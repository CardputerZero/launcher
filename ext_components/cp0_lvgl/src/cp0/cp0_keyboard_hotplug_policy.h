/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define CP0_KEYBOARD_MAX_TRACKED_DEVICES 32
#define CP0_KEYBOARD_HOTPLUG_RETRY_LIMIT 3u
#define CP0_KEYBOARD_HOTPLUG_RETRY_BASE_MS 500u
#define CP0_KEYBOARD_HOTPLUG_RETRY_SLOW_MS 5000u

typedef enum {
    CP0_KEYBOARD_HOTPLUG_NONE = 0,
    CP0_KEYBOARD_HOTPLUG_ADD,
    CP0_KEYBOARD_HOTPLUG_REMOVE,
} cp0_keyboard_hotplug_action_t;

typedef enum {
    CP0_KEYBOARD_DEVICE_SLOT_APPEND = 0,
    CP0_KEYBOARD_DEVICE_SLOT_DUPLICATE,
    CP0_KEYBOARD_DEVICE_SLOT_REPLACE,
    CP0_KEYBOARD_DEVICE_SLOT_FULL,
} cp0_keyboard_device_slot_action_t;

static inline bool cp0_keyboard_devnode_is_event(const char *devnode)
{
    return devnode && strncmp(devnode, "/dev/input/event", 16) == 0;
}

static inline cp0_keyboard_hotplug_action_t cp0_keyboard_hotplug_action(
    const char *action, const char *devnode, bool keyboard_property, bool builtin)
{
    if (!action || !cp0_keyboard_devnode_is_event(devnode))
        return CP0_KEYBOARD_HOTPLUG_NONE;
    if (strcmp(action, "remove") == 0)
        return CP0_KEYBOARD_HOTPLUG_REMOVE;
    if (strcmp(action, "add") != 0 && strcmp(action, "change") != 0)
        return CP0_KEYBOARD_HOTPLUG_NONE;
    return (keyboard_property || builtin) ? CP0_KEYBOARD_HOTPLUG_ADD
                                          : CP0_KEYBOARD_HOTPLUG_NONE;
}

static inline bool cp0_keyboard_device_identity_matches(
    const char *devnode, const char *sysname, const char *syspath,
    const char *other_devnode, const char *other_sysname, const char *other_syspath)
{
    if (!devnode || !other_devnode || strcmp(devnode, other_devnode) != 0)
        return false;
    if (sysname && other_sysname && sysname[0] && other_sysname[0] &&
        strcmp(sysname, other_sysname) != 0)
        return false;
    if (syspath && other_syspath && syspath[0] && other_syspath[0] &&
        strcmp(syspath, other_syspath) != 0)
        return false;
    return true;
}

static inline cp0_keyboard_device_slot_action_t cp0_keyboard_device_slot_action(
    size_t tracked_count, size_t capacity, bool devnode_found, bool identity_matches)
{
    if (devnode_found)
        return identity_matches ? CP0_KEYBOARD_DEVICE_SLOT_DUPLICATE
                                : CP0_KEYBOARD_DEVICE_SLOT_REPLACE;
    if (tracked_count >= capacity)
        return CP0_KEYBOARD_DEVICE_SLOT_FULL;
    return CP0_KEYBOARD_DEVICE_SLOT_APPEND;
}

static inline bool cp0_keyboard_udev_is_builtin(
    const char *sysname, const char *syspath,
    const char *builtin_sysname, const char *builtin_syspath_marker)
{
    if (builtin_sysname && builtin_sysname[0] && sysname &&
        strcmp(sysname, builtin_sysname) == 0)
        return true;
    if (builtin_syspath_marker && builtin_syspath_marker[0] && syspath &&
        strstr(syspath, builtin_syspath_marker) != NULL)
        return true;
    return false;
}

static inline uint32_t cp0_keyboard_hotplug_retry_delay_ms(unsigned failed_attempt)
{
    if (failed_attempt == 0)
        return 0;
    if (failed_attempt > CP0_KEYBOARD_HOTPLUG_RETRY_LIMIT)
        return CP0_KEYBOARD_HOTPLUG_RETRY_SLOW_MS;
    return CP0_KEYBOARD_HOTPLUG_RETRY_BASE_MS << (failed_attempt - 1);
}
