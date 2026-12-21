/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "hal_lvgl_bsp.h"
#include "commount.h"
#include "cp0_lvgl_app.h"
#include "lvgl/lvgl.h"
#include <stdlib.h>

uint32_t lv_c_event[(2*CP0_C_EVENT_END)] = {0};

static const char *getenv_default(const char *name, const char *dflt)
{
    const char *value = getenv(name);
    return (value && value[0] != '\0') ? value : dflt;
}

void init_lvgl_env()
{
    setenv("XDG_RUNTIME_DIR", "/run/user/1000", 1);
    setenv("PIPEWIRE_RUNTIME_DIR", "/run/user/1000", 1);
    setenv("PULSE_SERVER", "unix:/run/user/1000/pulse/native", 1);

#if LV_USE_EVDEV
    /* Only explicit overrides are exported to child process environments.
     * Auto-detected I2C/SPI paths (including nodes found later) are resolved
     * live by cp0_keyboard_device_resolve()/cp0_file_path("keyboard_device");
     * the keyboard worker never changes the process environment. */
    const char *keyboard_device = getenv_default(
        "APPLAUNCH_LINUX_KEYBOARD_DEVICE",
        getenv_default("LV_LINUX_KEYBOARD_DEVICE", NULL));
    if (keyboard_device != NULL) {
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", keyboard_device, 1);
        setenv("LV_LINUX_KEYBOARD_DEVICE", keyboard_device, 1);
    } else {
        unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
        unsetenv("LV_LINUX_KEYBOARD_DEVICE");
    }

    const char *default_keyboard_map = cp0_file_path("keyboard_map");
    const char *keyboard_map = getenv("LV_LINUX_KEYBOARD_MAP");
    if (keyboard_map == NULL) keyboard_map = default_keyboard_map;
    setenv("APPLAUNCH_LINUX_KEYBOARD_MAP", keyboard_map, 1);
#endif
}

void init_lvgl_event()
{
    for (int i = 0; i < CP0_C_EVENT_END; i++)
        lv_c_event[i] = lv_event_register_id();
    init_lvgl_event_cpp();
}
