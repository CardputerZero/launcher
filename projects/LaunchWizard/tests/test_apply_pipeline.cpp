/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

// Runs the real WizardService::apply() pipeline with LAUNCH_WIZARD_DRY_RUN=1:
// every system command is printed instead of executed, so the test can pin the
// step count, the step order (in particular that the first-boot root
// filesystem expansion runs after the APPLaunch handoff and before the final
// step), and the exact commands that are issued, without touching the host.
// Desktop finalization runs against a temporary fake root so its real file
// cleanup/write logic is exercised without touching the host's /etc.

#include "apply_checkpoint.h"
#include "first_boot_desktop.h"
#include "wizard_model.h"
#include "wizard_service.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

namespace fs = std::filesystem;

std::string make_test_directory()
{
    char pattern[] = "/tmp/launch-wizard-apply-XXXXXX";
    char *directory = mkdtemp(pattern);
    return directory ? directory : std::string{};
}

void remove_test_directory(const std::string &directory)
{
    std::error_code error;
    fs::remove_all(directory, error);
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

bool exists(const std::string &path)
{
    struct stat info {};
    return lstat(path.c_str(), &info) == 0;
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

} // namespace

TEST_CASE("launch wizard apply pipeline runs in dry-run mode")
{
    using namespace launch_wizard;

    const std::string directory = make_test_directory();
    if (directory.empty()) {
        FAIL("could not create the apply pipeline test directory");
    }
    const std::string checkpoint_path = directory + "/apply.state";
    const std::string attempt_path = directory + "/expansion.attempt";
    const std::string log_path = directory + "/commands.log";
    const std::string desktop_root = directory + "/desktop-root";
    seed_standard_desktop(desktop_root);
    if (setenv("LAUNCH_WIZARD_APPLY_CHECKPOINT", checkpoint_path.c_str(), 1) != 0 ||
        setenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT", attempt_path.c_str(), 1) != 0 ||
        setenv("LAUNCH_WIZARD_DESKTOP_ROOT", desktop_root.c_str(), 1) != 0) {
        remove_test_directory(directory);
        FAIL("could not point the apply state at the test directory");
    }

    WizardModel model;
    // Skip the Wi-Fi/Ethernet branch: the pipeline's network step is not what
    // this test covers, and skipping it keeps the dry-run log deterministic.
    model.network_skipped = true;
    model.ssh_enabled = true;
    model.username = "alice";
    model.password = "secret";
    model.confirm = "secret";

    std::vector<int> steps;
    std::vector<std::string> labels;
    std::string error;
    {
        StdoutCapture capture(log_path);
        CHECK_MESSAGE(capture.active(), "could not capture the dry-run command log");
        error = WizardService::apply(
            model, [&steps, &labels](const ProgressEvent &event) {
                steps.push_back(event.step);
                labels.push_back(event.label);
            });
    }
    const bool checkpoint_cleared = access(checkpoint_path.c_str(), F_OK) != 0;
    const bool attempt_recorded = access(attempt_path.c_str(), F_OK) == 0;
    const std::string commands = read_file(log_path);

    const std::string autologin_conf = desktop_root +
        "/etc/lightdm/lightdm.conf.d/zz-launchwizard-autologin.conf";
    const std::string autologin_content = read_file(autologin_conf);
    const std::string main_conf_before =
        read_file(desktop_root + "/etc/lightdm/lightdm.conf");

    // A second apply (for example after a settings-driven re-run) must not touch
    // the partition table again: the image gets one expansion attempt only.
    std::string second_commands;
    {
        StdoutCapture capture(log_path);
        CHECK_MESSAGE(capture.active(), "could not capture the second dry-run command log");
        const std::string second_error =
            WizardService::apply(model, [](const ProgressEvent &) {});
        capture.stop();
        CHECK_MESSAGE(second_error.empty(), "second dry-run apply returned an error");
        second_commands = read_file(log_path);
    }
    const std::string second_autologin_content = read_file(autologin_conf);
    const std::string main_conf_after = read_file(desktop_root + "/etc/lightdm/lightdm.conf");
    unsetenv("LAUNCH_WIZARD_APPLY_CHECKPOINT");
    unsetenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT");
    unsetenv("LAUNCH_WIZARD_DESKTOP_ROOT");

    CHECK_MESSAGE(error.empty(), "dry-run apply returned an error: " << error);

    const std::size_t expected_steps = static_cast<std::size_t>(kApplyStepCount);
    CHECK_MESSAGE(steps.size() == expected_steps,
                  "apply reported a different number of progress events than kApplyStepCount");
    CHECK_MESSAGE(labels.size() == steps.size(),
                  "apply progress labels and step numbers diverged");
    for (std::size_t index = 0; index < steps.size(); ++index)
        CHECK_MESSAGE(steps[index] == static_cast<int>(index) + 1,
                      "apply progress steps were not sequential");

    const auto find_label = [&labels](const char *label) -> std::size_t {
        for (std::size_t index = 0; index < labels.size(); ++index)
            if (labels[index] == label) return index;
        return labels.size();
    };
    CHECK_MESSAGE((find_label("Enabling APPLaunch service...") + 1 < labels.size() &&
                   find_label("Expanding root filesystem...") ==
                       static_cast<std::size_t>(kApplyStepCount) - 2),
                  "root expansion is not the step before finalization");
    CHECK_MESSAGE(find_label("Finalizing configuration...") ==
                      static_cast<std::size_t>(kApplyStepCount) - 1,
                  "finalization is not the last apply step");
    CHECK_MESSAGE(find_label("Configuring desktop login...") == 5,
                  "desktop finalization is not apply step 6");
    CHECK_MESSAGE(find_label("Configuring desktop login...") + 1 ==
                      find_label("Enabling APPLaunch service..."),
                  "desktop finalization does not precede the APPLaunch service step");
    CHECK_MESSAGE(find_label("Enabling APPLaunch service...") + 1 ==
                      find_label("Expanding root filesystem..."),
                  "root expansion does not follow the APPLaunch service step");

    // Desktop finalization is part of step 6, not a separate apply step.
    const std::size_t userconfig_cmd =
        commands.find("systemctl disable --now userconfig.service");
    const std::size_t piwiz_cmd = commands.find("pkill -x piwiz");
    const std::size_t b4_cmd =
        commands.find("env SUDO_USER=alice raspi-config nonint do_boot_behaviour B4");
    const std::size_t show_config_cmd = commands.find("--show-config");
    const std::size_t account_cmd = commands.find("chpasswd");
    const std::size_t enable_cmd = commands.find("loginctl enable-linger");
    CHECK_MESSAGE(userconfig_cmd != std::string::npos,
                  "desktop step did not disable userconfig.service");
    CHECK_MESSAGE(piwiz_cmd != std::string::npos, "desktop step did not stop piwiz");
    CHECK_MESSAGE(b4_cmd != std::string::npos, "desktop step did not run raspi-config B4");
    CHECK_MESSAGE(show_config_cmd != std::string::npos,
                  "desktop step did not attempt lightdm --show-config verification");
    CHECK_MESSAGE((account_cmd != std::string::npos && account_cmd < userconfig_cmd),
                  "desktop finalization ran before the account step");
    CHECK_MESSAGE((userconfig_cmd < enable_cmd && piwiz_cmd < enable_cmd && b4_cmd < enable_cmd),
                  "desktop finalization ran after the APPLaunch service step");

    // The requirement itself: the packaged raspi-config entry point is invoked
    // with --expand-rootfs before the markers are cleared and the wizard
    // disables its own service.
    const std::size_t expansion = commands.find("/usr/bin/raspi-config --expand-rootfs");
    const std::size_t finalization = commands.find("systemctl disable LaunchWizard.service");
    const std::size_t rearm_marker = commands.find("rm -f /tmp/LaunchWizard-dry-run/rearm-run-oobe");
    const std::size_t factory_marker = commands.find("rm -f /tmp/LaunchWizard-dry-run/run-oobe");
    CHECK_MESSAGE(expansion != std::string::npos,
                  "dry-run apply did not issue /usr/bin/raspi-config --expand-rootfs");
    CHECK_MESSAGE(finalization != std::string::npos,
                  "dry-run apply did not disable LaunchWizard.service");
    CHECK_MESSAGE((expansion != std::string::npos && finalization != std::string::npos &&
                   expansion < finalization),
                  "root expansion was not issued before the wizard disabled its service");
    CHECK_MESSAGE((factory_marker != std::string::npos && rearm_marker != std::string::npos),
                  "finalization did not drop both OOBE markers");
    CHECK_MESSAGE((factory_marker < finalization && rearm_marker < finalization),
                  "OOBE markers were not removed before LaunchWizard was disabled");
    CHECK_MESSAGE((expansion < factory_marker && expansion < rearm_marker),
                  "OOBE markers were removed before root expansion");
    CHECK_MESSAGE(commands.find("disable --now LaunchWizard") == std::string::npos,
                  "apply finalization still stops LaunchWizard with --now");
    CHECK_MESSAGE((commands.find("enable --now APPLaunch.service") != std::string::npos ||
                   commands.find("systemctl --user enable APPLaunch.service") != std::string::npos),
                  "APPLaunch was not enabled during apply");
    CHECK_MESSAGE(attempt_recorded, "root expansion attempt was not recorded");
    CHECK_MESSAGE(second_commands.find("/usr/bin/raspi-config --expand-rootfs") ==
                      std::string::npos,
                  "a second apply retried the root expansion");
    CHECK_MESSAGE(second_commands.find("systemctl disable LaunchWizard.service") !=
                      std::string::npos,
                  "a second apply did not re-disable LaunchWizard.service");
    const std::size_t second_marker =
        second_commands.find("rm -f /tmp/LaunchWizard-dry-run/run-oobe");
    const std::size_t second_disable =
        second_commands.find("systemctl disable LaunchWizard.service");
    CHECK_MESSAGE((second_marker != std::string::npos &&
                   second_disable != std::string::npos && second_marker < second_disable),
                  "a second apply disabled LaunchWizard before clearing the markers");

    // Desktop file state produced by the real helper against the fake root.
    CHECK_MESSAGE(!exists(desktop_root +
                          "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf"),
                  "desktop step kept the product first-boot LightDM config");
    CHECK_MESSAGE(autologin_content.find("autologin-user=alice") != std::string::npos,
                  "desktop step did not write autologin-user for the configured user");
    CHECK_MESSAGE(autologin_content.find("autologin-session=rpd-labwc") != std::string::npos,
                  "desktop step did not preserve the product autologin session");
    CHECK_MESSAGE(read_file(desktop_root + "/etc/lightdm/lightdm.conf.d/50-vendor.conf") ==
                      "[Seat:*]\ngreeter-hide-users=true\n",
                  "desktop step modified a non-product LightDM config");
    CHECK_MESSAGE(main_conf_before.find("autologin-user=alice") != std::string::npos,
                  "desktop step did not repair the main LightDM autologin user");
    CHECK_MESSAGE(main_conf_before.find("rpi-first-boot-wizard") == std::string::npos,
                  "desktop step left the legacy wizard user in the main LightDM config");
    CHECK_MESSAGE(!exists(desktop_root + "/var/lib/userconf-pi/autologin"),
                  "desktop step did not clear the userconf autologin marker");
    CHECK_MESSAGE(read_file(desktop_root + "/etc/xdg/autostart/piwiz.desktop").find("Hidden=true") !=
                      std::string::npos,
                  "desktop step did not hide piwiz autostart");
    const LightdmAutologinConfig effective =
        read_lightdm_autologin_config(desktop_root);
    CHECK_MESSAGE((effective.found && !effective.ambiguous && effective.user == "alice"),
                  "effective LightDM autologin user is not the configured user");

    // The second apply must keep the desktop state idempotent.
    CHECK_MESSAGE(second_autologin_content == autologin_content,
                  "a second apply rewrote the autologin config differently");
    CHECK_MESSAGE(main_conf_after == main_conf_before,
                  "a second apply changed the main LightDM config");
    int autologin_file_matches = 0;
    for (const auto &entry : fs::directory_iterator(desktop_root +
                                                    "/etc/lightdm/lightdm.conf.d")) {
        const std::string name = entry.path().filename().string();
        if (name.find("launchwizard-autologin") != std::string::npos)
            ++autologin_file_matches;
    }
    CHECK_MESSAGE(autologin_file_matches == 1,
                  "a second apply left duplicate LaunchWizard autologin fragments");
    CHECK_MESSAGE(checkpoint_cleared, "successful apply did not clear its checkpoint");

    // A failure in apply step 6 (desktop finalization) must leave the apply
    // checkpoint at that step, must not reach root expansion, marker cleanup or
    // LaunchWizard disabling, and must complete from the checkpoint on retry.
    const std::string failure_directory = make_test_directory();
    if (failure_directory.empty()) {
        remove_test_directory(directory);
        FAIL("could not create the step-6 failure test directory");
    }
    const std::string failure_checkpoint = failure_directory + "/apply.state";
    const std::string failure_attempt = failure_directory + "/expansion.attempt";
    const std::string failure_log_path = failure_directory + "/commands.log";
    const std::string failure_root = failure_directory + "/desktop-root";
    seed_standard_desktop(failure_root);
    std::error_code failure_error_code;
    fs::remove_all(failure_root + "/etc/lightdm/lightdm.conf.d", failure_error_code);
    write_file(failure_root + "/etc/lightdm/lightdm.conf.d", "not a directory\n");
    if (setenv("LAUNCH_WIZARD_APPLY_CHECKPOINT", failure_checkpoint.c_str(), 1) != 0 ||
        setenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT", failure_attempt.c_str(), 1) != 0 ||
        setenv("LAUNCH_WIZARD_DESKTOP_ROOT", failure_root.c_str(), 1) != 0) {
        remove_test_directory(directory);
        remove_test_directory(failure_directory);
        FAIL("could not point the step-6 failure test at its directory");
    }

    WizardModel failure_model;
    failure_model.network_skipped = true;
    failure_model.ssh_enabled = true;
    failure_model.username = "bob";
    failure_model.password = "pw";
    failure_model.confirm = "pw";
    std::string failure_error;
    std::string failure_commands;
    {
        StdoutCapture capture(failure_log_path);
        CHECK_MESSAGE(capture.active(), "could not capture the step-6 failure log");
        failure_error = WizardService::apply(failure_model, [](const ProgressEvent &) {});
        capture.stop();
        failure_commands = read_file(failure_log_path);
    }
    CHECK_MESSAGE(!failure_error.empty(), "broken desktop finalization did not fail apply");
    CHECK_MESSAGE(failure_error.find("not a directory") != std::string::npos,
                  "desktop step failure discarded its diagnostic");
    CHECK_MESSAGE(failure_commands.find("/usr/bin/raspi-config --expand-rootfs") ==
                      std::string::npos,
                  "failed desktop finalization still ran root expansion");
    CHECK_MESSAGE(failure_commands.find("rm -f /tmp/LaunchWizard-dry-run/run-oobe") ==
                      std::string::npos,
                  "failed desktop finalization still dropped the factory marker");
    CHECK_MESSAGE(failure_commands.find("systemctl disable LaunchWizard.service") ==
                      std::string::npos,
                  "failed desktop finalization still disabled LaunchWizard");
    const ApplyCheckpointStore failure_store(failure_checkpoint);
    int failed_next_step = -1;
    std::string failure_load_error;
    const ApplyCheckpointLoad failed_load =
        failure_store.load(wizard_configuration_fingerprint(failure_model),
                           failed_next_step, failure_load_error);
    CHECK_MESSAGE((failed_load == ApplyCheckpointLoad::Resume && failed_next_step == 5),
                  "step-6 failure did not keep the checkpoint at the desktop step");

    // Repair the fake root and retry. The checkpoint contract deliberately
    // replays the whole pipeline from step 1 on a new invocation, while keeping
    // the failed step recorded for diagnostics; the retry must complete, drop
    // the markers before disabling LaunchWizard, and clear the checkpoint.
    fs::remove(failure_root + "/etc/lightdm/lightdm.conf.d", failure_error_code);
    std::string retry_error;
    std::string retry_commands;
    {
        StdoutCapture capture(failure_log_path);
        CHECK_MESSAGE(capture.active(), "could not capture the step-6 retry log");
        retry_error = WizardService::apply(failure_model, [](const ProgressEvent &) {});
        capture.stop();
        retry_commands = read_file(failure_log_path);
    }
    CHECK_MESSAGE(retry_error.empty(),
                  "retry from the desktop checkpoint failed: " << retry_error);
    CHECK_MESSAGE(retry_commands.find("/usr/bin/raspi-config --expand-rootfs") !=
                      std::string::npos,
                  "retry from the desktop checkpoint did not run root expansion");
    const std::size_t retry_marker =
        retry_commands.find("rm -f /tmp/LaunchWizard-dry-run/run-oobe");
    const std::size_t retry_disable =
        retry_commands.find("systemctl disable LaunchWizard.service");
    CHECK_MESSAGE((retry_marker != std::string::npos &&
                   retry_disable != std::string::npos && retry_marker < retry_disable),
                  "retry from the desktop checkpoint disabled LaunchWizard before clearing markers");
    const LightdmAutologinConfig retry_effective =
        read_lightdm_autologin_config(failure_root);
    CHECK_MESSAGE((retry_effective.found && !retry_effective.ambiguous &&
                   retry_effective.user == "bob"),
                  "retry from the desktop checkpoint did not configure the new user");
    CHECK_MESSAGE(access(failure_checkpoint.c_str(), F_OK) != 0,
                  "retry from the desktop checkpoint did not clear the checkpoint");
    unsetenv("LAUNCH_WIZARD_APPLY_CHECKPOINT");
    unsetenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT");
    unsetenv("LAUNCH_WIZARD_DESKTOP_ROOT");

    remove_test_directory(directory);
    remove_test_directory(failure_directory);
}
