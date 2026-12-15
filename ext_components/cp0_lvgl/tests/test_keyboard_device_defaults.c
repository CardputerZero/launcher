/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define _POSIX_C_SOURCE 200809L

#include "cp0_keyboard_device.h"

#include <assert.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define I2C_KEYBOARD_DEVICE "/dev/input/by-path/platform-3f804000.i2c-event"
#define SPI_KEYBOARD_DEVICE \
    "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event"
#define OVERRIDE_KEYBOARD_DEVICE "/dev/input/test-keyboard-override"

static const char *g_only_path;
static int g_wait_probe_calls;

static int probe_all(const char *path)
{
    (void)path;
    return 1;
}

static int probe_none(const char *path)
{
    (void)path;
    return 0;
}

static int probe_only(const char *path)
{
    return g_only_path != NULL && strcmp(path, g_only_path) == 0;
}

static int probe_wait_until_spi(const char *path)
{
    ++g_wait_probe_calls;
    if (g_wait_probe_calls <= 4) return 0;
    return strcmp(path, SPI_KEYBOARD_DEVICE) == 0;
}

static int probe_wait_never(const char *path)
{
    (void)path;
    ++g_wait_probe_calls;
    return 0;
}

static int stop_immediately(void *ctx)
{
    (void)ctx;
    return 1;
}

static int is_known_candidate(const char *const *candidates, size_t count, const char *path)
{
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(path, candidates[i]) == 0) return 1;
    }
    return 0;
}

int main(void)
{
    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    assert(candidates != NULL);
    assert(count >= 2);

    /* The existing I2C keypad keeps priority; the SPI keyboard is a fallback. */
    assert(strcmp(candidates[0], I2C_KEYBOARD_DEVICE) == 0);
    size_t spi_index = count;
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(candidates[i], SPI_KEYBOARD_DEVICE) == 0) {
            spi_index = i;
            break;
        }
    }
    assert(spi_index < count);
    assert(spi_index > 0);

    assert(cp0_keyboard_device_pick(candidates, count, probe_all) == candidates[0]);
    assert(cp0_keyboard_device_pick(candidates, count, probe_none) == candidates[0]);

    g_only_path = SPI_KEYBOARD_DEVICE;
    assert(cp0_keyboard_device_pick(candidates, count, probe_only) == candidates[spi_index]);

    /* Environment overrides win over probing; APPLAUNCH is checked before
     * LV_LINUX, and empty override strings count as unset. */
    assert(strcmp(cp0_keyboard_device_resolve_from(OVERRIDE_KEYBOARD_DEVICE, NULL, probe_none),
                  OVERRIDE_KEYBOARD_DEVICE) == 0);
    assert(strcmp(cp0_keyboard_device_resolve_from(NULL, OVERRIDE_KEYBOARD_DEVICE, probe_none),
                  OVERRIDE_KEYBOARD_DEVICE) == 0);
    assert(strcmp(cp0_keyboard_device_resolve_from(OVERRIDE_KEYBOARD_DEVICE, I2C_KEYBOARD_DEVICE,
                                                   probe_none),
                  OVERRIDE_KEYBOARD_DEVICE) == 0);
    assert(strcmp(cp0_keyboard_device_resolve_from("", I2C_KEYBOARD_DEVICE, probe_none),
                  I2C_KEYBOARD_DEVICE) == 0);
    assert(cp0_keyboard_device_resolve_from("", "", probe_all) == candidates[0]);
    assert(cp0_keyboard_device_resolve_from("", NULL, probe_all) == candidates[0]);
    assert(cp0_keyboard_device_resolve_from("", "", probe_none) == NULL);
    assert(cp0_keyboard_device_resolve_from(NULL, NULL, probe_none) == NULL);
    g_only_path = SPI_KEYBOARD_DEVICE;
    assert(cp0_keyboard_device_resolve_from(NULL, "", probe_only) == candidates[spi_index]);
    assert(cp0_keyboard_device_resolve_from("", NULL, probe_only) == candidates[spi_index]);

    /* Polling keeps probing I2C then SPI until a keyboard appears, and stops
     * when teardown requests it. */
    assert(CP0_KEYBOARD_DEVICE_POLL_INTERVAL_MS == 2000u);
    g_wait_probe_calls = 0;
    assert(cp0_keyboard_device_wait_from(NULL, NULL, probe_wait_until_spi, 1u, NULL, NULL) ==
           candidates[spi_index]);
    assert(g_wait_probe_calls == 6);

    g_wait_probe_calls = 0;
    assert(cp0_keyboard_device_wait_from(NULL, NULL, probe_wait_never, 1u, stop_immediately, NULL) ==
           NULL);
    assert(g_wait_probe_calls == 2);

    g_wait_probe_calls = 0;
    assert(strcmp(cp0_keyboard_device_wait_from(OVERRIDE_KEYBOARD_DEVICE, NULL, probe_wait_never,
                                                CP0_KEYBOARD_DEVICE_POLL_INTERVAL_MS,
                                                stop_immediately, NULL),
                  OVERRIDE_KEYBOARD_DEVICE) == 0);
    assert(g_wait_probe_calls == 0);

    /* The process-wide resolver reads the same environment variables. */
    assert(unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == 0);
    assert(unsetenv("LV_LINUX_KEYBOARD_DEVICE") == 0);

    const char *resolved = cp0_keyboard_device_resolve();
    if (resolved != NULL) assert(is_known_candidate(candidates, count, resolved));

    const char *fallback = cp0_keyboard_device_resolve_or_fallback();
    assert(fallback != NULL);
    assert(is_known_candidate(candidates, count, fallback));

    assert(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", OVERRIDE_KEYBOARD_DEVICE, 1) == 0);
    assert(strcmp(cp0_keyboard_device_resolve(), OVERRIDE_KEYBOARD_DEVICE) == 0);
    assert(strcmp(cp0_keyboard_device_resolve_or_fallback(), OVERRIDE_KEYBOARD_DEVICE) == 0);
    assert(strcmp(cp0_keyboard_device_wait(CP0_KEYBOARD_DEVICE_POLL_INTERVAL_MS,
                                           stop_immediately, NULL),
                  OVERRIDE_KEYBOARD_DEVICE) == 0);

    assert(setenv("LV_LINUX_KEYBOARD_DEVICE", I2C_KEYBOARD_DEVICE, 1) == 0);
    assert(strcmp(cp0_keyboard_device_resolve(), OVERRIDE_KEYBOARD_DEVICE) == 0);

    assert(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "", 1) == 0);
    assert(strcmp(cp0_keyboard_device_resolve(), I2C_KEYBOARD_DEVICE) == 0);

    assert(unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == 0);
    assert(unsetenv("LV_LINUX_KEYBOARD_DEVICE") == 0);
    return 0;
}
