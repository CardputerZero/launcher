/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_keyboard_hotplug_policy.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static int external_enable_calls;
static int external_disable_calls;

static void count_external_enable(void *context)
{
    assert(context != NULL);
    ++external_enable_calls;
}

static void count_external_disable(void *context)
{
    assert(context != NULL);
    ++external_disable_calls;
}

int main(void)
{
    assert(cp0_keyboard_udev_device_allowed(true, false));
    assert(cp0_keyboard_udev_device_allowed(false, true));
    assert(!cp0_keyboard_udev_device_allowed(false, false));
    assert(cp0_keyboard_key_event_allowed(true, false));
    assert(cp0_keyboard_key_event_allowed(false, true));
    assert(!cp0_keyboard_key_event_allowed(false, false));
    assert(cp0_keyboard_esc_reset_needed(true, false));
    assert(!cp0_keyboard_esc_reset_needed(true, true));
    assert(!cp0_keyboard_esc_reset_needed(false, false));
    assert(cp0_keyboard_monitor_recovery_needed(true, true));
    assert(cp0_keyboard_monitor_recovery_needed(false, false));
    assert(!cp0_keyboard_monitor_recovery_needed(false, true));
    assert(cp0_keyboard_external_transition(false, false) ==
           CP0_KEYBOARD_EXTERNAL_UNCHANGED);
    assert(cp0_keyboard_external_transition(true, true) ==
           CP0_KEYBOARD_EXTERNAL_UNCHANGED);
    assert(cp0_keyboard_external_transition(false, true) ==
           CP0_KEYBOARD_EXTERNAL_ENABLE);
    assert(cp0_keyboard_external_transition(true, false) ==
           CP0_KEYBOARD_EXTERNAL_DISABLE);

    int callback_context = 0;
    bool enabled = false;
    external_enable_calls = 0;
    external_disable_calls = 0;
    assert(cp0_keyboard_apply_external_transition(
               &enabled, false, count_external_enable, count_external_disable,
               &callback_context) == CP0_KEYBOARD_EXTERNAL_UNCHANGED);
    assert(!enabled && external_enable_calls == 0 && external_disable_calls == 0);
    assert(cp0_keyboard_apply_external_transition(
               &enabled, true, count_external_enable, count_external_disable,
               &callback_context) == CP0_KEYBOARD_EXTERNAL_ENABLE);
    assert(enabled && external_enable_calls == 1 && external_disable_calls == 0);
    assert(cp0_keyboard_apply_external_transition(
               &enabled, false, count_external_enable, count_external_disable,
               &callback_context) == CP0_KEYBOARD_EXTERNAL_DISABLE);
    assert(!enabled && external_enable_calls == 1 && external_disable_calls == 1);
    assert(cp0_keyboard_apply_external_transition(
               NULL, true, count_external_enable, count_external_disable,
               &callback_context) == CP0_KEYBOARD_EXTERNAL_UNCHANGED);
    assert(external_enable_calls == 1 && external_disable_calls == 1);
    assert(!cp0_keyboard_config_check_due(100u, 101u));
    assert(cp0_keyboard_config_check_due(101u, 101u));
    assert(cp0_keyboard_config_check_due(500u, 101u));
    assert(cp0_keyboard_next_config_check_ms(100u) == 100u + CP0_KEYBOARD_CONFIG_POLL_MS);

    assert(cp0_keyboard_external_config_enabled_text("1") == 1);
    assert(cp0_keyboard_external_config_enabled_text("0") == 0);
    assert(cp0_keyboard_external_config_enabled_text("2") == 0);
    assert(cp0_keyboard_external_config_enabled_text("1abc") == 0);
    assert(cp0_keyboard_external_config_enabled_text(" 1") == 0);
    assert(cp0_keyboard_external_config_enabled_text("01") == 0);
    assert(cp0_keyboard_external_config_enabled_text("1.5") == 0);
    assert(cp0_keyboard_external_config_enabled_text("") == 0);
    assert(cp0_keyboard_external_config_enabled_text(NULL) == 0);
    assert(cp0_keyboard_external_config_enabled_int(1) == 1);
    assert(cp0_keyboard_external_config_enabled_int(0) == 0);
    assert(cp0_keyboard_external_config_enabled_int(2) == 0);
    assert(cp0_keyboard_external_config_enabled_int(-1) == 0);

    assert(cp0_keyboard_hotplug_action(true, "add", "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_ADD);
    assert(cp0_keyboard_hotplug_action(true, "change", "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_ADD);
    assert(cp0_keyboard_hotplug_action(true, "add", "/dev/input/event3", false, true) ==
           CP0_KEYBOARD_HOTPLUG_ADD);
    assert(cp0_keyboard_hotplug_action(true, "add", "/dev/input/event3", false, false) ==
           CP0_KEYBOARD_HOTPLUG_NONE);
    assert(cp0_keyboard_hotplug_action(true, "add", "/dev/input/mouse0", true, false) ==
           CP0_KEYBOARD_HOTPLUG_NONE);
    assert(cp0_keyboard_hotplug_action(true, "remove", "/dev/input/event3", false, false) ==
           CP0_KEYBOARD_HOTPLUG_REMOVE);
    assert(cp0_keyboard_hotplug_action(true, "bind", "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_NONE);
    assert(cp0_keyboard_hotplug_action(true, NULL, "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_NONE);

    assert(cp0_keyboard_hotplug_action(false, "add", "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_NONE);
    assert(cp0_keyboard_hotplug_action(false, "change", "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_NONE);
    assert(cp0_keyboard_hotplug_action(false, "add", "/dev/input/event3", false, true) ==
           CP0_KEYBOARD_HOTPLUG_ADD);
    assert(cp0_keyboard_hotplug_action(false, "remove", "/dev/input/event3", true, false) ==
           CP0_KEYBOARD_HOTPLUG_REMOVE);
    assert(CP0_KEYBOARD_CONFIG_POLL_MS <= 500u);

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

    char builtin_sysname[16] = "event5";
    cp0_keyboard_builtin_sysname_after_add(builtin_sysname, sizeof(builtin_sysname), true, false);
    assert(builtin_sysname[0] == '\0');
    assert(!cp0_keyboard_udev_is_builtin("event5", "/sys/devices/usb/1-1/input/input9/event5",
                                         builtin_sysname, "3f804000.i2c"));
    assert(cp0_keyboard_udev_is_builtin("event7", "/sys/devices/platform/soc/3f804000.i2c/event7",
                                        builtin_sysname, "3f804000.i2c"));
    snprintf(builtin_sysname, sizeof(builtin_sysname), "event5");
    cp0_keyboard_builtin_sysname_after_add(builtin_sysname, sizeof(builtin_sysname), true, true);
    assert(strcmp(builtin_sysname, "event5") == 0);
    cp0_keyboard_builtin_sysname_after_add(builtin_sysname, sizeof(builtin_sysname), false, false);
    assert(strcmp(builtin_sysname, "event5") == 0);

    assert(cp0_keyboard_udev_is_builtin("event5", "/sys/devices/x/event5",
                                        "event5", "3f804000.i2c"));
    assert(cp0_keyboard_udev_is_builtin("event7", "/sys/devices/3f804000.i2c/event7",
                                        "", "3f804000.i2c"));
    assert(!cp0_keyboard_udev_is_builtin("event3", "/sys/devices/other/event3",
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
