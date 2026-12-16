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
    uint64_t event_time_us, uint64_t discard_before_us)
{
    return discard_before_us != 0u && event_time_us <= discard_before_us;
}

typedef enum {
    CP0_KEYBOARD_PAUSE_EVENT_DROP = 0,
    CP0_KEYBOARD_PAUSE_EVENT_FORWARD_ESC,
    CP0_KEYBOARD_PAUSE_EVENT_PROCESS,
} cp0_keyboard_pause_event_action_t;

static inline cp0_keyboard_pause_event_action_t cp0_keyboard_pause_event_action(
    bool stale, bool paused_now, bool process_keys, bool is_esc)
{
    if (stale) return CP0_KEYBOARD_PAUSE_EVENT_DROP;
    if (!process_keys || paused_now)
        return is_esc ? CP0_KEYBOARD_PAUSE_EVENT_FORWARD_ESC
                      : CP0_KEYBOARD_PAUSE_EVENT_DROP;
    return CP0_KEYBOARD_PAUSE_EVENT_PROCESS;
}

static inline void cp0_keyboard_pause_track_discarded_press(
    unsigned char *discarded, size_t count, uint32_t code, bool pressed)
{
    if (!discarded || code >= count) return;
    discarded[code] = pressed ? 1u : 0u;
}

static inline bool cp0_keyboard_pause_consume_release(
    unsigned char *discarded, size_t count, uint32_t code, bool pressed)
{
    if (!discarded || code >= count) return false;
    if (pressed) {
        discarded[code] = 0;
        return false;
    }
    if (!discarded[code]) return false;
    discarded[code] = 0;
    return true;
}
