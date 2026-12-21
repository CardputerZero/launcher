/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdint.h>

struct libinput;
struct libinput_device;
struct libinput_event;
struct libinput_event_keyboard;

struct libinput_interface {
    int (*open_restricted)(const char *path, int flags, void *user_data);
    void (*close_restricted)(int fd, void *user_data);
};

enum libinput_device_capability {
    LIBINPUT_DEVICE_CAP_KEYBOARD = 1,
};

enum libinput_event_type {
    LIBINPUT_EVENT_DEVICE_REMOVED = 1,
    LIBINPUT_EVENT_KEYBOARD_KEY = 2,
};

enum libinput_key_state {
    LIBINPUT_KEY_STATE_RELEASED = 0,
    LIBINPUT_KEY_STATE_PRESSED = 1,
};

enum libinput_led {
    LIBINPUT_LED_NUM_LOCK = 1,
    LIBINPUT_LED_CAPS_LOCK = 2,
    LIBINPUT_LED_SCROLL_LOCK = 4,
};

const char *libinput_device_get_name(struct libinput_device *device);
const char *libinput_device_get_sysname(struct libinput_device *device);
int libinput_device_has_capability(struct libinput_device *device,
                                   enum libinput_device_capability cap);
void libinput_device_led_update(struct libinput_device *device, enum libinput_led leds);
struct libinput_device *libinput_device_ref(struct libinput_device *device);
struct libinput_device *libinput_device_unref(struct libinput_device *device);
int libinput_dispatch(struct libinput *libinput);
void libinput_event_destroy(struct libinput_event *event);
struct libinput_device *libinput_event_get_device(struct libinput_event *event);
struct libinput_event_keyboard *libinput_event_get_keyboard_event(struct libinput_event *event);
enum libinput_event_type libinput_event_get_type(struct libinput_event *event);
uint32_t libinput_event_keyboard_get_key(struct libinput_event_keyboard *event);
enum libinput_key_state libinput_event_keyboard_get_key_state(struct libinput_event_keyboard *event);
uint64_t libinput_event_keyboard_get_time_usec(struct libinput_event_keyboard *event);
struct libinput_event *libinput_get_event(struct libinput *libinput);
int libinput_get_fd(struct libinput *libinput);
struct libinput *libinput_path_create_context(const struct libinput_interface *interface,
                                              void *user_data);
struct libinput_device *libinput_path_add_device(struct libinput *libinput, const char *path);
void libinput_path_remove_device(struct libinput_device *device);
struct libinput *libinput_unref(struct libinput *libinput);
