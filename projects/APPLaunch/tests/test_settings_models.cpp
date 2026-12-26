/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_about_help_model.hpp"
#include "../main/ui/settings/settings_boot_action_policy.hpp"
#include "../main/ui/settings/settings_launcher_model.hpp"

#include <string>

namespace {

struct Descriptor
{
    const char *label;
    const char *config_key;
    bool configurable;
    bool always_on;
    LauncherAppOrigin origin;
};

} // namespace

TEST_CASE("settings models")
{
    const Descriptor descriptors[] = {
        {"Hidden", "hidden", false, true, LauncherAppOrigin::Builtin},
        {"Calculator", "calculator", true, false, LauncherAppOrigin::Builtin},
        {"Python", "app_Python", true, false, LauncherAppOrigin::Builtin},
        {"Snake", "app_Game", true, false, LauncherAppOrigin::Builtin},
        {"Settings", "app_Setting", true, false, LauncherAppOrigin::Builtin},
        {"Store", "app_Store", true, false, LauncherAppOrigin::Builtin},
        {"CLI", "app_CLI", true, false, LauncherAppOrigin::Builtin},
        {"ZClaw", "app_desktop_zclaw", true, false, LauncherAppOrigin::Preinstalled},
        {"Downloaded", "app_desktop_downloaded", true, false, LauncherAppOrigin::StoreInstalled},
        {nullptr, "missing-label", true, false, LauncherAppOrigin::Builtin},
        {"Missing key", nullptr, true, false, LauncherAppOrigin::Builtin},
    };
    const auto entries = settings_t12b::launcher::configurable_entries(
        descriptors, 11, [](const Descriptor &descriptor) { return descriptor.always_on; });
    REQUIRE(entries.size() == 5);
    CHECK(entries[0].label == "Calculator");
    CHECK(entries[0].config_key == "calculator");
    CHECK(!entries[0].enabled);
    CHECK((entries[1].label == "Python" && entries[1].config_key == "app_Python"));
    CHECK((entries[2].label == "Snake" && entries[2].config_key == "app_Game"));
    CHECK((entries[3].label == "ZClaw" && entries[3].config_key == "app_desktop_zclaw"));
    CHECK((entries[4].label == "Downloaded" && entries[4].config_key == "app_desktop_downloaded"));
    using settings_t12b::boot_actions::Action;
    using settings_t12b::boot_actions::Operation;
    CHECK(settings_t12b::boot_actions::presentation(Action::Reboot).confirmation_title == "Reboot?");
    CHECK(settings_t12b::boot_actions::presentation(Action::Shutdown).confirmation_title == "Shutdown?");
    const std::vector<Operation> factory_plan = {
        Operation::RemoveLauncherSettings,
        Operation::Reboot,
    };
    const std::vector<Operation> oobe_plan = {
        Operation::TouchOobeMarker,
        Operation::Reboot,
    };
    CHECK(settings_t12b::boot_actions::operation_plan(Action::FactoryReset) == factory_plan);
    CHECK(settings_t12b::boot_actions::operation_plan(Action::RearmOobe) == oobe_plan);
    CHECK(settings_t12b::boot_actions::may_continue(Operation::RemoveLauncherSettings, true));
    CHECK(!settings_t12b::boot_actions::may_continue(Operation::RemoveLauncherSettings, false));
    CHECK(!settings_t12b::boot_actions::may_continue(Operation::Reboot, true));
    CHECK(std::string(settings_t12b::boot_actions::process_command(Operation::Reboot)) == "Reboot");
    CHECK(std::string(settings_t12b::boot_actions::filesystem_alias(Operation::TouchOobeMarker)) == "oobe_marker");

    const auto about = settings_t12b::about_help::about("1.2.3", "2026-08-24", "stable", "abc123");
    const auto credit = settings_t12b::about_help::credit();
    CHECK((!about.title.empty() && about.lines.size() >= 4));
    CHECK(credit.title == "Third-Party Licenses & Credits");
    REQUIRE(credit.lines.size() > 300);
    CHECK(credit.lines.front().find("Kickstarter backers") != std::string::npos);
    CHECK(credit.lines.back() == "CC0-1.0");
}
