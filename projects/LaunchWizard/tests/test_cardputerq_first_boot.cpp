/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

// CardputerQ first-boot coverage with LAUNCH_WIZARD_DRY_RUN=1:
// platform detection/defaults, the fixed arduino account, systemd SSH, skipped
// Zero desktop/expansion work, the Q APPLaunch handoff, and the keyboard guide
// environment. Every system command is printed instead of executed so the test
// never touches the host.

#include "cp0_cpos_kv.h"
#include "first_boot_policy.h"
#include "wizard_model.h"
#include "wizard_platform.h"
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

// Keep in sync with the dry-run marker paths in wizard_service.cpp.
constexpr const char *kRearmMarker = "/tmp/LaunchWizard-dry-run/rearm-run-oobe";
constexpr const char *kFactoryMarker = "/tmp/LaunchWizard-dry-run/run-oobe";

int failures = 0;

void expect(bool condition, const std::string &message)
{
    if (condition)
        return;
    std::cerr << "CardputerQ first-boot test failed: " << message << '\n';
    ++failures;
}

std::string make_test_directory()
{
    char pattern[] = "/tmp/launch-wizard-q-XXXXXX";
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
    if (!input)
        return {};
    std::ostringstream content;
    content << input.rdbuf();
    return content.str();
}

bool path_exists(const std::string &path)
{
    struct stat info {};
    return lstat(path.c_str(), &info) == 0;
}

bool directory_empty(const std::string &path)
{
    std::error_code error;
    return fs::is_empty(path, error) && !error;
}

void set_environment(const char *name, const std::string &value)
{
    expect(setenv(name, value.c_str(), 1) == 0,
           std::string("could not set ") + name);
}

bool write_binary_file(const std::string &path, const std::string &content)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output)
        return false;
    output.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(output);
}

std::string cached_string(const char *key)
{
    char buffer[8192];
    if (cp0_cpos_kv_get_str(key, "", buffer, static_cast<int>(sizeof(buffer))) != 0)
        return {};
    return std::string(buffer);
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
        if (stopped_)
            return;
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

struct ApplyRun {
    std::string error;
    std::string output;
    std::vector<int> steps;
    std::vector<std::string> labels;
};

ApplyRun run_apply(const launch_wizard::WizardModel &model,
                   const std::string &log_path)
{
    ApplyRun run;
    StdoutCapture capture(log_path);
    expect(capture.active(), "could not capture the dry-run command log");
    run.error = launch_wizard::WizardService::apply(
        model, [&run](const launch_wizard::ProgressEvent &event) {
            run.steps.push_back(event.step);
            run.labels.push_back(event.label);
        });
    capture.stop();
    run.output = read_file(log_path);
    return run;
}

void test_platform_profiles()
{
    using namespace launch_wizard;

    expect(std::string(kWizardDevicetreeCompatiblePath) ==
               "/sys/firmware/devicetree/base/compatible",
           "devicetree compatible property path changed");
    expect(std::string(kWizardBoardCompatibleKvKey) == "board.compatible",
           "board.compatible KV key changed");
    expect(std::string(kWizardBoardTypeKvKey) == "board_type",
           "board_type KV key changed");
    expect(platform_from_compatible_content("arduino,imola") ==
               DevicePlatform::CardputerQ,
           "arduino,imola must select CardputerQ");
    expect(platform_from_compatible_content("arduino,imola\n") ==
               DevicePlatform::CardputerQ,
           "newline-terminated compatible must select CardputerQ");
    expect(platform_from_compatible_content("arduino,imola\r\n") ==
               DevicePlatform::CardputerQ,
           "CRLF compatible must select CardputerQ");
    expect(platform_from_compatible_content(" \tarduino,imola \t") ==
               DevicePlatform::CardputerQ,
           "ASCII-whitespace-padded compatible must select CardputerQ");
    expect(platform_from_compatible_content(
               std::string("arduino,imola") + '\0' + "brcm,bcm2712") ==
               DevicePlatform::CardputerQ,
           "first NUL-separated compatible entry must select CardputerQ");
    expect(platform_from_compatible_content(
               std::string("raspberrypi,0-compute-module") + '\0' +
               "arduino,imola") == DevicePlatform::CardputerZero,
           "first NUL-separated Zero entry must win over later entries");
    expect(platform_from_compatible_content(
               "raspberrypi,0-compute-module\narduino,imola\n") ==
               DevicePlatform::CardputerZero,
           "first newline-separated entry must select CardputerZero");
    expect(platform_from_compatible_content(
               "unknown,board\narduino,imola\n") ==
               DevicePlatform::CardputerZero,
           "unknown first entry must not fall through to a later entry");
    expect(platform_from_compatible_content("raspberrypi,0-compute-module") ==
               DevicePlatform::CardputerZero,
           "raspberrypi,0-compute-module must select CardputerZero");
    expect(platform_from_compatible_content("unknown,board") ==
               DevicePlatform::CardputerZero,
           "unknown compatible must keep CardputerZero");
    expect(platform_from_compatible_content("cardputerq") ==
               DevicePlatform::CardputerZero,
           "legacy marker text must not select CardputerQ");
    expect(platform_from_compatible_content("") == DevicePlatform::CardputerZero,
           "empty compatible must keep CardputerZero");
    expect(platform_from_compatible_content(std::string("\0\n\r", 3)) ==
               DevicePlatform::CardputerZero,
           "compatible with only empty segments must keep CardputerZero");
    expect(platform_from_compatible_content(std::string("\0  ", 3) +
                                            "arduino,imola") ==
               DevicePlatform::CardputerQ,
           "empty and whitespace-only leading segments must be skipped");

    const WizardPlatform &zero = platform_profile_for(DevicePlatform::CardputerZero);
    expect(std::string(zero.brand) == "CardputerZero", "Zero brand changed");
    expect(std::string(zero.default_hostname) == "CardputerZero",
           "Zero default hostname changed");
    expect(std::string(zero.default_username) == "pi" &&
               std::string(zero.default_password) == "pi",
           "Zero default account must stay pi/pi");
    expect(std::string(zero.factory_username) == "pi" &&
               std::string(zero.factory_password) == "raspberry",
           "Zero factory account must stay pi/raspberry");
    expect(!zero.username_locked, "Zero username must stay editable");
    expect(zero.legacy_piwiz_signal, "Zero must keep the legacy piwiz signal");

    const WizardPlatform &q = platform_profile_for(DevicePlatform::CardputerQ);
    expect(std::string(q.brand) == "CardputerQ", "Q brand must be CardputerQ");
    expect(std::string(q.default_hostname) == "CardputerQ",
           "Q default hostname must be CardputerQ");
    expect(std::string(q.default_username) == "arduino" &&
               std::string(q.default_password) == "arduino",
           "Q default account must be arduino/arduino");
    expect(std::string(q.factory_username) == "arduino" &&
               std::string(q.factory_password) == "arduino",
           "Q factory account must be arduino/arduino");
    expect(q.username_locked, "Q username must be locked");
    expect(!q.legacy_piwiz_signal, "Q must ignore the legacy piwiz signal");

    expect(std::string(kKeyboardGuideKeyboardDeviceEnv) ==
               "KEYBOARD_GUIDE_KEYBOARD_DEVICE",
           "guide keyboard device environment name changed");
    expect(std::string(kCardputerQKeyboardGuideDevice) ==
               "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event",
           "Q keyboard guide device path changed");
    expect(keyboard_guide_device_for(DevicePlatform::CardputerQ) != nullptr &&
               std::string(keyboard_guide_device_for(DevicePlatform::CardputerQ)) ==
                   kCardputerQKeyboardGuideDevice,
           "Q must receive the verified keyboard guide device");
    expect(keyboard_guide_device_for(DevicePlatform::CardputerZero) == nullptr,
           "Zero must keep the binary's built-in keyboard device");
}

void test_platform_kv_detection()
{
    using namespace launch_wizard;

    unsetenv("LAUNCH_WIZARD_PLATFORM");

    cp0_cpos_kv_clear();
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "missing cached board_type must keep CardputerZero");

    cp0_cpos_kv_set_int(kWizardBoardTypeKvKey, 2);
    expect(detect_device_platform() == DevicePlatform::CardputerQ,
           "cached board_type=2 must select CardputerQ");

    cp0_cpos_kv_set_int(kWizardBoardTypeKvKey, 1);
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "cached board_type=1 must select CardputerZero");

    cp0_cpos_kv_set_int(kWizardBoardTypeKvKey, 0);
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "cached board_type=0 must select CardputerZero");

    cp0_cpos_kv_set_int(kWizardBoardTypeKvKey, 99);
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "unknown cached board_type must select CardputerZero");

    cp0_cpos_kv_set_str(kWizardBoardTypeKvKey, "2");
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "non-int cached board_type must keep CardputerZero");

    cp0_cpos_kv_clear();
    cp0_cpos_kv_set_str(kWizardBoardCompatibleKvKey, "arduino,imola");
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "cached board.compatible alone must not select CardputerQ");

    cp0_cpos_kv_set_int(kWizardBoardTypeKvKey, 2);
    set_environment("LAUNCH_WIZARD_PLATFORM", "cardputerzero");
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "Zero environment override must win over cached board_type=2");

    cp0_cpos_kv_set_int(kWizardBoardTypeKvKey, 1);
    set_environment("LAUNCH_WIZARD_PLATFORM", "cardputerq");
    expect(detect_device_platform() == DevicePlatform::CardputerQ,
           "Q environment override must win over cached board_type=1");

    cp0_cpos_kv_set_int(kWizardBoardTypeKvKey, 2);
    set_environment("LAUNCH_WIZARD_PLATFORM", "unknown");
    expect(detect_device_platform() == DevicePlatform::CardputerQ,
           "unknown environment value must fall back to cached board_type=2");

    cp0_cpos_kv_set_int(kWizardBoardTypeKvKey, 1);
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "unknown environment value must fall back to cached board_type=1");

    unsetenv("LAUNCH_WIZARD_PLATFORM");
    cp0_cpos_kv_clear();
}

void test_platform_kv_cache_files()
{
    using namespace launch_wizard;

    unsetenv("LAUNCH_WIZARD_PLATFORM");

    const std::string directory = make_test_directory();
    if (directory.empty()) {
        expect(false, "could not create the platform cache test directory");
        return;
    }
    const std::string q_path = directory + "/imola";
    const std::string zero_path = directory + "/zero";
    const std::string unknown_path = directory + "/unknown";
    const std::string empty_path = directory + "/empty";
    const std::string missing_path = directory + "/missing";

    expect(write_binary_file(
               q_path, std::string("arduino,imola") + '\0' + "brcm,bcm2712"),
           "could not write the Q compatible file");
    cp0_cpos_kv_clear();
    expect(cache_platform_compatible_file(q_path),
           "caching the imola compatible file must succeed");
    expect(cached_string(kWizardBoardCompatibleKvKey) ==
               "arduino,imola\nbrcm,bcm2712",
           "board.compatible must newline-join the parsed entries");
    expect(cp0_cpos_kv_get_int(kWizardBoardTypeKvKey, -1) == 2,
           "imola must cache board_type=2");
    expect(detect_device_platform() == DevicePlatform::CardputerQ,
           "cached imola board_type must select CardputerQ");

    expect(write_binary_file(zero_path, "raspberrypi,0-compute-module\n"),
           "could not write the Zero compatible file");
    expect(cache_platform_compatible_file(zero_path),
           "caching the Zero compatible file must succeed");
    expect(cached_string(kWizardBoardCompatibleKvKey) ==
               "raspberrypi,0-compute-module",
           "Zero board.compatible must drop the trailing separator");
    expect(cp0_cpos_kv_get_int(kWizardBoardTypeKvKey, -1) == 1,
           "0-compute-module must cache board_type=1");
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "cached Zero board_type must select CardputerZero");

    expect(write_binary_file(unknown_path, "unknown,board"),
           "could not write the unknown compatible file");
    expect(cache_platform_compatible_file(unknown_path),
           "caching the unknown compatible file must succeed");
    expect(cached_string(kWizardBoardCompatibleKvKey) == "unknown,board",
           "unknown board.compatible must keep the parsed entry");
    expect(cp0_cpos_kv_get_int(kWizardBoardTypeKvKey, -1) == 0,
           "unknown compatible must cache board_type=0");
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "unknown cached board_type must select CardputerZero");

    expect(write_binary_file(empty_path, ""),
           "could not write the empty compatible file");
    expect(!cache_platform_compatible_file(empty_path),
           "an empty compatible file must fail to cache");
    expect(!cp0_cpos_kv_has(kWizardBoardCompatibleKvKey) &&
               !cp0_cpos_kv_has(kWizardBoardTypeKvKey),
           "an empty compatible file must clear both cached keys");
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "an empty compatible file must select CardputerZero");

    expect(cache_platform_compatible_file(q_path),
           "re-seeding the imola compatible file must succeed");
    expect(!cache_platform_compatible_file(missing_path),
           "a missing compatible file must fail to cache");
    expect(!cp0_cpos_kv_has(kWizardBoardCompatibleKvKey) &&
               !cp0_cpos_kv_has(kWizardBoardTypeKvKey),
           "a missing compatible file must clear both cached keys");
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "a missing compatible file must select CardputerZero");

    cp0_cpos_kv_clear();
    remove_test_directory(directory);
}

void test_platform_env_override()
{
    using namespace launch_wizard;

    unsetenv("LAUNCH_WIZARD_PLATFORM");
    expect(std::string(kWizardBoardCompatibleEnv) == "APPLAUNCH_BOARD_COMPATIBLE",
           "environment override name must stay APPLAUNCH_BOARD_COMPATIBLE");

    // A non-empty environment value is cached directly; the devicetree file is
    // not read (this host has none).
    set_environment(kWizardBoardCompatibleEnv, "arduino,imola");
    cp0_cpos_kv_clear();
    expect(cache_platform_at_startup(),
           "non-empty environment override must cache successfully");
    expect(cached_string(kWizardBoardCompatibleKvKey) == "arduino,imola",
           "environment override must populate board.compatible");
    expect(cp0_cpos_kv_get_int(kWizardBoardTypeKvKey, -1) == 2,
           "environment override arduino,imola must cache board_type=2");
    expect(detect_device_platform() == DevicePlatform::CardputerQ,
           "environment override board_type=2 must select CardputerQ");

    set_environment(kWizardBoardCompatibleEnv,
                    "  raspberrypi,0-compute-module \n brcm,bcm2712 ");
    expect(cache_platform_at_startup(),
           "multi-entry environment override must cache successfully");
    expect(cached_string(kWizardBoardCompatibleKvKey) ==
               "raspberrypi,0-compute-module\nbrcm,bcm2712",
           "environment override must trim and newline-join the entries");
    expect(cp0_cpos_kv_get_int(kWizardBoardTypeKvKey, -1) == 1,
           "environment override 0-compute-module must cache board_type=1");
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "environment override board_type=1 must select CardputerZero");

    set_environment(kWizardBoardCompatibleEnv, "unknown,board");
    expect(cache_platform_at_startup(),
           "unknown environment override must cache successfully");
    expect(cached_string(kWizardBoardCompatibleKvKey) == "unknown,board",
           "unknown environment override must populate board.compatible");
    expect(cp0_cpos_kv_get_int(kWizardBoardTypeKvKey, -1) == 0,
           "unknown environment override must cache board_type=0");
    expect(detect_device_platform() == DevicePlatform::CardputerZero,
           "unknown environment override must select CardputerZero");

    // An empty environment value falls back to the devicetree path; only
    // assert the missing-file case on hosts without a devicetree property.
    set_environment(kWizardBoardCompatibleEnv, "");
    if (access(kWizardDevicetreeCompatiblePath, F_OK) != 0) {
        expect(!cache_platform_at_startup(),
               "empty environment override must fall back to the missing file");
        expect(!cp0_cpos_kv_has(kWizardBoardCompatibleKvKey) &&
                   !cp0_cpos_kv_has(kWizardBoardTypeKvKey),
               "empty environment fallback on a missing file must clear both keys");
    }
    unsetenv(kWizardBoardCompatibleEnv);
    cp0_cpos_kv_clear();
}

void test_platform_defaults_apply()
{
    using namespace launch_wizard;

    set_environment("LAUNCH_WIZARD_PLATFORM", "cardputerq");
    expect(platform_profile().device == DevicePlatform::CardputerQ,
           "LAUNCH_WIZARD_PLATFORM=cardputerq must select CardputerQ");

    WizardModel q;
    q.hostname = "stale";
    q.username = "stale";
    q.password = "stale";
    q.confirm = "stale";
    q.account_focus = 0;
    q.username_locked = false;
    apply_platform_defaults(q);
    expect(q.hostname == "CardputerQ", "Q default hostname not applied");
    expect(q.username == "arduino" && q.password == "arduino" &&
               q.confirm == "arduino",
           "Q default arduino credentials not applied");
    expect(q.username_locked, "Q username must be locked after defaults");
    expect(q.account_focus == 1, "Q account focus must start on PASSWORD");

    set_environment("LAUNCH_WIZARD_PLATFORM", "cardputerzero");
    expect(platform_profile().device == DevicePlatform::CardputerZero,
           "LAUNCH_WIZARD_PLATFORM=cardputerzero must select CardputerZero");

    WizardModel zero;
    apply_platform_defaults(zero);
    expect(zero.hostname == "CardputerZero", "Zero default hostname changed");
    expect(zero.username == "pi" && zero.password == "pi" &&
               zero.confirm == "pi",
           "Zero default pi credentials changed");
    expect(!zero.username_locked, "Zero username must stay editable");
    expect(zero.account_focus == 0, "Zero account focus must stay on USERNAME");
}

void test_q_policy_states()
{
    using namespace launch_wizard;

    // CardputerQ gathers factory state with arduino/arduino and ignores the
    // legacy piwiz signal; the pure policy itself keeps its existing semantics.
    FirstBootState state;
    state.factory_marker = true;
    state.factory_username = true;
    expect(should_run_wizard(state),
           "Q factory marker with no password must run the wizard");
    state.user_has_password = true;
    state.factory_credentials = true;
    expect(should_run_wizard(state),
           "Q factory arduino/arduino credentials must run the wizard");
    state.factory_credentials = false;
    expect(!should_run_wizard(state),
           "Q changed password must take the skip path");

    state = {};
    state.rearm_marker = true;
    expect(should_run_wizard(state), "Q rearm marker must run the wizard");

    state = {};
    expect(!should_run_wizard(state),
           "Q with no markers and no legacy signal must skip the wizard");
}

void test_q_apply_pipeline()
{
    using namespace launch_wizard;

    const std::string directory = make_test_directory();
    if (directory.empty()) {
        expect(false, "could not create the Q apply test directory");
        return;
    }
    const std::string checkpoint_path = directory + "/apply.state";
    const std::string attempt_path = directory + "/expansion.attempt";
    const std::string desktop_root = directory + "/desktop-root";
    const std::string log_path = directory + "/commands.log";
    fs::create_directories(desktop_root);
    set_environment("LAUNCH_WIZARD_PLATFORM", "cardputerq");
    set_environment("LAUNCH_WIZARD_APPLY_CHECKPOINT", checkpoint_path);
    set_environment("LAUNCH_WIZARD_EXPANSION_ATTEMPT", attempt_path);
    set_environment("LAUNCH_WIZARD_DESKTOP_ROOT", desktop_root);
    unsetenv("LAUNCH_WIZARD_DRY_RUN_FAIL_COMMAND");
    unsetenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE");

    WizardModel model;
    apply_platform_defaults(model);
    model.network_skipped = true;
    model.ssh_enabled = true;

    const ApplyRun run = run_apply(model, log_path);
    const std::string &commands = run.output;
    const bool checkpoint_cleared = !path_exists(checkpoint_path);
    const bool attempt_recorded = path_exists(attempt_path);
    const bool desktop_untouched = directory_empty(desktop_root);

    expect(run.error.empty(), "Q apply returned an error: " + run.error);
    expect(run.steps.size() == static_cast<std::size_t>(kApplyStepCount),
           "Q apply did not report kApplyStepCount progress events");
    for (std::size_t index = 0; index < run.steps.size(); ++index)
        expect(run.steps[index] == static_cast<int>(index) + 1,
               "Q apply progress steps were not sequential");
    expect(run.labels.size() == static_cast<std::size_t>(kApplyStepCount) &&
               run.labels[5] == "Configuring desktop login..." &&
               run.labels[7] == "Expanding root filesystem..." &&
               run.labels[8] == "Finalizing configuration...",
           "Q apply step labels/count changed");

    const std::size_t chpasswd = commands.find("chpasswd <stdin:16 bytes>");
    const std::size_t chage = commands.find(
        "chage -d 1 -M 99999 -I -1 -E -1 arduino");
    const std::size_t ssh_enable = commands.find("systemctl enable ssh.service");
    const std::size_t ssh_start = commands.find("systemctl start ssh.service");
    const std::size_t ssh_active =
        commands.find("systemctl is-active --quiet ssh.service");
    const std::size_t linger = commands.find("loginctl enable-linger arduino");
    const std::size_t user_manager =
        commands.find("systemctl start user@1000.service");
    const std::size_t user_applaunch =
        commands.find("systemctl --user enable APPLaunch.service");
    const std::size_t rearm_marker =
        commands.find(std::string("rm -f ") + kRearmMarker);
    const std::size_t factory_marker =
        commands.find(std::string("rm -f ") + kFactoryMarker);
    const std::size_t wizard_disable =
        commands.find("systemctl disable LaunchWizard.service");

    expect(commands.find("hostnamectl set-hostname CardputerQ") != std::string::npos,
           "Q apply did not set the CardputerQ hostname");
    expect(chpasswd != std::string::npos,
           "Q apply did not set the arduino password with chpasswd");
    expect(chage != std::string::npos,
           "Q apply did not normalize arduino account aging with chage");
    expect(chpasswd != std::string::npos && chage != std::string::npos &&
               chpasswd < chage,
           "Q aging normalization ran before setting the password");
    expect(ssh_enable != std::string::npos && ssh_start != std::string::npos &&
               ssh_active != std::string::npos &&
               ssh_enable < ssh_start && ssh_start < ssh_active,
           "Q apply did not enable/start/verify ssh.service through systemd");
    expect(commands.find("raspi-config") == std::string::npos,
           "Q apply called raspi-config");
    expect(commands.find("--expand-rootfs") == std::string::npos,
           "Q apply requested root expansion");
    expect(commands.find("piwiz") == std::string::npos,
           "Q apply touched piwiz");
    expect(commands.find("userconfig") == std::string::npos,
           "Q apply touched userconfig");
    expect(commands.find("lightdm") == std::string::npos,
           "Q apply touched lightdm");
    expect(commands.find("pkill -x piwiz") == std::string::npos,
           "Q apply killed piwiz");
    expect(commands.find("no LightDM desktop present") == std::string::npos,
           "Q apply ran the Zero desktop finalization");
    expect(commands.find("usermod") == std::string::npos &&
               commands.find("groupmod") == std::string::npos &&
               commands.find("useradd") == std::string::npos &&
               commands.find("userconf") == std::string::npos,
           "Q apply renamed or recreated the account");
    expect(linger != std::string::npos && user_manager != std::string::npos &&
               user_applaunch != std::string::npos,
           "Q apply did not enable APPLaunch for arduino");
    expect(commands.find("runuser -u arduino") != std::string::npos,
           "Q apply did not run the handoff as arduino");
    expect(rearm_marker != std::string::npos &&
               factory_marker != std::string::npos &&
               wizard_disable != std::string::npos,
           "Q apply did not clear markers and disable LaunchWizard");
    expect(rearm_marker < wizard_disable && factory_marker < wizard_disable,
           "Q apply disabled LaunchWizard before clearing OOBE markers");
    expect(commands.find("disable --now LaunchWizard") == std::string::npos,
           "Q apply stopped LaunchWizard with --now");
    expect(commands.find("systemctl reboot") == std::string::npos,
           "Q apply rebooted instead of handing off");
    expect(!attempt_recorded,
           "Q apply recorded a root filesystem expansion attempt");
    expect(desktop_untouched,
           "Q apply wrote into the Zero desktop finalization root");
    expect(checkpoint_cleared,
           "Q apply did not clear its apply checkpoint after success");

    unsetenv("LAUNCH_WIZARD_APPLY_CHECKPOINT");
    unsetenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT");
    unsetenv("LAUNCH_WIZARD_DESKTOP_ROOT");
    remove_test_directory(directory);
}

void test_q_apply_rejects_non_arduino_account()
{
    using namespace launch_wizard;

    const std::string directory = make_test_directory();
    if (directory.empty()) {
        expect(false, "could not create the Q bad-account test directory");
        return;
    }
    const std::string checkpoint_path = directory + "/apply.state";
    const std::string attempt_path = directory + "/expansion.attempt";
    const std::string desktop_root = directory + "/desktop-root";
    const std::string log_path = directory + "/commands.log";
    fs::create_directories(desktop_root);
    set_environment("LAUNCH_WIZARD_PLATFORM", "cardputerq");
    set_environment("LAUNCH_WIZARD_APPLY_CHECKPOINT", checkpoint_path);
    set_environment("LAUNCH_WIZARD_EXPANSION_ATTEMPT", attempt_path);
    set_environment("LAUNCH_WIZARD_DESKTOP_ROOT", desktop_root);
    unsetenv("LAUNCH_WIZARD_DRY_RUN_FAIL_COMMAND");
    unsetenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE");

    WizardModel model;
    apply_platform_defaults(model);
    model.username = "alice";
    model.password = "secret";
    model.confirm = "secret";
    model.network_skipped = true;
    model.ssh_enabled = true;

    const ApplyRun run = run_apply(model, log_path);
    const std::string &commands = run.output;

    expect(!run.error.empty(),
           "Q apply accepted a non-arduino username");
    expect(run.error.find("CardputerQ account name is fixed to arduino") !=
               std::string::npos,
           "Q bad-account error did not explain the fixed arduino name");
    expect(run.steps.size() == static_cast<std::size_t>(5),
           "Q bad-account apply did not stop at the account step");
    expect(commands.find("chpasswd") == std::string::npos,
           "Q bad-account apply still set the password");
    expect(commands.find("chage") == std::string::npos,
           "Q bad-account apply still changed account aging");
    expect(commands.find("loginctl enable-linger") == std::string::npos &&
               commands.find("systemctl disable LaunchWizard.service") ==
                   std::string::npos &&
               commands.find("rm -f ") == std::string::npos,
           "Q bad-account apply continued to APPLaunch handoff/finalization");

    unsetenv("LAUNCH_WIZARD_APPLY_CHECKPOINT");
    unsetenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT");
    unsetenv("LAUNCH_WIZARD_DESKTOP_ROOT");
    remove_test_directory(directory);
}

void test_q_apply_disables_ssh()
{
    using namespace launch_wizard;

    const std::string directory = make_test_directory();
    if (directory.empty()) {
        expect(false, "could not create the Q SSH test directory");
        return;
    }
    const std::string checkpoint_path = directory + "/apply.state";
    const std::string attempt_path = directory + "/expansion.attempt";
    const std::string desktop_root = directory + "/desktop-root";
    const std::string log_path = directory + "/commands.log";
    fs::create_directories(desktop_root);
    set_environment("LAUNCH_WIZARD_PLATFORM", "cardputerq");
    set_environment("LAUNCH_WIZARD_APPLY_CHECKPOINT", checkpoint_path);
    set_environment("LAUNCH_WIZARD_EXPANSION_ATTEMPT", attempt_path);
    set_environment("LAUNCH_WIZARD_DESKTOP_ROOT", desktop_root);
    unsetenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE");
    // Make both post-disable verifications report failure (non-zero), which in
    // production means ssh.service is disabled and inactive.
    set_environment("LAUNCH_WIZARD_DRY_RUN_FAIL_COMMAND", "--quiet ssh.service");

    WizardModel model;
    apply_platform_defaults(model);
    model.network_skipped = true;
    model.ssh_enabled = false;

    const ApplyRun run = run_apply(model, log_path);
    const std::string &commands = run.output;
    unsetenv("LAUNCH_WIZARD_DRY_RUN_FAIL_COMMAND");

    const std::size_t disable =
        commands.find("systemctl disable --now ssh.service");
    const std::size_t disabled_check =
        commands.find("systemctl is-enabled --quiet ssh.service");
    const std::size_t active_check =
        commands.find("systemctl is-active --quiet ssh.service");
    expect(run.error.empty(), "Q SSH disable returned an error: " + run.error);
    expect(disable != std::string::npos &&
               disabled_check != std::string::npos &&
               active_check != std::string::npos,
           "Q SSH disable did not verify disabled/inactive state");
    expect(disable < disabled_check && disabled_check < active_check,
           "Q SSH disable verification order changed");
    expect(commands.find("raspi-config") == std::string::npos,
           "Q SSH disable called raspi-config");

    unsetenv("LAUNCH_WIZARD_APPLY_CHECKPOINT");
    unsetenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT");
    unsetenv("LAUNCH_WIZARD_DESKTOP_ROOT");
    remove_test_directory(directory);
}

void test_q_finish_configured_system()
{
    using namespace launch_wizard;

    const std::string directory = make_test_directory();
    if (directory.empty()) {
        expect(false, "could not create the Q finish test directory");
        return;
    }
    const std::string attempt_path = directory + "/expansion.attempt";
    const std::string desktop_root = directory + "/desktop-root";
    const std::string log_path = directory + "/commands.log";
    fs::create_directories(desktop_root);
    set_environment("LAUNCH_WIZARD_PLATFORM", "cardputerq");
    set_environment("LAUNCH_WIZARD_EXPANSION_ATTEMPT", attempt_path);
    set_environment("LAUNCH_WIZARD_DESKTOP_ROOT", desktop_root);
    unsetenv("LAUNCH_WIZARD_DRY_RUN_FAIL_COMMAND");
    unsetenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE");

    int result = -1;
    {
        StdoutCapture capture(log_path);
        expect(capture.active(), "could not capture the Q finish log");
        result = WizardService::finish_configured_system();
        capture.stop();
    }
    const std::string commands = read_file(log_path);
    const bool attempt_recorded = path_exists(attempt_path);
    const bool desktop_untouched = directory_empty(desktop_root);

    const std::size_t sample_files = commands.find("runuser -u arduino -- sh -c");
    const std::size_t linger = commands.find("loginctl enable-linger arduino");
    const std::size_t user_manager =
        commands.find("systemctl start user@1000.service");
    const std::size_t user_applaunch =
        commands.find("systemctl --user enable --now APPLaunch.service");
    const std::size_t active_check =
        commands.find("is-active --quiet APPLaunch.service");
    const std::size_t rearm_marker =
        commands.find(std::string("rm -f ") + kRearmMarker);
    const std::size_t factory_marker =
        commands.find(std::string("rm -f ") + kFactoryMarker);
    const std::size_t wizard_disable =
        commands.find("systemctl disable LaunchWizard.service");

    expect(result == 0, "Q finish_configured_system did not return 0");
    expect(commands.find("lightdm") == std::string::npos &&
               commands.find("piwiz") == std::string::npos &&
               commands.find("userconfig") == std::string::npos &&
               commands.find("raspi-config") == std::string::npos &&
               commands.find("--expand-rootfs") == std::string::npos &&
               commands.find("systemctl reboot") == std::string::npos &&
               commands.find("no LightDM desktop present") == std::string::npos,
           "Q skip path ran Zero desktop/finalization or expansion work");
    expect(sample_files != std::string::npos,
           "Q skip path did not run best-effort sample file installation");
    expect(linger != std::string::npos && user_manager != std::string::npos &&
               user_applaunch != std::string::npos,
           "Q skip path did not start APPLaunch for arduino");
    expect(commands.find("runuser -u arduino -- env XDG_RUNTIME_DIR=/run/user/1000") !=
               std::string::npos,
           "Q skip path handoff did not run as arduino");
    expect(active_check != std::string::npos,
           "Q skip path did not verify APPLaunch active");
    expect(rearm_marker != std::string::npos &&
               factory_marker != std::string::npos &&
               wizard_disable != std::string::npos,
           "Q skip path did not clear markers and disable LaunchWizard");
    expect(active_check < rearm_marker && active_check < factory_marker &&
               rearm_marker < wizard_disable && factory_marker < wizard_disable,
           "Q skip path ordering of active check, marker cleanup and disable changed");
    expect(commands.find("disable --now LaunchWizard") == std::string::npos,
           "Q skip path stopped LaunchWizard with --now");
    expect(commands.find("started APPLaunch for arduino and disabled LaunchWizard.service") !=
               std::string::npos,
           "Q skip path did not report the arduino handoff");
    expect(!attempt_recorded,
           "Q skip path recorded a root filesystem expansion attempt");
    expect(desktop_untouched,
           "Q skip path wrote into the Zero desktop finalization root");

    unsetenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT");
    unsetenv("LAUNCH_WIZARD_DESKTOP_ROOT");
    remove_test_directory(directory);
}

}  // namespace

int main()
{
    test_platform_profiles();
    test_platform_kv_detection();
    test_platform_kv_cache_files();
    test_platform_env_override();
    test_platform_defaults_apply();
    test_q_policy_states();
    test_q_apply_pipeline();
    test_q_apply_rejects_non_arduino_account();
    test_q_apply_disables_ssh();
    test_q_finish_configured_system();

    unsetenv("LAUNCH_WIZARD_PLATFORM");
    unsetenv("LAUNCH_WIZARD_APPLY_CHECKPOINT");
    unsetenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT");
    unsetenv("LAUNCH_WIZARD_DESKTOP_ROOT");
    unsetenv("LAUNCH_WIZARD_DRY_RUN_FAIL_COMMAND");
    unsetenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE");

    if (failures != 0) {
        std::cerr << "CardputerQ first-boot tests failed (" << failures << ")\n";
        return 1;
    }
    std::cout << "CardputerQ first-boot tests passed\n";
    return 0;
}
