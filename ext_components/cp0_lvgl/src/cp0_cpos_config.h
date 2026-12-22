/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Board configuration loaded from /usr/share/APPLaunch/etc/cpos.conf.
 *
 * Every getter below lazily loads cpos.conf on its first call (once per
 * process), merging the key-value file with environment overrides and the
 * compiled-in defaults from cp0_cpos_defaults.h.  For keys that have an
 * environment override (input.*, framebuffer.device) the order is always:
 * environment variable > explicit cpos.conf key > compiled default; other
 * keys use cpos.conf > compiled default.  The returned pointers stay valid for
 * the lifetime of the process.
 */

typedef struct cp0_cpos_power_gpio {
    /* /dev/gpiochipN, gpiochipN, or a GPIO chip name/label ("m5io-hub-gpio"). */
    const char *chip;
    /* Numeric line offset or GPIO line name ("HAT_EN"). */
    const char *line;
    int active_low;
    /* LED brightness sysfs path; an empty string disables the LED route. */
    const char *led;
} cp0_cpos_power_gpio_t;

const char *cp0_cpos_keyboard_device(void);
const char *cp0_cpos_keyboard_map(void);

/* Ordered keyboard evdev candidates from cpos.conf input.keyboard_device
 * (comma separated) or the compiled default candidates when the key is unset.
 * Environment overrides are NOT folded in here: the runtime keyboard resolver
 * (cp0_keyboard_device) applies APPLAUNCH_LINUX_KEYBOARD_DEVICE >
 * LV_LINUX_KEYBOARD_DEVICE precedence plus late-probe retry and
 * rejected-candidate fallback. index out of range returns "". */
size_t cp0_cpos_keyboard_device_candidate_count(void);
const char *cp0_cpos_keyboard_device_candidate_at(size_t index);

/* Resolved framebuffer device: environment override (verbatim), explicit
 * cpos.conf key, or the default auto-detection order: first candidate
 * (/dev/fb_lcd), then a /proc/fb entry carrying the panel token (/dev/fb<N>),
 * then the remaining candidates (/dev/fb0); the first candidate is kept when
 * none exists. */
const char *cp0_cpos_framebuffer_device(void);

size_t cp0_cpos_backlight_device_count(void);
const char *cp0_cpos_backlight_device_at(size_t index);

/* "EXT5V"/"GROVE5V"/"GROVE5V_IIC"/"QWIIC_OUT" (case-insensitive; legacy
 * extport_* and devicetree label aliases accepted).  Returns 1 and fills *out
 * when the port is known, 0 otherwise. */
int cp0_cpos_extport_gpio(const char *name, cp0_cpos_power_gpio_t *out);

#ifdef __cplusplus
}
#endif
