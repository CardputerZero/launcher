/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "app_switcher_model.hpp"

#include "input_keys.h"

#include <algorithm>

bool app_switcher_is_trigger(const AppSwitcherKeyInput &input)
{
    return input.pressed && input.alt && input.key_code == KEY_TAB;
}

AppSwitcherCommand app_switcher_command_for(const AppSwitcherKeyInput &input)
{
    if (!input.pressed && !input.repeated)
        return AppSwitcherCommand::NONE;

    if (input.key_code == KEY_TAB)
        return input.shift ? AppSwitcherCommand::PREVIOUS : AppSwitcherCommand::NEXT;

    const uint32_t code = input.semantic_key ? input.semantic_key : input.key_code;
    switch (code) {
        case KEY_DOWN:
        case KEY_RIGHT:
            return AppSwitcherCommand::NEXT;
        case KEY_UP:
        case KEY_LEFT:
            return AppSwitcherCommand::PREVIOUS;
        default:
            break;
    }

    if (!input.pressed)
        return AppSwitcherCommand::NONE;

    switch (code) {
        case KEY_ENTER:
        case KEY_SPACE:
            return AppSwitcherCommand::ACTIVATE;
        case KEY_BACKSPACE:
        case KEY_DELETE:
            return AppSwitcherCommand::CLOSE;
        case KEY_ESC:
            return AppSwitcherCommand::DISMISS;
        default:
            return AppSwitcherCommand::NONE;
    }
}

AppSwitcherLayout app_switcher_layout(const std::vector<AppSwitcherCandidate> &running,
                                      uint64_t foreground_id)
{
    std::vector<AppSwitcherCandidate> ordered = running;
    std::stable_sort(ordered.begin(), ordered.end(),
                     [foreground_id](const AppSwitcherCandidate &a, const AppSwitcherCandidate &b) {
                         const bool a_front = a.id == foreground_id;
                         const bool b_front = b.id == foreground_id;
                         if (a_front != b_front) return a_front;
                         return a.last_used > b.last_used;
                     });

    AppSwitcherLayout layout;
    for (const AppSwitcherCandidate &candidate : ordered)
        layout.ids.push_back(candidate.id);

    const bool app_in_front = foreground_id != 0 &&
        std::any_of(running.begin(), running.end(),
                    [foreground_id](const AppSwitcherCandidate &c) { return c.id == foreground_id; });
    if (app_in_front) {
        layout.ids.push_back(0);
        layout.selected = layout.ids.size() > 1 ? 1 : 0;
    }
    return layout;
}

size_t app_switcher_step(size_t index, int delta, size_t count)
{
    if (count == 0) return 0;
    const long long size = static_cast<long long>(count);
    long long next = (static_cast<long long>(index) + delta) % size;
    if (next < 0) next += size;
    return static_cast<size_t>(next);
}
