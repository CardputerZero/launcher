/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "hal_lvgl_bsp.h"
#include "commount.h"
#include "cp0_lvgl_app.h"
#include "cp0_cpos_config.h"
#include "lvgl/lvgl.h"
#include <stdlib.h>

uint32_t lv_c_event[(2*CP0_C_EVENT_END)] = {0};

void init_lvgl_env()
{
    setenv("XDG_RUNTIME_DIR", "/run/user/1000", 1);
    setenv("PIPEWIRE_RUNTIME_DIR", "/run/user/1000", 1);
    setenv("PULSE_SERVER", "unix:/run/user/1000/pulse/native", 1);

#if LV_USE_EVDEV
    /* Environment overrides win over cpos.conf, which wins over compiled
     * defaults; the getters fold all layers so the exported child-process
     * values are final. */
    const char *keyboard_device = cp0_cpos_keyboard_device();
    if (keyboard_device != NULL && keyboard_device[0] != '\0') {
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", keyboard_device, 1);
        setenv("LV_LINUX_KEYBOARD_DEVICE", keyboard_device, 1);
    }

    const char *keyboard_map = cp0_cpos_keyboard_map();
    if (keyboard_map != NULL && keyboard_map[0] != '\0') {
        setenv("APPLAUNCH_LINUX_KEYBOARD_MAP", keyboard_map, 1);
        setenv("LV_LINUX_KEYBOARD_MAP", keyboard_map, 1);
    }
#endif
}

void init_lvgl_event()
{
    for (int i = 0; i < CP0_C_EVENT_END; i++)
        lv_c_event[i] = lv_event_register_id();
    init_lvgl_event_cpp();
}
