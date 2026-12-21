/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <libinput.h>
#include <libudev.h>

static int mock_clock_gettime(clockid_t id, struct timespec *ts);
static int mock_poll(struct pollfd *fds, nfds_t nfds, int timeout);
static int mock_access(const char *path, int mode);
static char *mock_realpath(const char *path, char *out);
static int mock_pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                               void *(*start_routine)(void *), void *arg);

static void *mock_thread_arg;
static void *(*mock_thread_start)(void *);
static int mock_thread_creates;

static int mock_pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                               void *(*start_routine)(void *), void *arg)
{
    (void)thread;
    (void)attr;
    mock_thread_start = start_routine;
    mock_thread_arg = arg;
    ++mock_thread_creates;
    return 0;
}

#define clock_gettime mock_clock_gettime
#define poll mock_poll
#define access mock_access
#define realpath mock_realpath
#define pthread_create mock_pthread_create
#include "../src/cp0/cp0_lvgl_keyboard.c"
#include "../src/cp0/cp0_keyboard_device.c"
#undef clock_gettime
#undef poll
#undef access
#undef realpath
#undef pthread_create

/* Board-configuration layer stub: the recovery scenarios exercise the
 * compiled default candidates (cpos.conf layer reports no configured list). */
size_t cp0_cpos_keyboard_device_candidate_count(void)
{
    return 0;
}

const char *cp0_cpos_keyboard_device_candidate_at(size_t index)
{
    (void)index;
    return "";
}

const char *cp0_cpos_keyboard_map(void)
{
    return "/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map";
}

/* cp0_keyboard_lvgl_input.c is linked into the full build; these recovery
 * scenarios only exercise the device layer, so stub the LVGL input reset that
 * cp0_keyboard_discard_pending_events() (UI-lock hand-over) calls. */
void cp0_keyboard_reset_lvgl_input_state(void) {}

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
#define CUSTOM_DEVICE_SYSPATH "/sys/devices/platform/custom/input/input7"
#define CUSTOM_REPLUG_DEVICE_SYSPATH "/sys/devices/platform/custom/input/input9"
#define CUSTOM_EVENT_SYSPATH CUSTOM_DEVICE_SYSPATH "/event4"
#define CUSTOM_BYPATH_PATH \
    "/dev/input/by-path/pci-0000:00:14.0-usb-0:11:1.1-event-kbd"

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
    SC_SPI_UDEV_ONLY,
    SC_SPI_SCAN_ONLY,
    SC_EXPLICIT_CUSTOM_REPLUG,
    SC_CUSTOM_BYPATH_LATE,
    SC_CUSTOM_BYPATH_REPLUG,
    SC_INVALID_NODE_PATH,
    SC_NOT_KEYBOARD_FALLBACK,
    SC_INIT_INPUT_ENV,
    SC_BUILTIN_RETRY_LOG_ONCE,
    SC_EXPLICIT_REMOVED_MISSING,
    SC_EXPLICIT_MISSING_I2C,
    SC_RETRY_LOG_CYCLE,
    SC_RETRY_LOG_CYCLE_UDEV,
    SC_OPEN_ERROR_REASON,
    SC_UDEV_FAIL_LATE,
    SC_REJECTED_RESCAN,
    SC_NOT_KEYBOARD_SPI_NOLINK,
    SC_NON_EVDEV_CHAR_PATH,
    SC_SCAN_FAIL_FALLBACK,
    SC_MONITOR_REJECT_SKIP,
    SC_UDEV_NOT_KEYBOARD_LOG,
    SC_UDEV_PROBE_FAIL_LOG_ONCE,
    SC_SCAN_CLEAR_IDENTITY,
    SC_MONITOR_CLEAR_IDENTITY,
    SC_PROBE_CLEAR_IDENTITY,
    SC_UDEV_ONLY_RETRY_AFTER_FAIL,
    SC_UDEV_ONLY_NOT_KEYBOARD_RETRY,
    SC_SCAN_NOT_KEYBOARD_REJECT,
};

static int fake;
static int now_ms;
static int polls;
static enum scenario_id scenario;

static bool active_i2c;
static bool active_spi;
static bool active_custom;
static bool event3_present;
static bool event4_present;
static bool event5_present;
static bool event3_invalid_node;
static const char *event3_device_syspath = I2C_DEVICE_SYSPATH;
static const char *event4_device_syspath = SPI_DEVICE_SYSPATH;
static const char *event5_device_syspath = USB5_DEVICE_SYSPATH;
static bool event3_is_external;
static bool event4_is_external;
static bool fail_event3_add;
static bool fail_event3_open;
static bool fail_event3_not_keyboard;
static bool fail_event4_not_keyboard_once;
static bool scan_entry_available;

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

static bool probe_spi_sent;
static bool probe_key_sent;
static bool udev_retry_ready;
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
    if (strcmp(path, CUSTOM_BYPATH_PATH) == 0) return active_custom ? 0 : -1;
    if (strcmp(path, "/dev/null") == 0) return 0;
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
    if (strcmp(path, CUSTOM_BYPATH_PATH) == 0) {
        if (!active_custom) return NULL;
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

extern int __real_stat(const char *path, struct stat *st);
int __wrap_stat(const char *path, struct stat *st)
{
    if (!path || !st) {
        errno = ENOENT;
        return -1;
    }
    memset(st, 0, sizeof(*st));
    if (strcmp(path, "/dev/input/event3") == 0) {
        if (!event3_present) {
            errno = ENOENT;
            return -1;
        }
        st->st_mode = (event3_invalid_node ? S_IFREG : S_IFCHR) | 0600;
        return 0;
    }
    if (strcmp(path, "/dev/input/event4") == 0) {
        if (!event4_present) {
            errno = ENOENT;
            return -1;
        }
        st->st_mode = S_IFCHR | 0600;
        return 0;
    }
    if (strcmp(path, "/dev/input/event5") == 0) {
        if (!event5_present) {
            errno = ENOENT;
            return -1;
        }
        st->st_mode = S_IFCHR | 0600;
        return 0;
    }
    return __real_stat(path, st);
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
           scenario == SC_EXPLICIT_MISSING_TRACKED || scenario == SC_MONITOR_REJECT_SKIP;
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
    if (fail_event3_open && strcmp(path, "/dev/input/event3") == 0) {
        (void)open_restricted("/definitely/missing/keyboard-node",
                              O_RDONLY | O_NONBLOCK, NULL);
        return NULL;
    }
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
    if (fail_event3_not_keyboard && strstr(last_added_path, "event3") != NULL) return 0;
    if (fail_event4_not_keyboard_once && strstr(last_added_path, "event4") != NULL) {
        fail_event4_not_keyboard_once = false;
        return 0;
    }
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
    if (scenario == SC_SCAN_NOT_KEYBOARD_REJECT)
        assert(cp0_keyboard_device_candidate_is_rejected(I2C_KEYBOARD_PATH));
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
    return scan_entry_available ? PTR(udev_list_entry) : NULL;
}

struct udev_list_entry *udev_list_entry_get_next(struct udev_list_entry *entry)
{
    (void)entry;
    return NULL;
}

const char *udev_list_entry_get_name(struct udev_list_entry *entry)
{
    (void)entry;
    return scan_entry_available ? udev_syspath : NULL;
}

struct udev_device *udev_device_new_from_syspath(struct udev *udev, const char *syspath)
{
    (void)udev;
    (void)syspath;
    return scan_entry_available ? PTR(udev_device) : NULL;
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
            active_spi = true;
            active_custom = true;
            event4_present = true;
            event4_is_external = true;
            event4_device_syspath = CUSTOM_DEVICE_SYSPATH;
            send_udev_event("event4", "/dev/input/event4", CUSTOM_EVENT_SYSPATH, 1);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (now_ms == 2000 && !reject_candidate_at_probe) {
            cp0_keyboard_device_reject_candidate(SPI_KEYBOARD_PATH);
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
    case SC_SPI_UDEV_ONLY:
        if (polls == 2) {
            event4_present = true;
            event4_device_syspath = SPI_DEVICE_SYSPATH;
            send_udev_event("event4", "/dev/input/event4", SPI_EVENT_SYSPATH, 0);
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
        if (now_ms >= 600) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_SPI_SCAN_ONLY:
        if (polls == 1) {
            current_key_code = KEY_F;
            current_key_state = LIBINPUT_KEY_STATE_PRESSED;
            pending_li_event = LI_EVENT_KEY;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 200) record_monitor_before_shutdown();
        if (now_ms >= 300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_EXPLICIT_CUSTOM_REPLUG:
        if (polls == 1) {
            event3_device_syspath = CUSTOM_REPLUG_DEVICE_SYSPATH;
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
    case SC_CUSTOM_BYPATH_LATE:
        if (polls == 2) {
            active_custom = true;
            event4_present = true;
            event4_device_syspath = CUSTOM_DEVICE_SYSPATH;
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
    case SC_CUSTOM_BYPATH_REPLUG:
        if (polls == 1) {
            active_custom = false;
            event4_present = false;
            event4_device_syspath = CUSTOM_REPLUG_DEVICE_SYSPATH;
            pending_li_event = LI_EVENT_REMOVE;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (polls == 5) {
            active_custom = true;
            event4_present = true;
            event4_device_syspath = CUSTOM_REPLUG_DEVICE_SYSPATH;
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
    case SC_INVALID_NODE_PATH:
        if (now_ms >= 2300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_NOT_KEYBOARD_FALLBACK:
        if (now_ms >= 300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_INIT_INPUT_ENV:
        if (now_ms >= 300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_BUILTIN_RETRY_LOG_ONCE:
        if (now_ms >= 2200) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_EXPLICIT_REMOVED_MISSING:
        if (polls == 1) {
            event3_present = false;
            pending_li_event = LI_EVENT_REMOVE;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 4500) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_EXPLICIT_MISSING_I2C:
        if (polls == 2) {
            event5_present = true;
            event5_device_syspath = I2C_DEVICE_SYSPATH;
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
    case SC_RETRY_LOG_CYCLE:
        if (polls == 2) {
            event3_present = true;
            event3_device_syspath = I2C_DEVICE_SYSPATH;
        }
        if (polls == 22) {
            event3_present = false;
            event3_device_syspath = I2C_DEVICE_SYSPATH;
            pending_li_event = LI_EVENT_REMOVE;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 2400) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_RETRY_LOG_CYCLE_UDEV:
        if (polls == 2) {
            active_i2c = true;
            event3_present = true;
            event3_device_syspath = I2C_DEVICE_SYSPATH;
            send_udev_event("event3", "/dev/input/event3", I2C_EVENT_SYSPATH, 0);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (polls == 22) {
            active_i2c = false;
            event3_present = false;
            event3_device_syspath = I2C_DEVICE_SYSPATH;
            pending_li_event = LI_EVENT_REMOVE;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 2400) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_OPEN_ERROR_REASON:
        if (now_ms >= 300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_UDEV_FAIL_LATE:
        if (polls == 2) {
            active_i2c = true;
            active_spi = true;
            event3_present = true;
            event4_present = true;
            event3_device_syspath = I2C_DEVICE_SYSPATH;
            event4_device_syspath = SPI_DEVICE_SYSPATH;
            fail_event3_add = true;
            send_udev_event("event3", "/dev/input/event3", I2C_EVENT_SYSPATH, 0);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (now_ms >= 2300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_REJECTED_RESCAN:
        if (now_ms >= 200) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_NOT_KEYBOARD_SPI_NOLINK:
        if (polls == 1) {
            current_key_code = KEY_F;
            current_key_state = LIBINPUT_KEY_STATE_PRESSED;
            pending_li_event = LI_EVENT_KEY;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_NON_EVDEV_CHAR_PATH:
        if (now_ms >= 300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_SCAN_FAIL_FALLBACK:
        if (now_ms >= 2300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_MONITOR_REJECT_SKIP:
        if (polls == 2) {
            send_udev_event("event3", "/dev/input/event3", I2C_EVENT_SYSPATH, 1);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (now_ms >= 500) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_UDEV_NOT_KEYBOARD_LOG:
        if (now_ms >= 500) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_UDEV_PROBE_FAIL_LOG_ONCE:
        if (polls == 2) {
            active_i2c = true;
            event3_present = true;
            event3_device_syspath = I2C_DEVICE_SYSPATH;
            fail_event3_add = true;
            send_udev_event("event3", "/dev/input/event3", I2C_EVENT_SYSPATH, 0);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (now_ms >= 2400) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_SCAN_CLEAR_IDENTITY:
        if (polls == 1) {
            active_i2c = false;
            event3_present = false;
            pending_li_event = LI_EVENT_REMOVE;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (polls == 2) {
            active_spi = true;
            event4_present = true;
            event4_device_syspath = SPI_DEVICE_SYSPATH;
            send_udev_event("event4", "/dev/input/event4", SPI_EVENT_SYSPATH, 0);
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
        if (now_ms >= 2400) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_MONITOR_CLEAR_IDENTITY:
        if (polls == 1) {
            active_i2c = false;
            event3_present = false;
            pending_li_event = LI_EVENT_REMOVE;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (polls == 2) {
            send_udev_event("event3", "/dev/input/event3", I2C_EVENT_SYSPATH, 0);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (polls == 3) {
            active_spi = true;
            event4_present = true;
            event4_device_syspath = SPI_DEVICE_SYSPATH;
            send_udev_event("event4", "/dev/input/event4", SPI_EVENT_SYSPATH, 0);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (polls == 5) {
            current_key_code = KEY_F;
            current_key_state = LIBINPUT_KEY_STATE_PRESSED;
            pending_li_event = LI_EVENT_KEY;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 2400) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_SCAN_NOT_KEYBOARD_REJECT:
        if (now_ms >= 300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_UDEV_ONLY_RETRY_AFTER_FAIL:
    case SC_UDEV_ONLY_NOT_KEYBOARD_RETRY:
        if (polls == 2) {
            event4_present = true;
            event4_device_syspath = SPI_DEVICE_SYSPATH;
            if (scenario == SC_UDEV_ONLY_RETRY_AFTER_FAIL)
                fail_first_add = true;
            else
                fail_event4_not_keyboard_once = true;
            send_udev_event("event4", "/dev/input/event4", SPI_EVENT_SYSPATH, 0);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (attempts >= 1 && !udev_retry_ready) {
            udev_retry_ready = true;
            scan_entry_available = true;
            udev_sysname = "event4";
            udev_devnode = "/dev/input/event4";
            udev_syspath = SPI_EVENT_SYSPATH;
            udev_keyboard_property = 0;
        }
        if (attempts >= 2 && !probe_key_sent) {
            probe_key_sent = true;
            current_key_code = KEY_F;
            current_key_state = LIBINPUT_KEY_STATE_PRESSED;
            pending_li_event = LI_EVENT_KEY;
            fds[0].revents = POLLIN;
            return 1;
        }
        if (now_ms >= 4300) atomic_store(&keyboard_shutdown_requested, true);
        break;
    case SC_PROBE_CLEAR_IDENTITY:
        if (polls == 2) {
            active_i2c = true;
            event3_present = true;
            event3_device_syspath = I2C_DEVICE_SYSPATH;
            fail_event3_not_keyboard = true;
        }
        if (attempts >= 1 && !probe_spi_sent) {
            probe_spi_sent = true;
            event4_present = true;
            event4_device_syspath = SPI_DEVICE_SYSPATH;
            send_udev_event("event4", "/dev/input/event4", SPI_EVENT_SYSPATH, 0);
            if (nfds == 3) {
                fds[2].revents = POLLIN;
                return 1;
            }
        }
        if (added_path_count >= 2 && !probe_key_sent) {
            probe_key_sent = true;
            current_key_code = KEY_F;
            current_key_state = LIBINPUT_KEY_STATE_PRESSED;
            pending_li_event = LI_EVENT_KEY;
            fds[0].revents = POLLIN;
            return 1;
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
    {"spi_udev_only", SC_SPI_UDEV_ONLY},
    {"spi_scan_only", SC_SPI_SCAN_ONLY},
    {"explicit_custom_replug", SC_EXPLICIT_CUSTOM_REPLUG},
    {"custom_bypath_late", SC_CUSTOM_BYPATH_LATE},
    {"custom_bypath_replug", SC_CUSTOM_BYPATH_REPLUG},
    {"invalid_node_path", SC_INVALID_NODE_PATH},
    {"not_keyboard_fallback", SC_NOT_KEYBOARD_FALLBACK},
    {"init_input_env", SC_INIT_INPUT_ENV},
    {"builtin_retry_log_once", SC_BUILTIN_RETRY_LOG_ONCE},
    {"explicit_removed_missing", SC_EXPLICIT_REMOVED_MISSING},
    {"explicit_missing_i2c", SC_EXPLICIT_MISSING_I2C},
    {"retry_log_cycle", SC_RETRY_LOG_CYCLE},
    {"retry_log_cycle_udev", SC_RETRY_LOG_CYCLE_UDEV},
    {"open_error_reason", SC_OPEN_ERROR_REASON},
    {"udev_fail_late", SC_UDEV_FAIL_LATE},
    {"rejected_rescan", SC_REJECTED_RESCAN},
    {"not_keyboard_spi_nolink", SC_NOT_KEYBOARD_SPI_NOLINK},
    {"non_evdev_char_path", SC_NON_EVDEV_CHAR_PATH},
    {"scan_fail_fallback", SC_SCAN_FAIL_FALLBACK},
    {"monitor_reject_skip", SC_MONITOR_REJECT_SKIP},
    {"udev_not_keyboard_log", SC_UDEV_NOT_KEYBOARD_LOG},
    {"udev_probe_fail_log_once", SC_UDEV_PROBE_FAIL_LOG_ONCE},
    {"scan_clear_identity", SC_SCAN_CLEAR_IDENTITY},
    {"monitor_clear_identity", SC_MONITOR_CLEAR_IDENTITY},
    {"probe_clear_identity", SC_PROBE_CLEAR_IDENTITY},
    {"udev_only_retry_after_fail", SC_UDEV_ONLY_RETRY_AFTER_FAIL},
    {"udev_only_not_keyboard_retry", SC_UDEV_ONLY_NOT_KEYBOARD_RETRY},
    {"scan_not_keyboard_reject", SC_SCAN_NOT_KEYBOARD_REJECT},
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
    char actual[PATH_MAX];
    assert(resolve_device_syspath("/dev/input/event3", actual, sizeof(actual)));
    assert(syspath_matches_marker(actual, marker));
    event3_device_syspath = I2C_REPLUG_DEVICE_SYSPATH;
    assert(resolve_device_syspath("/dev/input/event3", actual, sizeof(actual)));
    assert(syspath_matches_marker(actual, marker));
    event3_device_syspath = USB3_DEVICE_SYSPATH;
    assert(resolve_device_syspath("/dev/input/event3", actual, sizeof(actual)));
    assert(!syspath_matches_marker(actual, marker));

    assert(!device_node_is_character_device("/tmp"));
    assert(device_node_is_character_device("/dev/null"));
    assert(device_node_is_event_device("/dev/input/event3"));
    assert(!device_node_is_event_device("/dev/null"));
    assert(!device_node_is_event_device("/dev/zero"));
    assert(!syspath_matches_marker("/sys/devices/platform/soc/3f804000.i2c/i2c-10",
                                   "/sys/devices/platform/soc/3f804000.i2c/i2c-1"));
    assert(strcmp(builtin_add_failure_reason(ENODEV), "not a character device") == 0);
    assert(strcmp(builtin_add_failure_reason(EACCES), strerror(EACCES)) == 0);

    scenario = SC_FIRST_FAIL;
    event3_is_external = false;
    snprintf(last_added_path, sizeof(last_added_path), "/dev/input/event3");
    assert(strcmp(keyboard_device_log_tag(PTR(libinput_device), true), " [tca8418]") == 0);
    assert(strcmp(keyboard_device_log_tag(PTR(libinput_device), false), " [tca8418]") == 0);
    scenario = SC_SPI_MARKER;
    assert(strcmp(keyboard_device_log_tag(PTR(libinput_device), true), " [builtin]") == 0);
    assert(strcmp(keyboard_device_log_tag(PTR(libinput_device), false), "") == 0);
    snprintf(last_added_path, sizeof(last_added_path), "/dev/input/event5");
    assert(strcmp(keyboard_device_log_tag(PTR(libinput_device), true), " [builtin]") == 0);
    assert(strcmp(keyboard_device_log_tag(PTR(libinput_device), false), "") == 0);

    int out[2];
    assert(pipe(out) == 0);
    const int saved = dup(STDERR_FILENO);
    assert(saved >= 0);
    assert(dup2(out[1], STDERR_FILENO) >= 0);
    last_restricted_open_errno = 0;
    errno = 0;
    const int fd = open_restricted("/definitely/missing/keyboard-node",
                                   O_RDONLY | O_NONBLOCK, NULL);
    const int open_errno = last_restricted_open_errno;
    fflush(stderr);
    assert(dup2(saved, STDERR_FILENO) >= 0);
    close(saved);
    close(out[1]);
    char discarded[32];
    const ssize_t discarded_bytes = read(out[0], discarded, sizeof(discarded));
    close(out[0]);
    assert(fd < 0);
    assert(open_errno == ENOENT);
    assert(discarded_bytes == 0);
}

static void test_init_input_env(void)
{
    active_i2c = true;
    event3_present = true;
    unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
    unsetenv("LV_LINUX_KEYBOARD_DEVICE");
    cp0_keyboard_device_clear_rejected_candidates();

    keyboard_thread_lifecycle = (cp0_keyboard_thread_lifecycle_t){0};
    mock_thread_creates = 0;
    mock_thread_arg = NULL;
    mock_thread_start = NULL;
    init_input();
    assert(mock_thread_creates == 1);
    assert(mock_thread_start == keyboard_read_thread);
    assert(getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == NULL);
    assert(getenv("LV_LINUX_KEYBOARD_DEVICE") == NULL);
    assert(mock_thread_arg != NULL && strcmp(mock_thread_arg, I2C_KEYBOARD_PATH) == 0);
    free(mock_thread_arg);
    mock_thread_arg = NULL;

    setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "", 1);
    setenv("LV_LINUX_KEYBOARD_DEVICE", "/dev/custom-lv", 1);
    keyboard_thread_lifecycle = (cp0_keyboard_thread_lifecycle_t){0};
    mock_thread_creates = 0;
    init_input();
    assert(mock_thread_creates == 1);
    assert(mock_thread_arg != NULL && strcmp(mock_thread_arg, "/dev/custom-lv") == 0);
    free(mock_thread_arg);
    mock_thread_arg = NULL;
    assert(getenv("LV_LINUX_KEYBOARD_DEVICE") != NULL);
    assert(strcmp(getenv("LV_LINUX_KEYBOARD_DEVICE"), "/dev/custom-lv") == 0);

    setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/custom-app", 1);
    setenv("LV_LINUX_KEYBOARD_DEVICE", "/dev/custom-lv", 1);
    keyboard_thread_lifecycle = (cp0_keyboard_thread_lifecycle_t){0};
    mock_thread_creates = 0;
    init_input();
    assert(mock_thread_creates == 1);
    assert(mock_thread_arg != NULL && strcmp(mock_thread_arg, "/dev/custom-app") == 0);
    free(mock_thread_arg);
    mock_thread_arg = NULL;

    unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
    unsetenv("LV_LINUX_KEYBOARD_DEVICE");
    active_i2c = false;
    active_spi = false;
    event3_present = false;
    keyboard_thread_lifecycle = (cp0_keyboard_thread_lifecycle_t){0};
    mock_thread_creates = 0;
    init_input();
    assert(mock_thread_creates == 1);
    assert(mock_thread_arg == NULL);
    assert(getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == NULL);
    assert(getenv("LV_LINUX_KEYBOARD_DEVICE") == NULL);

    setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "", 1);
    setenv("LV_LINUX_KEYBOARD_DEVICE", "", 1);
    keyboard_thread_lifecycle = (cp0_keyboard_thread_lifecycle_t){0};
    mock_thread_creates = 0;
    init_input();
    assert(mock_thread_creates == 1);
    assert(mock_thread_arg == NULL);
    assert(getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == NULL);
    assert(getenv("LV_LINUX_KEYBOARD_DEVICE") == NULL);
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
    if (scenario == SC_INIT_INPUT_ENV) {
        test_init_input_env();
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
        event4_present = false;
        event4_device_syspath = CUSTOM_DEVICE_SYSPATH;
        event4_is_external = true;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", CUSTOM_BYPATH_PATH, 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, CUSTOM_BYPATH_PATH) == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_SPI_UDEV_ONLY) {
        arg = NULL;
    } else if (scenario == SC_SPI_SCAN_ONLY) {
        event4_present = true;
        event4_device_syspath = SPI_DEVICE_SYSPATH;
        scan_entry_available = true;
        udev_sysname = "event4";
        udev_devnode = "/dev/input/event4";
        udev_syspath = SPI_EVENT_SYSPATH;
        udev_keyboard_property = 0;
        arg = NULL;
    } else if (scenario == SC_EXPLICIT_CUSTOM_REPLUG) {
        event3_present = true;
        event3_device_syspath = CUSTOM_DEVICE_SYSPATH;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_CUSTOM_BYPATH_LATE || scenario == SC_CUSTOM_BYPATH_REPLUG) {
        active_custom = scenario == SC_CUSTOM_BYPATH_REPLUG;
        event4_present = active_custom;
        event3_present = true;
        active_i2c = true;
        scan_entry_available = true;
        udev_sysname = "event3";
        udev_devnode = "/dev/input/event3";
        udev_syspath = I2C_EVENT_SYSPATH;
        udev_keyboard_property = 0;
        event4_device_syspath = CUSTOM_DEVICE_SYSPATH;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", CUSTOM_BYPATH_PATH, 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, CUSTOM_BYPATH_PATH) == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_INVALID_NODE_PATH) {
        event3_present = true;
        event3_invalid_node = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_NOT_KEYBOARD_FALLBACK) {
        active_i2c = true;
        active_spi = true;
        event3_present = true;
        event4_present = true;
        fail_event3_not_keyboard = true;
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, I2C_KEYBOARD_PATH) == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_BUILTIN_RETRY_LOG_ONCE) {
        event3_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        fail_event3_add = true;
        scan_entry_available = true;
        udev_sysname = "event3";
        udev_devnode = "/dev/input/event3";
        udev_syspath = I2C_EVENT_SYSPATH;
        udev_keyboard_property = 0;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_EXPLICIT_REMOVED_MISSING) {
        event3_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_EXPLICIT_MISSING_I2C) {
        event5_present = false;
        event5_device_syspath = I2C_DEVICE_SYSPATH;
        event3_present = true;
        active_i2c = true;
        scan_entry_available = true;
        udev_sysname = "event3";
        udev_devnode = "/dev/input/event3";
        udev_syspath = I2C_EVENT_SYSPATH;
        udev_keyboard_property = 0;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event5", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event5") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_RETRY_LOG_CYCLE) {
        event3_present = false;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_RETRY_LOG_CYCLE_UDEV) {
        event3_present = false;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", I2C_KEYBOARD_PATH, 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, I2C_KEYBOARD_PATH) == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_OPEN_ERROR_REASON) {
        event3_present = true;
        fail_event3_open = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/event3", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/input/event3") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_UDEV_FAIL_LATE) {
        arg = NULL;
    } else if (scenario == SC_REJECTED_RESCAN) {
        active_i2c = true;
        active_spi = true;
        event3_present = true;
        event4_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        event4_device_syspath = SPI_DEVICE_SYSPATH;
        fail_event3_add = true;
        scan_entry_available = true;
        udev_sysname = "event3";
        udev_devnode = "/dev/input/event3";
        udev_syspath = I2C_EVENT_SYSPATH;
        udev_keyboard_property = 0;
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, I2C_KEYBOARD_PATH) == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_NOT_KEYBOARD_SPI_NOLINK) {
        active_i2c = true;
        active_spi = false;
        event3_present = true;
        event4_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        event4_device_syspath = SPI_DEVICE_SYSPATH;
        fail_event3_not_keyboard = true;
        scan_entry_available = true;
        udev_sysname = "event4";
        udev_devnode = "/dev/input/event4";
        udev_syspath = SPI_EVENT_SYSPATH;
        udev_keyboard_property = 0;
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, I2C_KEYBOARD_PATH) == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_NON_EVDEV_CHAR_PATH) {
        setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/null", 1);
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, "/dev/null") == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_SCAN_FAIL_FALLBACK) {
        active_i2c = true;
        active_spi = true;
        event3_present = true;
        event4_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        event4_device_syspath = SPI_DEVICE_SYSPATH;
        fail_event3_add = true;
        scan_entry_available = true;
        udev_sysname = "event3";
        udev_devnode = "/dev/input/event3";
        udev_syspath = I2C_EVENT_SYSPATH;
        udev_keyboard_property = 0;
        arg = NULL;
    } else if (scenario == SC_MONITOR_REJECT_SKIP) {
        active_i2c = true;
        active_spi = true;
        event3_present = true;
        event4_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        event4_device_syspath = SPI_DEVICE_SYSPATH;
        fail_event3_add = true;
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, I2C_KEYBOARD_PATH) == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_UDEV_NOT_KEYBOARD_LOG) {
        event3_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        fail_event3_not_keyboard = true;
        scan_entry_available = true;
        udev_sysname = "event3";
        udev_devnode = "/dev/input/event3";
        udev_syspath = I2C_EVENT_SYSPATH;
        udev_keyboard_property = 0;
        arg = NULL;
    } else if (scenario == SC_UDEV_PROBE_FAIL_LOG_ONCE) {
        arg = NULL;
    } else if (scenario == SC_SCAN_CLEAR_IDENTITY) {
        active_i2c = true;
        event3_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        scan_entry_available = true;
        udev_sysname = "event3";
        udev_devnode = "/dev/input/event3";
        udev_syspath = I2C_EVENT_SYSPATH;
        udev_keyboard_property = 0;
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, I2C_KEYBOARD_PATH) == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_MONITOR_CLEAR_IDENTITY) {
        active_i2c = true;
        event3_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        const char *resolved = cp0_keyboard_device_resolve();
        assert(resolved != NULL && strcmp(resolved, I2C_KEYBOARD_PATH) == 0);
        arg = strdup(resolved);
    } else if (scenario == SC_SCAN_NOT_KEYBOARD_REJECT) {
        event3_present = true;
        event3_device_syspath = I2C_DEVICE_SYSPATH;
        fail_event3_not_keyboard = true;
        scan_entry_available = true;
        udev_sysname = "event3";
        udev_devnode = "/dev/input/event3";
        udev_syspath = I2C_EVENT_SYSPATH;
        udev_keyboard_property = 0;
        arg = NULL;
    } else if (scenario == SC_PROBE_CLEAR_IDENTITY ||
               scenario == SC_UDEV_ONLY_RETRY_AFTER_FAIL ||
               scenario == SC_UDEV_ONLY_NOT_KEYBOARD_RETRY) {
        arg = NULL;
    }

    int log_pipe[2] = {-1, -1};
    int saved_stdout = -1;
    const bool capture_stdout =
        scenario == SC_BUILTIN_RETRY_LOG_ONCE || scenario == SC_EXPLICIT_REMOVED_MISSING ||
        scenario == SC_EXPLICIT_PASSIVE || scenario == SC_SPI_SCAN_ONLY ||
        scenario == SC_RETRY_LOG_CYCLE || scenario == SC_RETRY_LOG_CYCLE_UDEV ||
        scenario == SC_OPEN_ERROR_REASON || scenario == SC_UDEV_FAIL_LATE ||
        scenario == SC_REJECTED_RESCAN || scenario == SC_NON_EVDEV_CHAR_PATH ||
        scenario == SC_EXPLICIT_MISSING_HIJACK || scenario == SC_UDEV_NOT_KEYBOARD_LOG ||
        scenario == SC_UDEV_PROBE_FAIL_LOG_ONCE;
    if (capture_stdout) {
        assert(pipe(log_pipe) == 0);
        saved_stdout = dup(STDOUT_FILENO);
        assert(saved_stdout >= 0);
        assert(dup2(log_pipe[1], STDOUT_FILENO) >= 0);
        close(log_pipe[1]);
    }
    keyboard_read_thread(arg);
    if (capture_stdout) {
        fflush(stdout);
        assert(dup2(saved_stdout, STDOUT_FILENO) >= 0);
        close(saved_stdout);
        char log_text[8192];
        ssize_t used = 0;
        for (;;) {
            const ssize_t got = read(log_pipe[0], log_text + used,
                                     sizeof(log_text) - 1 - (size_t)used);
            if (got <= 0) break;
            used += got;
            if ((size_t)used >= sizeof(log_text) - 1) break;
        }
        close(log_pipe[0]);
        log_text[used] = '\0';
        int failed_lines = 0;
        int mismatch_lines = 0;
        int not_keyboard_lines = 0;
        const char *cursor = log_text;
        while ((cursor = strstr(cursor, "failed to add")) != NULL) {
            ++failed_lines;
            cursor += strlen("failed to add");
        }
        cursor = log_text;
        while ((cursor = strstr(cursor, "does not match")) != NULL) {
            ++mismatch_lines;
            cursor += strlen("does not match");
        }
        cursor = log_text;
        while ((cursor = strstr(cursor, "is not a keyboard device")) != NULL) {
            ++not_keyboard_lines;
            cursor += strlen("is not a keyboard device");
        }
        if (scenario == SC_BUILTIN_RETRY_LOG_ONCE) {
            assert(failed_lines == 1);
            assert(attempts >= 2);
        } else if (scenario == SC_EXPLICIT_REMOVED_MISSING) {
            assert(failed_lines == 1);
            assert(mismatch_lines == 0);
            assert(strstr(log_text, "device node does not exist") != NULL);
            assert(attempts == 1);
        } else if (scenario == SC_EXPLICIT_PASSIVE) {
            assert(failed_lines == 0);
            assert(mismatch_lines == 1);
        } else if (scenario == SC_SPI_SCAN_ONLY) {
            assert(strstr(log_text, "built-in: event4") != NULL);
        } else if (scenario == SC_RETRY_LOG_CYCLE) {
            assert(failed_lines == 2);
        } else if (scenario == SC_RETRY_LOG_CYCLE_UDEV) {
            assert(failed_lines == 2);
        } else if (scenario == SC_OPEN_ERROR_REASON) {
            assert(failed_lines == 1);
            assert(strstr(log_text, "device node does not exist") != NULL);
            assert(strstr(log_text, "root permissions") == NULL);
        } else if (scenario == SC_UDEV_FAIL_LATE || scenario == SC_REJECTED_RESCAN) {
            assert(failed_lines == 1);
        } else if (scenario == SC_NON_EVDEV_CHAR_PATH) {
            assert(failed_lines == 1);
            assert(strstr(log_text, "Inappropriate ioctl for device") != NULL);
            assert(strstr(log_text, "root permissions") == NULL);
        } else if (scenario == SC_EXPLICIT_MISSING_HIJACK) {
            assert(failed_lines == 1);
            assert(mismatch_lines == 1);
            assert(strstr(log_text, "device node does not exist") != NULL);
        } else if (scenario == SC_UDEV_NOT_KEYBOARD_LOG) {
            assert(not_keyboard_lines == 1);
            assert(failed_lines == 0);
            assert(strstr(log_text, I2C_KEYBOARD_PATH) != NULL);
        } else if (scenario == SC_UDEV_PROBE_FAIL_LOG_ONCE) {
            assert(failed_lines == 1);
        }
    }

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
        assert(strcmp(after, SPI_KEYBOARD_PATH) == 0);
    } else if (scenario == SC_PROBE_ADD_FAIL_FALLBACK) {
        assert(attempts == 2);
        assert(added == 1);
        assert(added_path_count == 1);
        assert(strstr(added_paths[0], "event4") != NULL);
        assert(add_time_ms == 4000);
        assert(external_added == 0);
    } else if (scenario == SC_SPI_UDEV_ONLY) {
        assert(attempts == 1);
        assert(added == 1);
        assert(external_added == 0);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_SPI_SCAN_ONLY) {
        assert(attempts == 1);
        assert(added == 1);
        assert(external_added == 0);
        assert(monitor_active_before_shutdown == 0);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_EXPLICIT_CUSTOM_REPLUG) {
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
    } else if (scenario == SC_CUSTOM_BYPATH_LATE) {
        assert(attempts == 1);
        assert(added == 1);
        assert(added_path_count == 1);
        assert(strstr(added_paths[0], "event4") != NULL);
        assert(add_time_ms == 2000);
        assert(external_added == 0);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_CUSTOM_BYPATH_REPLUG) {
        assert(attempts == 2);
        assert(added == 2);
        assert(added_path_count == 2);
        assert(strstr(added_paths[0], "event4") != NULL);
        assert(strstr(added_paths[1], "event4") != NULL);
        assert(external_added == 0);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_INVALID_NODE_PATH) {
        assert(attempts == 0);
        assert(added == 0);
        assert(external_added == 0);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_NOT_KEYBOARD_FALLBACK) {
        assert(attempts == 2);
        assert(added == 2);
        assert(added_path_count == 2);
        assert(strstr(added_paths[0], "event3") != NULL);
        assert(strstr(added_paths[1], "event4") != NULL);
        assert(external_added == 0);
    } else if (scenario == SC_BUILTIN_RETRY_LOG_ONCE) {
        assert(attempts >= 2);
        assert(added == 0);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_EXPLICIT_REMOVED_MISSING) {
        assert(attempts == 1);
        assert(added == 1);
        assert(external_added == 0);
    } else if (scenario == SC_EXPLICIT_MISSING_I2C) {
        assert(attempts == 1);
        assert(added == 1);
        assert(added_path_count == 1);
        assert(strstr(added_paths[0], "event5") != NULL);
        assert(add_time_ms == 2000);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_RETRY_LOG_CYCLE) {
        assert(attempts == 1);
        assert(added == 1);
        assert(external_added == 0);
    } else if (scenario == SC_RETRY_LOG_CYCLE_UDEV) {
        assert(attempts == 1);
        assert(added == 1);
        assert(external_added == 0);
    } else if (scenario == SC_OPEN_ERROR_REASON) {
        assert(attempts >= 1);
        assert(added == 0);
        assert(external_added == 0);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_UDEV_FAIL_LATE) {
        assert(attempts == 2);
        assert(added == 1);
        assert(added_path_count == 1);
        assert(strstr(added_paths[0], "event4") != NULL);
        assert(add_time_ms == 2000);
        assert(external_added == 0);
    } else if (scenario == SC_REJECTED_RESCAN) {
        assert(attempts == 2);
        assert(added == 1);
        assert(added_path_count == 1);
        assert(strstr(added_paths[0], "event4") != NULL);
        assert(add_time_ms == 0);
        assert(external_added == 0);
    } else if (scenario == SC_NOT_KEYBOARD_SPI_NOLINK) {
        assert(attempts == 2);
        assert(added_path_count == 2);
        assert(strstr(added_paths[0], "event3") != NULL);
        assert(strstr(added_paths[1], "event4") != NULL);
        assert(add_time_ms == 0);
        assert(external_added == 0);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->key_code == KEY_F);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_NON_EVDEV_CHAR_PATH) {
        assert(attempts == 0);
        assert(added == 0);
        assert(external_added == 0);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_SCAN_FAIL_FALLBACK) {
        assert(attempts == 2);
        assert(added == 1);
        assert(added_path_count == 1);
        assert(strstr(added_paths[0], "event4") != NULL);
        assert(add_time_ms == 0);
        assert(external_added == 0);
    } else if (scenario == SC_MONITOR_REJECT_SKIP) {
        assert(attempts == 2);
        assert(added == 1);
        assert(added_path_count == 1);
        assert(strstr(added_paths[0], "event4") != NULL);
        assert(external_added == 0);
    } else if (scenario == SC_UDEV_NOT_KEYBOARD_LOG) {
        assert(attempts >= 2);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_UDEV_PROBE_FAIL_LOG_ONCE) {
        assert(attempts >= 2);
        assert(added == 0);
    } else if (scenario == SC_SCAN_CLEAR_IDENTITY) {
        assert(added_path_count == 2);
        assert(strstr(added_paths[1], "event4") != NULL);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
    } else if (scenario == SC_MONITOR_CLEAR_IDENTITY) {
        assert(added_path_count == 2);
        assert(strstr(added_paths[1], "event4") != NULL);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
    } else if (scenario == SC_PROBE_CLEAR_IDENTITY) {
        assert(attempts == 2);
        assert(added == 2);
        assert(added_path_count == 2);
        assert(strstr(added_paths[1], "event4") != NULL);
        assert(cp0_keyboard_device_candidate_is_rejected(I2C_KEYBOARD_PATH));
        assert(external_added == 0);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_SCAN_NOT_KEYBOARD_REJECT) {
        assert(attempts >= 2);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_UDEV_ONLY_RETRY_AFTER_FAIL) {
        assert(attempts == 2);
        assert(added == 1);
        assert(added_path_count == 1);
        assert(strstr(added_paths[0], "event4") != NULL);
        assert(add_time_ms == 2000);
        assert(external_added == 0);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    } else if (scenario == SC_UDEV_ONLY_NOT_KEYBOARD_RETRY) {
        assert(attempts == 2);
        assert(added == 2);
        assert(added_path_count == 2);
        assert(strstr(added_paths[1], "event4") != NULL);
        assert(external_added == 0);
        struct key_item *item = cp0_keyboard_queue_pop();
        assert(item != NULL);
        assert(item->builtin);
        assert(item->semantic_key == KEY_UP);
        free(item);
        assert(cp0_keyboard_queue_pop() == NULL);
    }
    return 0;
}
