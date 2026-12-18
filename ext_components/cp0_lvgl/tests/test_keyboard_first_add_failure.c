/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <libinput.h>
#include <libudev.h>

static int mock_clock_gettime(clockid_t id, struct timespec *ts);
static int mock_poll(struct pollfd *fds, nfds_t nfds, int timeout);
static int mock_access(const char *path, int mode);
static char *mock_realpath(const char *path, char *out);

#define clock_gettime mock_clock_gettime
#define poll mock_poll
#define access mock_access
#define realpath mock_realpath
#include "../src/cp0/cp0_lvgl_keyboard.c"
#include "../src/cp0/cp0_keyboard_device.c"
#undef clock_gettime
#undef poll
#undef access
#undef realpath

#define PTR(type) ((struct type *)(void *)&fake)
#define I2C_KEYBOARD_PATH kDefaultKeyboardDevices[0]
#define BUILTIN_SYSPATH "/sys/devices/platform/soc/3f804000.i2c/i2c-1/input/input3/event3"
#define EXTERNAL_SYSPATH "/sys/devices/usb/1-1/input/input9/event3"

static int fake;
static int now_ms;
static int polls;
static int active_i2c;
static int need_external_event;
static int need_builtin_event;
static int stage;
static int attempts;
static int added;
static int external_added;
static const char *hardware_syspath = EXTERNAL_SYSPATH;

static int mock_clock_gettime(clockid_t id, struct timespec *ts)
{
    (void)id;
    ts->tv_sec = now_ms / 1000;
    ts->tv_nsec = (now_ms % 1000) * 1000000;
    return 0;
}

static int mock_access(const char *path, int mode)
{
    (void)mode;
    if (strcmp(path, I2C_KEYBOARD_PATH) == 0) return active_i2c ? 0 : -1;
    if (strncmp(path, "/dev/input/event", 16) == 0) return 0;
    return -1;
}

static char *mock_realpath(const char *path, char *out)
{
    if (strcmp(path, I2C_KEYBOARD_PATH) == 0) {
        if (!active_i2c) return NULL;
        strcpy(out, "/dev/input/event3");
        return out;
    }
    if (mock_access(path, F_OK) != 0) return NULL;
    strcpy(out, path);
    return out;
}

void cp0_keyboard_create_lvgl_input_devices(void) {}
void init_lvgl_event_cpp(void) {}
const char *cp0_file_path_c(const char *file)
{
    (void)file;
    return "/default.map";
}
int cp0_external_keyboard_config_enabled(void)
{
    return 0;
}

struct libinput *libinput_path_create_context(const struct libinput_interface *interface,
                                              void *user_data)
{
    (void)interface;
    (void)user_data;
    return PTR(libinput);
}

struct libinput *libinput_unref(struct libinput *libinput)
{
    (void)libinput;
    return NULL;
}

struct libinput_device *libinput_path_add_device(struct libinput *libinput, const char *path)
{
    (void)libinput;
    assert(strcmp(path, "/dev/input/event3") == 0);
    ++attempts;
    if (attempts == 1) {
        active_i2c = 0;
        return NULL;
    }
    if (stage == 1) ++external_added;
    ++added;
    return PTR(libinput_device);
}

void libinput_path_remove_device(struct libinput_device *device)
{
    (void)device;
}

struct libinput_device *libinput_device_ref(struct libinput_device *device)
{
    return device;
}

struct libinput_device *libinput_device_unref(struct libinput_device *device)
{
    (void)device;
    return NULL;
}

int libinput_device_has_capability(struct libinput_device *device,
                                   enum libinput_device_capability cap)
{
    (void)device;
    (void)cap;
    return 1;
}

const char *libinput_device_get_sysname(struct libinput_device *device)
{
    (void)device;
    return "event3";
}

const char *libinput_device_get_name(struct libinput_device *device)
{
    (void)device;
    return stage == 1 ? "external-USB" : "built-in-I2C";
}

void libinput_device_led_update(struct libinput_device *device, enum libinput_led leds)
{
    (void)device;
    (void)leds;
}

int libinput_get_fd(struct libinput *libinput)
{
    (void)libinput;
    return 123;
}

int libinput_dispatch(struct libinput *libinput)
{
    (void)libinput;
    return 0;
}

struct libinput_event *libinput_get_event(struct libinput *libinput)
{
    (void)libinput;
    return NULL;
}

enum libinput_event_type libinput_event_get_type(struct libinput_event *event)
{
    (void)event;
    return LIBINPUT_EVENT_DEVICE_REMOVED;
}

struct libinput_device *libinput_event_get_device(struct libinput_event *event)
{
    (void)event;
    return PTR(libinput_device);
}

struct libinput_event_keyboard *libinput_event_get_keyboard_event(struct libinput_event *event)
{
    (void)event;
    return PTR(libinput_event_keyboard);
}

uint32_t libinput_event_keyboard_get_key(struct libinput_event_keyboard *event)
{
    (void)event;
    return 0;
}

enum libinput_key_state libinput_event_keyboard_get_key_state(struct libinput_event_keyboard *event)
{
    (void)event;
    return LIBINPUT_KEY_STATE_RELEASED;
}

uint64_t libinput_event_keyboard_get_time_usec(struct libinput_event_keyboard *event)
{
    (void)event;
    return 0;
}

void libinput_event_destroy(struct libinput_event *event)
{
    (void)event;
}

struct udev *udev_new(void)
{
    return PTR(udev);
}

struct udev *udev_unref(struct udev *udev)
{
    (void)udev;
    return NULL;
}

struct udev_monitor *udev_monitor_new_from_netlink(struct udev *udev, const char *name)
{
    (void)udev;
    (void)name;
    return PTR(udev_monitor);
}

struct udev_monitor *udev_monitor_unref(struct udev_monitor *monitor)
{
    (void)monitor;
    return NULL;
}

int udev_monitor_filter_add_match_subsystem_devtype(
    struct udev_monitor *monitor, const char *subsystem, const char *devtype)
{
    (void)monitor;
    (void)subsystem;
    (void)devtype;
    return 0;
}

int udev_monitor_enable_receiving(struct udev_monitor *monitor)
{
    (void)monitor;
    return 0;
}

int udev_monitor_get_fd(struct udev_monitor *monitor)
{
    (void)monitor;
    return 456;
}

struct udev_device *udev_monitor_receive_device(struct udev_monitor *monitor)
{
    (void)monitor;
    if (stage == 1 && need_external_event) {
        need_external_event = 0;
        hardware_syspath = EXTERNAL_SYSPATH;
        return PTR(udev_device);
    }
    if (stage == 2 && need_builtin_event) {
        need_builtin_event = 0;
        hardware_syspath = BUILTIN_SYSPATH;
        return PTR(udev_device);
    }
    return NULL;
}

struct udev_enumerate *udev_enumerate_new(struct udev *udev)
{
    (void)udev;
    return PTR(udev_enumerate);
}

struct udev_enumerate *udev_enumerate_unref(struct udev_enumerate *enumerate)
{
    (void)enumerate;
    return NULL;
}

int udev_enumerate_add_match_subsystem(struct udev_enumerate *enumerate, const char *subsystem)
{
    (void)enumerate;
    (void)subsystem;
    return 0;
}

int udev_enumerate_scan_devices(struct udev_enumerate *enumerate)
{
    (void)enumerate;
    return 0;
}

struct udev_list_entry *udev_enumerate_get_list_entry(struct udev_enumerate *enumerate)
{
    (void)enumerate;
    return NULL;
}

struct udev_list_entry *udev_list_entry_get_next(struct udev_list_entry *entry)
{
    (void)entry;
    return NULL;
}

const char *udev_list_entry_get_name(struct udev_list_entry *entry)
{
    (void)entry;
    return NULL;
}

struct udev_device *udev_device_new_from_syspath(struct udev *udev, const char *syspath)
{
    (void)udev;
    (void)syspath;
    return NULL;
}

struct udev_device *udev_device_unref(struct udev_device *device)
{
    (void)device;
    return NULL;
}

const char *udev_device_get_sysname(struct udev_device *device)
{
    (void)device;
    return "event3";
}

const char *udev_device_get_syspath(struct udev_device *device)
{
    (void)device;
    return hardware_syspath;
}

const char *udev_device_get_devnode(struct udev_device *device)
{
    (void)device;
    return "/dev/input/event3";
}

const char *udev_device_get_action(struct udev_device *device)
{
    (void)device;
    return "add";
}

const char *udev_device_get_property_value(struct udev_device *device, const char *key)
{
    (void)device;
    (void)key;
    return "1";
}

static int mock_poll(struct pollfd *fds, nfds_t nfds, int timeout)
{
    ++polls;
    now_ms += timeout;
    if (polls == 3) {
        stage = 1;
        need_external_event = 1;
        if (nfds == 3) {
            fds[2].revents = POLLIN;
            return 1;
        }
    }
    if (polls == 10) {
        stage = 2;
        need_builtin_event = 1;
        if (nfds == 3) {
            fds[2].revents = POLLIN;
            return 1;
        }
    }
    if (now_ms >= 1500) {
        atomic_store(&keyboard_shutdown_requested, true);
    }
    return 0;
}

int main(void)
{
    unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
    unsetenv("LV_LINUX_KEYBOARD_DEVICE");
    setenv("LV_LINUX_KEYBOARD_MAP", "", 1);
    active_i2c = 1;
    const char *resolved = cp0_keyboard_device_resolve();
    assert(resolved != NULL && strcmp(resolved, I2C_KEYBOARD_PATH) == 0);
    keyboard_read_thread(strdup(resolved));
    assert(attempts == 2);
    assert(added == 1);
    assert(external_added == 0);
    return 0;
}
