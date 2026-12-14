/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_keyboard_lvgl_key_policy.h"

#include <assert.h>

int main(void)
{
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_UP, true) == CP0_KEYBOARD_LVGL_KEY_UP);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_DOWN, false) == CP0_KEYBOARD_LVGL_KEY_DOWN);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_LEFT, false) == CP0_KEYBOARD_LVGL_KEY_LEFT);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_RIGHT, false) == CP0_KEYBOARD_LVGL_KEY_RIGHT);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_ESC, false) == CP0_KEYBOARD_LVGL_KEY_ESC);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_DELETE, false) == CP0_KEYBOARD_LVGL_KEY_DEL);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_BACKSPACE, false) ==
           CP0_KEYBOARD_LVGL_KEY_BACKSPACE);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_ENTER, false) == CP0_KEYBOARD_LVGL_KEY_ENTER);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_KPENTER, false) == CP0_KEYBOARD_LVGL_KEY_ENTER);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_KPENTER, true) == CP0_KEYBOARD_LVGL_KEY_ENTER);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_NEXT, false) == CP0_KEYBOARD_LVGL_KEY_NEXT);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_PREVIOUS, false) == CP0_KEYBOARD_LVGL_KEY_PREV);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_HOME, false) == CP0_KEYBOARD_LVGL_KEY_HOME);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_END, false) == CP0_KEYBOARD_LVGL_KEY_END);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_PAGEUP, false) == KEY_PAGEUP);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_PAGEDOWN, true) == KEY_PAGEDOWN);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_TAB, false) == KEY_TAB);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_TAB, true) == KEY_TAB);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_F, false) == CP0_KEYBOARD_LVGL_KEY_NONE);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_A, false) == CP0_KEYBOARD_LVGL_KEY_NONE);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_F, true) == KEY_F);
    assert(cp0_keyboard_lvgl_key_from_evdev(KEY_A, true) == KEY_A);
    return 0;
}
