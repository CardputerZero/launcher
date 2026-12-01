/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/model/app_switcher_model.hpp"

#include "input_keys.h"

#include <cassert>
#include <vector>

namespace {

AppSwitcherKeyInput press(uint32_t key, bool alt = false, bool shift = false)
{
    AppSwitcherKeyInput input;
    input.key_code = key;
    input.pressed = true;
    input.alt = alt;
    input.shift = shift;
    return input;
}

void test_trigger()
{
    assert(app_switcher_is_trigger(press(KEY_TAB, true)));
    assert(!app_switcher_is_trigger(press(KEY_TAB)));
    assert(!app_switcher_is_trigger(press(KEY_A, true)));
    AppSwitcherKeyInput release = press(KEY_TAB, true);
    release.pressed = false;
    assert(!app_switcher_is_trigger(release));
}

void test_commands()
{
    assert(app_switcher_command_for(press(KEY_TAB)) == AppSwitcherCommand::NEXT);
    assert(app_switcher_command_for(press(KEY_TAB, true)) == AppSwitcherCommand::NEXT);
    assert(app_switcher_command_for(press(KEY_TAB, false, true)) == AppSwitcherCommand::PREVIOUS);
    assert(app_switcher_command_for(press(KEY_DOWN)) == AppSwitcherCommand::NEXT);
    assert(app_switcher_command_for(press(KEY_UP)) == AppSwitcherCommand::PREVIOUS);
    assert(app_switcher_command_for(press(KEY_ENTER)) == AppSwitcherCommand::ACTIVATE);
    assert(app_switcher_command_for(press(KEY_BACKSPACE)) == AppSwitcherCommand::CLOSE);
    assert(app_switcher_command_for(press(KEY_ESC)) == AppSwitcherCommand::DISMISS);
    assert(app_switcher_command_for(press(KEY_A)) == AppSwitcherCommand::NONE);

    AppSwitcherKeyInput semantic = press(KEY_SEMICOLON);
    semantic.semantic_key = KEY_UP;
    assert(app_switcher_command_for(semantic) == AppSwitcherCommand::PREVIOUS);

    AppSwitcherKeyInput repeat = press(KEY_DOWN);
    repeat.pressed = false;
    repeat.repeated = true;
    assert(app_switcher_command_for(repeat) == AppSwitcherCommand::NEXT);
    repeat.key_code = KEY_ENTER;
    assert(app_switcher_command_for(repeat) == AppSwitcherCommand::NONE);

    AppSwitcherKeyInput release = press(KEY_ENTER);
    release.pressed = false;
    assert(app_switcher_command_for(release) == AppSwitcherCommand::NONE);
}

void test_layout_from_home()
{
    const AppSwitcherLayout layout = app_switcher_layout({{1, 5}, {2, 9}, {3, 7}}, 0);
    assert((layout.ids == std::vector<uint64_t>{2, 3, 1}));
    assert(layout.selected == 0);
}

void test_layout_from_app()
{
    const AppSwitcherLayout layout = app_switcher_layout({{1, 5}, {2, 9}, {3, 7}}, 1);
    assert((layout.ids == std::vector<uint64_t>{1, 2, 3, 0}));
    assert(layout.selected == 1);

    const AppSwitcherLayout single = app_switcher_layout({{4, 1}}, 4);
    assert((single.ids == std::vector<uint64_t>{4, 0}));
    assert(single.selected == 1);
}

void test_step()
{
    assert(app_switcher_step(0, 1, 3) == 1);
    assert(app_switcher_step(2, 1, 3) == 0);
    assert(app_switcher_step(0, -1, 3) == 2);
    assert(app_switcher_step(0, 1, 0) == 0);
}

} // namespace

int main()
{
    test_trigger();
    test_commands();
    test_layout_from_home();
    test_layout_from_app();
    test_step();
    return 0;
}
