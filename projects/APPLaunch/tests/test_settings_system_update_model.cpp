/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_system_model.hpp"

TEST_CASE("update status labels")
{
    using namespace settings_system;

    CHECK(update_job_label(UpdateAction::UpdateLauncher, 0, "downloading") ==
          "Downloading launcher update...");
    CHECK(update_job_label(UpdateAction::UpdateLauncher, 0, "repairing") ==
          "Repairing package state...");
    CHECK(update_job_label(UpdateAction::UpdateLauncher, 0, "installing") ==
          "Installing launcher update...");
    CHECK(update_job_label(UpdateAction::UpdateLauncher, 0, "restarting") ==
          "Restarting Launcher...");
    CHECK(update_job_label(UpdateAction::UpdateLauncher, 0, "recovering:install") ==
          "Update failed; restoring previous version...");
    CHECK(update_job_label(UpdateAction::UpdateLauncher, 1,
                           "failed:download-package:1") ==
          "Update download failed");
    CHECK(update_job_label(UpdateAction::UpdateLauncher, 1,
                           "failed:incompatible:1") ==
          "No compatible update");
    CHECK(update_job_label(UpdateAction::UpdateLauncher, 1,
                           "failed:version-not-newer:1") ==
          "Launcher is up to date");
    CHECK(update_job_label(UpdateAction::UpdateLauncher, 1,
                           "failed:rollback-unavailable:1") ==
          "Update blocked: no rollback");
    CHECK(launcher_state_label("downloading") ==
          "Downloading launcher update...");
    CHECK(launcher_state_label("failed:checksum") ==
          "Update verification failed");
}

TEST_CASE("parse update status")
{
    using namespace settings_system;

    const UpdateStatusInfo current = parse_update_status(
        "succeeded:up-to-date|version=1.4.0|commit=abc1234");
    CHECK(current.terminal);
    CHECK(current.availability_known);
    CHECK(!current.available);
    CHECK(current.version == "1.4.0");
    CHECK(current.commit == "abc1234");
    CHECK(current.progress == static_cast<int>(UpdateStatusInfo::Progress::Unknown));
    CHECK(current.stage == "succeeded");

    const UpdateStatusInfo available = parse_update_status(
        "succeeded:update-available", "version=1.5.0|commit=Add launcher update dialog");
    CHECK(available.terminal);
    CHECK(available.availability_known);
    CHECK(available.available);
    CHECK(available.version == "1.5.0");
    CHECK(available.commit == "Add launcher update dialog");

    const UpdateStatusInfo zero_progress = parse_update_status("checking:0");
    CHECK(!zero_progress.terminal);
    CHECK(zero_progress.progress == 0);
    CHECK(zero_progress.stage == "checking");

    const UpdateStatusInfo full_progress = parse_update_status("installing:100");
    CHECK(!full_progress.terminal);
    CHECK(full_progress.progress == 100);
    CHECK(full_progress.stage == "installing");

    CHECK(parse_update_status("downloading:-15").progress == 0);
    CHECK(parse_update_status("verifying:140").progress == 100);
    CHECK(parse_update_status("repairing:not-a-number").progress == -1);
    CHECK(parse_update_status("restarting:999999999999999999999999").progress == -1);

    const UpdateStatusInfo legacy_success = parse_update_status("succeeded:1.3.0");
    CHECK(legacy_success.terminal);
    CHECK(legacy_success.availability_known);
    CHECK(!legacy_success.available);
    CHECK(legacy_success.version == "1.3.0");

    const UpdateStatusInfo empty_success = parse_update_status("succeeded");
    CHECK(empty_success.terminal);
    CHECK(empty_success.version.empty());

    const UpdateStatusInfo legacy_stage = parse_update_status("recovering:install");
    CHECK(!legacy_stage.terminal);
    CHECK(legacy_stage.stage == "recovering");
    CHECK(legacy_stage.progress == static_cast<int>(UpdateStatusInfo::Progress::Unknown));
}

TEST_CASE("update entry access")
{
    using namespace settings_system;

    // CardputerQ Phase 1 update lock: the Software page keeps the Zero
    // behavior by default, while CardputerQ only allows whole-image upgrades.
    CHECK(update_entry_access(false) == UpdateEntryAccess::Available);
    CHECK(update_entry_access(true) == UpdateEntryAccess::WholeImageUpgradeOnly);
    CHECK(update_entry_allows_check(UpdateEntryAccess::Available));
    CHECK(update_entry_allows_launcher_update(UpdateEntryAccess::Available));
    CHECK(update_entry_allows_app_update(UpdateEntryAccess::Available));
    CHECK(!update_entry_allows_check(UpdateEntryAccess::WholeImageUpgradeOnly));
    CHECK(!update_entry_allows_launcher_update(
        UpdateEntryAccess::WholeImageUpgradeOnly));
    CHECK(!update_entry_allows_app_update(UpdateEntryAccess::WholeImageUpgradeOnly));
    CHECK(std::string(update_entry_status(UpdateEntryAccess::Available)) ==
          "Press ENTER to check for updates");
    CHECK(std::string(update_entry_hint(UpdateEntryAccess::Available)) ==
          "ENTER: check   ESC: back");
    CHECK(std::string(update_entry_body(UpdateEntryAccess::Available)).empty());
    CHECK(std::string(update_entry_status(UpdateEntryAccess::WholeImageUpgradeOnly))
              .find("full system image") != std::string::npos);
    CHECK(std::string(update_entry_hint(UpdateEntryAccess::WholeImageUpgradeOnly)) ==
          "ESC: back");
    CHECK(std::string(update_entry_body(UpdateEntryAccess::WholeImageUpgradeOnly))
              .find("full system image") != std::string::npos);
    CHECK(update_job_label(UpdateAction::UpdateLauncher, 1,
                           "failed:platform-unsupported:1") ==
          "Updates unavailable on this device");
}
