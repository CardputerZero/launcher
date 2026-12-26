/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/ip_panel_shortcut_action.hpp"

TEST_CASE("ip panel shortcut action")
{
    key_item item{};
    item.key_code = KEY_HELP;
    CHECK(ip_panel_shortcut_action(&item) == IpPanelShortcutAction::SHOW_HELP);

    item = {};
    item.key_code = KEY_H;
    item.mods = KBD_MOD_FN;
    CHECK(ip_panel_shortcut_action(&item) == IpPanelShortcutAction::NONE);

    item = {};
    item.key_code = KEY_H;
    item.semantic_key = KEY_HELP;
    CHECK(ip_panel_shortcut_action(&item) == IpPanelShortcutAction::SHOW_HELP);

    item = {};
    item.key_code = KEY_F1;
    CHECK(ip_panel_shortcut_action(&item) == IpPanelShortcutAction::SHOW_HELP);

    item = {};
    item.key_code = KEY_F1;
    item.semantic_key = KEY_F1;
    CHECK(ip_panel_shortcut_action(&item) == IpPanelShortcutAction::SHOW_HELP);
    CHECK(ip_panel_shortcut_action(nullptr) == IpPanelShortcutAction::NONE);
}
