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

    assert(cp0_keyboard_device_repeat_delay_ms(true, KEY_F, KBD_INPUT_CONTEXT_NAVIGATION) ==
           CP0_KEYBOARD_NAV_REPEAT_DELAY_MS);
    assert(cp0_keyboard_device_repeat_delay_ms(false, KEY_UP, KBD_INPUT_CONTEXT_NAVIGATION) ==
           CP0_KEYBOARD_TEXT_REPEAT_DELAY_MS);
    assert(cp0_keyboard_device_repeat_delay_ms(true, KEY_A, KBD_INPUT_CONTEXT_NAVIGATION) ==
           CP0_KEYBOARD_TEXT_REPEAT_DELAY_MS);

    assert(cp0_keyboard_device_fn_active(true, true, KEY_H, 1));
    assert(cp0_keyboard_device_fn_active(true, false, KEY_FN, 1));
    assert(!cp0_keyboard_device_fn_active(false, true, KEY_H, 1));
    assert(!cp0_keyboard_device_fn_active(false, false, KEY_FN, 1));
    assert(!cp0_keyboard_device_fn_active(true, false, KEY_H, 1));

    assert(cp0_keyboard_device_keymap_lookup(true, KEY_LEFTBRACE) != NULL);
    assert(cp0_keyboard_device_keymap_lookup(false, KEY_LEFTBRACE) == NULL);
    return 0;
}
