/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/ssh_shortcut_action.hpp"

TEST_CASE("ssh_shortcut_action maps plain keys to no action")
{
    key_item item{};
    item.key_code = KEY_H;
    CHECK(ssh_shortcut_action(&item) == SshShortcutAction::NONE);

    item.mods = KBD_MOD_FN;
    CHECK(ssh_shortcut_action(&item) == SshShortcutAction::NONE);
}

TEST_CASE("ssh_shortcut_action maps help and function keys")
{
    key_item item{};
    item.key_code = KEY_HELP;
    CHECK(ssh_shortcut_action(&item) == SshShortcutAction::SHOW_HELP);

    item = {};
    item.key_code = KEY_F1;
    CHECK(ssh_shortcut_action(&item) == SshShortcutAction::SHOW_HELP);
}

TEST_CASE("ssh_shortcut_action maps Fn and arrow keys")
{
    key_item item{};
    item.mods = KBD_MOD_FN;
    item.key_code = KEY_F;
    CHECK(ssh_shortcut_action(&item) == SshShortcutAction::PREVIOUS_FIELD);
    item.key_code = KEY_X;
    CHECK(ssh_shortcut_action(&item) == SshShortcutAction::NEXT_FIELD);

    item = {};
    item.key_code = KEY_UP;
    CHECK(ssh_shortcut_action(&item) == SshShortcutAction::PREVIOUS_FIELD);
    item.key_code = KEY_DOWN;
    CHECK(ssh_shortcut_action(&item) == SshShortcutAction::NEXT_FIELD);
    item.key_code = KEY_F;
    CHECK(ssh_shortcut_action(&item) == SshShortcutAction::NONE);
    CHECK(ssh_shortcut_action(nullptr) == SshShortcutAction::NONE);
}
