/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define _POSIX_C_SOURCE 200809L

#include "cp0_keyboard_device.h"

#include <errno.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define CP0_KEYBOARD_DEVICE_POLL_SLICE_MS 100u

/* Order matters: the I2C keypad stays first so boards that already expose it
 * keep using the same device node. The SPI keyboard is selected only when the
 * I2C one is absent. */
static const char *const kDefaultKeyboardDevices[] = {
    "/dev/input/by-path/platform-3f804000.i2c-event",
    "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event",
};

static int device_exists_probe(const char *path)
{
    return path != NULL && access(path, F_OK) == 0;
}

static const char *first_present(const char *const *candidates, size_t count,
                                 int (*probe)(const char *path))
{
    if (candidates == NULL || count == 0) return NULL;
    if (probe == NULL) probe = device_exists_probe;
    for (size_t i = 0; i < count; ++i) {
        if (probe(candidates[i])) return candidates[i];
    }
    return NULL;
}

const char *const *cp0_keyboard_device_candidates(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(kDefaultKeyboardDevices) / sizeof(kDefaultKeyboardDevices[0]);
    }
    return kDefaultKeyboardDevices;
}

const char *cp0_keyboard_device_pick(const char *const *candidates, size_t count,
                                     int (*probe)(const char *path))
{
    if (candidates == NULL || count == 0) return NULL;
    const char *picked = first_present(candidates, count, probe);
    return picked != NULL ? picked : candidates[0];
}

static const char *non_empty(const char *value)
{
    return (value != NULL && value[0] != '\0') ? value : NULL;
}

const char *cp0_keyboard_device_resolve_from(const char *app_override,
                                             const char *lv_override,
                                             int (*probe)(const char *path))
{
    const char *configured = non_empty(app_override);
    if (configured == NULL) configured = non_empty(lv_override);
    if (configured != NULL) return configured;

    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    return first_present(candidates, count, probe);
}

const char *cp0_keyboard_device_resolve(void)
{
    return cp0_keyboard_device_resolve_from(
        getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE"),
        getenv("LV_LINUX_KEYBOARD_DEVICE"),
        NULL);
}

const char *cp0_keyboard_device_resolve_or_fallback(void)
{
    const char *path = cp0_keyboard_device_resolve();
    if (path != NULL) return path;

    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    return (candidates != NULL && count > 0) ? candidates[0] : "";
}

static void sleep_ms(unsigned ms)
{
    struct timespec remaining = {
        .tv_sec = (time_t)(ms / 1000u),
        .tv_nsec = (long)((ms % 1000u) * 1000000u),
    };
    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR) {
    }
}

const char *cp0_keyboard_device_wait_from(const char *app_override,
                                          const char *lv_override,
                                          int (*probe)(const char *path),
                                          unsigned interval_ms,
                                          int (*should_stop)(void *ctx),
                                          void *ctx)
{
    if (interval_ms == 0) interval_ms = CP0_KEYBOARD_DEVICE_POLL_INTERVAL_MS;

    for (;;) {
        const char *path = cp0_keyboard_device_resolve_from(app_override, lv_override, probe);
        if (path != NULL) return path;
        if (should_stop != NULL && should_stop(ctx)) return NULL;

        unsigned remaining = interval_ms;
        while (remaining > 0) {
            unsigned slice = remaining > CP0_KEYBOARD_DEVICE_POLL_SLICE_MS
                                 ? CP0_KEYBOARD_DEVICE_POLL_SLICE_MS
                                 : remaining;
            sleep_ms(slice);
            remaining -= slice;
            if (should_stop != NULL && should_stop(ctx)) return NULL;
        }
    }
}

const char *cp0_keyboard_device_wait(unsigned interval_ms,
                                     int (*should_stop)(void *ctx),
                                     void *ctx)
{
    return cp0_keyboard_device_wait_from(
        getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE"),
        getenv("LV_LINUX_KEYBOARD_DEVICE"),
        NULL, interval_ms, should_stop, ctx);
}
