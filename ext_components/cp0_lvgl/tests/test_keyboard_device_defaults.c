/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define _POSIX_C_SOURCE 200809L

#include "cp0_keyboard_device.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define I2C_KEYBOARD_DEVICE "/dev/input/by-path/platform-3f804000.i2c-event"
#define SPI_KEYBOARD_DEVICE \
    "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event"
#define OVERRIDE_KEYBOARD_DEVICE "/dev/input/test-keyboard-override"

/* Board-configuration layer stub: this standalone test exercises the compiled
 * default candidates (cpos.conf layer reports no configured candidate list). */
size_t cp0_cpos_keyboard_device_candidate_count(void)
{
    return 0;
}

const char *cp0_cpos_keyboard_device_candidate_at(size_t index)
{
    (void)index;
    return "";
}

static const char *g_only_path;

#if defined(__linux__)
static bool g_fake_i2c_exists;
static bool g_fake_spi_exists;

extern int __real_access(const char *path, int mode);
int __wrap_access(const char *path, int mode)
{
    if (strcmp(path, I2C_KEYBOARD_DEVICE) == 0) return g_fake_i2c_exists ? 0 : -1;
    if (strcmp(path, SPI_KEYBOARD_DEVICE) == 0) return g_fake_spi_exists ? 0 : -1;
    return __real_access(path, mode);
}
#endif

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

    /* No override: first existing candidate wins, or NULL when none exists so
     * the keyboard thread can keep external hotplug running and retry later. */
    assert(strcmp(cp0_keyboard_device_resolve_from(NULL, NULL, probe_all),
                  I2C_KEYBOARD_DEVICE) == 0);
    assert(cp0_keyboard_device_resolve_from(NULL, NULL, probe_none) == NULL);

    g_only_path = SPI_KEYBOARD_DEVICE;
    assert(strcmp(cp0_keyboard_device_resolve_from(NULL, NULL, probe_only),
                  SPI_KEYBOARD_DEVICE) == 0);

    /* Late-probed node: the same resolver picks it up once the probe turns
     * positive, without latching the earlier miss as an override. */
    g_only_path = I2C_KEYBOARD_DEVICE;
    assert(cp0_keyboard_device_resolve_from(NULL, NULL, probe_only) != NULL);
    g_only_path = SPI_KEYBOARD_DEVICE;
    assert(strcmp(cp0_keyboard_device_resolve_from(NULL, NULL, probe_only),
                  candidates[spi_index]) == 0);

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
    assert(strcmp(cp0_keyboard_device_resolve_from("", "", probe_all), I2C_KEYBOARD_DEVICE) == 0);
    assert(strcmp(cp0_keyboard_device_resolve_from("", NULL, probe_all), I2C_KEYBOARD_DEVICE) == 0);
    assert(cp0_keyboard_device_resolve_from("", "", probe_none) == NULL);
    assert(cp0_keyboard_device_resolve_from(NULL, NULL, probe_none) == NULL);
    g_only_path = SPI_KEYBOARD_DEVICE;
    assert(strcmp(cp0_keyboard_device_resolve_from(NULL, "", probe_only),
                  candidates[spi_index]) == 0);
    assert(strcmp(cp0_keyboard_device_resolve_from("", NULL, probe_only),
                  candidates[spi_index]) == 0);

    /* A rejected candidate is skipped so a late probe can try the next one;
     * an explicit override still wins over candidate probing. */
    assert(cp0_keyboard_device_resolve_from_excluding(NULL, NULL, I2C_KEYBOARD_DEVICE, probe_all) ==
           candidates[spi_index]);
    assert(cp0_keyboard_device_resolve_from_excluding(NULL, NULL, SPI_KEYBOARD_DEVICE, probe_all) ==
           candidates[0]);
    g_only_path = I2C_KEYBOARD_DEVICE;
    assert(cp0_keyboard_device_resolve_from_excluding(NULL, NULL, I2C_KEYBOARD_DEVICE, probe_only) ==
           NULL);
    assert(strcmp(cp0_keyboard_device_resolve_from_excluding(OVERRIDE_KEYBOARD_DEVICE, NULL,
                                                              OVERRIDE_KEYBOARD_DEVICE, probe_none),
                  OVERRIDE_KEYBOARD_DEVICE) == 0);

    /* The process-wide resolver path shares candidate selection with the
     * injected probe, including SPI fallback and rejected-candidate retry. */
    assert(unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == 0);
    assert(unsetenv("LV_LINUX_KEYBOARD_DEVICE") == 0);
    cp0_keyboard_device_clear_rejected_candidates();
    g_only_path = SPI_KEYBOARD_DEVICE;
    assert(strcmp(cp0_keyboard_device_resolve_with_probe(NULL, NULL, probe_only),
                  SPI_KEYBOARD_DEVICE) == 0);
    cp0_keyboard_device_reject_candidate(SPI_KEYBOARD_DEVICE);
    assert(cp0_keyboard_device_resolve_with_probe(NULL, NULL, probe_only) == NULL);
    assert(strcmp(cp0_keyboard_device_resolve_retry_with_probe(NULL, NULL, probe_only),
                  SPI_KEYBOARD_DEVICE) == 0);
    assert(strcmp(cp0_keyboard_device_resolve_with_probe(NULL, NULL, probe_only),
                  SPI_KEYBOARD_DEVICE) == 0);
    cp0_keyboard_device_reject_candidate(SPI_KEYBOARD_DEVICE);
    cp0_keyboard_device_clear_rejected_candidates();
    assert(strcmp(cp0_keyboard_device_resolve_with_probe(NULL, NULL, probe_only),
                  SPI_KEYBOARD_DEVICE) == 0);
    assert(CP0_KEYBOARD_DEVICE_POLL_INTERVAL_MS == 2000u);

#if defined(__linux__)
    assert(unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == 0);
    assert(unsetenv("LV_LINUX_KEYBOARD_DEVICE") == 0);
    cp0_keyboard_device_clear_rejected_candidates();
    g_fake_i2c_exists = true;
    g_fake_spi_exists = false;
    cp0_keyboard_device_reject_candidate(I2C_KEYBOARD_DEVICE);
    assert(cp0_keyboard_device_resolve() == NULL);
    assert(strcmp(cp0_keyboard_device_resolve_retry(), I2C_KEYBOARD_DEVICE) == 0);
    g_fake_i2c_exists = false;
    g_fake_spi_exists = true;
    assert(strcmp(cp0_keyboard_device_resolve(), SPI_KEYBOARD_DEVICE) == 0);

    g_fake_i2c_exists = true;
    g_fake_spi_exists = true;
    cp0_keyboard_device_clear_rejected_candidates();
    cp0_keyboard_device_reject_candidate(I2C_KEYBOARD_DEVICE);
    assert(strcmp(cp0_keyboard_device_resolve(), SPI_KEYBOARD_DEVICE) == 0);
    cp0_keyboard_device_clear_rejected_for_path(SPI_KEYBOARD_DEVICE);
    assert(strcmp(cp0_keyboard_device_resolve(), SPI_KEYBOARD_DEVICE) == 0);
    cp0_keyboard_device_clear_rejected_for_path(I2C_KEYBOARD_DEVICE);
    assert(strcmp(cp0_keyboard_device_resolve(), I2C_KEYBOARD_DEVICE) == 0);

    cp0_keyboard_device_reject_candidate(I2C_KEYBOARD_DEVICE);
    cp0_keyboard_device_clear_rejected_for_marker("4a80000.spi");
    assert(strcmp(cp0_keyboard_device_resolve(), SPI_KEYBOARD_DEVICE) == 0);
    cp0_keyboard_device_clear_rejected_for_marker("3f804000.i2c");
    assert(strcmp(cp0_keyboard_device_resolve(), I2C_KEYBOARD_DEVICE) == 0);

    g_fake_i2c_exists = false;
    g_fake_spi_exists = false;
    cp0_keyboard_device_clear_rejected_candidates();
#endif

    /* The process-wide resolver reads the same environment variables. */
    const char *resolved = cp0_keyboard_device_resolve();
    if (resolved != NULL) assert(is_known_candidate(candidates, count, resolved));

    const char *fallback = cp0_keyboard_device_resolve_or_fallback();
    assert(fallback != NULL);
    assert(is_known_candidate(candidates, count, fallback));

    assert(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", OVERRIDE_KEYBOARD_DEVICE, 1) == 0);
    assert(strcmp(cp0_keyboard_device_resolve(), OVERRIDE_KEYBOARD_DEVICE) == 0);
    assert(strcmp(cp0_keyboard_device_resolve_or_fallback(), OVERRIDE_KEYBOARD_DEVICE) == 0);

    assert(setenv("LV_LINUX_KEYBOARD_DEVICE", I2C_KEYBOARD_DEVICE, 1) == 0);
    assert(strcmp(cp0_keyboard_device_resolve(), OVERRIDE_KEYBOARD_DEVICE) == 0);

    assert(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "", 1) == 0);
    assert(strcmp(cp0_keyboard_device_resolve(), I2C_KEYBOARD_DEVICE) == 0);

    assert(unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == 0);
    assert(unsetenv("LV_LINUX_KEYBOARD_DEVICE") == 0);

    cp0_keyboard_device_clear_rejected_candidates();
    cp0_keyboard_device_reject_candidate(I2C_KEYBOARD_DEVICE);
    assert(strcmp(cp0_keyboard_device_resolve_or_fallback(), SPI_KEYBOARD_DEVICE) == 0);
    cp0_keyboard_device_reject_candidate(SPI_KEYBOARD_DEVICE);
    const char *all_rejected = cp0_keyboard_device_resolve_or_fallback();
    assert(all_rejected != NULL && strcmp(all_rejected, I2C_KEYBOARD_DEVICE) == 0);
    cp0_keyboard_device_clear_rejected_candidates();
    cp0_keyboard_device_reject_candidate(I2C_KEYBOARD_DEVICE);
    cp0_keyboard_device_reject_candidate(OVERRIDE_KEYBOARD_DEVICE);
    assert(strcmp(cp0_keyboard_device_resolve_with_probe(NULL, NULL, probe_all),
                  SPI_KEYBOARD_DEVICE) == 0);
    cp0_keyboard_device_clear_rejected_candidates();
    return 0;
}
