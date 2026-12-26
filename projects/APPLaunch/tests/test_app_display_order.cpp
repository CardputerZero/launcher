/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/app_display_order.hpp"

#include <array>
#include <string_view>

TEST_CASE("builtin app display order")
{
    constexpr std::array<std::string_view, 24> expected = {
        "Settings", "Store", "CLI", "Python", "ZClaw", "SSH", "IP Panel", "Files",
        "Camera", "Rec", "Music", "Piano", "Compass", "IR Remote", "IR Chat",
        "Calculator", "Snake", "Tank", "Keyboard Guide", "FactoryTest", "GPS", "LoRa",
        "NFC", "SubG Chat",
    };

    for (std::size_t index = 0; index < expected.size(); ++index)
        CHECK(launcher_builtin_app_display_order(expected[index]) == static_cast<int>(index));

    // Desktop files in the existing image use this spelling for IP Panel.
    CHECK(launcher_builtin_app_display_order("IP_PANEL") == 6);
    // Existing images may use the hardware-prefixed SubG desktop name.
    CHECK(launcher_builtin_app_display_order("Cap-CC1101-SubG-Chat") == 23);
    CHECK(launcher_builtin_app_display_order("Vim") == -1);
}

TEST_CASE("builtin desktop app management")
{
    constexpr std::array<std::string_view, 24> expected = {
        "Settings", "Store", "CLI", "Python", "ZClaw", "SSH", "IP Panel", "Files",
        "Camera", "Rec", "Music", "Piano", "Compass", "IR Remote", "IR Chat",
        "Calculator", "Snake", "Tank", "Keyboard Guide", "FactoryTest", "GPS", "LoRa",
        "NFC", "SubG Chat",
    };

    CHECK(!launcher_builtin_desktop_app_is_managed("Settings"));
    CHECK(!launcher_builtin_desktop_app_is_managed("Store"));
    CHECK(!launcher_builtin_desktop_app_is_managed("CLI"));
    for (std::size_t index = 3; index < expected.size(); ++index)
        CHECK(launcher_builtin_desktop_app_is_managed(expected[index]));
    CHECK(launcher_builtin_desktop_app_is_managed("Cap-CC1101-SubG-Chat"));
    CHECK(!launcher_builtin_desktop_app_is_managed("Vim"));
}

TEST_CASE("managed desktop filenames")
{
    CHECK(launcher_builtin_desktop_filename_is_managed("files.desktop"));
    CHECK(launcher_builtin_desktop_filename_is_managed("camera_app.desktop"));
    CHECK(launcher_builtin_desktop_filename_is_managed("recorder.desktop"));
    CHECK(launcher_builtin_desktop_filename_is_managed("cap-lora-1262.desktop"));
    CHECK(launcher_builtin_desktop_filename_is_managed("cap-cc1101-nfc.desktop"));
    CHECK(launcher_builtin_desktop_filename_is_managed("cap-cc1101-subg-chat.desktop"));
    CHECK(!launcher_builtin_desktop_filename_is_managed("downloaded.desktop"));
}

TEST_CASE("reserved builtin app labels")
{
    constexpr std::array<std::string_view, 9> reserved = {
        "Settings", "Store", "CLI", "Python", "SSH", "IP Panel", "Calculator", "Snake", "Tank",
    };
    for (const std::string_view label : reserved)
        CHECK(launcher_builtin_app_label_is_reserved(label));
    CHECK(launcher_builtin_app_label_is_reserved("IP_PANEL"));
    CHECK(launcher_builtin_app_label_is_reserved("ip panel"));
    CHECK(launcher_builtin_app_label_is_reserved("S.S.H"));
    CHECK(launcher_builtin_app_label_is_reserved("TANK"));
    CHECK(!launcher_builtin_app_label_is_reserved(""));
    CHECK(!launcher_builtin_app_label_is_reserved("Vim"));
    CHECK(!launcher_builtin_app_label_is_reserved("ZClaw"));
    CHECK(!launcher_builtin_app_label_is_reserved("Files"));
    CHECK(!launcher_builtin_app_label_is_reserved("Camera"));
    CHECK(!launcher_builtin_app_label_is_reserved("Python3"));
}
