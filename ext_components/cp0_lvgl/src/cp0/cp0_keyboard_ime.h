/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "keyboard_input.h"

#ifdef __cplusplus
extern "C" {
#endif

/* LVGL thread only. Returns 1 when the key was consumed: its replacement
 * (Backspace presses and text items) is then returned by cp0_ime_pop(). */
int cp0_ime_filter(const struct key_item *item);
struct key_item *cp0_ime_pop(void);     /* caller frees */
int cp0_ime_pending(void);
void cp0_ime_update_indicator(void);

#ifdef __cplusplus
}
#endif
