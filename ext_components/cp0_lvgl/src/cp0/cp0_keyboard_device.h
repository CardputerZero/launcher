/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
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

/* Like cp0_keyboard_device_resolve_from(), but skips a candidate path that was
 * already found unusable so a late probe can try the remaining candidates. An
 * explicit environment override still wins over probing. */
const char *cp0_keyboard_device_resolve_from_excluding(const char *app_override,
                                                       const char *lv_override,
                                                       const char *excluded,
                                                       int (*probe)(const char *path));

/* Non-blocking resolution using the process environment and the real
 * filesystem: APPLAUNCH_LINUX_KEYBOARD_DEVICE, then LV_LINUX_KEYBOARD_DEVICE,
 * then the first existing I2C/SPI candidate. Empty values are treated as
 * unset; returns NULL when no override is set and neither node exists yet. */
const char *cp0_keyboard_device_resolve(void);

/* Like cp0_keyboard_device_resolve(), but uses an injected probe and the
 * process-wide rejected-candidate mask. Exposed so tests can exercise the
 * production candidate selection and rejection paths without /dev. */
const char *cp0_keyboard_device_resolve_with_probe(const char *app_override,
                                                   const char *lv_override,
                                                   int (*probe)(const char *path));

/* Like cp0_keyboard_device_resolve(), but when every existing candidate is
 * rejected, clears the rejected mask and resolves once more in the same call
 * so the retry interval stays bounded. */
const char *cp0_keyboard_device_resolve_retry(void);

/* Testable retry variant with an injected probe. */
const char *cp0_keyboard_device_resolve_retry_with_probe(const char *app_override,
                                                         const char *lv_override,
                                                         int (*probe)(const char *path));

/* Record a built-in candidate that libinput rejected so process-wide resolvers
 * skip it until cleared. Non-candidate paths are ignored; explicit environment
 * overrides are never filtered. Safe to call from any thread. */
void cp0_keyboard_device_reject_candidate(const char *path);

/* Clear candidates recorded by cp0_keyboard_device_reject_candidate(). */
void cp0_keyboard_device_clear_rejected_candidates(void);

/* Clear only the rejected candidate matching `path` directly or by resolving
 * candidate symlinks to the same device node. */
void cp0_keyboard_device_clear_rejected_for_path(const char *path);

/* Clear the rejected candidate whose path contains `hardware_marker`. */
void cp0_keyboard_device_clear_rejected_for_marker(const char *hardware_marker);

/* Whether `path` is one of the built-in candidates and currently rejected. */
bool cp0_keyboard_device_candidate_is_rejected(const char *path);

/* Like cp0_keyboard_device_resolve(), but returns a candidate name when no node
 * exists so callers that must name a concrete path keep their old error
 * behavior: the historical I2C candidate normally, or the first non-rejected
 * candidate when I2C was rejected, or the first candidate if all were rejected. */
const char *cp0_keyboard_device_resolve_or_fallback(void);

#ifdef __cplusplus
}
#endif
