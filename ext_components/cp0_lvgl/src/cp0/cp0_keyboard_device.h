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

/* Polling period used while no keyboard device node exists yet. */
#define CP0_KEYBOARD_DEVICE_POLL_INTERVAL_MS 2000u

/* Default keyboard evdev candidates, in preference order. The platform ships
 * two keyboard wirings (an I2C TCA8418 keypad and a SPI-connected keypad);
 * a given board exposes only one of them. */
const char *const *cp0_keyboard_device_candidates(size_t *count);

/* Pure selection step: return the first candidate accepted by probe(), or the
 * first candidate when none is accepted (keeps the historical default so the
 * failure log still names a concrete path). probe == NULL probes the real
 * filesystem. Exposed so tests can inject a probe instead of depending on the
 * /dev contents of the build host. */
const char *cp0_keyboard_device_pick(const char *const *candidates, size_t count,
                                     int (*probe)(const char *path));

/* Pure resolution step: a non-empty environment override wins over hardware
 * probing. `app_override` is APPLAUNCH_LINUX_KEYBOARD_DEVICE and `lv_override`
 * is LV_LINUX_KEYBOARD_DEVICE; the first non-empty one is returned verbatim.
 * With neither set, the first existing candidate is returned (I2C preferred,
 * SPI fallback), or NULL when neither exists. Exposed so tests can inject
 * overrides and a probe instead of depending on the process environment or
 * /dev. */
const char *cp0_keyboard_device_resolve_from(const char *app_override,
                                             const char *lv_override,
                                             int (*probe)(const char *path));

/* Non-blocking resolution using the process environment and the real
 * filesystem: APPLAUNCH_LINUX_KEYBOARD_DEVICE, then LV_LINUX_KEYBOARD_DEVICE,
 * then the first existing I2C/SPI candidate. Empty values are treated as
 * unset; returns NULL when no override is set and neither node exists yet. */
const char *cp0_keyboard_device_resolve(void);

/* Like cp0_keyboard_device_resolve(), but returns the historical I2C candidate
 * when neither node exists so callers that must name a concrete path keep
 * their old error behavior. */
const char *cp0_keyboard_device_resolve_or_fallback(void);

/* Poll cp0_keyboard_device_resolve_from() every interval_ms until a path is
 * available or should_stop(ctx) returns non-zero. Sleeps in short slices so
 * teardown stays responsive. interval_ms == 0 selects
 * CP0_KEYBOARD_DEVICE_POLL_INTERVAL_MS. Returns NULL when stopped. Exposed so
 * tests can inject overrides, a probe and a stop predicate. */
const char *cp0_keyboard_device_wait_from(const char *app_override,
                                          const char *lv_override,
                                          int (*probe)(const char *path),
                                          unsigned interval_ms,
                                          int (*should_stop)(void *ctx),
                                          void *ctx);

/* Poll with the process environment and the real filesystem. */
const char *cp0_keyboard_device_wait(unsigned interval_ms,
                                     int (*should_stop)(void *ctx),
                                     void *ctx);

#ifdef __cplusplus
}
#endif
