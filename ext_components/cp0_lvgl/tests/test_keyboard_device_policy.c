/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_keyboard_device_policy.h"

#include <assert.h>

int main(void)
{
    assert(cp0_keyboard_device_semantic_key(true, KEY_F, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_UP);
    assert(cp0_keyboard_device_semantic_key(false, KEY_F, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_F);
    assert(cp0_keyboard_device_semantic_key(true, KEY_F, KBD_INPUT_CONTEXT_TEXT) == KEY_F);
    assert(cp0_keyboard_device_semantic_key(false, KEY_F, KBD_INPUT_CONTEXT_TEXT) == KEY_F);
    assert(cp0_keyboard_device_semantic_key(false, KEY_UP, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_UP);

    assert(cp0_keyboard_device_fn_active(true, true, KEY_H, 1));
    assert(cp0_keyboard_device_fn_active(true, false, KEY_FN, 1));
    assert(!cp0_keyboard_device_fn_active(false, true, KEY_H, 1));
    assert(!cp0_keyboard_device_fn_active(false, false, KEY_FN, 1));
    assert(!cp0_keyboard_device_fn_active(true, false, KEY_H, 1));

    assert(cp0_keyboard_device_keymap_lookup(true, KEY_LEFTBRACE) != NULL);
    assert(cp0_keyboard_device_keymap_lookup(false, KEY_LEFTBRACE) == NULL);

    assert(!cp0_keyboard_pause_event_stale(100u, 0u));
    assert(cp0_keyboard_pause_event_stale(100u, 100u));
    assert(cp0_keyboard_pause_event_stale(99u, 100u));
    assert(!cp0_keyboard_pause_event_stale(101u, 100u));
    assert(!cp0_keyboard_pause_event_stale(
        100ULL + 30ULL * 24ULL * 3600ULL * 1000000ULL, 100ULL));
    assert(!cp0_keyboard_pause_event_stale(
        0x100000001ULL, 0x100000000ULL));
    assert(!cp0_keyboard_pause_event_stale(
        0x180000065ULL, 0x100000064ULL));
    return 0;
}
