/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_keyboard_hotplug_policy.h"

#include <assert.h>

int main(void)
{
    assert(cp0_keyboard_hotplug_action("add", "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_ADD);
    assert(cp0_keyboard_hotplug_action("change", "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_ADD);
    assert(cp0_keyboard_hotplug_action("add", "/dev/input/event3", false, true) ==
           CP0_KEYBOARD_HOTPLUG_ADD);
    assert(cp0_keyboard_hotplug_action("add", "/dev/input/event3", false, false) ==
           CP0_KEYBOARD_HOTPLUG_NONE);
    assert(cp0_keyboard_hotplug_action("add", "/dev/input/mouse0", true, false) ==
           CP0_KEYBOARD_HOTPLUG_NONE);
    assert(cp0_keyboard_hotplug_action("remove", "/dev/input/event3", false, false) ==
           CP0_KEYBOARD_HOTPLUG_REMOVE);
    assert(cp0_keyboard_hotplug_action("bind", "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_NONE);
    assert(cp0_keyboard_hotplug_action(NULL, "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_NONE);

    assert(cp0_keyboard_device_identity_matches(
        "/dev/input/event3", "event3", "/sys/devices/a/event3",
        "/dev/input/event3", "event3", "/sys/devices/a/event3"));
    assert(cp0_keyboard_device_identity_matches(
        "/dev/input/event3", "event3", "",
        "/dev/input/event3", "event3", "/sys/devices/a/event3"));
    assert(!cp0_keyboard_device_identity_matches(
        "/dev/input/event3", "event3", "/sys/devices/a/event3",
        "/dev/input/event3", "event3", "/sys/devices/b/event3"));
    assert(!cp0_keyboard_device_identity_matches(
        "/dev/input/event3", "event3", "/sys/devices/a/event3",
        "/dev/input/event4", "event4", "/sys/devices/a/event4"));

    assert(cp0_keyboard_device_slot_action(0, 32, false, false) ==
           CP0_KEYBOARD_DEVICE_SLOT_APPEND);
    assert(cp0_keyboard_device_slot_action(32, 32, false, false) ==
           CP0_KEYBOARD_DEVICE_SLOT_FULL);
    assert(cp0_keyboard_device_slot_action(32, 32, true, true) ==
           CP0_KEYBOARD_DEVICE_SLOT_DUPLICATE);
    assert(cp0_keyboard_device_slot_action(32, 32, true, false) ==
           CP0_KEYBOARD_DEVICE_SLOT_REPLACE);

    assert(cp0_keyboard_udev_is_builtin("event5", "/sys/devices/x/event5",
                                        "event5", "3f804000.i2c"));
    assert(cp0_keyboard_udev_is_builtin("event7", "/sys/devices/3f804000.i2c/event7",
                                        "", "3f804000.i2c"));
    assert(!cp0_keyboard_udev_is_builtin("event7", "/sys/devices/other/event7",
                                         "event5", "3f804000.i2c"));

    assert(cp0_keyboard_hotplug_retry_delay_ms(0) == 0);
    assert(cp0_keyboard_hotplug_retry_delay_ms(1) == 500);
    assert(cp0_keyboard_hotplug_retry_delay_ms(2) == 1000);
    assert(cp0_keyboard_hotplug_retry_delay_ms(3) == 2000);
    assert(cp0_keyboard_hotplug_retry_delay_ms(4) == CP0_KEYBOARD_HOTPLUG_RETRY_SLOW_MS);
    assert(cp0_keyboard_hotplug_retry_delay_ms(4) == 5000);
    assert(cp0_keyboard_hotplug_retry_delay_ms(100) == 5000);
    return 0;
}
