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
#define CP0_KEYBOARD_CONFIG_POLL_MS 250u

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

static inline bool cp0_keyboard_udev_device_allowed(bool external_enabled, bool builtin)
{
    return builtin || external_enabled;
}

static inline bool cp0_keyboard_key_event_allowed(bool external_enabled, bool device_builtin)
{
    return cp0_keyboard_udev_device_allowed(external_enabled, device_builtin);
}

static inline bool cp0_keyboard_esc_reset_needed(bool removed_esc_pressed,
                                                 bool any_remaining_esc_pressed)
{
    return removed_esc_pressed && !any_remaining_esc_pressed;
}

static inline bool cp0_keyboard_monitor_recovery_needed(bool external_enabled,
                                                        bool has_builtin)
{
    return external_enabled || !has_builtin;
}

typedef enum {
    CP0_KEYBOARD_EXTERNAL_UNCHANGED = 0,
    CP0_KEYBOARD_EXTERNAL_ENABLE,
    CP0_KEYBOARD_EXTERNAL_DISABLE,
} cp0_keyboard_external_transition_t;

static inline cp0_keyboard_external_transition_t cp0_keyboard_external_transition(
    bool current, bool desired)
{
    if (current == desired) return CP0_KEYBOARD_EXTERNAL_UNCHANGED;
    return desired ? CP0_KEYBOARD_EXTERNAL_ENABLE : CP0_KEYBOARD_EXTERNAL_DISABLE;
}

typedef void (*cp0_keyboard_external_action_fn)(void *context);

static inline cp0_keyboard_external_transition_t cp0_keyboard_apply_external_transition(
    bool *current, bool desired, cp0_keyboard_external_action_fn enable_action,
    cp0_keyboard_external_action_fn disable_action, void *context)
{
    if (!current) return CP0_KEYBOARD_EXTERNAL_UNCHANGED;
    const cp0_keyboard_external_transition_t transition =
        cp0_keyboard_external_transition(*current, desired);
    if (transition == CP0_KEYBOARD_EXTERNAL_UNCHANGED) return transition;
    *current = desired;
    if (transition == CP0_KEYBOARD_EXTERNAL_ENABLE) {
        if (enable_action) enable_action(context);
    } else if (disable_action) {
        disable_action(context);
    }
    return transition;
}

static inline bool cp0_keyboard_config_check_due(uint64_t now_ms, uint64_t next_ms)
{
    return now_ms >= next_ms;
}

static inline uint64_t cp0_keyboard_next_config_check_ms(uint64_t now_ms)
{
    return now_ms + CP0_KEYBOARD_CONFIG_POLL_MS;
}

static inline int cp0_keyboard_external_config_enabled_text(const char *value)
{
    return value && strcmp(value, "1") == 0 ? 1 : 0;
}

static inline int cp0_keyboard_external_config_enabled_int(int value)
{
    return value == 1 ? 1 : 0;
}

static inline cp0_keyboard_hotplug_action_t cp0_keyboard_hotplug_action(
    bool external_enabled, const char *action, const char *devnode,
    bool keyboard_property, bool builtin)
{
    if (!action || !cp0_keyboard_devnode_is_event(devnode))
        return CP0_KEYBOARD_HOTPLUG_NONE;
    if (strcmp(action, "remove") == 0)
        return CP0_KEYBOARD_HOTPLUG_REMOVE;
    if (strcmp(action, "add") != 0 && strcmp(action, "change") != 0)
        return CP0_KEYBOARD_HOTPLUG_NONE;
    if (!cp0_keyboard_udev_device_allowed(external_enabled, builtin))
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

static inline void cp0_keyboard_builtin_sysname_after_add(
    char *builtin_sysname, size_t builtin_sysname_size,
    bool builtin, bool add_ok)
{
    if (!builtin_sysname || builtin_sysname_size == 0) return;
    if (builtin && !add_ok) builtin_sysname[0] = '\0';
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
