/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define _GNU_SOURCE
#include <assert.h>
#include <stdlib.h>
#include <string.h>

const char *cp0_file_path_c(const char *file)
{
    if (file != NULL && strcmp(file, "keyboard_map") == 0) return "/default-keyboard.map";
    return "/default-keyboard-device";
}

void init_lvgl_event_cpp(void) {}
void init_lvgl_env(void);

int main(void)
{
    unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
    unsetenv("LV_LINUX_KEYBOARD_DEVICE");
    unsetenv("LV_LINUX_KEYBOARD_MAP");
    unsetenv("APPLAUNCH_LINUX_KEYBOARD_MAP");
    init_lvgl_env();
    assert(getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == NULL);
    assert(getenv("LV_LINUX_KEYBOARD_DEVICE") == NULL);
    assert(getenv("APPLAUNCH_LINUX_KEYBOARD_MAP") != NULL);
    assert(strcmp(getenv("APPLAUNCH_LINUX_KEYBOARD_MAP"), "/default-keyboard.map") == 0);

    setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "", 1);
    setenv("LV_LINUX_KEYBOARD_DEVICE", "/dev/custom-keyboard", 1);
    setenv("LV_LINUX_KEYBOARD_MAP", "", 1);
    init_lvgl_env();
    assert(strcmp(getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE"), "/dev/custom-keyboard") == 0);
    assert(strcmp(getenv("LV_LINUX_KEYBOARD_DEVICE"), "/dev/custom-keyboard") == 0);
    assert(strcmp(getenv("APPLAUNCH_LINUX_KEYBOARD_MAP"), "") == 0);

    setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/primary-keyboard", 1);
    setenv("LV_LINUX_KEYBOARD_DEVICE", "/dev/custom-keyboard", 1);
    init_lvgl_env();
    assert(strcmp(getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE"), "/dev/primary-keyboard") == 0);
    assert(strcmp(getenv("LV_LINUX_KEYBOARD_DEVICE"), "/dev/primary-keyboard") == 0);

    setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "", 1);
    setenv("LV_LINUX_KEYBOARD_DEVICE", "", 1);
    init_lvgl_env();
    assert(getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == NULL);
    assert(getenv("LV_LINUX_KEYBOARD_DEVICE") == NULL);
    return 0;
}
