/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "keyboard_input.h"

namespace launcher_ui::keyboard_shortcut {

inline bool builtin_matches(const key_item &item, uint32_t key)
{
    return item.builtin && (item.key_code == key || item.semantic_key == key);
}

} // namespace launcher_ui::keyboard_shortcut
