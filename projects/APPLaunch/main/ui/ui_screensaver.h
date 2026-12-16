/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct key_item;

/* Legacy API names retained for keyboard backends; this module only handles
 * the lock screen, not the removed bouncing-image screensaver. */
void ui_screensaver_init(void);
void ui_screensaver_deinit(void);
int ui_screensaver_filter_key(const struct key_item *item);
/* Includes the exit animation, until the working screen is fully visible. */
int ui_screensaver_is_active(void);
void ui_screensaver_set_foreground(int foreground);
/* Page UI lock hand-over (C3): another program owns the framebuffer through
 * the page UI lock.  Unlike ui_screensaver_set_foreground(), these calls keep
 * the launcher's lock-screen, deep-sleep and backlight state: begin snapshots
 * and freezes it, end restores it.  Duplicate begin/end calls are harmless. */
void ui_screensaver_external_handover_begin(void);
void ui_screensaver_external_handover_end(void);

#ifdef __cplusplus
}
#endif
