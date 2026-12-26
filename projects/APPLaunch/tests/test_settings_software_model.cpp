/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_software_model.hpp"

#include <cstdio>
#include <fstream>
#include <string>
#include <unistd.h>

namespace {

std::string write_status_file()
{
    char path[] = "/tmp/settings-software-status-XXXXXX";
    const int descriptor = mkstemp(path);
    REQUIRE(descriptor >= 0);
    close(descriptor);

    std::ofstream file(path);
    file << "Package: m5cardputerzero-recorder\n"
            "Status: install ok installed\n"
            "Version: 0.1.8\n"
            "Description: Recorder application for M5CardputerZero APPLaunch\n"
            " Recorder application, launcher entry, and runtime icon.\n"
            "\n"
            "Package: m5cardputerzero-compass\n"
            "Status: install ok installed\n"
            "Version: 0.2.4\n"
            "Description: Compass application for M5CardputerZero APPLaunch\n"
            " Compass application, launcher entry, and runtime icon.\n"
            "\n"
            "Package: camera\n"
            "Status: install ok installed\n"
            "Version: 1.0.1-m5stack1\n"
            "Description: Camera application for M5CardputerZero APPLaunch\n"
            "\n"
            "Package: obsolete-package\n"
            "Status: deinstall ok config-files\n"
            "Version: 9.9.9\n"
            "Description: Removed package\n"
            "\n";
    file.close();
    return path;
}

} // namespace

TEST_CASE("settings software model")
{
    using namespace settings_software;

    REQUIRE(app_definitions().size() == 14);
    CHECK(std::string(app_definitions().front().package) ==
          "m5cardputerzero-recorder");
    CHECK(std::string(app_definitions().back().package) ==
          "m5cardputerzero-keyboard-guide");
    CHECK(std::string(kAssetSuffix) == "_m5stack1_arm64.deb");

    CHECK(short_name("m5cardputerzero-recorder") == "recorder");
    CHECK(short_name("camera") == "camera");
    CHECK(short_name("m5cardputerzero-") == "m5cardputerzero-");

    const std::vector<InstalledApp> missing = read_installed_apps(
        "/nonexistent/settings-software-status");
    CHECK(missing.size() == app_definitions().size());
    for (const InstalledApp &app : missing) {
        CHECK(!app.installed);
        CHECK(app.version == "--");
        CHECK(app.description == "Not installed");
    }

    const std::string path = write_status_file();
    const std::vector<InstalledApp> apps = read_installed_apps(path);
    std::remove(path.c_str());
    REQUIRE(apps.size() == app_definitions().size());

    const auto app_for = [&apps](const std::string &package) -> const InstalledApp & {
        for (const InstalledApp &app : apps)
            if (app.package == package) return app;
        CHECK_MESSAGE(false, "package not found: " << package);
        return apps.front();
    };

    const InstalledApp &recorder = app_for("m5cardputerzero-recorder");
    CHECK(recorder.installed);
    CHECK(recorder.short_name == "recorder");
    CHECK(recorder.version == "0.1.8");
    CHECK(recorder.description ==
          "Recorder application for M5CardputerZero APPLaunch\n"
          "Recorder application, launcher entry, and runtime icon.");

    const InstalledApp &compass = app_for("m5cardputerzero-compass");
    CHECK(compass.installed);
    CHECK(compass.version == "0.2.4");

    const InstalledApp &camera = app_for("camera");
    CHECK(camera.installed);
    CHECK(camera.version == "1.0.1-m5stack1");
    CHECK(camera.description == "Camera application for M5CardputerZero APPLaunch");

    const InstalledApp &files = app_for("m5cardputerzero-files");
    CHECK(!files.installed);
    CHECK(files.version == "--");
    CHECK(files.description == "Not installed");

    CheckResult result;
    CHECK(parse_check_result(
        "succeeded:software|checked=14|failed=1|skipped=0|"
        "updates=m5cardputerzero-recorder=0.1.8>0.1.9;"
        "m5cardputerzero-files=1.0.0>1.0.2|"
        "launcher_known=1|launcher_available=1|"
        "launcher_installed=0.6.100|launcher_version=0.7.0|"
        "launcher_commit=abcdef1|launcher_failed=0",
        result));
    CHECK(result.checked == 14);
    CHECK(result.failed == 1);
    CHECK(result.skipped == 0);
    REQUIRE(result.updates.size() == 2);
    CHECK(result.updates[0].package == "m5cardputerzero-recorder");
    CHECK(result.updates[0].installed == "0.1.8");
    CHECK(result.updates[0].latest == "0.1.9");
    CHECK(result.updates[1].latest == "1.0.2");
    CHECK(result.launcher_known);
    CHECK(result.launcher_available);
    CHECK(result.launcher_installed == "0.6.100");
    CHECK(result.launcher_version == "0.7.0");
    CHECK(result.launcher_commit == "abcdef1");
    CHECK(!result.launcher_failed);

    CheckResult current;
    CHECK(parse_check_result(
        "succeeded:software|checked=14|failed=0|skipped=0|updates=|"
        "launcher_known=1|launcher_available=0|launcher_installed=0.6.100|"
        "launcher_version=0.6.100|launcher_commit=abcdef1|launcher_failed=0",
        current));
    CHECK(current.updates.empty());
    CHECK(!current.launcher_available);
    CHECK(!current.launcher_failed);

    CheckResult malformed;
    CHECK(!parse_check_result("succeeded:up-to-date|version=0.6.100", malformed));
    CHECK(!parse_check_result("failed:software-check:1", malformed));

    AppUpdateState app_state;
    CHECK(parse_app_update_status("starting", app_state));
    CHECK(app_state.phase == AppUpdateState::Phase::Starting);
    CHECK(parse_app_update_status("checking:2:7:m5cardputerzero-recorder", app_state));
    CHECK(app_state.phase == AppUpdateState::Phase::Checking);
    CHECK(app_state.index == 2);
    CHECK(app_state.total == 7);
    CHECK(app_state.package == "m5cardputerzero-recorder");
    // The live counters are optional so older status files stay readable.
    CHECK(parse_app_update_status("checking:2:7:m5cardputerzero-recorder:1:0",
                                  app_state));
    CHECK(app_state.updated_count == 1);
    CHECK(app_state.failed_count == 0);
    CHECK(parse_app_update_status("downloading:3:7:camera", app_state));
    CHECK(app_state.phase == AppUpdateState::Phase::Downloading);
    CHECK(parse_app_update_status("installing:4:7:factorytest:1:1", app_state));
    CHECK(app_state.phase == AppUpdateState::Phase::Installing);
    CHECK(app_state.updated_count == 1);
    CHECK(app_state.failed_count == 1);
    CHECK(parse_app_update_status(
        "succeeded:updated=m5cardputerzero-recorder:0.1.9,"
        "m5cardputerzero-files:1.0.2|failed=camera:install,", app_state));
    CHECK(app_state.phase == AppUpdateState::Phase::Succeeded);
    CHECK(app_state.updated_count == 2);
    CHECK(app_state.failed_count == 1);
    REQUIRE(app_state.updated.size() == 2);
    CHECK(app_state.updated[0].package == "m5cardputerzero-recorder");
    CHECK(app_state.updated[0].version == "0.1.9");
    REQUIRE(app_state.failures.size() == 1);
    CHECK(app_state.failures[0].package == "camera");
    CHECK(app_state.failures[0].reason == "install");
    CHECK(parse_app_update_status("succeeded:updated=|failed=", app_state));
    CHECK(app_state.updated_count == 0);
    CHECK(app_state.failed_count == 0);
    CHECK(app_state.updated.empty());
    CHECK(app_state.failures.empty());
    CHECK(parse_app_update_status("failed:unexpected", app_state));
    CHECK(app_state.phase == AppUpdateState::Phase::Failed);
    CHECK(app_state.detail == "unexpected");
    CHECK(parse_app_update_status("cancelled", app_state));
    CHECK(app_state.phase == AppUpdateState::Phase::Cancelled);
    CHECK(parse_app_update_status("cancelling:installing", app_state));
    CHECK(app_state.phase == AppUpdateState::Phase::Cancelling);
    CHECK(!parse_app_update_status("garbage", app_state));

    AppUpdateFailure warning;
    CHECK(parse_app_update_warning("m5cardputerzero-files:download\n", warning));
    CHECK(warning.package == "m5cardputerzero-files");
    CHECK(warning.reason == "download");
    CHECK(!parse_app_update_warning("", warning));
    CHECK(!parse_app_update_warning("download", warning));
    CHECK(!parse_app_update_warning(":download", warning));

    CHECK(app_update_failure_label("download") == "download failed");
    CHECK(app_update_failure_label("install") == "install failed");
    CHECK(app_update_failure_label("verify") == "verification failed");
    CHECK(app_update_failure_label("invalid-package") == "invalid package");
    CHECK(app_update_failure_label("metadata") == "check failed");
    CHECK(app_update_failure_label("release") == "check failed");
    CHECK(app_update_failure_label("version") == "check failed");
    CHECK(app_update_failure_label("") == "failed");
    CHECK(app_update_failure_label("custom") == "custom");

    {
        char warnings_path[] = "/tmp/settings-software-warnings-XXXXXX";
        const int warnings_descriptor = mkstemp(warnings_path);
        REQUIRE(warnings_descriptor >= 0);
        close(warnings_descriptor);
        {
            std::ofstream warnings_file(warnings_path);
            warnings_file << "camera:download\n"
                             "m5cardputerzero-files:install\n"
                             "\n";
        }
        const std::vector<AppUpdateFailure> warnings =
            read_app_update_warnings(warnings_path);
        std::remove(warnings_path);
        REQUIRE(warnings.size() == 2);
        CHECK(warnings[0].package == "camera");
        CHECK(warnings[0].reason == "download");
        CHECK(warnings[1].package == "m5cardputerzero-files");
        CHECK(warnings[1].reason == "install");
    }
    CHECK(read_app_update_warnings("/nonexistent/settings-software-warnings").empty());

    {
        const std::vector<UpdateInfo> expected = {
            {"m5cardputerzero-recorder", "0.1.8", "0.1.9"},
            {"m5cardputerzero-compass", "0.2.4", "1.0.1"},
            {"factorytest", "1.0.2-m5stack1", "1.0.3-m5stack1"},
        };
        const std::vector<InstalledPackage> installed = {
            {"m5cardputerzero-recorder", "0.1.9", true},
            {"m5cardputerzero-compass", "0.2.4", true},
            {"factorytest", "--", false},
        };
        AppUpdateState backend;
        backend.phase = AppUpdateState::Phase::Succeeded;
        backend.updated.push_back({"m5cardputerzero-recorder", "0.1.9"});
        backend.failures.push_back({"m5cardputerzero-compass", "install"});
        const std::vector<AppUpdateFailure> warnings = {
            {"m5cardputerzero-compass", "download"},
        };
        const AppUpdateResolution resolution =
            resolve_app_update(expected, installed, backend, warnings);
        REQUIRE(resolution.updated.size() == 1);
        CHECK(resolution.updated[0].package == "m5cardputerzero-recorder");
        CHECK(resolution.updated[0].version == "0.1.9");
        REQUIRE(resolution.failed.size() == 2);
        // Compass still reports the old version: the backend reason wins over
        // the warning recorded next to it.
        CHECK(resolution.failed[0].package == "m5cardputerzero-compass");
        CHECK(resolution.failed[0].reason == "install");
        // A package removed as an apt side effect is a failure, not an update.
        CHECK(resolution.failed[1].package == "factorytest");
        CHECK(resolution.failed[1].reason == "not installed");
    }

    {
        // A package the backend never mentions and that did not change is
        // reported as "not updated" instead of silently disappearing.
        const std::vector<UpdateInfo> expected = {
            {"m5cardputerzero-files", "1.0.2", "1.0.3"},
        };
        const std::vector<InstalledPackage> installed = {
            {"m5cardputerzero-files", "1.0.2", true},
        };
        AppUpdateState backend;
        backend.phase = AppUpdateState::Phase::Succeeded;
        const AppUpdateResolution resolution =
            resolve_app_update(expected, installed, backend, {});
        CHECK(resolution.updated.empty());
        REQUIRE(resolution.failed.size() == 1);
        CHECK(resolution.failed[0].reason == "not updated");
    }

    {
        // The installed version is authoritative: a stale backend failure must
        // not hide a successful install.
        const std::vector<UpdateInfo> expected = {
            {"camera", "1.0.3-m5stack1", "1.0.4-m5stack1"},
        };
        const std::vector<InstalledPackage> installed = {
            {"camera", "1.0.4-m5stack1", true},
        };
        AppUpdateState backend;
        backend.failures.push_back({"camera", "install"});
        const AppUpdateResolution resolution =
            resolve_app_update(expected, installed, backend, {});
        REQUIRE(resolution.updated.size() == 1);
        CHECK(resolution.updated[0].package == "camera");
        CHECK(resolution.failed.empty());
    }

    UpdateInfo update{"m5cardputerzero-recorder", "0.1.8", "0.1.9"};
    CHECK(update_changes_version(update));
    CHECK(!update_changes_version(UpdateInfo{"pkg", "1.0.0", "1.0.0"}));
    CHECK(!update_changes_version(UpdateInfo{"pkg", "", "1.0.0"}));
    CHECK(update_line(update) == "recorder 0.1.8 -> 0.1.9");
    CHECK(launcher_update_line("0.6.100", "0.7.0") ==
          "APPLaunch 0.6.100 -> 0.7.0");
}
