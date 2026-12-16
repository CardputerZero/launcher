/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "input_keys.h"

#include <stdbool.h>
#include <stdint.h>

#define CP0_KEYBOARD_LVGL_KEY_NONE 0u
#define CP0_KEYBOARD_LVGL_KEY_HOME 2u
#define CP0_KEYBOARD_LVGL_KEY_END 3u
#define CP0_KEYBOARD_LVGL_KEY_BACKSPACE 8u
#define CP0_KEYBOARD_LVGL_KEY_NEXT 9u
#define CP0_KEYBOARD_LVGL_KEY_ENTER 10u
#define CP0_KEYBOARD_LVGL_KEY_PREV 11u
#define CP0_KEYBOARD_LVGL_KEY_UP 17u
#define CP0_KEYBOARD_LVGL_KEY_DOWN 18u
#define CP0_KEYBOARD_LVGL_KEY_RIGHT 19u
#define CP0_KEYBOARD_LVGL_KEY_LEFT 20u
#define CP0_KEYBOARD_LVGL_KEY_ESC 27u
#define CP0_KEYBOARD_LVGL_KEY_DEL 127u

static inline uint32_t cp0_keyboard_lvgl_key_from_evdev(uint16_t code, bool builtin)
{
    switch (code) {
    case KEY_UP: return CP0_KEYBOARD_LVGL_KEY_UP;
    case KEY_DOWN: return CP0_KEYBOARD_LVGL_KEY_DOWN;
    case KEY_RIGHT: return CP0_KEYBOARD_LVGL_KEY_RIGHT;
    case KEY_LEFT: return CP0_KEYBOARD_LVGL_KEY_LEFT;
    case KEY_ESC: return CP0_KEYBOARD_LVGL_KEY_ESC;
    case KEY_DELETE: return CP0_KEYBOARD_LVGL_KEY_DEL;
    case KEY_BACKSPACE: return CP0_KEYBOARD_LVGL_KEY_BACKSPACE;
    case KEY_ENTER:
    case KEY_KPENTER: return CP0_KEYBOARD_LVGL_KEY_ENTER;
    case KEY_NEXT: return CP0_KEYBOARD_LVGL_KEY_NEXT;
    case KEY_PAGEUP:
    case KEY_PAGEDOWN: return code;
    case KEY_TAB: return KEY_TAB;
    case KEY_PREVIOUS: return CP0_KEYBOARD_LVGL_KEY_PREV;
    case KEY_HOME: return CP0_KEYBOARD_LVGL_KEY_HOME;
    case KEY_END: return CP0_KEYBOARD_LVGL_KEY_END;
    default: return builtin ? code : CP0_KEYBOARD_LVGL_KEY_NONE;
    }
}
