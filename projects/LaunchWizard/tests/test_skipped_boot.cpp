/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

// Covers the skip-path first boot with LAUNCH_WIZARD_DRY_RUN=1: when the OOBE is
// skipped on a factory card (Imager provisioned the account), the wizard must
// expand the root filesystem and reboot instead of handing off, and the next
// boot must hand off without touching the partition table again. Every system
// command is printed instead of executed, so the test pins the command order
// without touching the host. Desktop finalization runs against temporary fake
// roots so the real cleanup/file logic is exercised without touching /etc.

#include "first_boot_desktop.h"
#include "wizard_service.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

namespace fs = std::filesystem;

// Keep in sync with the dry-run marker paths in wizard_service.cpp.
constexpr const char *kDryRunDirectory = "/tmp/LaunchWizard-dry-run";
constexpr const char *kFactoryMarker = "/tmp/LaunchWizard-dry-run/run-oobe";
constexpr const char *kRearmMarker = "/tmp/LaunchWizard-dry-run/rearm-run-oobe";
// The one-shot expansion attempt is redirected here via
// LAUNCH_WIZARD_EXPANSION_ATTEMPT so the test never sees another run's marker.
constexpr const char *kExpansionAttempt =
    "/tmp/LaunchWizard-dry-run/skipped-boot-expansion.attempt";

int failures = 0;

void expect(bool condition, const std::string &message)
{
    if (!condition) {
        std::cerr << "skipped boot test failed: " << message << '\n';
        ++failures;
    }
}

std::string read_file(const std::string &path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) return {};
    std::ostringstream content;
    content << input.rdbuf();
    return content.str();
}

void write_file(const std::string &path, const std::string &content, mode_t mode = 0644)
{
    std::error_code error;
    fs::create_directories(fs::path(path).parent_path(), error);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << content;
    output.close();
    chmod(path.c_str(), mode);
}

bool path_exists(const std::string &path)
{
    struct stat info {};
    return lstat(path.c_str(), &info) == 0;
}

std::string make_temp_directory()
{
    char pattern[] = "/tmp/launch-wizard-skipped-XXXXXX";
    char *directory = mkdtemp(pattern);
    return directory ? directory : std::string{};
}

void remove_directory(const std::string &directory)
{
    std::error_code error;
    fs::remove_all(directory, error);
}

void seed_standard_desktop(const std::string &root)
{
    write_file(root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
    write_file(root + "/etc/systemd/system/userconfig.service", "[Unit]\n", 0644);
    write_file(root + "/var/lib/userconf-pi/autologin", "");
    write_file(root + "/etc/xdg/autostart/piwiz.desktop",
               "[Desktop Entry]\nType=Application\nName=piwiz\nExec=piwiz\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/50-vendor.conf",
               "[Seat:*]\ngreeter-hide-users=true\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf",
               "[Seat:*]\nautologin-user=rpi-first-boot-wizard\nautologin-session=rpd-labwc\n");
    write_file(root + "/etc/lightdm/lightdm.conf",
               "[Seat:*]\nautologin-user=rpi-first-boot-wizard\nuser-session=rpd-labwc\n");
}

void seed_lite_root(const std::string &root)
{
    write_file(root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
    write_file(root + "/etc/systemd/system/userconfig.service", "[Unit]\n", 0644);
    write_file(root + "/var/lib/userconf-pi/autologin", "");
    write_file(root + "/etc/xdg/autostart/piwiz.desktop",
               "[Desktop Entry]\nExec=piwiz\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf",
               "[Seat:*]\nautologin-user=rpi-first-boot-wizard\nautologin-session=rpd-labwc\n");
    write_file(root + "/etc/systemd/system/getty@tty1.service.d/autologin.conf",
               "[Service]\nExecStart=\n"
               "ExecStart=-/sbin/agetty --autologin rpi-first-boot-wizard "
               "--noclear %I $TERM\n");
}

void seed_broken_conf_dir(const std::string &root)
{
    seed_standard_desktop(root);
    std::error_code error;
    fs::remove_all(root + "/etc/lightdm/lightdm.conf.d", error);
    write_file(root + "/etc/lightdm/lightdm.conf.d", "not a directory\n");
}

// Redirects std::printf output produced by the dry-run command logger.
class StdoutCapture {
public:
    explicit StdoutCapture(const std::string &path)
    {
        file_ = std::fopen(path.c_str(), "w");
        std::fflush(stdout);
        original_ = dup(STDOUT_FILENO);
        if (file_ && original_ >= 0)
            dup2(fileno(file_), STDOUT_FILENO);
    }

    ~StdoutCapture() { stop(); }

    bool active() const { return file_ != nullptr && original_ >= 0; }

    void stop()
    {
        if (stopped_) return;
        stopped_ = true;
        std::fflush(stdout);
        if (file_) {
            if (original_ >= 0)
                dup2(original_, STDOUT_FILENO);
            std::fclose(file_);
            file_ = nullptr;
        }
        if (original_ >= 0) {
            close(original_);
            original_ = -1;
        }
    }

private:
    std::FILE *file_ = nullptr;
    int original_ = -1;
    bool stopped_ = false;
};

void enter_dry_run_directory()
{
    if (mkdir(kDryRunDirectory, 0700) != 0 && errno != EEXIST)
        std::cerr << "could not create " << kDryRunDirectory << ": "
                  << std::strerror(errno) << '\n';
}

void clear_markers()
{
    unlink(kFactoryMarker);
    unlink(kRearmMarker);
    unlink(kExpansionAttempt);
}

void create_factory_marker()
{
    std::FILE *file = std::fopen(kFactoryMarker, "w");
    if (file) std::fclose(file);
}

}  // namespace

int main()
{
    using namespace launch_wizard;

    enter_dry_run_directory();
    clear_markers();
    unsetenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE");

    const std::string temp_directory = make_temp_directory();
    if (temp_directory.empty()) {
        std::cerr << "could not create the skipped boot test directory\n";
        return 1;
    }
    const std::string desktop_root = temp_directory + "/desktop";
    const std::string lite_root = temp_directory + "/lite";
    const std::string broken_root = temp_directory + "/broken";
    const std::string handoff_fail_root = temp_directory + "/handoff-fail";
    seed_standard_desktop(desktop_root);
    seed_lite_root(lite_root);
    seed_broken_conf_dir(broken_root);
    seed_standard_desktop(handoff_fail_root);

    if (setenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT", kExpansionAttempt, 1) != 0 ||
        setenv("LAUNCH_WIZARD_DESKTOP_ROOT", desktop_root.c_str(), 1) != 0) {
        std::cerr << "could not configure the dry-run test environment\n";
        remove_directory(temp_directory);
        return 1;
    }

    const std::string log_path = std::string(kDryRunDirectory) + "/skipped-boot.log";

    // First boot: factory marker still present -> expand and reboot.
    create_factory_marker();
    std::string commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the dry-run command log");
        const bool rebooted = WizardService::expand_rootfs_for_skipped_boot();
        capture.stop();
        expect(rebooted, "factory skip did not request a reboot");
        commands = read_file(log_path);
    }

    const std::size_t expansion = commands.find("/usr/bin/raspi-config --expand-rootfs");
    const std::size_t factory_removed = commands.find(std::string("rm -f ") + kFactoryMarker);
    const std::size_t rearm_removed = commands.find(std::string("rm -f ") + kRearmMarker);
    const std::size_t reboot = commands.find("systemctl reboot");
    const std::size_t handoff = commands.find("loginctl enable-linger");
    expect(expansion != std::string::npos,
           "factory skip did not run /usr/bin/raspi-config --expand-rootfs");
    expect(reboot != std::string::npos, "factory skip did not reboot");
    expect(factory_removed != std::string::npos,
           "factory skip did not drop the factory marker");
    expect(rearm_removed != std::string::npos,
           "factory skip did not drop the re-arm marker");
    expect(expansion != std::string::npos && factory_removed != std::string::npos &&
               factory_removed < reboot,
           "factory marker was not dropped between expansion and reboot");
    expect(expansion != std::string::npos && expansion < reboot,
           "root expansion was not issued before the reboot");
    expect(handoff == std::string::npos,
           "skip expansion also handed off to APPLaunch");
    expect(path_exists(kExpansionAttempt),
           "factory skip did not record the one-shot expansion attempt");

    // The attempt is recorded before raspi-config runs, so even with the factory
    // marker still in place (power loss before the marker cleanup) a second skip
    // must not expand or reboot again.
    std::string retry_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the retry dry-run log");
        const bool rebooted = WizardService::expand_rootfs_for_skipped_boot();
        capture.stop();
        expect(!rebooted, "a second skip retried the expansion");
        retry_commands = read_file(log_path);
    }
    expect(retry_commands.empty(), "a second skip issued commands again");

    // The dry-run logger never deletes files; model the reboot by clearing the
    // OOBE markers only (the attempt marker persists on the device), then check
    // the next boot hands off without expanding again.
    unlink(kFactoryMarker);
    unlink(kRearmMarker);
    std::string second_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the second dry-run log");
        const bool rebooted = WizardService::expand_rootfs_for_skipped_boot();
        capture.stop();
        expect(!rebooted, "skip after the expansion reboot requested another reboot");
        second_commands = read_file(log_path);
    }
    expect(second_commands.empty(),
           "skip after the expansion reboot issued commands again");

    // finish_configured_system() on a factory-skipped card: desktop finalization
    // runs before the expansion reboot so the rebooted system is clean, then the
    // expansion, marker cleanup and reboot are issued without a handoff.
    unlink(kExpansionAttempt);
    create_factory_marker();
    std::string finish_expand_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the finish dry-run log");
        const int result = WizardService::finish_configured_system();
        capture.stop();
        expect(result == 0, "finish_configured_system reported a failure");
        finish_expand_commands = read_file(log_path);
    }
    const std::size_t finish_userconfig =
        finish_expand_commands.find("systemctl disable --now userconfig.service");
    const std::size_t finish_piwiz = finish_expand_commands.find("pkill -x piwiz");
    const std::size_t finish_b4 =
        finish_expand_commands.find("env SUDO_USER=pi raspi-config nonint do_boot_behaviour B4");
    const std::size_t finish_expansion =
        finish_expand_commands.find("/usr/bin/raspi-config --expand-rootfs");
    const std::size_t finish_marker =
        finish_expand_commands.find(std::string("rm -f ") + kFactoryMarker);
    const std::size_t finish_reboot = finish_expand_commands.find("systemctl reboot");
    expect(finish_userconfig != std::string::npos && finish_piwiz != std::string::npos &&
               finish_b4 != std::string::npos,
           "skip path did not run desktop first-boot finalization before expansion");
    expect(finish_userconfig < finish_expansion && finish_piwiz < finish_expansion &&
               finish_b4 < finish_expansion,
           "desktop finalization did not run before the skip expansion");
    expect(finish_expansion != std::string::npos,
           "finish_configured_system did not expand the skipped factory card");
    expect(finish_reboot != std::string::npos,
           "finish_configured_system did not reboot after expansion");
    expect(finish_marker != std::string::npos && finish_marker < finish_reboot,
           "finish_configured_system did not drop the factory marker before reboot");
    expect(finish_expand_commands.find("loginctl enable-linger") == std::string::npos,
           "skip expansion handed off instead of rebooting");
    expect(!path_exists(desktop_root +
                        "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf"),
           "skip path did not remove the product first-boot LightDM config");
    const std::string skip_autologin = read_file(
        desktop_root + "/etc/lightdm/lightdm.conf.d/zz-launchwizard-autologin.conf");
    expect(skip_autologin.find("autologin-user=pi") != std::string::npos,
           "skip path did not write autologin-user for the configured user");
    expect(skip_autologin.find("autologin-session=rpd-labwc") != std::string::npos,
           "skip path did not preserve the product autologin session");
    expect(read_file(desktop_root + "/etc/lightdm/lightdm.conf").find(
               "autologin-user=pi") != std::string::npos,
           "skip path did not repair the main LightDM autologin user");
    const std::string skip_main_conf = read_file(desktop_root + "/etc/lightdm/lightdm.conf");
    expect(read_file(desktop_root + "/etc/lightdm/lightdm.conf.d/50-vendor.conf") ==
               "[Seat:*]\ngreeter-hide-users=true\n",
           "skip path modified a non-product LightDM config");
    const LightdmAutologinConfig skip_effective =
        read_lightdm_autologin_config(desktop_root);
    expect(skip_effective.found && !skip_effective.ambiguous &&
               skip_effective.user == "pi",
           "skip path effective LightDM autologin user is not the UID 1000 user");

    // Model the reboot: the expansion path removed the markers, and the next
    // boot reaches the post-expansion skip path, which must verify the desktop
    // again (idempotently), hand off to APPLaunch, clear markers and disable
    // LaunchWizard without --now, and never expand again.
    unlink(kFactoryMarker);
    unlink(kRearmMarker);
    std::string handoff_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the post-expansion handoff log");
        const int result = WizardService::finish_configured_system();
        capture.stop();
        expect(result == 0, "post-expansion skip handoff reported a failure");
        handoff_commands = read_file(log_path);
    }
    expect(handoff_commands.find("/usr/bin/raspi-config --expand-rootfs") ==
               std::string::npos,
           "post-expansion skip path retried the root expansion");
    expect(handoff_commands.find("systemctl reboot") == std::string::npos,
           "post-expansion skip path requested another reboot");
    expect(handoff_commands.find("systemctl --global disable APPLaunch.service") !=
               std::string::npos,
           "post-expansion handoff did not remove legacy global APPLaunch enablement");
    expect(handoff_commands.find("loginctl enable-linger pi") != std::string::npos,
           "post-expansion handoff did not enable linger for UID 1000");
    expect(handoff_commands.find("enable --now APPLaunch.service") != std::string::npos,
           "post-expansion handoff did not start and enable APPLaunch");
    const std::size_t active_check =
        handoff_commands.find("is-active --quiet APPLaunch.service");
    const std::size_t handoff_factory_marker =
        handoff_commands.find(std::string("rm -f ") + kFactoryMarker);
    const std::size_t handoff_rearm_marker =
        handoff_commands.find(std::string("rm -f ") + kRearmMarker);
    const std::size_t wizard_disable =
        handoff_commands.find("systemctl disable LaunchWizard.service");
    expect(active_check != std::string::npos,
           "post-expansion handoff did not verify APPLaunch active");
    expect(handoff_factory_marker != std::string::npos &&
               handoff_rearm_marker != std::string::npos,
           "post-expansion handoff did not clear the OOBE markers");
    expect(wizard_disable != std::string::npos,
           "post-expansion handoff did not disable LaunchWizard.service");
    expect(active_check < handoff_factory_marker &&
               active_check < handoff_rearm_marker,
           "post-expansion handoff cleared markers before APPLaunch was active");
    expect(handoff_factory_marker < wizard_disable &&
               handoff_rearm_marker < wizard_disable,
           "post-expansion handoff disabled LaunchWizard before clearing the markers");
    expect(handoff_commands.find("disable --now LaunchWizard") == std::string::npos,
           "post-expansion handoff stopped LaunchWizard with --now");
    expect(handoff_commands.find("started APPLaunch for pi and disabled LaunchWizard.service") !=
               std::string::npos,
           "post-expansion handoff did not report success");
    expect(read_file(desktop_root + "/etc/lightdm/lightdm.conf.d/zz-launchwizard-autologin.conf") ==
               skip_autologin,
           "post-expansion desktop finalization was not idempotent");
    expect(read_file(desktop_root + "/etc/lightdm/lightdm.conf") == skip_main_conf,
           "post-expansion desktop finalization broke the main LightDM config");

    // A repeated post-expansion skip run (for example if LaunchWizard is
    // re-enabled or the first handoff failed after the reboot) must still not
    // expand and must still clean markers before disabling.
    std::string repeat_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the repeated handoff log");
        const int result = WizardService::finish_configured_system();
        capture.stop();
        expect(result == 0, "repeated post-expansion skip handoff reported a failure");
        repeat_commands = read_file(log_path);
    }
    expect(repeat_commands.find("/usr/bin/raspi-config --expand-rootfs") ==
               std::string::npos,
           "repeated skip handoff retried the root expansion");
    expect(repeat_commands.find("disable --now LaunchWizard") == std::string::npos,
           "repeated skip handoff used --now");
    const std::size_t repeat_marker =
        repeat_commands.find(std::string("rm -f ") + kFactoryMarker);
    const std::size_t repeat_disable =
        repeat_commands.find("systemctl disable LaunchWizard.service");
    expect(repeat_marker != std::string::npos && repeat_disable != std::string::npos &&
               repeat_marker < repeat_disable,
           "repeated skip handoff disabled LaunchWizard before clearing markers");

    // Lite image skip path: no LightDM/desktop, so the desktop setup is skipped
    // with a log line while cleanup, expansion and reboot still work.
    setenv("LAUNCH_WIZARD_DESKTOP_ROOT", lite_root.c_str(), 1);
    unlink(kExpansionAttempt);
    create_factory_marker();
    std::string lite_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the lite skip log");
        const int result = WizardService::finish_configured_system();
        capture.stop();
        expect(result == 0, "lite skip finish reported a failure");
        lite_commands = read_file(log_path);
    }
    expect(lite_commands.find("systemctl disable --now userconfig.service") !=
               std::string::npos,
           "lite skip path did not clean up userconfig.service");
    expect(lite_commands.find("systemctl set-default graphical.target") ==
               std::string::npos,
           "lite skip path set a graphical target");
    expect(lite_commands.find("do_boot_behaviour") == std::string::npos,
           "lite skip path ran raspi-config B4");
    expect(lite_commands.find("--show-config") == std::string::npos,
           "lite skip path ran lightdm --show-config");
    expect(lite_commands.find("no LightDM desktop present") != std::string::npos,
           "lite skip path did not log the missing desktop");
    expect(lite_commands.find("/usr/bin/raspi-config --expand-rootfs") !=
               std::string::npos,
           "lite skip path did not expand the factory card");
    expect(lite_commands.find("systemctl reboot") != std::string::npos,
           "lite skip path did not reboot after expansion");
    expect(!path_exists(lite_root + "/etc/lightdm/lightdm.conf.d/zz-launchwizard-autologin.conf"),
           "lite skip path created a LightDM autologin config");
    expect(!path_exists(lite_root +
                        "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf"),
           "lite skip path kept the product first-boot LightDM config");
    expect(read_file(lite_root +
                     "/etc/systemd/system/getty@tty1.service.d/autologin.conf")
                   .find("--autologin rpi-first-boot-wizard") != std::string::npos,
           "lite skip path modified the TTY1 autologin drop-in");

    // A desktop-finalization failure must stop before expansion/reboot/handoff
    // and keep the OOBE state retryable; fixing the fixture must allow the next
    // attempt to complete.
    setenv("LAUNCH_WIZARD_DESKTOP_ROOT", broken_root.c_str(), 1);
    unlink(kExpansionAttempt);
    create_factory_marker();
    std::string broken_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the broken desktop log");
        const int result = WizardService::finish_configured_system();
        capture.stop();
        expect(result == 3,
               "broken desktop finalization did not return the skip failure code");
        broken_commands = read_file(log_path);
    }
    expect(broken_commands.find("/usr/bin/raspi-config --expand-rootfs") ==
               std::string::npos,
           "broken desktop finalization still expanded the card");
    expect(broken_commands.find("systemctl reboot") == std::string::npos,
           "broken desktop finalization still rebooted");
    expect(broken_commands.find("loginctl enable-linger") == std::string::npos,
           "broken desktop finalization still handed off to APPLaunch");
    expect(broken_commands.find(std::string("rm -f ") + kFactoryMarker) ==
               std::string::npos,
           "broken desktop finalization dropped the factory marker before failing");
    expect(path_exists(kFactoryMarker),
           "broken desktop finalization removed the factory marker");

    // Retry boot where APPLaunch is already active: the same skip failure must
    // report APPLaunch-active (2) instead of the generic failure code, without
    // touching expansion/reboot/handoff or clearing the markers.
    setenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE", "1", 1);
    std::string broken_active_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the active broken desktop log");
        const int result = WizardService::finish_configured_system();
        capture.stop();
        expect(result == 2,
               "broken desktop with active APPLaunch did not return active code 2");
        broken_active_commands = read_file(log_path);
    }
    expect(broken_active_commands.find("/usr/bin/raspi-config --expand-rootfs") ==
               std::string::npos,
           "active APPLaunch retry still expanded the card");
    expect(broken_active_commands.find("systemctl reboot") == std::string::npos,
           "active APPLaunch retry still rebooted");
    expect(broken_active_commands.find("loginctl enable-linger") == std::string::npos,
           "active APPLaunch retry still handed off");
    expect(broken_active_commands.find(std::string("rm -f ") + kFactoryMarker) ==
               std::string::npos,
           "active APPLaunch retry still dropped the factory marker");
    unsetenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE");

    std::error_code remove_error;
    fs::remove(broken_root + "/etc/lightdm/lightdm.conf.d", remove_error);
    std::string repaired_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the repaired desktop log");
        const int result = WizardService::finish_configured_system();
        capture.stop();
        expect(result == 0, "repaired desktop finalization still failed");
        repaired_commands = read_file(log_path);
    }
    expect(repaired_commands.find("/usr/bin/raspi-config --expand-rootfs") !=
               std::string::npos,
           "retry after desktop failure did not expand the card");

    // An early handoff failure (before APPLaunch is confirmed active) must
    // query UID 1000's APPLaunch state: if a previous boot already left it
    // active, return 2 (no wizard); otherwise return 3 (skip failure, no OOBE).
    setenv("LAUNCH_WIZARD_DESKTOP_ROOT", handoff_fail_root.c_str(), 1);
    unlink(kFactoryMarker);
    unlink(kRearmMarker);
    setenv("LAUNCH_WIZARD_DRY_RUN_FAIL_COMMAND", "loginctl enable-linger", 1);
    setenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE", "1", 1);
    std::string early_active_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the early-active handoff log");
        const int result = WizardService::finish_configured_system();
        capture.stop();
        expect(result == 2,
               "early handoff failure with active APPLaunch did not return 2");
        early_active_commands = read_file(log_path);
    }
    expect(early_active_commands.find("loginctl enable-linger") != std::string::npos,
           "early handoff failure test did not reach the injected command");
    expect(early_active_commands.find("enable --now APPLaunch.service") ==
               std::string::npos,
           "early handoff failure continued past the injected command");
    expect(early_active_commands.find("systemctl disable LaunchWizard.service") ==
               std::string::npos,
           "early handoff failure disabled LaunchWizard");

    unsetenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE");
    std::string early_failed_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the early-failure handoff log");
        const int result = WizardService::finish_configured_system();
        capture.stop();
        expect(result == 3,
               "early handoff failure with inactive APPLaunch did not return 3");
        early_failed_commands = read_file(log_path);
    }
    expect(early_failed_commands.find("systemctl disable LaunchWizard.service") ==
               std::string::npos,
           "early handoff failure disabled LaunchWizard");

    unsetenv("LAUNCH_WIZARD_DRY_RUN_FAIL_COMMAND");
    std::string early_retry_commands;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the early-failure retry log");
        const int result = WizardService::finish_configured_system();
        capture.stop();
        expect(result == 0, "retry after early handoff failure still failed");
        early_retry_commands = read_file(log_path);
    }
    expect(early_retry_commands.find("enable --now APPLaunch.service") !=
               std::string::npos,
           "retry after early handoff failure did not start APPLaunch");
    expect(early_retry_commands.find("systemctl disable LaunchWizard.service") !=
               std::string::npos,
           "retry after early handoff failure did not disable LaunchWizard");

    unsetenv("LAUNCH_WIZARD_DESKTOP_ROOT");
    unsetenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT");
    clear_markers();
    unlink(log_path.c_str());
    remove_directory(temp_directory);

    if (failures != 0) {
        std::cerr << "Wizard skipped boot tests failed (" << failures << ")\n";
        return 1;
    }
    std::cout << "Wizard skipped boot tests passed\n";
    return 0;
}
