/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "cp0_keyboard_keymap.h"
#include "cp0_keyboard_navigation_contract.h"
#include "input_keys.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static inline bool cp0_keyboard_device_fn_active(
    bool builtin, bool fn_pressed, uint32_t code, bool pressed)
{
    return builtin && (fn_pressed || (code == KEY_FN && pressed));
}

static inline uint32_t cp0_keyboard_device_semantic_key(
    bool builtin, uint32_t physical_key, cp0_keyboard_input_context_t context)
{
    return builtin ? cp0_keyboard_semantic_key(physical_key, context)
                   : physical_key;
}

static inline uint32_t cp0_keyboard_device_repeat_delay_ms(
    bool builtin, uint32_t physical_key, cp0_keyboard_input_context_t context)
{
    return builtin ? cp0_keyboard_repeat_delay_ms(physical_key, context)
                   : CP0_KEYBOARD_TEXT_REPEAT_DELAY_MS;
}

static inline const struct cp0_keyboard_keymap_entry *
cp0_keyboard_device_keymap_lookup(bool builtin, uint32_t code)
{
    return builtin ? cp0_keyboard_keymap_lookup(code) : NULL;
}

static inline bool cp0_keyboard_pause_event_stale(
    uint32_t event_time_ms, uint32_t discard_before_ms)
{
    return discard_before_ms != 0u &&
           (int32_t)(event_time_ms - discard_before_ms) <= 0;
}
