/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/app_display_order.hpp"

#include <array>
#include <cassert>
#include <string_view>

int main()
{
    constexpr std::array<std::string_view, 24> expected = {
        "Settings", "Store", "CLI", "Python", "ZClaw", "SSH", "IP Panel", "Files",
        "Camera", "Rec", "Music", "Piano", "Compass", "IR Remote", "IR Chat",
        "Calculator", "Snake", "Tank", "Keyboard Guide", "FactoryTest", "GPS", "LoRa",
        "NFC", "SubG Chat",
    };

    for (std::size_t index = 0; index < expected.size(); ++index)
        assert(launcher_builtin_app_display_order(expected[index]) == static_cast<int>(index));

    // Desktop files in the existing image use this spelling for IP Panel.
    assert(launcher_builtin_app_display_order("IP_PANEL") == 6);
    // Existing images may use the hardware-prefixed SubG desktop name.
    assert(launcher_builtin_app_display_order("Cap-CC1101-SubG-Chat") == 23);
    assert(launcher_builtin_app_display_order("Vim") == -1);

    assert(!launcher_builtin_desktop_app_is_managed("Settings"));
    assert(!launcher_builtin_desktop_app_is_managed("Store"));
    assert(!launcher_builtin_desktop_app_is_managed("CLI"));
    for (std::size_t index = 3; index < expected.size(); ++index)
        assert(launcher_builtin_desktop_app_is_managed(expected[index]));
    assert(launcher_builtin_desktop_app_is_managed("Cap-CC1101-SubG-Chat"));
    assert(!launcher_builtin_desktop_app_is_managed("Vim"));

    assert(launcher_builtin_desktop_filename_is_managed("files.desktop"));
    assert(launcher_builtin_desktop_filename_is_managed("camera_app.desktop"));
    assert(launcher_builtin_desktop_filename_is_managed("recorder.desktop"));
    assert(launcher_builtin_desktop_filename_is_managed("cap-lora-1262.desktop"));
    assert(launcher_builtin_desktop_filename_is_managed("cap-cc1101-nfc.desktop"));
    assert(launcher_builtin_desktop_filename_is_managed("cap-cc1101-subg-chat.desktop"));
    assert(!launcher_builtin_desktop_filename_is_managed("downloaded.desktop"));

    constexpr std::array<std::string_view, 9> reserved = {
        "Settings", "Store", "CLI", "Python", "SSH", "IP Panel", "Calculator", "Snake", "Tank",
    };
    for (const std::string_view label : reserved)
        assert(launcher_builtin_app_label_is_reserved(label));
    assert(launcher_builtin_app_label_is_reserved("IP_PANEL"));
    assert(launcher_builtin_app_label_is_reserved("ip panel"));
    assert(launcher_builtin_app_label_is_reserved("S.S.H"));
    assert(launcher_builtin_app_label_is_reserved("TANK"));
    assert(!launcher_builtin_app_label_is_reserved(""));
    assert(!launcher_builtin_app_label_is_reserved("Vim"));
    assert(!launcher_builtin_app_label_is_reserved("ZClaw"));
    assert(!launcher_builtin_app_label_is_reserved("Files"));
    assert(!launcher_builtin_app_label_is_reserved("Camera"));
    assert(!launcher_builtin_app_label_is_reserved("Python3"));
    return 0;
}
