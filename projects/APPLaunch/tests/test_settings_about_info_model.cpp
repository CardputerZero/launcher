/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_about_info_model.hpp"

#include <cstdio>
#include <fstream>
#include <string>

namespace {

constexpr const char *kCommit = "cd0981140bacbeca1f58f722312e0b7cfac2221a";

TEST_CASE("settings_about_info_model: example os issue text")
{
    const auto info = SettingsAboutInfoModel::parse_os_issue_text(
        "Raspberry Pi reference 2026-08-27\n"
        "Generated using pi-gen, https://github.com/RPi-Distro/pi-gen, "
        "cd0981140bacbeca1f58f722312e0b7cfac2221a, stage4\n");
    CHECK(info.build_date == "2026-08-27");
    CHECK(info.commit == kCommit);
}

TEST_CASE("settings_about_info_model: crlf and extra whitespace")
{
    const auto info = SettingsAboutInfoModel::parse_os_issue_text(
        "  Raspberry   Pi  reference   2024-02-29  \r\n"
        " Generated   using pi-gen  ,  https://github.com/RPi-Distro/pi-gen  , "
        " cd0981140bacbeca1f58f722312e0b7cfac2221a , stage4 \r\n");
    CHECK(info.build_date == "2024-02-29");
    CHECK(info.commit == kCommit);
}

TEST_CASE("settings_about_info_model: invalid fields fall back independently")
{
    const auto invalid = SettingsAboutInfoModel::parse_os_issue_text(
        "Raspberry Pi reference 2025-02-29\n"
        "Generated using something-else, https://example.com, not-a-commit, stage4\n");
    CHECK(invalid.build_date == "unknown");
    CHECK(invalid.commit == "unknown");

    const auto date_only = SettingsAboutInfoModel::parse_os_issue_text(
        "Raspberry Pi reference 2026-08-27\n"
        "Generated using pi-gen, https://example.com, invalid, stage4\n");
    CHECK(date_only.build_date == "2026-08-27");
    CHECK(date_only.commit == "unknown");
}

TEST_CASE("settings_about_info_model: file reading")
{
    const std::string missing_path = "/tmp/applaunch-settings-about-info-missing.txt";
    std::remove(missing_path.c_str());
    const auto missing = SettingsAboutInfoModel::read_os_issue_file(missing_path);
    CHECK(missing.build_date == "unknown");
    CHECK(missing.commit == "unknown");

    const std::string path = "/tmp/applaunch-settings-about-info-test.txt";
    {
        std::ofstream file(path);
        REQUIRE(static_cast<bool>(file));
        file << "Raspberry Pi reference 2026-08-27\n"
             << "Generated using pi-gen, https://github.com/RPi-Distro/pi-gen, "
             << kCommit << ", stage4\n";
    }
    const auto info = SettingsAboutInfoModel::read_os_issue_file(path);
    std::remove(path.c_str());
    CHECK(info.build_date == "2026-08-27");
    CHECK(info.commit == kCommit);
}

} // namespace
