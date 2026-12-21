/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

/* Standalone builds need the X/Open declarations (realpath, strdup, ...).
 * Test translation units include this file after defining _GNU_SOURCE and
 * pulling in libc headers; newer glibc already defines _XOPEN_SOURCE (800)
 * there, so only request 700 when neither macro is present. */
#if !defined(_XOPEN_SOURCE) && !defined(_GNU_SOURCE)
#define _XOPEN_SOURCE 700
#endif

#include "cp0_keyboard_device.h"
#include "../cp0_cpos_config.h"

#include <errno.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Compiled fallback candidates, used when the cpos.conf board configuration
 * layer provides no candidate list (for example in standalone unit tests).
 * Order matters: the I2C keypad stays first so boards that already expose it
 * keep using the same device node. The SPI keyboard is selected only when the
 * I2C one is absent. The production candidate list comes from
 * cp0_cpos_keyboard_device_candidate_*(): cpos.conf input.keyboard_device
 * (comma candidates) or the CP0_CPOS_DEFAULT_KEYBOARD_DEVICES defaults, which
 * match this fallback list. */
static const char *const kDefaultKeyboardDevices[] = {
    "/dev/input/by-path/platform-3f804000.i2c-event",
    "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event",
};

#define CP0_KEYBOARD_MAX_CANDIDATES 16u

static atomic_int candidates_ready = 0;
static const char *candidate_storage[CP0_KEYBOARD_MAX_CANDIDATES];
static size_t candidate_count = 0;

static void ensure_candidates(void)
{
    if (atomic_load_explicit(&candidates_ready, memory_order_acquire)) return;
    size_t count = cp0_cpos_keyboard_device_candidate_count();
    if (count > CP0_KEYBOARD_MAX_CANDIDATES) count = CP0_KEYBOARD_MAX_CANDIDATES;
    for (size_t i = 0; i < count; ++i) {
        const char *path = cp0_cpos_keyboard_device_candidate_at(i);
        candidate_storage[i] = (path != NULL && path[0] != '\0') ? path : NULL;
    }
    if (count == 0) {
        count = sizeof(kDefaultKeyboardDevices) / sizeof(kDefaultKeyboardDevices[0]);
        for (size_t i = 0; i < count; ++i) candidate_storage[i] = kDefaultKeyboardDevices[i];
    } else {
        /* Compact out empty entries so probes never match "". */
        size_t write = 0;
        for (size_t i = 0; i < count; ++i) {
            if (candidate_storage[i] != NULL) candidate_storage[write++] = candidate_storage[i];
        }
        if (write == 0) {
            count = sizeof(kDefaultKeyboardDevices) / sizeof(kDefaultKeyboardDevices[0]);
            for (size_t i = 0; i < count; ++i) candidate_storage[i] = kDefaultKeyboardDevices[i];
        } else {
            count = write;
        }
    }
    candidate_count = count;
    atomic_store_explicit(&candidates_ready, 1, memory_order_release);
}

static int device_exists_probe(const char *path)
{
    return path != NULL && access(path, F_OK) == 0;
}

static const char *non_empty(const char *value)
{
    return (value != NULL && value[0] != '\0') ? value : NULL;
}

const char *const *cp0_keyboard_device_candidates(size_t *count)
{
    ensure_candidates();
    if (count != NULL) *count = candidate_count;
    return candidate_storage;
}

static atomic_uint rejected_candidate_mask = 0;

static int candidate_index(const char *path)
{
    if (path == NULL) return -1;
    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(candidates[i], path) == 0) return (int)i;
    }
    return -1;
}

static bool candidate_is_rejected(size_t index)
{
    if (index >= 32u) return false;
    return (atomic_load_explicit(&rejected_candidate_mask, memory_order_acquire) &
            (1u << index)) != 0u;
}

void cp0_keyboard_device_reject_candidate(const char *path)
{
    const int index = candidate_index(path);
    if (index < 0 || index >= 32) return;
    atomic_fetch_or_explicit(&rejected_candidate_mask, 1u << (unsigned)index,
                             memory_order_release);
}

void cp0_keyboard_device_clear_rejected_candidates(void)
{
    atomic_store_explicit(&rejected_candidate_mask, 0u, memory_order_release);
}

static void clear_candidate_index(int index)
{
    if (index < 0 || index >= 32) return;
    atomic_fetch_and_explicit(&rejected_candidate_mask, ~(1u << (unsigned)index),
                              memory_order_release);
}

bool cp0_keyboard_device_candidate_is_rejected(const char *path)
{
    const int index = candidate_index(path);
    return index >= 0 && candidate_is_rejected((size_t)index);
}

void cp0_keyboard_device_clear_rejected_for_path(const char *path)
{
    if (path == NULL || path[0] == '\0') return;
    clear_candidate_index(candidate_index(path));
    char resolved[PATH_MAX];
    if (realpath(path, resolved) == NULL) return;
    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    if (candidates == NULL) return;
    for (size_t i = 0; i < count; ++i) {
        char target[PATH_MAX];
        if (realpath(candidates[i], target) != NULL && strcmp(target, resolved) == 0)
            clear_candidate_index((int)i);
    }
}

void cp0_keyboard_device_clear_rejected_for_marker(const char *hardware_marker)
{
    if (hardware_marker == NULL || hardware_marker[0] == '\0') return;
    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    if (candidates == NULL) return;
    for (size_t i = 0; i < count; ++i) {
        if (strstr(candidates[i], hardware_marker) != NULL) clear_candidate_index((int)i);
    }
}

static const char *resolve_candidates(const char *app_override,
                                      const char *lv_override,
                                      const char *excluded,
                                      int (*probe)(const char *path),
                                      bool honor_rejected)
{
    const char *configured = non_empty(app_override);
    if (configured == NULL) configured = non_empty(lv_override);
    if (configured != NULL) return configured;

    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    if (candidates == NULL || count == 0) return NULL;
    if (probe == NULL) probe = device_exists_probe;
    for (size_t i = 0; i < count; ++i) {
        if (excluded != NULL && strcmp(candidates[i], excluded) == 0) continue;
        if (honor_rejected && candidate_is_rejected(i)) continue;
        if (probe(candidates[i])) return candidates[i];
    }
    return NULL;
}

const char *cp0_keyboard_device_resolve_from_excluding(const char *app_override,
                                                       const char *lv_override,
                                                       const char *excluded,
                                                       int (*probe)(const char *path))
{
    return resolve_candidates(app_override, lv_override, excluded, probe, false);
}

const char *cp0_keyboard_device_resolve_from(const char *app_override,
                                             const char *lv_override,
                                             int (*probe)(const char *path))
{
    return cp0_keyboard_device_resolve_from_excluding(app_override, lv_override, NULL, probe);
}

const char *cp0_keyboard_device_resolve_with_probe(const char *app_override,
                                                   const char *lv_override,
                                                   int (*probe)(const char *path))
{
    return resolve_candidates(app_override, lv_override, NULL, probe, true);
}

const char *cp0_keyboard_device_resolve_retry_with_probe(const char *app_override,
                                                         const char *lv_override,
                                                         int (*probe)(const char *path))
{
    const char *found = cp0_keyboard_device_resolve_with_probe(app_override, lv_override, probe);
    if (found == NULL) {
        cp0_keyboard_device_clear_rejected_candidates();
        found = cp0_keyboard_device_resolve_with_probe(app_override, lv_override, probe);
    }
    return found;
}

const char *cp0_keyboard_device_resolve(void)
{
    return cp0_keyboard_device_resolve_with_probe(
        getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE"),
        getenv("LV_LINUX_KEYBOARD_DEVICE"),
        device_exists_probe);
}

const char *cp0_keyboard_device_resolve_retry(void)
{
    return cp0_keyboard_device_resolve_retry_with_probe(
        getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE"),
        getenv("LV_LINUX_KEYBOARD_DEVICE"),
        device_exists_probe);
}

const char *cp0_keyboard_device_resolve_or_fallback(void)
{
    const char *path = cp0_keyboard_device_resolve();
    if (path != NULL) return path;

    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    if (candidates == NULL || count == 0) return "";
    for (size_t i = 0; i < count; ++i) {
        if (!candidate_is_rejected(i)) return candidates[i];
    }
    return candidates[0];
}
