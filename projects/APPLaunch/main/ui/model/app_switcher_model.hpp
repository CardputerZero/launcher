/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

enum class AppSwitcherCommand {
    NONE,
    NEXT,
    PREVIOUS,
    ACTIVATE,
    CLOSE,
    DISMISS,
};

struct AppSwitcherKeyInput {
    uint32_t key_code = 0;  // raw evdev code
    uint32_t semantic_key = 0;  // context-normalized code (0 when none)
    bool pressed = false;
    bool repeated = false;
    bool alt = false;
    bool shift = false;
};

// Alt+Tab press opens the switcher from anywhere inside the launcher.
bool app_switcher_is_trigger(const AppSwitcherKeyInput &input);

// Key mapping while the switcher is open.
AppSwitcherCommand app_switcher_command_for(const AppSwitcherKeyInput &input);

struct AppSwitcherCandidate {
    uint64_t id = 0;
    uint64_t last_used = 0;
};

// id 0 in `ids` stands for the launcher home screen.
struct AppSwitcherLayout {
    std::vector<uint64_t> ids;
    size_t selected = 0;
};

// Orders entries most-recently-used first: the foreground app (if any), the
// other running apps, then Home when an app is in the foreground. The initial
// selection is the entry the user most likely wants: the previous app.
AppSwitcherLayout app_switcher_layout(const std::vector<AppSwitcherCandidate> &running,
                                      uint64_t foreground_id);

size_t app_switcher_step(size_t index, int delta, size_t count);
