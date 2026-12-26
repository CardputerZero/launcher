/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "first_boot_desktop.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

namespace fs = std::filesystem;

class TempRoot {
public:
    TempRoot()
    {
        char pattern[] = "/tmp/launch-wizard-desktop-XXXXXX";
        char *directory = mkdtemp(pattern);
        if (directory)
            root_ = directory;
    }

    ~TempRoot()
    {
        if (root_.empty())
            return;
        std::error_code error;
        fs::remove_all(root_, error);
    }

    const std::string &path() const { return root_; }
    std::string operator+(const std::string &relative) const { return root_ + relative; }

private:
    std::string root_;
};

std::string read_file(const std::string &path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return {};
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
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

bool exists(const std::string &path)
{
    struct stat info {};
    return lstat(path.c_str(), &info) == 0;
}

std::string joined(const std::vector<std::string> &args)
{
    std::string result;
    for (const std::string &arg : args) {
        if (!result.empty())
            result += ' ';
        result += arg;
    }
    return result;
}

struct FakeRunner {
    std::vector<std::string> calls;
    std::function<launch_wizard::DesktopCommandResult(const std::vector<std::string> &)> respond;

    launch_wizard::DesktopCommandResult run(const std::vector<std::string> &args)
    {
        calls.push_back(joined(args));
        if (respond)
            return respond(args);
        return {};
    }

    bool has_call(const std::string &needle) const
    {
        for (const std::string &call : calls) {
            if (call.find(needle) != std::string::npos)
                return true;
        }
        return false;
    }

    std::size_t index_of(const std::string &needle) const
    {
        for (std::size_t index = 0; index < calls.size(); ++index) {
            if (calls[index].find(needle) != std::string::npos)
                return index;
        }
        return calls.size();
    }
};

std::vector<std::string> list_conf_names(const std::string &root)
{
    std::vector<std::string> names;
    std::error_code error;
    const fs::path directory = fs::path(root) / "etc/lightdm/lightdm.conf.d";
    if (!fs::exists(directory, error))
        return names;
    for (const auto &entry : fs::directory_iterator(directory, error)) {
        if (entry.is_regular_file())
            names.push_back(entry.path().filename().string());
    }
    std::sort(names.begin(), names.end());
    return names;
}

void seed_standard_desktop(const TempRoot &root)
{
    write_file(root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
    write_file(root + "/etc/systemd/system/userconfig.service", "[Unit]\n", 0644);
    write_file(root + "/var/lib/userconf-pi/autologin", "");
    write_file(root + "/etc/xdg/autostart/piwiz.desktop",
               "[Desktop Entry]\nType=Application\nName=piwiz\nExec=piwiz\n");
    write_file(root + "/etc/xdg/autostart/piwiz.desktop.dpkg-old", "old\n");
    write_file(root + "/home/alice/.config/autostart/piwiz.desktop",
               "[Desktop Entry]\nExec=piwiz\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/50-vendor.conf",
               "[Seat:*]\ngreeter-hide-users=true\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/99-vendor.conf",
               "[Seat:*]\nallow-guest=false\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/50-launchwizard-autologin.conf",
               "[Seat:*]\nautologin-user=stale\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf",
               "[Seat:*]\nautologin-user=rpi-first-boot-wizard\nautologin-session=rpd-labwc\n");
    write_file(root + "/etc/lightdm/lightdm.conf",
               "[LightDM]\nbackup-logs=true\n\n[Seat:*]\n"
               "autologin-user=rpi-first-boot-wizard\nuser-session=rpd-labwc\n");
    write_file(root + "/etc/systemd/system/getty@tty1.service.d/autologin.conf",
               "[Service]\nExecStart=-/sbin/agetty --autologin rpi-first-boot-wizard "
               "--noclear %I $TERM\n");
}

launch_wizard::DesktopFinalizeOptions options_for(const TempRoot &root,
                                                  std::vector<std::string> *logs = nullptr)
{
    launch_wizard::DesktopFinalizeOptions options;
    options.root = root.path();
    options.apply_user_ownership = false;
    if (logs) {
        options.log = [logs](const std::string &message) {
            logs->push_back(message);
        };
    }
    return options;
}

TEST_CASE("standard_desktop_cleanup_and_idempotency")
{
    TempRoot root;
    seed_standard_desktop(root);
    FakeRunner runner;
    std::vector<std::string> logs;
    const auto run = [&runner](const std::vector<std::string> &args) {
        return runner.run(args);
    };

    const launch_wizard::DesktopFinalizeResult first =
        launch_wizard::finalize_first_boot_desktop("alice", run, options_for(root, &logs));
    CHECK_MESSAGE(first.error.empty(), "standard desktop finalization failed: ", first.error);
    CHECK_MESSAGE(first.lightdm_present, "LightDM was not detected");
    CHECK_MESSAGE(first.raspi_config_present, "raspi-config was not detected");
    CHECK_MESSAGE(first.desktop_present, "desktop was not detected");
    CHECK_MESSAGE(first.ran_desktop_setup, "standard desktop setup did not run");
    CHECK_MESSAGE(first.verified, "standard desktop setup was not verified");
    CHECK_MESSAGE(!first.verified_via_tool,
           "fallback verification should be used when show-config gives no output");

    CHECK_MESSAGE(runner.calls.size() == 6, "unexpected standard desktop command count");
    CHECK_MESSAGE(runner.index_of("systemctl disable --now userconfig.service") == 0,
           "userconfig.service was not stopped and disabled first");
    CHECK_MESSAGE(runner.index_of("pkill -x piwiz") == 1, "piwiz was not stopped");
    CHECK_MESSAGE(runner.index_of("systemctl set-default graphical.target") == 2,
           "graphical.target was not set");
    CHECK_MESSAGE(runner.index_of("env SUDO_USER=alice raspi-config nonint do_boot_behaviour B4") == 3,
           "raspi-config B4 was not run for the configured user");
    CHECK_MESSAGE(runner.index_of("systemctl daemon-reload") == 4,
           "systemd was not reloaded after removing the TTY1 autologin drop-in");
    CHECK_MESSAGE(runner.index_of("--show-config") == 5,
           "lightdm --show-config was not attempted before file fallback");

    CHECK_MESSAGE(!exists(root + "/var/lib/userconf-pi/autologin"),
           "userconf autologin marker was not removed");
    CHECK_MESSAGE(!exists(root + "/var/lib/userconf-pi"),
           "empty userconf directory was not removed");
    CHECK_MESSAGE(!exists(root + "/etc/xdg/autostart/piwiz.desktop.dpkg-old"),
           "stale piwiz dpkg file was not removed");
    const std::string system_piwiz = read_file(root + "/etc/xdg/autostart/piwiz.desktop");
    CHECK_MESSAGE(system_piwiz.find("Hidden=true") != std::string::npos,
           "system piwiz autostart was not hidden");
    const std::string user_piwiz =
        read_file(root + "/home/alice/.config/autostart/piwiz.desktop");
    CHECK_MESSAGE(user_piwiz.find("Hidden=true") != std::string::npos,
           "user piwiz autostart was not hidden");
    struct stat piwiz_info {};
    CHECK_MESSAGE((stat((root + "/etc/xdg/autostart/piwiz.desktop").c_str(), &piwiz_info) == 0 &&
               (piwiz_info.st_mode & 0777) == 0644),
           "hidden piwiz entry does not have mode 0644");

    CHECK_MESSAGE(!exists(root + "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf"),
           "product first-boot LightDM config was not removed");
    CHECK_MESSAGE(!exists(root + "/etc/lightdm/lightdm.conf.d/50-launchwizard-autologin.conf"),
           "legacy LaunchWizard autologin config was not removed");
    CHECK_MESSAGE(read_file(root + "/etc/lightdm/lightdm.conf.d/50-vendor.conf") ==
               "[Seat:*]\ngreeter-hide-users=true\n",
           "non-product LightDM config was modified or removed");
    CHECK_MESSAGE(read_file(root + "/etc/lightdm/lightdm.conf.d/99-vendor.conf") ==
               "[Seat:*]\nallow-guest=false\n",
           "another vendor 99- LightDM config was modified or removed");

    const std::string conf_name = fs::path(first.autologin_conf_path).filename().string();
    CHECK_MESSAGE(conf_name == "zz-launchwizard-autologin.conf",
           "unexpected autologin config name: ", conf_name);
    CHECK_MESSAGE(conf_name > "50-vendor.conf", "autologin config does not sort after vendor config");
    const std::string autologin_conf = read_file(first.autologin_conf_path);
    CHECK_MESSAGE(autologin_conf.find("autologin-user=alice") != std::string::npos,
           "autologin config does not target the UID 1000 user");
    CHECK_MESSAGE(autologin_conf.find("autologin-user-timeout=0") != std::string::npos,
           "autologin config does not disable the autologin timeout");
    CHECK_MESSAGE(autologin_conf.find("autologin-session=rpd-labwc") != std::string::npos,
           "product autologin session was not preserved");
    CHECK_MESSAGE(!exists(root + "/etc/lightdm/lightdm.conf.d/50-launchwizard-autologin.conf"),
           "obsolete product autologin file remains");

    const std::string main_conf = read_file(root + "/etc/lightdm/lightdm.conf");
    CHECK_MESSAGE(main_conf.find("autologin-user=alice") != std::string::npos,
           "main lightdm.conf still overrides autologin-user");
    CHECK_MESSAGE(main_conf.find("rpi-first-boot-wizard") == std::string::npos,
           "main lightdm.conf still contains the legacy wizard user");
    CHECK_MESSAGE((main_conf.find("backup-logs=true") != std::string::npos &&
               main_conf.find("user-session=rpd-labwc") != std::string::npos),
           "main lightdm.conf unrelated settings were not preserved");
    CHECK_MESSAGE(!exists(root + "/etc/systemd/system/getty@tty1.service.d/autologin.conf"),
           "stale TTY1 autologin artifact was not removed");

    const launch_wizard::LightdmAutologinConfig effective =
        launch_wizard::read_lightdm_autologin_config(root.path());
    CHECK_MESSAGE((effective.found && !effective.ambiguous && effective.user == "alice"),
           "effective LightDM autologin user is not the configured user");
    CHECK_MESSAGE(effective.user == "alice", "effective user mismatch");

    bool logged_skip = false;
    for (const std::string &line : logs) {
        if (line.find("desktop first-boot finalization") != std::string::npos)
            logged_skip = true;
    }
    CHECK_MESSAGE(logged_skip, "desktop finalization did not log its detection summary");

    // A second run (for example on the post-expansion skip boot or a settings
    // re-run) must be idempotent: same files, same single autologin fragment,
    // and the preserved session must survive even though 99-... is gone.
    FakeRunner second_runner;
    const launch_wizard::DesktopFinalizeResult second =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&second_runner](const std::vector<std::string> &args) {
                return second_runner.run(args);
            },
            options_for(root));
    CHECK_MESSAGE(second.error.empty(), "repeated desktop finalization failed: ", second.error);
    CHECK_MESSAGE(second.verified, "repeated desktop finalization was not verified");
    const std::vector<std::string> names_after_second = list_conf_names(root.path());
    CHECK_MESSAGE((names_after_second ==
               std::vector<std::string>{"50-vendor.conf", "99-vendor.conf",
                                        "zz-launchwizard-autologin.conf"}),
           "repeated finalization left extra autologin config files");
    const std::string second_conf = read_file(second.autologin_conf_path);
    CHECK_MESSAGE(second_conf.find("autologin-session=rpd-labwc") != std::string::npos,
           "repeated finalization dropped the preserved autologin session");
    CHECK_MESSAGE(second_conf == autologin_conf,
           "repeated finalization changed the autologin config content");
    CHECK_MESSAGE(read_file(root + "/etc/lightdm/lightdm.conf") == main_conf,
           "repeated finalization rewrote the main LightDM config");
}

TEST_CASE("lightdm_show_config_verification")
{
    TempRoot root;
    write_file(root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);

    FakeRunner runner;
    runner.respond = [](const std::vector<std::string> &args) {
        if (args.size() == 2 && args[1] == "--show-config") {
            return launch_wizard::DesktopCommandResult{
                0,
                "   [Seat:*]\n"
                " A  autologin-user=alice\n"
                " A  autologin-session=rpd-labwc\n"
                "\nSources:\n"
                "A  /etc/lightdm/lightdm.conf.d/zz-launchwizard-autologin.conf\n"};
        }
        return launch_wizard::DesktopCommandResult{};
    };
    const launch_wizard::DesktopFinalizeResult result =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&runner](const std::vector<std::string> &args) {
                return runner.run(args);
            },
            options_for(root));
    CHECK_MESSAGE(result.error.empty(), "show-config verification failed: ", result.error);
    CHECK_MESSAGE((result.verified && result.verified_via_tool),
           "effective config was not verified through lightdm --show-config");
    CHECK_MESSAGE(runner.has_call("--show-config"),
           "lightdm --show-config was not executed");

    // A show-config result naming another user must fail verification instead
    // of being masked by the files we just wrote.
    TempRoot mismatch_root;
    write_file(mismatch_root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
    write_file(mismatch_root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
    write_file(mismatch_root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
    FakeRunner mismatch_runner;
    mismatch_runner.respond = [](const std::vector<std::string> &args) {
        if (args.size() == 2 && args[1] == "--show-config") {
            return launch_wizard::DesktopCommandResult{
                0,
                "[Seat:*]\nB  autologin-user=rpi-first-boot-wizard\n\nSources:\n"
                "B  /etc/lightdm/lightdm.conf\n"};
        }
        return launch_wizard::DesktopCommandResult{};
    };
    const launch_wizard::DesktopFinalizeResult mismatch =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&mismatch_runner](const std::vector<std::string> &args) {
                return mismatch_runner.run(args);
            },
            options_for(mismatch_root));
    CHECK_MESSAGE(!mismatch.verified, "mismatched show-config unexpectedly verified");
    CHECK_MESSAGE(mismatch.error.find("rpi-first-boot-wizard") != std::string::npos,
           "verification mismatch did not report the effective user");

    // If show-config is unavailable, the conf.d/main-file fallback still
    // verifies the configuration.
    TempRoot fallback_root;
    write_file(fallback_root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
    write_file(fallback_root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
    FakeRunner fallback_runner;
    const launch_wizard::DesktopFinalizeResult fallback =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&fallback_runner](const std::vector<std::string> &args) {
                return fallback_runner.run(args);
            },
            options_for(fallback_root));
    CHECK_MESSAGE(fallback.error.empty(), "file fallback verification failed: ", fallback.error);
    CHECK_MESSAGE((fallback.verified && !fallback.verified_via_tool),
           "file fallback did not verify the LightDM config");
    CHECK_MESSAGE(!fallback_runner.has_call("--show-config"),
           "show-config was attempted without a LightDM binary");
}

TEST_CASE("lite_and_no_desktop")
{
    TempRoot root;
    write_file(root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
    write_file(root + "/etc/systemd/system/userconfig.service", "[Unit]\n", 0644);
    write_file(root + "/var/lib/userconf-pi/autologin", "");
    write_file(root + "/etc/xdg/autostart/piwiz.desktop", "[Desktop Entry]\nExec=piwiz\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf",
               "[Seat:*]\nautologin-user=rpi-first-boot-wizard\nautologin-session=rpd-labwc\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/50-launchwizard-autologin.conf",
               "[Seat:*]\nautologin-user=old\n");
    write_file(root + "/etc/systemd/system/getty@tty1.service.d/autologin.conf",
               "[Service]\nExecStart=\n"
               "ExecStart=-/sbin/agetty --autologin rpi-first-boot-wizard "
               "--noclear %I $TERM\n");

    FakeRunner runner;
    std::vector<std::string> logs;
    const launch_wizard::DesktopFinalizeResult result =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&runner](const std::vector<std::string> &args) {
                return runner.run(args);
            },
            options_for(root, &logs));
    CHECK_MESSAGE(result.error.empty(), "lite cleanup returned an error: ", result.error);
    CHECK_MESSAGE(!result.lightdm_present, "lite image reported LightDM present");
    CHECK_MESSAGE(!result.desktop_present, "lite image reported desktop present");
    CHECK_MESSAGE(!result.ran_desktop_setup, "lite image ran desktop setup");
    CHECK_MESSAGE(!result.verified, "lite image attempted LightDM verification");
    CHECK_MESSAGE(runner.has_call("systemctl disable --now userconfig.service"),
           "lite image did not disable userconfig.service");
    CHECK_MESSAGE(runner.has_call("pkill -x piwiz"), "lite image did not stop piwiz");
    CHECK_MESSAGE(!runner.has_call("set-default"), "lite image set a graphical target");
    CHECK_MESSAGE(!runner.has_call("raspi-config"), "lite image ran raspi-config");
    CHECK_MESSAGE(!runner.has_call("--show-config"), "lite image ran lightdm --show-config");
    CHECK_MESSAGE(!exists(root + "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf"),
           "lite image kept the product first-boot LightDM config");
    CHECK_MESSAGE(!exists(root + "/etc/lightdm/lightdm.conf.d/50-launchwizard-autologin.conf"),
           "lite image kept the legacy LaunchWizard autologin config");
    CHECK_MESSAGE(!exists(root + "/etc/lightdm/lightdm.conf.d/zz-launchwizard-autologin.conf"),
           "lite image created a LightDM autologin config");
    CHECK_MESSAGE(!exists(root + "/var/lib/userconf-pi/autologin"),
           "lite image kept the userconf autologin marker");
    CHECK_MESSAGE(read_file(root + "/etc/systemd/system/getty@tty1.service.d/autologin.conf")
                   .find("--autologin rpi-first-boot-wizard") != std::string::npos,
           "lite image unexpectedly modified the TTY1 drop-in");
    CHECK_MESSAGE(read_file(root + "/etc/xdg/autostart/piwiz.desktop").find("Hidden=true") !=
               std::string::npos,
           "lite image did not hide piwiz autostart");
    bool logged_lite = false;
    for (const std::string &line : logs) {
        if (line.find("lite image") != std::string::npos)
            logged_lite = true;
    }
    CHECK_MESSAGE(logged_lite, "lite image did not log its skip reason");

    // A completely bare root (no leftovers, no desktop) must also succeed
    // without touching LightDM paths.
    TempRoot bare;
    FakeRunner bare_runner;
    bare_runner.respond = [](const std::vector<std::string> &args) {
        if (!args.empty() && args[0] == "pkill")
            return launch_wizard::DesktopCommandResult{1, ""};
        return launch_wizard::DesktopCommandResult{};
    };
    const launch_wizard::DesktopFinalizeResult bare_result =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&bare_runner](const std::vector<std::string> &args) {
                return bare_runner.run(args);
            },
            options_for(bare));
    CHECK_MESSAGE(bare_result.error.empty(), "bare lite image failed: ", bare_result.error);
    CHECK_MESSAGE(!bare_result.desktop_present, "bare lite image reported desktop present");
    CHECK_MESSAGE(!exists(bare + "/etc/lightdm"), "bare lite image created LightDM config");
    CHECK_MESSAGE(!exists(bare + "/etc/xdg/autostart/piwiz.desktop"),
           "bare lite image created piwiz autostart state");
    CHECK_MESSAGE((bare_runner.calls.size() == 1 && bare_runner.calls[0] == "pkill -x piwiz"),
           "bare lite image ran unexpected commands");
}

TEST_CASE("desktop_without_raspi_config_or_init_script")
{
    // LightDM binary/unit present but no raspi-config and no init script: direct
    // configuration must still repair the main config and verify.
    TempRoot root;
    write_file(root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/etc/lightdm/lightdm.conf",
               "[Seat:*]\nautologin-user=rpi-first-boot-wizard\n");
    FakeRunner runner;
    const launch_wizard::DesktopFinalizeResult result =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&runner](const std::vector<std::string> &args) {
                return runner.run(args);
            },
            options_for(root));
    CHECK_MESSAGE(result.error.empty(), "direct LightDM fallback failed: ", result.error);
    CHECK_MESSAGE((result.desktop_present && result.lightdm_present), "desktop was not detected");
    CHECK_MESSAGE(!result.raspi_config_present, "missing raspi-config was reported present");
    CHECK_MESSAGE(runner.has_call("systemctl set-default graphical.target"),
           "direct fallback did not set graphical.target");
    CHECK_MESSAGE(!runner.has_call("raspi-config"),
           "missing raspi-config was invoked anyway");
    CHECK_MESSAGE(read_file(root + "/etc/lightdm/lightdm.conf").find("autologin-user=alice") !=
               std::string::npos,
           "direct fallback did not repair the main LightDM config");
    CHECK_MESSAGE(result.verified, "direct fallback was not verified");
}

TEST_CASE("conflicting_configs_and_last_sorting")
{
    TempRoot root;
    write_file(root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
    write_file(root + "/etc/lightdm/lightdm.conf.d/50-vendor.conf",
               "[Seat:*]\ngreeter-hide-users=true\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/zzz-vendor.conf",
               "[Seat:*]\nuser-session=rpd-labwc\n");
    // A stale LaunchWizard fragment from a previous naming scheme must not
    // survive to override the new fragment.
    write_file(root + "/etc/lightdm/lightdm.conf.d/zzzzz-launchwizard-autologin.conf",
               "[Seat:*]\nautologin-user=stale\nautologin-session=rpd-labwc\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf",
               "[Seat:*]\nautologin-user=rpi-first-boot-wizard\n");

    FakeRunner runner;
    const launch_wizard::DesktopFinalizeResult result =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&runner](const std::vector<std::string> &args) {
                return runner.run(args);
            },
            options_for(root));
    CHECK_MESSAGE(result.error.empty(), "conflicting config finalization failed: ", result.error);
    const std::string chosen = fs::path(result.autologin_conf_path).filename().string();
    CHECK_MESSAGE(chosen > "zzz-vendor.conf",
           "autologin config does not sort after the vendor config");
    CHECK_MESSAGE(!exists(root + "/etc/lightdm/lightdm.conf.d/zzzzz-launchwizard-autologin.conf"),
           "stale dynamic LaunchWizard fragment was not removed");
    CHECK_MESSAGE(read_file(result.autologin_conf_path).find("autologin-session=rpd-labwc") !=
               std::string::npos,
           "session was not preserved when the autologin fragment name changed");
    CHECK_MESSAGE(read_file(root + "/etc/lightdm/lightdm.conf.d/zzz-vendor.conf").find(
               "user-session=rpd-labwc") != std::string::npos,
           "vendor config was modified");
    const launch_wizard::LightdmAutologinConfig effective =
        launch_wizard::read_lightdm_autologin_config(root.path());
    CHECK_MESSAGE((effective.found && !effective.ambiguous && effective.user == "alice"),
           "conflicting config did not resolve to the configured user");

    // A non-managed TTY1 autologin entry for another user must be preserved.
    TempRoot tty_root;
    write_file(tty_root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
    write_file(tty_root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
    write_file(tty_root + "/etc/systemd/system/getty@tty1.service.d/autologin.conf",
               "[Service]\nExecStart=-/sbin/agetty --autologin bob --noclear %I $TERM\n");
    FakeRunner tty_runner;
    const launch_wizard::DesktopFinalizeResult tty_result =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&tty_runner](const std::vector<std::string> &args) {
                return tty_runner.run(args);
            },
            options_for(tty_root));
    CHECK_MESSAGE(tty_result.error.empty(), "tty cleanup test failed: ", tty_result.error);
    CHECK_MESSAGE(exists(tty_root + "/etc/systemd/system/getty@tty1.service.d/autologin.conf"),
           "non-managed TTY1 autologin entry was removed");
}

TEST_CASE("failure_and_retry")
{
    // userconfig.service disable failure: stop before touching the product
    // LightDM config; a retry must complete the whole sequence.
    TempRoot root;
    seed_standard_desktop(root);
    FakeRunner failing;
    failing.respond = [](const std::vector<std::string> &args) {
        if (args.size() >= 3 && args[0] == "systemctl" && args[1] == "disable" &&
            args[2] == "--now") {
            return launch_wizard::DesktopCommandResult{1, "injected userconfig failure"};
        }
        return launch_wizard::DesktopCommandResult{};
    };
    const launch_wizard::DesktopFinalizeResult failed =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&failing](const std::vector<std::string> &args) {
                return failing.run(args);
            },
            options_for(root));
    CHECK_MESSAGE(!failed.error.empty(), "userconfig failure was not reported");
    CHECK_MESSAGE(failed.error.find("injected userconfig failure") != std::string::npos,
           "userconfig failure discarded diagnostics");
    CHECK_MESSAGE(exists(root + "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf"),
           "userconfig failure went on to remove the product LightDM config");
    CHECK_MESSAGE(exists(root + "/var/lib/userconf-pi/autologin"),
           "userconfig failure went on to clear the autologin marker");
    CHECK_MESSAGE(!exists(root + "/etc/lightdm/lightdm.conf.d/zz-launchwizard-autologin.conf"),
           "userconfig failure went on to write the autologin config");

    FakeRunner recovery;
    const launch_wizard::DesktopFinalizeResult recovered =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&recovery](const std::vector<std::string> &args) {
                return recovery.run(args);
            },
            options_for(root));
    CHECK_MESSAGE(recovered.error.empty(), "retry after userconfig failure failed: ", recovered.error);
    CHECK_MESSAGE(recovered.verified, "retry after userconfig failure was not verified");

    // Failure after some cleanup (set-default) still leaves a retryable state.
    TempRoot setup_root;
    seed_standard_desktop(setup_root);
    FakeRunner setup_failing;
    setup_failing.respond = [](const std::vector<std::string> &args) {
        if (args.size() >= 2 && args[0] == "systemctl" && args[1] == "set-default")
            return launch_wizard::DesktopCommandResult{1, "injected target failure"};
        return launch_wizard::DesktopCommandResult{};
    };
    const launch_wizard::DesktopFinalizeResult setup_failed =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&setup_failing](const std::vector<std::string> &args) {
                return setup_failing.run(args);
            },
            options_for(setup_root));
    CHECK_MESSAGE(!setup_failed.error.empty(), "set-default failure was not reported");
    CHECK_MESSAGE(setup_failed.error.find("injected target failure") != std::string::npos,
           "set-default failure discarded diagnostics");
    CHECK_MESSAGE(setup_failed.ran_desktop_setup, "set-default failure did not report desktop setup");
    FakeRunner setup_recovery;
    const launch_wizard::DesktopFinalizeResult setup_recovered =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&setup_recovery](const std::vector<std::string> &args) {
                return setup_recovery.run(args);
            },
            options_for(setup_root));
    CHECK_MESSAGE(setup_recovered.error.empty(),
           "retry after set-default failure failed: ", setup_recovered.error);

    // raspi-config B4 failure must stop before writing a new LightDM fragment.
    TempRoot b4_root;
    seed_standard_desktop(b4_root);
    FakeRunner b4_failing;
    b4_failing.respond = [](const std::vector<std::string> &args) {
        for (const std::string &arg : args) {
            if (arg == "do_boot_behaviour")
                return launch_wizard::DesktopCommandResult{1, "injected B4 failure"};
        }
        return launch_wizard::DesktopCommandResult{};
    };
    const launch_wizard::DesktopFinalizeResult b4_failed =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&b4_failing](const std::vector<std::string> &args) {
                return b4_failing.run(args);
            },
            options_for(b4_root));
    CHECK_MESSAGE(!b4_failed.error.empty(), "B4 failure was not reported");
    CHECK_MESSAGE(!exists(b4_root + "/etc/lightdm/lightdm.conf.d/zz-launchwizard-autologin.conf"),
           "B4 failure still wrote a new autologin fragment");

    // pkill failure must stop before removing product files.
    TempRoot piwiz_root;
    seed_standard_desktop(piwiz_root);
    FakeRunner piwiz_failing;
    piwiz_failing.respond = [](const std::vector<std::string> &args) {
        if (!args.empty() && args[0] == "pkill")
            return launch_wizard::DesktopCommandResult{2, "injected pkill failure"};
        return launch_wizard::DesktopCommandResult{};
    };
    const launch_wizard::DesktopFinalizeResult piwiz_failed =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&piwiz_failing](const std::vector<std::string> &args) {
                return piwiz_failing.run(args);
            },
            options_for(piwiz_root));
    CHECK_MESSAGE(!piwiz_failed.error.empty(), "pkill failure was not reported");
    CHECK_MESSAGE(exists(piwiz_root + "/etc/lightdm/lightdm.conf.d/99-cardputerzero-firstboot.conf"),
           "pkill failure went on to remove the product LightDM config");

    // A directory where the conf.d directory must be is a hard error.
    TempRoot broken_root;
    write_file(broken_root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
    write_file(broken_root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
    write_file(broken_root + "/etc/lightdm/lightdm.conf.d", "not a directory\n");
    FakeRunner broken_runner;
    const launch_wizard::DesktopFinalizeResult broken =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&broken_runner](const std::vector<std::string> &args) {
                return broken_runner.run(args);
            },
            options_for(broken_root));
    CHECK_MESSAGE(!broken.error.empty(), "non-directory conf.d path was not reported");
}

TEST_CASE("root_override_policy")
{
    CHECK_MESSAGE(launch_wizard::resolve_desktop_finalize_root(false, "/tmp/override") == "/",
           "production root resolution honored LAUNCH_WIZARD_DESKTOP_ROOT");
    CHECK_MESSAGE(launch_wizard::resolve_desktop_finalize_root(false, nullptr) == "/",
           "production root resolution did not default to /");
    CHECK_MESSAGE(launch_wizard::resolve_desktop_finalize_root(true, "/tmp/override") ==
               "/tmp/override",
           "dry-run/test root resolution ignored the override");
    CHECK_MESSAGE(launch_wizard::resolve_desktop_finalize_root(true, "") ==
               "/tmp/LaunchWizard-dry-run/desktop-root",
           "dry-run root resolution did not use the default dry-run root");
    CHECK_MESSAGE(launch_wizard::resolve_desktop_finalize_root(true, nullptr) ==
               "/tmp/LaunchWizard-dry-run/desktop-root",
           "dry-run root resolution did not handle a missing override");
}

struct TtyDropinCaseResult {
    launch_wizard::DesktopFinalizeResult result;
    bool file_present = false;
    bool daemon_reload = false;
    bool left_unchanged_logged = false;
};

TtyDropinCaseResult run_tty_dropin_case(const std::string &content, bool desktop)
{
    TempRoot root;
    if (desktop) {
        write_file(root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
        write_file(root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
        write_file(root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
    }
    const std::string dropin =
        root + "/etc/systemd/system/getty@tty1.service.d/autologin.conf";
    write_file(dropin, content);
    FakeRunner runner;
    std::vector<std::string> logs;
    TtyDropinCaseResult output;
    output.result = launch_wizard::finalize_first_boot_desktop(
        "alice",
        [&runner](const std::vector<std::string> &args) {
            return runner.run(args);
        },
        options_for(root, &logs));
    output.file_present = exists(dropin);
    output.daemon_reload = runner.has_call("systemctl daemon-reload");
    for (const std::string &line : logs) {
        if (line.find("left TTY1 autologin drop-in") != std::string::npos)
            output.left_unchanged_logged = true;
    }
    return output;
}

TEST_CASE("tty1_dropin_conservative_cleanup")
{
    // The exact raspi-config B4 drop-in (or the same form without the reset
    // line) is safe to remove for the current or legacy product user.
    const std::string b4_dropin =
        "[Service]\n"
        "ExecStart=\n"
        "ExecStart=-/sbin/agetty --autologin rpi-first-boot-wizard --noclear %I $TERM\n";
    TtyDropinCaseResult pure = run_tty_dropin_case(b4_dropin, true);
    CHECK_MESSAGE(pure.result.error.empty(), "pure TTY drop-in cleanup failed: ", pure.result.error);
    CHECK_MESSAGE(!pure.file_present, "pure legacy TTY1 autologin drop-in was not removed");
    CHECK_MESSAGE(pure.daemon_reload, "systemd was not reloaded after removing the TTY1 drop-in");

    const std::string pure_target =
        "[Service]\n"
        "ExecStart=-/sbin/agetty --autologin alice --noclear %I $TERM\n";
    TtyDropinCaseResult target = run_tty_dropin_case(pure_target, true);
    CHECK_MESSAGE(target.result.error.empty(), "target TTY drop-in cleanup failed");
    CHECK_MESSAGE(!target.file_present, "pure target TTY1 autologin drop-in was not removed");

    const std::string equals_form =
        "[Service]\n"
        "ExecStart=-/sbin/agetty --autologin=alice --noclear %I $TERM\n";
    TtyDropinCaseResult equals_result = run_tty_dropin_case(equals_form, true);
    CHECK_MESSAGE(!equals_result.file_present,
           "--autologin=<user> TTY1 drop-in was not recognized");

    // Any other [Service] setting, comment, non-autologin command, other user
    // or duplicate autologin line makes the file user content: keep it intact.
    const std::string mixed_service =
        "[Service]\n"
        "Environment=MY_OPTION=1\n"
        "ExecStart=-/sbin/agetty --autologin alice --noclear %I $TERM\n";
    TtyDropinCaseResult mixed = run_tty_dropin_case(mixed_service, true);
    CHECK_MESSAGE(mixed.result.error.empty(), "mixed TTY drop-in case failed");
    CHECK_MESSAGE(mixed.file_present, "TTY1 drop-in with other [Service] settings was deleted");
    CHECK_MESSAGE(mixed.left_unchanged_logged, "mixed TTY1 drop-in was not logged as preserved");

    const std::string comment_dropin =
        "# user note\n"
        "[Service]\n"
        "ExecStart=-/sbin/agetty --autologin alice --noclear %I $TERM\n";
    TtyDropinCaseResult commented = run_tty_dropin_case(comment_dropin, true);
    CHECK_MESSAGE(commented.file_present, "annotated TTY1 drop-in was deleted");
    CHECK_MESSAGE(commented.left_unchanged_logged, "annotated TTY1 drop-in was not logged as preserved");

    const std::string non_autologin =
        "[Service]\n"
        "ExecStart=/bin/true\n";
    TtyDropinCaseResult other_command = run_tty_dropin_case(non_autologin, true);
    CHECK_MESSAGE(other_command.file_present, "non-autologin TTY1 drop-in was deleted");
    CHECK_MESSAGE(!other_command.daemon_reload, "non-autologin TTY1 drop-in triggered daemon-reload");

    const std::string other_user =
        "[Service]\n"
        "ExecStart=-/sbin/agetty --autologin bob --noclear %I $TERM\n";
    TtyDropinCaseResult other = run_tty_dropin_case(other_user, true);
    CHECK_MESSAGE(other.file_present, "TTY1 drop-in for another user was deleted");

    const std::string duplicate_autologin =
        "[Service]\n"
        "ExecStart=-/sbin/agetty --autologin alice --noclear %I $TERM\n"
        "ExecStart=-/sbin/agetty --autologin rpi-first-boot-wizard --noclear %I $TERM\n";
    TtyDropinCaseResult duplicate = run_tty_dropin_case(duplicate_autologin, true);
    CHECK_MESSAGE(duplicate.file_present, "TTY1 drop-in with duplicate autologin lines was deleted");
    CHECK_MESSAGE(duplicate.left_unchanged_logged,
           "duplicate-autologin TTY1 drop-in was not logged as preserved");

    // Lite/no-desktop images never run raspi-config B4 and leave TTY1 getty
    // configuration untouched.
    TtyDropinCaseResult lite = run_tty_dropin_case(b4_dropin, false);
    CHECK_MESSAGE(lite.result.error.empty(), "lite TTY drop-in case failed");
    CHECK_MESSAGE(!lite.result.desktop_present, "lite TTY drop-in case detected a desktop");
    CHECK_MESSAGE(lite.file_present, "lite image modified the TTY1 autologin drop-in");
    CHECK_MESSAGE(!lite.daemon_reload, "lite image reloaded systemd for a TTY1 drop-in");

    // Sibling backups belong to the user: remove only autologin.conf and keep
    // the non-empty directory.
    {
        TempRoot root;
        write_file(root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
        write_file(root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
        write_file(root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
        const std::string directory =
            root + "/etc/systemd/system/getty@tty1.service.d";
        write_file(directory + "/autologin.conf", b4_dropin);
        write_file(directory + "/autologin.conf.bak", "user backup\n");
        FakeRunner runner;
        const launch_wizard::DesktopFinalizeResult result =
            launch_wizard::finalize_first_boot_desktop(
                "alice",
                [&runner](const std::vector<std::string> &args) {
                    return runner.run(args);
                },
                options_for(root));
        CHECK_MESSAGE(result.error.empty(), "TTY backup preservation case failed: ", result.error);
        CHECK_MESSAGE(!exists(directory + "/autologin.conf"),
               "pure TTY1 autologin drop-in was not removed next to a backup");
        CHECK_MESSAGE(read_file(directory + "/autologin.conf.bak") == "user backup\n",
               "TTY1 autologin sibling backup was modified or deleted");
        CHECK_MESSAGE(exists(directory),
               "non-empty getty@tty1.service.d directory was removed");
    }
}

TEST_CASE("main_lightdm_conf_only_autologin_user_changed")
{
    TempRoot root;
    write_file(root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
    const std::string input =
        "[LightDM]\n"
        "backup-logs=true\n"
        "# autologin-user=commented-header\n"
        "[Seat:*]\n"
        "user-session=rpd-labwc\n"
        "autologin-session=rpd-labwc\n"
        "autologin-user=rpi-first-boot-wizard\n"
        "autologin-user-timeout=0\n"
        "#autologin-user=commented-seat\n"
        "greeter-hide-users=true\n"
        "[Seat:seat0]\n"
        "autologin-user = old-user\n"
        "other=keep\n"
        "[Other]\n"
        "autologin-user=not-a-seat\n";
    const std::string expected =
        "[LightDM]\n"
        "backup-logs=true\n"
        "# autologin-user=commented-header\n"
        "[Seat:*]\n"
        "user-session=rpd-labwc\n"
        "autologin-session=rpd-labwc\n"
        "autologin-user=alice\n"
        "autologin-user-timeout=0\n"
        "#autologin-user=commented-seat\n"
        "greeter-hide-users=true\n"
        "[Seat:seat0]\n"
        "autologin-user=alice\n"
        "other=keep\n"
        "[Other]\n"
        "autologin-user=not-a-seat\n";
    write_file(root + "/etc/lightdm/lightdm.conf", input);
    FakeRunner runner;
    std::vector<std::string> logs;
    const launch_wizard::DesktopFinalizeResult result =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&runner](const std::vector<std::string> &args) {
                return runner.run(args);
            },
            options_for(root, &logs));
    CHECK_MESSAGE(result.error.empty(), "main config update failed: ", result.error);
    CHECK_MESSAGE(read_file(root + "/etc/lightdm/lightdm.conf") == expected,
           "main lightdm.conf repair changed more than the autologin-user key");

    FakeRunner second_runner;
    std::vector<std::string> second_logs;
    const launch_wizard::DesktopFinalizeResult second =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&second_runner](const std::vector<std::string> &args) {
                return second_runner.run(args);
            },
            options_for(root, &second_logs));
    CHECK_MESSAGE(second.error.empty(), "second main config repair failed: ", second.error);
    CHECK_MESSAGE(read_file(root + "/etc/lightdm/lightdm.conf") == expected,
           "second repair changed an already-correct main lightdm.conf");
    for (const std::string &line : second_logs) {
        CHECK_MESSAGE(line.find("updated conflicting autologin-user") == std::string::npos,
               "second repair reported a change to an already-correct main config");
    }
}

TEST_CASE("session_preserved_from_legacy_fragment")
{
    TempRoot root;
    write_file(root + "/etc/init.d/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/sbin/lightdm", "#!/bin/sh\n", 0755);
    write_file(root + "/usr/bin/raspi-config", "#!/bin/sh\n", 0755);
    write_file(root + "/etc/lightdm/lightdm.conf.d/50-launchwizard-autologin.conf",
               "[Seat:*]\nautologin-user=old\nautologin-session=rpd-labwc\n");
    FakeRunner runner;
    const launch_wizard::DesktopFinalizeResult result =
        launch_wizard::finalize_first_boot_desktop(
            "alice",
            [&runner](const std::vector<std::string> &args) {
                return runner.run(args);
            },
            options_for(root));
    CHECK_MESSAGE(result.error.empty(), "legacy fragment cleanup failed: ", result.error);
    CHECK_MESSAGE(!exists(root + "/etc/lightdm/lightdm.conf.d/50-launchwizard-autologin.conf"),
           "legacy 50- fragment was not removed");
    CHECK_MESSAGE(fs::path(result.autologin_conf_path).filename().string() !=
               "50-launchwizard-autologin.conf",
           "legacy fragment name was reused");
    CHECK_MESSAGE(read_file(result.autologin_conf_path).find("autologin-session=rpd-labwc") !=
               std::string::npos,
           "session was not preserved from the legacy 50- fragment");
}

TEST_CASE("config_parsers")
{
    TempRoot root;
    write_file(root + "/usr/share/lightdm/lightdm.conf.d/99-share.conf",
               "[Seat:*]\nautologin-user=share-user\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/50-first.conf",
               "[SeatDefaults]\nautologin-user=first-user\n");
    write_file(root + "/etc/lightdm/lightdm.conf.d/90-second.conf",
               "[Seat:*]\nautologin-user=second-user\n");
    write_file(root + "/etc/lightdm/lightdm.conf",
               "[Seat:*]\nautologin-user=main-user\n");
    launch_wizard::LightdmAutologinConfig config =
        launch_wizard::read_lightdm_autologin_config(root.path());
    CHECK_MESSAGE((config.found && !config.ambiguous && config.user == "main-user"),
           "main LightDM config did not take highest priority");

    std::error_code error;
    fs::remove(root + "/etc/lightdm/lightdm.conf", error);
    config = launch_wizard::read_lightdm_autologin_config(root.path());
    CHECK_MESSAGE((config.found && !config.ambiguous && config.user == "second-user"),
           "conf.d files were not merged in lexicographic order");

    write_file(root + "/etc/lightdm/lightdm.conf.d/95-seat.conf",
               "[Seat:seat0]\nautologin-user=seat-user\n");
    config = launch_wizard::read_lightdm_autologin_config(root.path());
    CHECK_MESSAGE((config.found && config.ambiguous), "seat-specific conflict was not detected");

    const launch_wizard::LightdmAutologinConfig parsed =
        launch_wizard::parse_lightdm_show_config(
            "   [Seat:*]\n"
            " A  greeter-session=pi-greeter-labwc\n"
            " B  autologin-user=alice\n"
            " B  autologin-user-timeout=0\n"
            "\n"
            "Sources:\n"
            "A  /usr/share/lightdm/lightdm.conf.d/50-rpi.conf\n"
            "B  /etc/lightdm/lightdm.conf.d/zz-launchwizard-autologin.conf\n");
    CHECK_MESSAGE((parsed.found && !parsed.ambiguous && parsed.user == "alice"),
           "lightdm --show-config parser failed for the standard format");

    const launch_wizard::LightdmAutologinConfig multi_source =
        launch_wizard::parse_lightdm_show_config(
            "  [Seat:*]\n"
            "26  autologin-user=alice\n"
            "\nSources:\n");
    CHECK_MESSAGE((multi_source.found && multi_source.user == "alice"),
           "lightdm --show-config parser failed for multi-character source ids");

    const launch_wizard::LightdmAutologinConfig ambiguous =
        launch_wizard::parse_lightdm_show_config(
            "[Seat:*]\nA  autologin-user=alice\n[Seat:seat0]\nB  autologin-user=bob\n");
    CHECK_MESSAGE((ambiguous.found && ambiguous.ambiguous),
           "lightdm --show-config parser did not flag seat conflicts");
}

}  // namespace
