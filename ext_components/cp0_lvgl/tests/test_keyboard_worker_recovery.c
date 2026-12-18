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
#define SPI_KEYBOARD_PATH kDefaultKeyboardDevices[1]
#define I2C_HARDWARE_MARKER "/sys/devices/platform/soc/3f804000.i2c/i2c-1"
#define I2C_DEVICE_SYSPATH I2C_HARDWARE_MARKER "/input/input3"
#define I2C_REPLUG_DEVICE_SYSPATH I2C_HARDWARE_MARKER "/input/input8"
#define I2C_EVENT_SYSPATH I2C_DEVICE_SYSPATH "/event3"
#define SPI_DEVICE_SYSPATH \
    "/sys/devices/platform/soc/4a80000.spi/spi_master/spi0/spi0.0/input/input4"
#define SPI_EVENT_SYSPATH SPI_DEVICE_SYSPATH "/event4"
#define USB3_DEVICE_SYSPATH "/sys/devices/usb/1-1/input/input9"
#define USB3_EVENT_SYSPATH USB3_DEVICE_SYSPATH "/event3"
#define USB5_DEVICE_SYSPATH "/sys/devices/usb/1-1/input/input7"
#define USB5_EVENT_SYSPATH USB5_DEVICE_SYSPATH "/event5"

enum scenario_id {
    SC_FIRST_FAIL,
    SC_REMOVED_REUSE,
    SC_CLEAR_REJECTED,
    SC_FALLBACK_SPI,
    SC_MISSING_PROBE,
    SC_MISSING_UDEV,
    SC_EXTERNAL_HOTPLUG,
    SC_EXPLICIT_PASSIVE,
    SC_EXPLICIT_SAME_POLL,
    SC_SPI_MARKER,
    SC_EXPLICIT_REPLUG_INPUT,
    SC_EXPLICIT_MISSING_HIJACK,
    SC_EXPLICIT_MISSING_BUILTIN,
    SC_EXPLICIT_MISSING_TRACKED,
    SC_PROBE_ADD_FAIL_FALLBACK,
};

static int fake;
static int now_ms;
static int polls;
static enum scenario_id scenario;

static bool active_i2c;
static bool active_spi;
static bool event3_present;
static bool event4_present;
static bool event5_present;
static const char *event3_device_syspath = I2C_DEVICE_SYSPATH;
static const char *event4_device_syspath = SPI_DEVICE_SYSPATH;
static const char *event5_device_syspath = USB5_DEVICE_SYSPATH;
static bool event3_is_external;
static bool event4_is_external;

static int attempts;
static int added;
static int external_added;
static int add_time_ms;
static char added_paths[8][128];
static int added_path_count;
static char last_added_path[128];

static int monitor_active;
static int monitor_unrefs;
static int monitor_active_before_shutdown = -1;

static bool udev_pending;
static const char *udev_syspath;
static const char *udev_devnode;
static const char *udev_sysname;
static int udev_keyboard_property;

enum libinput_event_kind {
    LI_EVENT_NONE = 0,
    LI_EVENT_REMOVE,
    LI_EVENT_KEY,
};

static enum libinput_event_kind pending_li_event;
static enum libinput_event_kind current_li_event;
static uint32_t current_key_code;
static enum libinput_key_state current_key_state;

static bool fail_first_add;
static bool fail_event3_add;
static int first_fail_added_after_usb = -1;
static int first_fail_attempts_after_usb = -1;
static bool reject_candidate_at_probe;

static bool path_is_external(const char *path)
{
    if (path == NULL) return false;
    if (strstr(path, "event5") != NULL) return true;
    if (strstr(path, "event3") != NULL && event3_is_external) return true;
    if (strstr(path, "event4") != NULL && event4_is_external) return true;
    return false;
}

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
    if (strcmp(path, SPI_KEYBOARD_PATH) == 0) return active_spi ? 0 : -1;
    if (strcmp(path, "/dev/input/event3") == 0) return event3_present ? 0 : -1;
    if (strcmp(path, "/dev/input/event4") == 0) return event4_present ? 0 : -1;
    if (strcmp(path, "/dev/input/event5") == 0) return event5_present ? 0 : -1;
    return -1;
}

static const char *sysfs_device_for(const char *event_name)
{
    if (strcmp(event_name, "event3") == 0) return event3_device_syspath;
    if (strcmp(event_name, "event4") == 0) return event4_device_syspath;
    if (strcmp(event_name, "event5") == 0) return event5_device_syspath;
    return NULL;
}

static bool event_is_present(const char *event_name)
{
    if (strcmp(event_name, "event3") == 0) return event3_present;
    if (strcmp(event_name, "event4") == 0) return event4_present;
    if (strcmp(event_name, "event5") == 0) return event5_present;
    return false;
}

static char *mock_realpath(const char *path, char *out)
{
    if (strcmp(path, I2C_KEYBOARD_PATH) == 0) {
        if (!active_i2c) return NULL;
        strcpy(out, "/dev/input/event3");
        return out;
    }
    if (strcmp(path, SPI_KEYBOARD_PATH) == 0) {
        if (!active_spi) return NULL;
        strcpy(out, "/dev/input/event4");
        return out;
    }
    static const char class_prefix[] = "/sys/class/input/";
    if (strncmp(path, class_prefix, sizeof(class_prefix) - 1) == 0) {
        const char *event_name = path + sizeof(class_prefix) - 1;
        char event_copy[16];
        size_t len = 0;
        while (event_name[len] != '\0' && event_name[len] != '/' && len + 1 < sizeof(event_copy)) {
            event_copy[len] = event_name[len];
            ++len;
        }
        event_copy[len] = '\0';
        if (strcmp(event_name + len, "/device") == 0 && event_is_present(event_copy)) {
            const char *syspath = sysfs_device_for(event_copy);
            if (syspath != NULL) {
                strcpy(out, syspath);
                return out;
            }
        }
        return NULL;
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
    return scenario == SC_EXTERNAL_HOTPLUG || scenario == SC_EXPLICIT_SAME_POLL ||
           scenario == SC_EXPLICIT_MISSING_TRACKED;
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
    ++attempts;
    if (mock_access(path, F_OK) != 0) return NULL;
    if (fail_event3_add && strcmp(path, "/dev/input/event3") == 0) return NULL;
    if (fail_first_add && attempts == 1) {
        fail_first_add = false;
        if (scenario == SC_FIRST_FAIL) {
            active_i2c = false;
            event3_present = false;
        }
        return NULL;
    }
    snprintf(last_added_path, sizeof(last_added_path), "%s", path);
    if (added_path_count < 8) {
        snprintf(added_paths[added_path_count], sizeof(added_paths[0]), "%s", path);
        ++added_path_count;
    }
    if (path_is_external(path)) ++external_added;
    ++added;
    if (add_time_ms == 0) add_time_ms = now_ms;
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
    if (strstr(last_added_path, "event5") != NULL) return "event5";
    if (strstr(last_added_path, "event4") != NULL) return "event4";
    return "event3";
}

const char *libinput_device_get_name(struct libinput_device *device)
{
    (void)device;
    if (path_is_external(last_added_path)) return "external-USB";
    if (scenario == SC_FIRST_FAIL) return "tca8418c";
    return "built-in-keyboard";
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
    if (pending_li_event == LI_EVENT_NONE) return NULL;
    current_li_event = pending_li_event;
    pending_li_event = LI_EVENT_NONE;
    return PTR(libinput_event);
}

enum libinput_event_type libinput_event_get_type(struct libinput_event *event)
{
    (void)event;
    return current_li_event == LI_EVENT_KEY ? LIBINPUT_EVENT_KEYBOARD_KEY
                                            : LIBINPUT_EVENT_DEVICE_REMOVED;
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
    return current_key_code;
}

enum libinput_key_state libinput_event_keyboard_get_key_state(struct libinput_event_keyboard *event)
{
    (void)event;
    return current_key_state;
}

uint64_t libinput_event_keyboard_get_time_usec(struct libinput_event_keyboard *event)
{
    (void)event;
    return 1000000u;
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
    ++monitor_active;
    return PTR(udev_monitor);
}

struct udev_monitor *udev_monitor_unref(struct udev_monitor *monitor)
{
    (void)monitor;
    ++monitor_unrefs;
    if (monitor_active > 0) --monitor_active;
    return NULL;
}

int udev_monitor_filter_add_match_subsystem_devtype(struct udev_monitor *monitor,
                                                    const char *subsystem, const char *devtype)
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
    if (!udev_pending) return NULL;
    udev_pending = false;
    return PTR(udev_device);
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
    return udev_sysname;
}

const char *udev_device_get_syspath(struct udev_device *device)
{
    (void)device;
    return udev_syspath;
}

const char *udev_device_get_devnode(struct udev_device *device)
{
    (void)device;
    return udev_devnode;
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
    return udev_keyboard_property ? "1" : NULL;
}

static void send_udev_event(const char *sysname, const char *devnode,
                            const char *syspath, int keyboard_property)
{
    udev_sysname = sysname;
    udev_devnode = devnode;
    udev_syspath = syspath;
    udev_keyboard_property = keyboard_property;
    udev_pending = true;
}

static void record_monitor_before_shutdown(void)
{
    if (monitor_active_before_shutdown < 0) monitor_active_before_shutdown = monitor_active;
}

static int mock_poll(struct pollfd *fds, nfds_t nfds, int timeout)
{
    ++polls;
    now_ms += timeout;
    switch (scenario) {
    case SC_FIRST_FAIL:
        if (polls == 3) {
            event3_present = true;
            event3_is_external = true;
            event3_device_syspath = USB3_DEVICE_SYSPATH;
            send_udev_event("event3", "/dev/input/event3", USB3_EVENT_SYSPATH, 1);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (polls == 4) {
            first_fail_added_after_usb = added;
            first_fail_attempts_after_usb = attempts;
        }
        if (polls == 5) {
            event3_present = false;
            event3_is_external = false;
            event3_device_syspath = I2C_DEVICE_SYSPATH;
        }
        if (polls == 10) {
            active_i2c = true;
            event3_present = true;
            send_udev_event("event3", "/dev/input/event3", I2C_EVENT_SYSPATH, 0);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (now_ms >= 1500) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_REMOVED_REUSE:
        if (polls == 1) {
            active_i2c = false;
            event3_device_syspath = USB3_DEVICE_SYSPATH;
            event3_is_external = true;
            pending_li_event = LI_EVENT_REMOVE;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (!udev_pending && udev_sysname == NULL && monitor_active > 0 && polls >= 2) {
            send_udev_event("event3", "/dev/input/event3", USB3_EVENT_SYSPATH, 1);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (now_ms >= 600) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_CLEAR_REJECTED:
        if (now_ms >= 250) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_FALLBACK_SPI:
        if (now_ms >= 400) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_MISSING_PROBE:
        if (polls == 2) {
            active_i2c = true;
            event3_present = true;
        }
        if (now_ms >= 2300) record_monitor_before_shutdown();
        if (now_ms >= 2600) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_MISSING_UDEV:
        if (polls == 2) {
            active_i2c = true;
            event3_present = true;
            send_udev_event("event3", "/dev/input/event3", I2C_EVENT_SYSPATH, 0);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (now_ms >= 400) record_monitor_before_shutdown();
        if (now_ms >= 700) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_EXTERNAL_HOTPLUG:
        if (polls == 2) {
            event5_present = true;
            send_udev_event("event5", "/dev/input/event5", USB5_EVENT_SYSPATH, 1);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (polls == 4) {
            current_key_code = KEY_F;
            current_key_state = LIBINPUT_KEY_STATE_PRESSED;
            pending_li_event = LI_EVENT_KEY;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 800) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_EXPLICIT_PASSIVE:
        if (polls == 1) {
            event3_device_syspath = USB3_DEVICE_SYSPATH;
            event3_is_external = true;
            pending_li_event = LI_EVENT_REMOVE;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (!udev_pending && udev_sysname == NULL && monitor_active > 0 && polls >= 2) {
            send_udev_event("event3", "/dev/input/event3", USB3_EVENT_SYSPATH, 1);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (now_ms >= 2600) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_EXPLICIT_SAME_POLL:
        if (polls == 1 && nfds == 3) {
            event3_device_syspath = USB3_DEVICE_SYSPATH;
            event3_is_external = true;
            pending_li_event = LI_EVENT_REMOVE;
            send_udev_event("event3", "/dev/input/event3", USB3_EVENT_SYSPATH, 1);
            fds[0].revents = POLLIN;
            fds[2].revents = POLLIN;
            return 1;
        }
        if (polls == 3) {
            current_key_code = KEY_F;
            current_key_state = LIBINPUT_KEY_STATE_PRESSED;
            pending_li_event = LI_EVENT_KEY;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 2600) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_SPI_MARKER:
        atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_EXPLICIT_REPLUG_INPUT:
        if (polls == 1) {
            event3_device_syspath = I2C_REPLUG_DEVICE_SYSPATH;
            pending_li_event = LI_EVENT_REMOVE;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (polls == 4) {
            current_key_code = KEY_F;
            current_key_state = LIBINPUT_KEY_STATE_PRESSED;
            pending_li_event = LI_EVENT_KEY;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 600) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_EXPLICIT_MISSING_HIJACK:
        if (polls == 2) {
            event3_present = true;
            event3_device_syspath = USB3_DEVICE_SYSPATH;
            event3_is_external = true;
            send_udev_event("event3", "/dev/input/event3", USB3_EVENT_SYSPATH, 1);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (now_ms >= 2300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_EXPLICIT_MISSING_BUILTIN:
        if (polls == 2) {
            active_i2c = true;
            event3_present = true;
            event3_device_syspath = I2C_DEVICE_SYSPATH;
        }
        if (polls == 22) {
            current_key_code = KEY_F;
            current_key_state = LIBINPUT_KEY_STATE_PRESSED;
            pending_li_event = LI_EVENT_KEY;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 2400) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_EXPLICIT_MISSING_TRACKED:
        if (polls == 2) {
            active_i2c = true;
            event3_present = true;
            event3_device_syspath = I2C_DEVICE_SYSPATH;
            send_udev_event("event3", "/dev/input/event3", I2C_EVENT_SYSPATH, 1);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (now_ms == 2000 && !reject_candidate_at_probe) {
            cp0_keyboard_device_reject_candidate(I2C_KEYBOARD_PATH);
            reject_candidate_at_probe = true;
        }
        if (polls == 22) {
            current_key_code = KEY_F;
            current_key_state = LIBINPUT_KEY_STATE_PRESSED;
            pending_li_event = LI_EVENT_KEY;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 2400) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_PROBE_ADD_FAIL_FALLBACK:
        if (polls == 2) {
            active_i2c = true;
            active_spi = true;
            event3_present = true;
            event4_present = true;
            fail_event3_add = true;
        }
        if (now_ms >= 4300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    }
    return 0;
}

static const struct {
    const char *name;
    enum scenario_id id;
} kScenarios[] = {
    {"first_fail", SC_FIRST_FAIL},
    {"removed_reuse", SC_REMOVED_REUSE},
    {"clear_rejected", SC_CLEAR_REJECTED},
    {"fallback_spi", SC_FALLBACK_SPI},
    {"missing_probe", SC_MISSING_PROBE},
    {"missing_udev", SC_MISSING_UDEV},
    {"external_hotplug", SC_EXTERNAL_HOTPLUG},
    {"explicit_passive", SC_EXPLICIT_PASSIVE},
    {"explicit_same_poll", SC_EXPLICIT_SAME_POLL},
    {"spi_marker", SC_SPI_MARKER},
    {"explicit_replug_input", SC_EXPLICIT_REPLUG_INPUT},
    {"explicit_missing_hijack", SC_EXPLICIT_MISSING_HIJACK},
    {"explicit_missing_builtin", SC_EXPLICIT_MISSING_BUILTIN},
    {"explicit_missing_tracked", SC_EXPLICIT_MISSING_TRACKED},
    {"probe_add_fail_fallback", SC_PROBE_ADD_FAIL_FALLBACK},
};

static bool select_scenario(const char *name)
{
    for (size_t i = 0; i < sizeof(kScenarios) / sizeof(kScenarios[0]); ++i) {
        if (strcmp(name, kScenarios[i].name) == 0) {
            scenario = kScenarios[i].id;
            return true;
        }
    }
    return false;
}

static void test_spi_marker(void)
{
    char marker[512];
    resolve_builtin_syspath_marker(SPI_KEYBOARD_PATH, marker, sizeof(marker));
    assert(strcmp(marker, "4a80000.spi") == 0);
    assert(cp0_keyboard_udev_is_builtin("event4", SPI_EVENT_SYSPATH, "", marker));
    assert(!cp0_keyboard_udev_is_builtin("event4", USB3_EVENT_SYSPATH, "", marker));
    resolve_builtin_syspath_marker(I2C_KEYBOARD_PATH, marker, sizeof(marker));
    assert(strcmp(marker, "3f804000.i2c") == 0);
    assert(cp0_keyboard_udev_is_builtin("event3", I2C_EVENT_SYSPATH, "", marker));

    event3_present = true;
    event3_device_syspath = I2C_DEVICE_SYSPATH;
    resolve_builtin_syspath_marker("/dev/input/event3", marker, sizeof(marker));
    assert(strcmp(marker, I2C_HARDWARE_MARKER) == 0);
    assert(builtin_identity_matches_path("/dev/input/event3", marker));
    event3_device_syspath = I2C_REPLUG_DEVICE_SYSPATH;
    assert(builtin_identity_matches_path("/dev/input/event3", marker));
    event3_device_syspath = USB3_DEVICE_SYSPATH;
    assert(!builtin_identity_matches_path("/dev/input/event3", marker));
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    assert(select_scenario(argv[1]));
    unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
    unsetenv("LV_LINUX_KEYBOARD_DEVICE");
    setenv("LV_LINUX_KEYBOARD_MAP", "", 1);

    if (scenario == SC_SPI_MARKER) {
        test_spi_marker();
        return 0;
    }

    char *arg = NULL;
    if (scenario == SC_FIRST_FAIL) {
        active_i2c = true;
        event3_present = true;
        fail_first_add = true;
        arg = strdup(I2C_KEYBOARD_PATH);
    } else if (scenario == SC_REMOVED_REUSE) {
        active_i2c = true;
        event3_present = true;
        arg = strdup(I2C_KEYBOARD_PATH);
    } else if (scenario == SC_CLEAR_REJECTED) {
        active_i2c = true;
        event3_present = true;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", I2C_KEYBOARD_PATH, 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL);
        arg = strdup(resolved);
        fail_first_add = true;
    } else if (scenario == SC_FALLBACK_SPI) {
        active_i2c = true;
        active_spi = true;
        event3_present = true;
        event4_present = true;
        fail_event3_add = true;
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL);
        arg = strdup(resolved);
    } else if (scenario == SC_MISSING_PROBE || scenario == SC_MISSING_UDEV) {
        arg = NULL;
    } else if (scenario == SC_EXTERNAL_HOTPLUG) {
        arg = NULL;
    } else if (scenario == SC_EXPLICIT_PASSIVE || scenario == SC_EXPLICIT_SAME_POLL) {
        event3_present = true;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_EXPLICIT_REPLUG_INPUT) {
        event3_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_EXPLICIT_MISSING_HIJACK) {
        event3_present = false;
        event3_device_syspath = USB3_DEVICE_SYSPATH;
        event3_is_external = true;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_EXPLICIT_MISSING_BUILTIN) {
        event3_present = false;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_EXPLICIT_MISSING_TRACKED) {
        event3_present = false;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        event3_is_external = true;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    }

    keyboard_read_thread(arg);

    if (scenario == SC_FIRST_FAIL) {
        assert(first_fail_added_after_usb == 0);
        assert(first_fail_attempts_after_usb == 1);
        assert(attempts == 2);
        assert(added == 1);
        assert(external_added == 0);
    } else if (scenario == SC_REMOVED_REUSE) {
        assert(attempts == 1);
        assert(added == 1);
        assert(external_added == 0);
    } else if (scenario == SC_CLEAR_REJECTED) {
        assert(attempts == 2);
        assert(added == 1);
        unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
        unsetenv("LV_LINUX_KEYBOARD_DEVICE");
        const char *after = cp0_keyboard_device_resolve();
        assert(after != NULL);
        assert(strcmp(after, I2C_KEYBOARD_PATH) == 0);
    } else if (scenario == SC_FALLBACK_SPI) {
        assert(attempts == 2);
        assert(added == 1);
        assert(added_path_count == 1);
        assert(strstr(added_paths[0], "event4") != NULL);
    } else if (scenario == SC_MISSING_PROBE) {
        assert(attempts == 1);
        assert(added == 1);
        assert(add_time_ms == 2000);
        assert(monitor_active_before_shutdown == 0);
    } else if (scenario == SC_MISSING_UDEV) {
        assert(attempts == 1);
        assert(added == 1);
        assert(add_time_ms == 200);
        assert(monitor_active_before_shutdown == 0);
    } else if (scenario == SC_EXTERNAL_HOTPLUG) {
        assert(attempts == 1);
        assert(added == 1);
        assert(external_added == 1);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(!item->builtin);
        assert(item->semantic_key == KEY_F);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_EXPLICIT_PASSIVE) {
        assert(attempts == 1);
        assert(added == 1);
        assert(external_added == 0);
    } else if (scenario == SC_EXPLICIT_SAME_POLL) {
        assert(attempts == 2);
        assert(added == 2);
        assert(external_added == 1);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(!item->builtin);
        assert(item->semantic_key == KEY_F);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_EXPLICIT_REPLUG_INPUT) {
        assert(attempts == 2);
        assert(added == 2);
        assert(external_added == 0);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_EXPLICIT_MISSING_HIJACK) {
        assert(attempts == 0);
        assert(added == 0);
        assert(external_added == 0);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_EXPLICIT_MISSING_BUILTIN) {
        assert(attempts == 1);
        assert(added == 1);
        assert(add_time_ms == 2000);
        assert(external_added == 0);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_EXPLICIT_MISSING_TRACKED) {
        assert(attempts == 1);
        assert(added == 1);
        assert(external_added == 1);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
        unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
        unsetenv("LV_LINUX_KEYBOARD_DEVICE");
        const char *after = cp0_keyboard_device_resolve();
        assert(after != NULL);
        assert(strcmp(after, I2C_KEYBOARD_PATH) == 0);
    } else if (scenario == SC_PROBE_ADD_FAIL_FALLBACK) {
        assert(attempts == 2);
        assert(added == 1);
        assert(added_path_count == 1);
        assert(strstr(added_paths[0], "event4") != NULL);
        assert(add_time_ms == 4000);
        assert(external_added == 0);
    }
    return 0;
}
