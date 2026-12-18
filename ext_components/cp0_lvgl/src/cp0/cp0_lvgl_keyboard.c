/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#ifdef __linux__
#include <poll.h>
#include <locale.h>
#endif
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <time.h>
#ifdef __linux__
#include <limits.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <libudev.h>
#include <linux/input.h>
#include <libinput.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>
#else
#include "input_keys.h"
#endif
#include "cp0_lvgl_app.h"
#include "cp0_keyboard_keymap.h"
#include "cp0_keyboard_device.h"
#include "cp0_keyboard_navigation_contract.h"
#include "cp0_keyboard_device_policy.h"
#include "cp0_keyboard_hotplug_policy.h"
#include "cp0_keyboard_lvgl_input.h"
#include "../cp0_keyboard_thread_lifecycle.h"
#include "../cp0_keyboard_queue.h"
#include "cp0_esc_state.h"
#include "../cp0_keyboard_text.h"
#include "keyboard_input.h"
#include "lvgl/lvgl.h"
#include "../../../../SDK/components/utilities/include/sample_log.h"

#undef SLOGD
#define SLOGD(...) do { } while (0)

/* ============================================================
 *  Global queue
 * ============================================================ */
struct keyboard_queue_t keyboard_queue;
pthread_mutex_t keyboard_mutex = PTHREAD_MUTEX_INITIALIZER;
volatile int LVGL_RUN_FLAGE = 1;
volatile uint32_t LV_EVENT_KEYBOARD;

static atomic_bool keyboard_paused_flag = false;
static atomic_bool keyboard_resume_reset_requested = false;
static atomic_uint_fast64_t keyboard_pause_discard_before_us = 0;
static atomic_bool keyboard_shutdown_requested = false;
static uint64_t monotonic_ms(void);
static uint64_t monotonic_us(void);
static pthread_t keyboard_read_thread_id;
static cp0_keyboard_thread_lifecycle_t keyboard_thread_lifecycle = {0};
static pthread_mutex_t keyboard_thread_mutex = PTHREAD_MUTEX_INITIALIZER;
#ifdef __linux__
void keyboard_pause(void) {
    atomic_store_explicit(&keyboard_paused_flag, true, memory_order_release);
    cp0_esc_state_reset();
    SLOGI("[KBD] keyboard_pause()");
}
void keyboard_resume(void) {
    cp0_keyboard_queue_clear();
    atomic_store_explicit(&keyboard_pause_discard_before_us,
                          monotonic_us(), memory_order_release);
    atomic_store_explicit(&keyboard_resume_reset_requested, true, memory_order_release);
    atomic_store_explicit(&keyboard_paused_flag, false, memory_order_release);
    SLOGI("[KBD] keyboard_resume()");
}
#else
void keyboard_pause(void) {
    atomic_store_explicit(&keyboard_paused_flag, true, memory_order_release);
}
void keyboard_resume(void) {
    atomic_store_explicit(&keyboard_paused_flag, false, memory_order_release);
}
#endif

/* ============================================================
 *  Debug: key_state name
 * ============================================================ */
const char *kbd_state_name(int state)
{
    switch (state) {
    case 0:  return "UP";
    case 1:  return "DOWN";
    case 2:  return "REPEAT";
    default: return "???";
    }
}

/* ============================================================
 *  Debug: dump all ASCII printable + letter + digit mappings once
 *  Call on startup so we can see how each key_code maps to utf8.
 * ============================================================ */
#ifdef __linux__
void kbd_dump_keymap_table(void)
{
    /* Linux evdev KEY_* values we care about: 2..53 covers 1..0 qwerty zxcvbnm */
    static const struct { uint32_t code; const char *name; } keys[] = {
        {KEY_1,"1"},{KEY_2,"2"},{KEY_3,"3"},{KEY_4,"4"},{KEY_5,"5"},
        {KEY_6,"6"},{KEY_7,"7"},{KEY_8,"8"},{KEY_9,"9"},{KEY_0,"0"},
        {KEY_Q,"q"},{KEY_W,"w"},{KEY_E,"e"},{KEY_R,"r"},{KEY_T,"t"},
        {KEY_Y,"y"},{KEY_U,"u"},{KEY_I,"i"},{KEY_O,"o"},{KEY_P,"p"},
        {KEY_A,"a"},{KEY_S,"s"},{KEY_D,"d"},{KEY_F,"f"},{KEY_G,"g"},
        {KEY_H,"h"},{KEY_J,"j"},{KEY_K,"k"},{KEY_L,"l"},
        {KEY_Z,"z"},{KEY_X,"x"},{KEY_C,"c"},{KEY_V,"v"},{KEY_B,"b"},
        {KEY_N,"n"},{KEY_M,"m"},
        {KEY_MINUS,"-"},{KEY_EQUAL,"="},{KEY_LEFTBRACE,"["},{KEY_RIGHTBRACE,"]"},
        {KEY_SEMICOLON,";"},{KEY_APOSTROPHE,"'"},{KEY_GRAVE,"`"},
        {KEY_BACKSLASH,"\\"},{KEY_COMMA,","},{KEY_DOT,"."},{KEY_SLASH,"/"},
        {KEY_SPACE,"SPACE"},{KEY_ENTER,"ENTER"},{KEY_ESC,"ESC"},
        {KEY_BACKSPACE,"BS"},{KEY_TAB,"TAB"},
        {KEY_UP,"UP"},{KEY_DOWN,"DOWN"},{KEY_LEFT,"LEFT"},{KEY_RIGHT,"RIGHT"},
        {KEY_HOME,"HOME"},{KEY_END,"END"},{KEY_DELETE,"DEL"},{KEY_INSERT,"INS"},
        {KEY_LEFTSHIFT,"LSHIFT"},{KEY_LEFTCTRL,"LCTRL"},{KEY_LEFTALT,"LALT"},
    };
    SLOGD("[KBD] ==== evdev key_code -> label table ====");
    for (size_t i = 0; i < sizeof(keys)/sizeof(keys[0]); i++) {
        SLOGD("[KBD]   code=%3u  %s", keys[i].code, keys[i].name);
    }
    SLOGD("[KBD] ==== end ====");
    fflush(stdout);
}
#else
void kbd_dump_keymap_table(void) {}
#endif

/* ============================================================
 *  Parameters
 * ============================================================ */
#define EVDEV_KEYCODE_OFFSET   8
#define REPEAT_RATE_MS        50   /* interval between subsequent repeats */

static atomic_int keyboard_input_context = KBD_INPUT_CONTEXT_NAVIGATION;
static atomic_uint keyboard_input_context_generation = 1;

void cp0_keyboard_set_input_context(cp0_keyboard_input_context_t context)
{
    if (context < KBD_INPUT_CONTEXT_NAVIGATION || context > KBD_INPUT_CONTEXT_GAME)
        context = KBD_INPUT_CONTEXT_NAVIGATION;
    const int previous = atomic_exchange_explicit(
        &keyboard_input_context, context, memory_order_acq_rel);
    if (previous != context)
        atomic_fetch_add_explicit(
            &keyboard_input_context_generation, 1, memory_order_release);
}

cp0_keyboard_input_context_t cp0_keyboard_get_input_context(void)
{
    return (cp0_keyboard_input_context_t)atomic_load_explicit(
        &keyboard_input_context, memory_order_acquire);
}

/* ============================================================
 *  libinput open/close callbacks
 * ============================================================ */
static int last_restricted_open_errno;

static int open_restricted(const char *path, int flags, void *user_data) {
    (void)user_data;
    int fd = open(path, flags);
    if (fd < 0) {
        last_restricted_open_errno = errno;
        return -errno;
    }
    /* Keyboard grabbing is intentionally disabled so other programs can read
     * the same input device while APPLaunch is running.
     *
     * if (ioctl(fd, EVIOCGRAB, 1) < 0 && errno != EBUSY) {
     *     fprintf(stderr, "[KBD] EVIOCGRAB %s failed: %s\n", path, strerror(errno));
     * }
     */
    return fd;
}
static void close_restricted(int fd, void *user_data) { (void)user_data; close(fd); }
static const struct libinput_interface interface = {
    .open_restricted  = open_restricted,
    .close_restricted = close_restricted,
};

/* ============================================================
 *  Keyboard context
 * ============================================================ */
#define MAX_TRACKED_KEYBOARDS CP0_KEYBOARD_MAX_TRACKED_DEVICES
#define KBD_PRESSED_KEY_BYTES ((KEY_MAX + 8) / 8)

struct tracked_kbd_dev {
    struct libinput_device *dev;
    char devnode[128];
    char sysname[64];
    char syspath[512];
    bool builtin;
    bool esc_pressed;
    unsigned char pressed_keys[KBD_PRESSED_KEY_BYTES];
};

struct builtin_error_log {
    char paths[4][PATH_MAX];
    size_t count;
};

static void builtin_error_log_reset(struct builtin_error_log *log)
{
    if (log != NULL) log->count = 0;
}

struct kbd_ctx {
    struct libinput        *li;
    struct libinput_device *dev;
    struct libinput_device *repeat_dev;
    struct tracked_kbd_dev  devices[MAX_TRACKED_KEYBOARDS];
    size_t                  device_count;
    char                    builtin_sysname[64];
    char                    builtin_syspath_marker[512];
    struct builtin_error_log *error_log;
    int                     last_open_errno;
    bool                    explicit_override;
    bool                    builtin_identity_established;
    bool                    external_enabled;
    bool                    rescan_pending;
    uint64_t                rescan_at_ms;
    bool                    rescan_on_remove;
    unsigned                hotplug_retry_attempts;
    unsigned char           discarded_press[KEY_MAX + 1];

    struct xkb_context        *ctx;
    struct xkb_keymap         *keymap;
    struct xkb_state          *state;
    struct xkb_compose_table  *compose_table;
    struct xkb_compose_state  *compose_state;

    /* key repeat */
    int      repeat_fd;
    bool     repeating;
    bool     repeat_builtin;
    struct key_item repeat_template;   /* save the last pressed key for repeat copies */
    bool fn_pressed;
    uint64_t fn_pressed_at_ms;
    unsigned int input_context_generation;
};

static uint64_t monotonic_ms(void)
{
    struct timespec now = {0};
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}

static uint64_t monotonic_us(void)
{
    struct timespec now = {0};
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (uint64_t)now.tv_sec * 1000000u + (uint64_t)now.tv_nsec / 1000u;
}

static void recover_stale_fn(struct kbd_ctx *kc)
{
    const unsigned int generation = atomic_load_explicit(
        &keyboard_input_context_generation, memory_order_acquire);
    const uint64_t now = monotonic_ms();
    if (kc->input_context_generation != generation ||
        (kc->fn_pressed && now - kc->fn_pressed_at_ms >= 10000u)) {
        kc->fn_pressed = false;
        kc->input_context_generation = generation;
    }
}

/* ============================================================
 *  xkbcommon log callback
 * ============================================================ */
static void uxkb_log(struct xkb_context *ctx, enum xkb_log_level level,
                     const char *fmt, va_list args)
{
    (void)ctx; (void)level;
    vfprintf(stderr, fmt, args);
}

/* ============================================================
 *  modifier bitmask
 * ============================================================ */
static uint32_t get_mods(struct xkb_state *state) {
    uint32_t m = 0;
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0)
        m |= KBD_MOD_SHIFT;
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0)
        m |= KBD_MOD_CTRL;
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0)
        m |= KBD_MOD_ALT;
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0)
        m |= KBD_MOD_LOGO;
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_EFFECTIVE) > 0)
        m |= KBD_MOD_CAPS;
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_NUM, XKB_STATE_MODS_EFFECTIVE) > 0)
        m |= KBD_MOD_NUM;
    return m;
}

static void canonicalize_devnode(const char *path, char *out, size_t out_size)
{
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!path || path[0] == '\0') return;
    char resolved[PATH_MAX];
    const char *target = realpath(path, resolved) ? resolved : path;
    snprintf(out, out_size, "%s", target);
}

static void resolve_builtin_sysname(const char *device_path, char *out, size_t out_size)
{
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!device_path || device_path[0] == '\0') return;
    char resolved[PATH_MAX];
    if (!realpath(device_path, resolved))
        return;
    const char *base = strrchr(resolved, '/');
    const char *name = base ? base + 1 : resolved;
    if (strncmp(name, "event", 5) != 0)
        return;
    snprintf(out, out_size, "%s", name);
}

static bool resolve_device_syspath(const char *device_path, char *out, size_t out_size)
{
    if (!device_path || !out || out_size == 0) return false;
    out[0] = '\0';
    char resolved[PATH_MAX];
    const char *target = realpath(device_path, resolved) ? resolved : device_path;
    const char *base = strrchr(target, '/');
    const char *name = base ? base + 1 : target;
    if (strncmp(name, "event", 5) != 0) return false;
    char class_path[PATH_MAX];
    const int written = snprintf(class_path, sizeof(class_path),
                                 "/sys/class/input/%s/device", name);
    if (written <= 0 || (size_t)written >= sizeof(class_path)) return false;
    if (!realpath(class_path, resolved)) return false;
    snprintf(out, out_size, "%s", resolved);
    return out[0] != '\0';
}

static void trim_input_instance_suffix(char *path)
{
    if (!path || path[0] == '\0') return;
    char *suffix = NULL;
    char *search = path;
    while ((search = strstr(search, "/input/input")) != NULL) {
        const char *digits = search + strlen("/input/input");
        const char *cursor = digits;
        while (*cursor >= '0' && *cursor <= '9') ++cursor;
        if (cursor != digits && *cursor == '\0') suffix = search;
        ++search;
    }
    if (suffix != NULL) *suffix = '\0';
}

static bool syspath_matches_marker(const char *actual, const char *marker)
{
    if (!actual || !marker || marker[0] == '\0') return false;
    if (marker[0] != '/') return strstr(actual, marker) != NULL;
    const size_t length = strlen(marker);
    return strncmp(actual, marker, length) == 0 &&
           (actual[length] == '\0' || actual[length] == '/');
}

static void resolve_builtin_syspath_marker(const char *device_path, char *out, size_t out_size)
{
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!device_path) return;
    const char *by_path = strstr(device_path, "/by-path/");
    if (!by_path) {
        char resolved[PATH_MAX];
        if (!resolve_device_syspath(device_path, resolved, sizeof(resolved))) return;
        trim_input_instance_suffix(resolved);
        snprintf(out, out_size, "%s", resolved);
        return;
    }
    const char *name = by_path + strlen("/by-path/");
    const char *suffix = strstr(name, "-event");
    size_t length = suffix ? (size_t)(suffix - name) : strlen(name);
    static const char platform_prefix[] = "platform-";
    const size_t prefix_length = sizeof(platform_prefix) - 1;
    if (length > prefix_length && strncmp(name, platform_prefix, prefix_length) == 0) {
        name += prefix_length;
        length -= prefix_length;
    }
    const char *chip_select = strstr(name, "-cs-");
    if (chip_select && chip_select < name + length)
        length = (size_t)(chip_select - name);
    if (length == 0) return;
    if (length >= out_size) length = out_size - 1;
    memcpy(out, name, length);
    out[length] = '\0';
}

static bool builtin_hardware_matches_known_candidate(const char *device_path)
{
    char actual[PATH_MAX];
    if (!resolve_device_syspath(device_path, actual, sizeof(actual))) return false;
    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    if (!candidates) return false;
    for (size_t i = 0; i < count; ++i) {
        char candidate_marker[512];
        resolve_builtin_syspath_marker(candidates[i], candidate_marker,
                                       sizeof(candidate_marker));
        if (candidate_marker[0] != '\0' && syspath_matches_marker(actual, candidate_marker))
            return true;
    }
    return false;
}

static bool device_path_is_default_candidate(const char *path)
{
    if (!path) return false;
    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    if (!candidates) return false;
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(candidates[i], path) == 0) return true;
    }
    return false;
}

static bool env_has_explicit_keyboard_device(void)
{
    const char *app = getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
    const char *lv = getenv("LV_LINUX_KEYBOARD_DEVICE");
    return (app && app[0] != '\0') || (lv && lv[0] != '\0');
}

static const char *builtin_candidate_for_syspath(const char *syspath,
                                                 char *matched_marker,
                                                 size_t matched_marker_size)
{
    if (matched_marker && matched_marker_size > 0) matched_marker[0] = '\0';
    if (!syspath || syspath[0] == '\0') return NULL;
    size_t count = 0;
    const char *const *candidates = cp0_keyboard_device_candidates(&count);
    if (!candidates) return NULL;
    for (size_t i = 0; i < count; ++i) {
        char marker[512];
        resolve_builtin_syspath_marker(candidates[i], marker, sizeof(marker));
        if (marker[0] != '\0' && syspath_matches_marker(syspath, marker)) {
            if (matched_marker && matched_marker_size > 0)
                snprintf(matched_marker, matched_marker_size, "%s", marker);
            return candidates[i];
        }
    }
    return NULL;
}

static bool kbd_udev_is_builtin_candidate(const struct kbd_ctx *kc,
                                          const char *sysname, const char *syspath,
                                          char *matched_marker,
                                          size_t matched_marker_size)
{
    if (matched_marker && matched_marker_size > 0) matched_marker[0] = '\0';
    if (cp0_keyboard_udev_is_builtin(sysname, syspath, kc->builtin_sysname,
                                     kc->builtin_syspath_marker))
        return true;
    if (!kc->explicit_override && !kc->builtin_identity_established &&
        builtin_candidate_for_syspath(syspath, matched_marker,
                                      matched_marker_size) != NULL)
        return true;
    return false;
}

static bool device_node_is_character_device(const char *path)
{
#ifdef __linux__
    struct stat st;
    return path != NULL && stat(path, &st) == 0 && S_ISCHR(st.st_mode);
#else
    (void)path;
    return true;
#endif
}

static bool device_node_is_event_device(const char *path)
{
    if (!path) return false;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (strncmp(base, "event", 5) != 0) return false;
    const char *digits = base + 5;
    if (*digits == '\0') return false;
    for (const char *cursor = digits; *cursor != '\0'; ++cursor) {
        if (*cursor < '0' || *cursor > '9') return false;
    }
    char sysfs[PATH_MAX];
    return resolve_device_syspath(path, sysfs, sizeof(sysfs));
}

static const char *builtin_add_failure_reason(int open_errno);
static bool builtin_error_log_should_report(struct builtin_error_log *log, const char *path);

static bool device_name_contains_tca8418(struct libinput_device *dev)
{
    if (!dev) return false;
    const char *name = libinput_device_get_name(dev);
    return name && strcasestr(name, "tca8418") != NULL;
}

static const char *keyboard_device_log_tag(struct libinput_device *dev, bool builtin)
{
    if (device_name_contains_tca8418(dev)) return " [tca8418]";
    if (builtin) return " [builtin]";
    return "";
}

/* ============================================================
 *  LED update (via libinput; no need to write evdev directly)
 * ============================================================ */
static void update_leds(struct kbd_ctx *kc) {
    if (!kc->dev) return;
    enum libinput_led leds = 0;
    if (xkb_state_led_name_is_active(kc->state, XKB_LED_NAME_NUM) > 0)
        leds |= LIBINPUT_LED_NUM_LOCK;
    if (xkb_state_led_name_is_active(kc->state, XKB_LED_NAME_CAPS) > 0)
        leds |= LIBINPUT_LED_CAPS_LOCK;
    if (xkb_state_led_name_is_active(kc->state, XKB_LED_NAME_SCROLL) > 0)
        leds |= LIBINPUT_LED_SCROLL_LOCK;
    libinput_device_led_update(kc->dev, leds);
}

/* ============================================================
 *  Enqueue
 * ============================================================ */
static void enqueue_key(const struct key_item *src) {
    struct key_item item = *src;
    item.flage = 0;

    /* DEBUG: every raw key event from keyboard thread */
    char utf8_dbg[64] = "";
    int di = 0;
    for (int i = 0; i < (int)sizeof(item.utf8) && item.utf8[i] && di < 60; i++) {
        unsigned char c = (unsigned char)item.utf8[i];
        if (c >= 0x20 && c < 0x7f) utf8_dbg[di++] = (char)c;
        else di += snprintf(utf8_dbg+di, 64-di, "\\x%02x", c);
    }
    utf8_dbg[di] = '\0';
    SLOGD("[KBD] enqueue code=%u state=%s sym=%s utf8='%s' cp=0x%x mods=0x%x run=%d home_flag=%d",
          item.key_code, kbd_state_name(item.key_state), item.sym_name,
          utf8_dbg, item.codepoint, item.mods, LVGL_RUN_FLAGE, cp0_esc_state_read());
    (void)cp0_keyboard_queue_push(&item);
}

int cp0_keyboard_inject(uint32_t key_code, int key_state, uint32_t mods)
{
    if (key_state != KBD_KEY_RELEASED && key_state != KBD_KEY_PRESSED &&
        key_state != KBD_KEY_REPEATED)
        return -1;

    struct key_item item = {0};
    item.key_code = key_code;
    item.key_state = key_state;
    item.mods = mods;
    item.input_context = cp0_keyboard_get_input_context();
    item.semantic_key = cp0_keyboard_semantic_key(key_code, item.input_context);
    item.builtin = true;
    const char *ctrl = cp0_keyboard_control_utf8(key_code);
    if (ctrl) snprintf(item.utf8, sizeof(item.utf8), "%s", ctrl);
    snprintf(item.sym_name, sizeof(item.sym_name), "RPC_%u", key_code);
    enqueue_key(&item);
    return 0;
}

int cp0_keyboard_inject_text(const char *utf8)
{
    if (!utf8 || cp0_keyboard_utf8_validate(utf8) != 0)
        return -1;

    const char *cursor = utf8;
    while (*cursor) {
        size_t length = 0;
        uint32_t codepoint = 0;
        if (cp0_keyboard_utf8_decode_one(cursor, &codepoint, &length) != 0) return -1;

        struct key_item item = {0};
        item.key_state = KBD_KEY_RELEASED;
        item.builtin = true;
        memcpy(item.utf8, cursor, length);
        item.codepoint = codepoint;
        snprintf(item.sym_name, sizeof(item.sym_name), "RPC_TEXT");
        enqueue_key(&item);
        cursor += length;
    }
    return 0;
}

/* ============================================================
 *  Key repeat control
 * ============================================================ */
static void repeat_start(struct kbd_ctx *kc, bool builtin) {
    if (kc->repeat_fd < 0) {
        kc->repeating = false;
        return;
    }
    const uint32_t key_code = kc->repeat_template.key_code;
    const uint32_t delay_ms = cp0_keyboard_device_repeat_delay_ms(
        builtin, key_code, kc->repeat_template.input_context);
    struct itimerspec ts = {
        .it_interval = { .tv_sec = 0, .tv_nsec = (long)REPEAT_RATE_MS  * 1000000L },
        .it_value    = { .tv_sec = 0, .tv_nsec = (long)delay_ms * 1000000L },
    };
    timerfd_settime(kc->repeat_fd, 0, &ts, NULL);
    kc->repeat_dev = kc->dev;
    kc->repeat_builtin = builtin;
    kc->repeating = true;
}
static void repeat_stop(struct kbd_ctx *kc) {
    struct itimerspec ts = {0};
    if (kc->repeat_fd >= 0) timerfd_settime(kc->repeat_fd, 0, &ts, NULL);
    kc->repeat_dev = NULL;
    kc->repeat_builtin = false;
    kc->repeating = false;
}

static bool kbd_device_is_builtin(const struct kbd_ctx *kc, struct libinput_device *dev)
{
    if (!kc || !dev) return false;
    for (size_t i = 0; i < kc->device_count; ++i)
        if (kc->devices[i].dev == dev) return kc->devices[i].builtin;
    return false;
}

static bool kbd_has_builtin_device(const struct kbd_ctx *kc)
{
    if (!kc) return false;
    for (size_t i = 0; i < kc->device_count; ++i)
        if (kc->devices[i].builtin) return true;
    return false;
}

static void kbd_track_pressed_key(struct kbd_ctx *kc, uint32_t code, bool pressed)
{
    if (!kc || !kc->dev || code > KEY_MAX) return;
    for (size_t i = 0; i < kc->device_count; ++i) {
        if (kc->devices[i].dev != kc->dev) continue;
        const unsigned char mask = (unsigned char)(1u << (code & 7u));
        unsigned char *byte = &kc->devices[i].pressed_keys[code >> 3];
        if (pressed) *byte |= mask;
        else *byte &= (unsigned char)~mask;
        return;
    }
}

static void kbd_release_tracked_keys(struct kbd_ctx *kc, struct tracked_kbd_dev *slot)
{
    if (!kc || !slot) return;
    for (uint32_t code = 0; code <= KEY_MAX; ++code) {
        const unsigned char mask = (unsigned char)(1u << (code & 7u));
        if ((slot->pressed_keys[code >> 3] & mask) == 0) continue;
        slot->pressed_keys[code >> 3] &= (unsigned char)~mask;
        if (kc->state)
            xkb_state_update_key(kc->state, code + EVDEV_KEYCODE_OFFSET, XKB_KEY_UP);
    }
}

/* Encode a UTF-32 code point as UTF-8 and return the byte count */
/* ============================================================
 *  Core: handle one key event
 * ============================================================ */
static void process_key(struct kbd_ctx *kc, uint32_t code, int pressed)
{
    recover_stale_fn(kc);
    xkb_keycode_t keycode = code + EVDEV_KEYCODE_OFFSET;
    struct key_item item = {0};
    item.key_code  = code;
    item.key_state = pressed ? KBD_KEY_PRESSED : KBD_KEY_RELEASED;
    item.input_context = cp0_keyboard_get_input_context();
    const bool builtin = kbd_device_is_builtin(kc, kc->dev);
    item.builtin = builtin;
    item.semantic_key = cp0_keyboard_device_semantic_key(
        builtin, code, item.input_context);
    const bool fn_active = cp0_keyboard_device_fn_active(
        builtin, kc->fn_pressed, code, pressed);
    if (builtin && code == KEY_FN) {
        kc->fn_pressed = pressed;
        if (pressed) kc->fn_pressed_at_ms = monotonic_ms();
    }

    /* ---------- 1. TCA8418 custom keycodes first (built-in keypad only) ---------- */
    const struct cp0_keyboard_keymap_entry *mapped =
        cp0_keyboard_device_keymap_lookup(builtin, code);
    if (mapped) {
        xkb_keysym_t sym = xkb_keysym_from_name(mapped->sym_name,
                                                XKB_KEYSYM_NO_FLAGS);
        snprintf(item.sym_name, sizeof(item.sym_name), "%s", mapped->sym_name);
        snprintf(item.utf8,     sizeof(item.utf8),     "%s", mapped->utf8);
        item.keysym    = sym;
        item.codepoint = (sym != XKB_KEY_NoSymbol) ? xkb_keysym_to_utf32(sym) : 0;
        item.mods      = get_mods(kc->state) | (fn_active ? KBD_MOD_FN : 0);

        /* repeat handling */
        if (pressed) {
            kc->repeat_template = item;
            kc->repeat_template.key_state = KBD_KEY_REPEATED;
            repeat_start(kc, builtin);
        } else if (kc->repeating && kc->repeat_template.key_code == code) {
            repeat_stop(kc);
        }
        enqueue_key(&item);
        return;
    }

    /* ---------- 2. standard xkbcommon flow ---------- */
    const xkb_keysym_t *syms;
    int num = xkb_state_key_get_syms(kc->state, keycode, &syms);
    xkb_keysym_t one_sym = XKB_KEY_NoSymbol;

    if (num == 1) {
        /* handle Lock modifiers (following uterm + libxkbcommon recommendations) */
        one_sym = xkb_state_key_get_one_sym(kc->state, keycode);
    } else if (num > 1) {
        one_sym = syms[0];
    }

    /* ---------- 3. Compose handling (dead keys, etc.) ---------- */
    enum xkb_compose_status cstatus = XKB_COMPOSE_NOTHING;
    bool compose_produced_utf8 = false;

    if (kc->compose_state && pressed) {
        xkb_compose_state_feed(kc->compose_state, one_sym);
        cstatus = xkb_compose_state_get_status(kc->compose_state);

        if (cstatus == XKB_COMPOSE_COMPOSED) {
            xkb_keysym_t csym = xkb_compose_state_get_one_sym(kc->compose_state);
            if (csym != XKB_KEY_NoSymbol) {
                one_sym = csym;
            }
            /* get the composed UTF-8 string */
            int n = xkb_compose_state_get_utf8(kc->compose_state,
                                               item.utf8, sizeof(item.utf8));
            if (n > 0) compose_produced_utf8 = true;

            /* If neither keysym nor utf8 is available, treat it as canceled */
            if (csym == XKB_KEY_NoSymbol && !compose_produced_utf8)
                cstatus = XKB_COMPOSE_CANCELLED;
        }
        if (cstatus == XKB_COMPOSE_COMPOSED || cstatus == XKB_COMPOSE_CANCELLED)
            xkb_compose_state_reset(kc->compose_state);
    }

    /* ---------- 4. update xkb state (must be after get_syms) ---------- */
    kbd_track_pressed_key(kc, code, pressed != 0);
    enum xkb_state_component changed = 0;
    if (pressed)
        changed = xkb_state_update_key(kc->state, keycode, XKB_KEY_DOWN);
    else
        changed = xkb_state_update_key(kc->state, keycode, XKB_KEY_UP);
    if (changed & XKB_STATE_LEDS)
        update_leds(kc);

    /* ---------- 5. filter events that are composing or canceled ---------- */
    if (cstatus == XKB_COMPOSE_COMPOSING || cstatus == XKB_COMPOSE_CANCELLED)
        return;
    if (num <= 0 && !compose_produced_utf8)
        return;

    /* ---------- 6. fill item ---------- */
    xkb_keysym_get_name(one_sym, item.sym_name, sizeof(item.sym_name));
    item.keysym    = one_sym;
    item.codepoint = (one_sym != XKB_KEY_NoSymbol)
                         ? xkb_keysym_to_utf32(one_sym) : 0;
    item.mods      = get_mods(kc->state) | (fn_active ? KBD_MOD_FN : 0);

    /* If compose did not provide utf8, get it from xkb_state */
    if (item.utf8[0] == '\0') {
        xkb_state_key_get_utf8(kc->state, keycode,
                               item.utf8, sizeof(item.utf8));
        if (item.utf8[0] == '\0' && item.codepoint != 0) {
            /* get_utf8 filters control characters; fall back to manual encoding */
            (void)cp0_keyboard_utf32_to_utf8(item.codepoint, item.utf8, sizeof(item.utf8));
        }
        if (item.codepoint == 0)
            item.codepoint = xkb_state_key_get_utf32(kc->state, keycode);
    }
    
    /* ---------- 6.5 control-key fallback mapping ---------- */
    /* xkbcommon does not produce utf8 for function keys (UP/DOWN/ENTER/BACKSPACE, etc.),
    * manually fill ANSI/VT100 terminal control characters here for upper layers */
    if (item.utf8[0] == '\0') {
        const char *ctrl = cp0_keyboard_control_utf8(code);
        if (ctrl) {
            snprintf(item.utf8, sizeof(item.utf8), "%s", ctrl);
        }
    }

    /* ---------- 7. repeat control ---------- */
    if (pressed && xkb_keymap_key_repeats(kc->keymap, keycode)) {
        kc->repeat_template = item;
        kc->repeat_template.key_state = KBD_KEY_REPEATED;
        repeat_start(kc, builtin);
    } else if (!pressed && kc->repeating &&
               kc->repeat_template.key_code == code) {
        repeat_stop(kc);
    }

    /* ---------- 8. Enqueue ---------- */
    enqueue_key(&item);
}

/* ============================================================
 *  xkb initialization (with rmlvo fallback + compose)
 * ============================================================ */
static int init_xkb(struct kbd_ctx *kc,
                    const char *layout, const char *locale)
{
    kc->ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!kc->ctx) { fprintf(stderr, "xkb_context_new failed\n"); return -1; }
    xkb_context_set_log_fn(kc->ctx, uxkb_log);

    struct xkb_rule_names rmlvo = {
        .rules   = "evdev",
        .model   = NULL,
        .layout  = layout ? layout : "us",
        .variant = NULL,
        .options = NULL,
    };
    kc->keymap = xkb_keymap_new_from_names(kc->ctx, &rmlvo,
                                           XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!kc->keymap) {
        /* empty rmlvo fallback */
        struct xkb_rule_names empty = {0};
        kc->keymap = xkb_keymap_new_from_names(kc->ctx, &empty,
                                               XKB_KEYMAP_COMPILE_NO_FLAGS);
    }
    if (!kc->keymap) { fprintf(stderr, "failed to create keymap\n"); return -1; }

    kc->state = xkb_state_new(kc->keymap);
    if (!kc->state) { fprintf(stderr, "failed to create xkb_state\n"); return -1; }

    /* Compose table */
    if (!locale || !*locale) {
        locale = getenv("LC_ALL");
        if (!locale || !*locale) locale = getenv("LC_CTYPE");
        if (!locale || !*locale) locale = getenv("LANG");
        if (!locale || !*locale) locale = "C";
    }
    kc->compose_table = xkb_compose_table_new_from_locale(
        kc->ctx, locale, XKB_COMPOSE_COMPILE_NO_FLAGS);
    if (kc->compose_table) {
        kc->compose_state = xkb_compose_state_new(kc->compose_table,
                                                  XKB_COMPOSE_STATE_NO_FLAGS);
        if (!kc->compose_state)
            fprintf(stderr, "Warning: failed to create compose_state; disabling compose\n");
    } else {
        fprintf(stderr, "Warning: locale=%s has no compose table\n", locale);
    }
    return 0;
}

static void free_xkb(struct kbd_ctx *kc) {
    if (kc->compose_state) xkb_compose_state_unref(kc->compose_state);
    if (kc->compose_table) xkb_compose_table_unref(kc->compose_table);
    if (kc->state)  xkb_state_unref(kc->state);
    if (kc->keymap) xkb_keymap_unref(kc->keymap);
    if (kc->ctx)    xkb_context_unref(kc->ctx);
}

static void kbd_reset_state(struct kbd_ctx *kc) {
    struct xkb_state *state = xkb_state_new(kc->keymap);
    if (!state) return;
    xkb_mod_mask_t locked_mods = xkb_state_serialize_mods(kc->state,
                                                          XKB_STATE_MODS_LOCKED);
    xkb_layout_index_t locked_layout = xkb_state_serialize_layout(
        kc->state, XKB_STATE_LAYOUT_LOCKED);
    xkb_state_unref(kc->state);
    kc->state = state;
    xkb_state_update_mask(kc->state, 0, 0, locked_mods, 0, 0, locked_layout);
    update_leds(kc);
    if (kc->compose_state) xkb_compose_state_reset(kc->compose_state);
}

enum kbd_add_result {
    KBD_ADD_OK = 0,
    KBD_ADD_DUPLICATE,
    KBD_ADD_NOT_KEYBOARD,
    KBD_ADD_TABLE_FULL,
    KBD_ADD_FAILED,
};

static void schedule_hotplug_rescan(struct kbd_ctx *kc, uint32_t delay_ms)
{
    if (!kc) return;
    const uint64_t now = monotonic_ms();
    const uint64_t when = now + delay_ms;
    if (!kc->rescan_pending || when < kc->rescan_at_ms) {
        kc->rescan_pending = true;
        kc->rescan_at_ms = when;
    }
}

static bool kbd_any_esc_pressed(const struct kbd_ctx *kc)
{
    if (!kc) return false;
    for (size_t i = 0; i < kc->device_count; ++i)
        if (kc->devices[i].esc_pressed) return true;
    return false;
}

static void kbd_track_esc_pressed(struct kbd_ctx *kc, struct libinput_device *dev, bool pressed)
{
    if (!kc || !dev) return;
    for (size_t i = 0; i < kc->device_count; ++i) {
        if (kc->devices[i].dev != dev) continue;
        kc->devices[i].esc_pressed = pressed;
        return;
    }
}

static void kbd_forget_device(struct kbd_ctx *kc, struct libinput_device *dev)
{
    if (!kc || !dev) return;
    for (size_t i = 0; i < kc->device_count; ++i) {
        if (kc->devices[i].dev != dev) continue;
        const bool rescan = kc->rescan_on_remove;
        const bool esc_pressed = kc->devices[i].esc_pressed;
        const bool was_builtin = kc->devices[i].builtin;
        kc->rescan_on_remove = false;
        SLOGI("[KBD] keyboard removed: %s (%s)",
              libinput_device_get_name(dev) ? libinput_device_get_name(dev) : "unknown",
              kc->devices[i].devnode);
        fflush(stdout);
        if (kc->dev == dev) kc->dev = NULL;
        if (kc->repeat_dev == dev) repeat_stop(kc);
        kbd_release_tracked_keys(kc, &kc->devices[i]);
        libinput_path_remove_device(dev);
        libinput_device_unref(dev);
        kc->devices[i] = kc->devices[kc->device_count - 1];
        memset(&kc->devices[kc->device_count - 1], 0, sizeof(kc->devices[0]));
        --kc->device_count;
        if (cp0_keyboard_esc_reset_needed(esc_pressed, kbd_any_esc_pressed(kc)))
            cp0_esc_state_reset();
        if (was_builtin) {
            kc->fn_pressed = false;
            kc->builtin_sysname[0] = '\0';
            if (kc->compose_state) xkb_compose_state_reset(kc->compose_state);
        }
        if (rescan) schedule_hotplug_rescan(kc, 0);
        if (was_builtin && !kc->external_enabled)
            schedule_hotplug_rescan(kc, 0);
        return;
    }
}

static bool kbd_mark_tracked_builtin(struct kbd_ctx *kc, const char *path)
{
    if (!kc || !path) return false;
    char devnode[128];
    canonicalize_devnode(path, devnode, sizeof(devnode));
    if (devnode[0] == '\0') return false;
    for (size_t i = 0; i < kc->device_count; ++i) {
        if (strcmp(kc->devices[i].devnode, devnode) == 0) {
            kc->devices[i].builtin = true;
            return true;
        }
    }
    return false;
}

static enum kbd_add_result kbd_add_device_path_impl(struct kbd_ctx *kc, const char *path,
                                                    const char *udev_syspath,
                                                    const char *udev_sysname, bool builtin)
{
    if (!kc || !kc->li || !path || path[0] == '\0') return KBD_ADD_FAILED;
    kc->last_open_errno = 0;

    char devnode[128];
    canonicalize_devnode(path, devnode, sizeof(devnode));
    if (devnode[0] == '\0') return KBD_ADD_FAILED;

    const char *syspath = udev_syspath ? udev_syspath : "";
    char sysname[64];
    if (udev_sysname && udev_sysname[0]) {
        snprintf(sysname, sizeof(sysname), "%.63s", udev_sysname);
    } else {
        const char *base = strrchr(devnode, '/');
        snprintf(sysname, sizeof(sysname), "%.63s", base ? base + 1 : devnode);
    }

    size_t existing = SIZE_MAX;
    for (size_t i = 0; i < kc->device_count; ++i) {
        if (strcmp(kc->devices[i].devnode, devnode) == 0) {
            existing = i;
            break;
        }
    }
    const bool identity_matches = existing != SIZE_MAX &&
        cp0_keyboard_device_identity_matches(
            kc->devices[existing].devnode, kc->devices[existing].sysname,
            kc->devices[existing].syspath, devnode, sysname, syspath);
    const cp0_keyboard_device_slot_action_t slot_action = cp0_keyboard_device_slot_action(
        kc->device_count, MAX_TRACKED_KEYBOARDS, existing != SIZE_MAX, identity_matches);
    if (slot_action == CP0_KEYBOARD_DEVICE_SLOT_DUPLICATE)
        return KBD_ADD_DUPLICATE;
    if (slot_action == CP0_KEYBOARD_DEVICE_SLOT_FULL)
        return KBD_ADD_TABLE_FULL;
    if (slot_action == CP0_KEYBOARD_DEVICE_SLOT_REPLACE) {
        SLOGW("[KBD] replacing stale keyboard entry for %s", devnode);
        fflush(stdout);
        kbd_forget_device(kc, kc->devices[existing].dev);
    }

    errno = 0;
    if (access(devnode, F_OK) != 0) {
        kc->last_open_errno = errno != 0 ? errno : ENOENT;
        return KBD_ADD_FAILED;
    }
    if (!device_node_is_character_device(devnode)) {
        kc->last_open_errno = ENODEV;
        return KBD_ADD_FAILED;
    }
    if (!device_node_is_event_device(devnode)) {
        kc->last_open_errno = ENOTTY;
        return KBD_ADD_FAILED;
    }

    last_restricted_open_errno = 0;
    struct libinput_device *dev = libinput_path_add_device(kc->li, devnode);
    if (!dev) {
        kc->last_open_errno = last_restricted_open_errno;
        return KBD_ADD_FAILED;
    }

    if (!libinput_device_has_capability(dev, LIBINPUT_DEVICE_CAP_KEYBOARD)) {
        libinput_path_remove_device(dev);
        return KBD_ADD_NOT_KEYBOARD;
    }

    struct tracked_kbd_dev *slot = &kc->devices[kc->device_count++];
    slot->dev = libinput_device_ref(dev);
    snprintf(slot->devnode, sizeof(slot->devnode), "%s", devnode);
    const char *libinput_sysname = libinput_device_get_sysname(dev);
    snprintf(slot->sysname, sizeof(slot->sysname), "%.63s",
             libinput_sysname && libinput_sysname[0] ? libinput_sysname : sysname);
    snprintf(slot->syspath, sizeof(slot->syspath), "%.511s", syspath);
    slot->builtin = builtin;
    if (builtin) {
        cp0_keyboard_device_clear_rejected_for_path(path);
        cp0_keyboard_device_clear_rejected_for_marker(kc->builtin_syspath_marker);
        if (kc->error_log) builtin_error_log_reset(kc->error_log);
    }

    const char *device_tag = keyboard_device_log_tag(dev, builtin);
    SLOGI("[KBD] keyboard added: %s (%s)%s",
          libinput_device_get_name(dev) ? libinput_device_get_name(dev) : "unknown",
          slot->sysname[0] ? slot->sysname : devnode,
          device_tag);
    fflush(stdout);
    return KBD_ADD_OK;
}

static enum kbd_add_result kbd_add_device_path(struct kbd_ctx *kc, const char *path,
                                               const char *udev_syspath,
                                               const char *udev_sysname, bool builtin)
{
    const enum kbd_add_result result =
        kbd_add_device_path_impl(kc, path, udev_syspath, udev_sysname, builtin);
    if (kc) {
        cp0_keyboard_builtin_sysname_after_add(
            kc->builtin_sysname, sizeof(kc->builtin_sysname), builtin,
            result == KBD_ADD_OK || result == KBD_ADD_DUPLICATE);
    }
    return result;
}

static void handle_kbd_add_result(struct kbd_ctx *kc, enum kbd_add_result result,
                                  const char *devnode, bool builtin,
                                  const char *candidate_path)
{
    if (!kc) return;
    switch (result) {
    case KBD_ADD_OK:
        kc->hotplug_retry_attempts = 0;
        break;
    case KBD_ADD_DUPLICATE:
        break;
    case KBD_ADD_NOT_KEYBOARD:
        if (builtin) {
            const char *log_key = candidate_path ? candidate_path : devnode;
            if (!kc->error_log || builtin_error_log_should_report(kc->error_log, log_key)) {
                SLOGW("[KBD] %s is not a keyboard device", log_key);
                fflush(stdout);
            }
        }
        break;
    case KBD_ADD_TABLE_FULL:
        SLOGW("[KBD] max tracked keyboards (%d) reached; skipping %s",
              MAX_TRACKED_KEYBOARDS, devnode);
        kc->rescan_on_remove = true;
        break;
    case KBD_ADD_FAILED: {
        ++kc->hotplug_retry_attempts;
        const uint32_t delay_ms =
            cp0_keyboard_hotplug_retry_delay_ms(kc->hotplug_retry_attempts);
        const char *reason = builtin_add_failure_reason(kc->last_open_errno);
        bool log_retry = true;
        const char *log_key = devnode;
        if (builtin) {
            log_key = candidate_path ? candidate_path : devnode;
            if (kc->error_log)
                log_retry = builtin_error_log_should_report(kc->error_log, log_key);
        }
        if (log_retry) {
            if (kc->hotplug_retry_attempts <= CP0_KEYBOARD_HOTPLUG_RETRY_LIMIT)
                SLOGW("[KBD] failed to add %s: %s; retrying in %u ms",
                      log_key, reason, delay_ms);
            else
                SLOGW("[KBD] failed to add %s: %s; retrying slowly in %u ms",
                      log_key, reason, delay_ms);
        }
        schedule_hotplug_rescan(kc, delay_ms);
        fflush(stdout);
        break;
    }
    }
}

static void kbd_remove_all_devices(struct kbd_ctx *kc)
{
    if (!kc) return;
    while (kc->device_count > 0)
        kbd_forget_device(kc, kc->devices[kc->device_count - 1].dev);
    kc->dev = NULL;
    kc->repeat_dev = NULL;
}

static void kbd_remove_external_devices(struct kbd_ctx *kc)
{
    if (!kc) return;
    for (;;) {
        bool removed = false;
        for (size_t i = 0; i < kc->device_count; ++i) {
            if (kc->devices[i].builtin) continue;
            kbd_forget_device(kc, kc->devices[i].dev);
            removed = true;
            break;
        }
        if (!removed) break;
    }
    kc->dev = NULL;
    cp0_keyboard_queue_discard_external();
    if (kc->compose_state) xkb_compose_state_reset(kc->compose_state);
}

static void kbd_scan_udev_keyboards(struct kbd_ctx *kc, struct udev *udev)
{
    if (!kc || !udev) return;
    struct udev_enumerate *enumerate = udev_enumerate_new(udev);
    if (!enumerate) {
        SLOGW("[KBD] udev enumerate alloc failed: %s", strerror(errno));
        fflush(stdout);
        ++kc->hotplug_retry_attempts;
        schedule_hotplug_rescan(kc, cp0_keyboard_hotplug_retry_delay_ms(kc->hotplug_retry_attempts));
        return;
    }

    if (udev_enumerate_add_match_subsystem(enumerate, "input") != 0) {
        SLOGW("[KBD] udev enumerate match failed: %s", strerror(errno));
        fflush(stdout);
        udev_enumerate_unref(enumerate);
        ++kc->hotplug_retry_attempts;
        schedule_hotplug_rescan(kc, cp0_keyboard_hotplug_retry_delay_ms(kc->hotplug_retry_attempts));
        return;
    }
    if (udev_enumerate_scan_devices(enumerate) != 0) {
        SLOGW("[KBD] udev enumerate scan failed: %s", strerror(errno));
        fflush(stdout);
        udev_enumerate_unref(enumerate);
        ++kc->hotplug_retry_attempts;
        schedule_hotplug_rescan(kc, cp0_keyboard_hotplug_retry_delay_ms(kc->hotplug_retry_attempts));
        return;
    }

    struct udev_list_entry *entry = NULL;
    bool add_failed = false;
    udev_list_entry_foreach(entry, udev_enumerate_get_list_entry(enumerate)) {
        const char *syspath = udev_list_entry_get_name(entry);
        if (!syspath) continue;
        struct udev_device *ud = udev_device_new_from_syspath(udev, syspath);
        if (!ud) continue;
        const char *devnode = udev_device_get_devnode(ud);
        const char *sysname = udev_device_get_sysname(ud);
        const char *is_kbd = udev_device_get_property_value(ud, "ID_INPUT_KEYBOARD");
        const bool keyboard_property = is_kbd && strcmp(is_kbd, "1") == 0;
        const char *matched_candidate = NULL;
        char resolved_marker[512];
        resolved_marker[0] = '\0';
        if (!kc->explicit_override) {
            matched_candidate = builtin_candidate_for_syspath(
                syspath, resolved_marker, sizeof(resolved_marker));
            if (matched_candidate &&
                cp0_keyboard_device_candidate_is_rejected(matched_candidate)) {
                udev_device_unref(ud);
                continue;
            }
        }
        char matched_marker[512];
        const bool builtin = kbd_udev_is_builtin_candidate(
            kc, sysname, syspath, matched_marker, sizeof(matched_marker));
        if (builtin && matched_marker[0] == '\0' && resolved_marker[0] != '\0')
            snprintf(matched_marker, sizeof(matched_marker), "%s", resolved_marker);
        if (cp0_keyboard_devnode_is_event(devnode) && (keyboard_property || builtin) &&
            cp0_keyboard_udev_device_allowed(kc->external_enabled, builtin)) {
            if (matched_marker[0] != '\0') {
                snprintf(kc->builtin_syspath_marker,
                         sizeof(kc->builtin_syspath_marker), "%s", matched_marker);
            }
            const enum kbd_add_result result =
                kbd_add_device_path(kc, devnode, syspath, sysname, builtin);
            if (result == KBD_ADD_OK && builtin) {
                kc->builtin_identity_established = true;
                if (kc->builtin_sysname[0] == '\0') {
                    snprintf(kc->builtin_sysname, sizeof(kc->builtin_sysname), "%.63s",
                             sysname ? sysname : "");
                }
            }
            if (builtin && matched_candidate &&
                (result == KBD_ADD_NOT_KEYBOARD || result == KBD_ADD_FAILED)) {
                cp0_keyboard_device_reject_candidate(matched_candidate);
                if (!kc->explicit_override) {
                    kc->builtin_identity_established = false;
                    kc->builtin_syspath_marker[0] = '\0';
                }
            }
            if (result == KBD_ADD_FAILED) add_failed = true;
            handle_kbd_add_result(kc, result, devnode, builtin, matched_candidate);
        }
        udev_device_unref(ud);
    }

    udev_enumerate_unref(enumerate);
    if (!add_failed) kc->hotplug_retry_attempts = 0;
}

static bool handle_udev_monitor_event(struct kbd_ctx *kc, struct udev_monitor *mon,
                                      const char *builtin_device_path)
{
    errno = 0;
    struct udev_device *ud = udev_monitor_receive_device(mon);
    if (!ud) {
        if (errno != 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            SLOGW("[KBD] udev monitor receive failed: %s; rescanning keyboards",
                  strerror(errno));
            fflush(stdout);
            schedule_hotplug_rescan(kc, 0);
        }
        return false;
    }

    (void)builtin_device_path;
    const char *action = udev_device_get_action(ud);
    const char *devnode = udev_device_get_devnode(ud);
    const char *sysname = udev_device_get_sysname(ud);
    const char *syspath = udev_device_get_syspath(ud);
    const char *is_kbd = udev_device_get_property_value(ud, "ID_INPUT_KEYBOARD");
    const bool keyboard_property = is_kbd && strcmp(is_kbd, "1") == 0;
    const char *matched_candidate = NULL;
    char resolved_marker[512];
    resolved_marker[0] = '\0';
    bool candidate_rejected = false;
    if (!kc->explicit_override) {
        matched_candidate = builtin_candidate_for_syspath(
            syspath, resolved_marker, sizeof(resolved_marker));
        candidate_rejected = matched_candidate &&
            cp0_keyboard_device_candidate_is_rejected(matched_candidate);
    }
    char matched_marker[512];
    const bool builtin = !candidate_rejected &&
        kbd_udev_is_builtin_candidate(kc, sysname, syspath,
                                      matched_marker, sizeof(matched_marker));
    if (builtin && matched_marker[0] == '\0' && resolved_marker[0] != '\0')
        snprintf(matched_marker, sizeof(matched_marker), "%s", resolved_marker);
    const cp0_keyboard_hotplug_action_t hotplug_action = candidate_rejected
        ? CP0_KEYBOARD_HOTPLUG_NONE
        : cp0_keyboard_hotplug_action(kc->external_enabled, action, devnode,
                                      keyboard_property, builtin);
    if (hotplug_action == CP0_KEYBOARD_HOTPLUG_ADD) {
        if (kc->hotplug_retry_attempts > CP0_KEYBOARD_HOTPLUG_RETRY_LIMIT)
            kc->hotplug_retry_attempts = 0;
        if (matched_marker[0] != '\0') {
            snprintf(kc->builtin_syspath_marker,
                     sizeof(kc->builtin_syspath_marker), "%s", matched_marker);
        }
        const enum kbd_add_result result =
            kbd_add_device_path(kc, devnode, syspath, sysname, builtin);
        if (result == KBD_ADD_OK && builtin) {
            kc->builtin_identity_established = true;
            if (kc->builtin_sysname[0] == '\0') {
                snprintf(kc->builtin_sysname, sizeof(kc->builtin_sysname), "%.63s",
                         sysname ? sysname : "");
            }
        }
        if (builtin && matched_candidate &&
            (result == KBD_ADD_NOT_KEYBOARD || result == KBD_ADD_FAILED)) {
            cp0_keyboard_device_reject_candidate(matched_candidate);
            if (!kc->explicit_override) {
                kc->builtin_identity_established = false;
                kc->builtin_syspath_marker[0] = '\0';
            }
        }
        handle_kbd_add_result(kc, result, devnode, builtin, matched_candidate);
    } else if (hotplug_action == CP0_KEYBOARD_HOTPLUG_REMOVE) {
        /* libinput emits DEVICE_REMOVED when this device disappears; removing
         * by devnode here could delete a new keyboard that reused the node. */
    }

    udev_device_unref(ud);
    return true;
}

static bool drain_libinput_events(struct kbd_ctx *kc, bool process_keys)
{
    if (!kc || !kc->li) return false;
    const int dispatch_result = libinput_dispatch(kc->li);
    if (dispatch_result != 0) {
        SLOGE("[KBD] libinput_dispatch failed: %s",
              strerror(dispatch_result < 0 ? -dispatch_result : errno));
        fflush(stdout);
        return false;
    }
    struct libinput_event *ev;
    while ((ev = libinput_get_event(kc->li)) != NULL) {
        enum libinput_event_type ev_type = libinput_event_get_type(ev);
        if (ev_type == LIBINPUT_EVENT_DEVICE_REMOVED) {
            kbd_forget_device(kc, libinput_event_get_device(ev));
        } else if (ev_type == LIBINPUT_EVENT_KEYBOARD_KEY) {
            struct libinput_device *event_dev = libinput_event_get_device(ev);
            const bool event_builtin = kbd_device_is_builtin(kc, event_dev);
            if (!cp0_keyboard_key_event_allowed(kc->external_enabled, event_builtin)) {
                libinput_event_destroy(ev);
                continue;
            }
            struct libinput_event_keyboard *kev =
                libinput_event_get_keyboard_event(ev);
            uint32_t code = libinput_event_keyboard_get_key(kev);
            enum libinput_key_state ks =
                libinput_event_keyboard_get_key_state(kev);
            const int pressed = ks == LIBINPUT_KEY_STATE_PRESSED ? 1 : 0;
            const bool paused_now = atomic_load_explicit(
                &keyboard_paused_flag, memory_order_acquire);
            const uint64_t event_time_us = libinput_event_keyboard_get_time_usec(kev);
            const uint64_t discard_before_us = atomic_load_explicit(
                &keyboard_pause_discard_before_us, memory_order_acquire);
            const bool stale = cp0_keyboard_pause_event_stale(
                event_time_us, discard_before_us);
            const cp0_keyboard_pause_event_action_t action =
                cp0_keyboard_pause_event_action(
                    stale, paused_now, process_keys, code == KEY_ESC);
            if (code == KEY_ESC && action != CP0_KEYBOARD_PAUSE_EVENT_DROP)
                kbd_track_esc_pressed(kc, event_dev, pressed != 0);
            if (action != CP0_KEYBOARD_PAUSE_EVENT_PROCESS) {
                cp0_keyboard_pause_track_discarded_press(
                    kc->discarded_press, KEY_MAX + 1, code, pressed != 0);
                if (action == CP0_KEYBOARD_PAUSE_EVENT_FORWARD_ESC)
                    cp0_esc_state_write(pressed);
            } else {
                if (cp0_keyboard_pause_consume_release(
                        kc->discarded_press, KEY_MAX + 1, code, pressed != 0)) {
                    libinput_event_destroy(ev);
                    continue;
                }
                kc->dev = event_dev;
                process_key(kc, code, pressed);
                kc->dev = NULL;
            }
        }
        libinput_event_destroy(ev);
    }
    return true;
}

static void disable_repeat_fd(struct kbd_ctx *kc)
{
    if (!kc) return;
    if (kc->repeat_fd >= 0) {
        close(kc->repeat_fd);
        kc->repeat_fd = -1;
    }
    kc->repeat_dev = NULL;
    kc->repeat_builtin = false;
    kc->repeating = false;
}

static bool start_udev_monitor(struct udev **udev, struct udev_monitor **mon, int *mon_fd)
{
    if (!udev || !mon || !mon_fd) return false;
    if (*mon) {
        udev_monitor_unref(*mon);
        *mon = NULL;
    }
    *mon_fd = -1;
    if (!*udev) {
        *udev = udev_new();
        if (!*udev) {
            SLOGW("[KBD] udev_new failed: %s", strerror(errno));
            fflush(stdout);
            return false;
        }
    }
    struct udev_monitor *candidate = udev_monitor_new_from_netlink(*udev, "udev");
    if (!candidate) {
        SLOGW("[KBD] udev monitor creation failed: %s", strerror(errno));
        fflush(stdout);
        return false;
    }
    if (udev_monitor_filter_add_match_subsystem_devtype(candidate, "input", NULL) != 0) {
        SLOGW("[KBD] udev monitor filter failed: %s", strerror(errno));
        fflush(stdout);
        udev_monitor_unref(candidate);
        return false;
    }
    if (udev_monitor_enable_receiving(candidate) != 0) {
        SLOGW("[KBD] udev monitor enable failed: %s", strerror(errno));
        fflush(stdout);
        udev_monitor_unref(candidate);
        return false;
    }
    const int fd = udev_monitor_get_fd(candidate);
    if (fd < 0) {
        SLOGW("[KBD] udev monitor get_fd failed");
        fflush(stdout);
        udev_monitor_unref(candidate);
        return false;
    }
    *mon = candidate;
    *mon_fd = fd;
    return true;
}

struct external_keyboard_control {
    struct kbd_ctx *kc;
    struct udev **udev;
    struct udev_monitor **mon;
    int *mon_fd;
    uint64_t *udev_retry_at_ms;
    uint64_t now;
};

static void enable_external_keyboard(void *context)
{
    struct external_keyboard_control *control =
        (struct external_keyboard_control *)context;
    if (!control || !control->kc) return;
    struct kbd_ctx *kc = control->kc;
    kc->hotplug_retry_attempts = 0;
    bool monitor_ok = true;
    if (*control->mon_fd < 0) {
        if (start_udev_monitor(control->udev, control->mon, control->mon_fd))
            *control->udev_retry_at_ms = 0;
        else {
            *control->udev_retry_at_ms = control->now + 5000u;
            monitor_ok = false;
        }
    } else {
        *control->udev_retry_at_ms = 0;
    }
    if (*control->udev) kbd_scan_udev_keyboards(kc, *control->udev);
    if (monitor_ok)
        SLOGI("[KBD] external keyboard enabled");
    else
        SLOGW("[KBD] external keyboard enabled; hotplug monitor retrying");
}

static void disable_external_keyboard(void *context)
{
    struct external_keyboard_control *control =
        (struct external_keyboard_control *)context;
    if (!control || !control->kc) return;
    struct kbd_ctx *kc = control->kc;
    kbd_remove_external_devices(kc);
    kc->rescan_pending = false;
    kc->rescan_on_remove = false;
    kc->hotplug_retry_attempts = 0;
    if (kbd_has_builtin_device(kc)) {
        if (*control->mon) udev_monitor_unref(*control->mon);
        *control->mon = NULL;
        *control->mon_fd = -1;
        *control->udev_retry_at_ms = 0;
    }
    SLOGI("[KBD] external keyboard disabled");
}

static bool builtin_error_log_should_report(struct builtin_error_log *log, const char *path)
{
    if (log == NULL || path == NULL) return false;
    for (size_t i = 0; i < log->count; ++i) {
        if (strcmp(log->paths[i], path) == 0) return false;
    }
    if (log->count >= sizeof(log->paths) / sizeof(log->paths[0])) return false;
    snprintf(log->paths[log->count], sizeof(log->paths[0]), "%s", path);
    ++log->count;
    return true;
}

static bool builtin_failure_rejects_candidate(enum kbd_add_result result)
{
    return result == KBD_ADD_NOT_KEYBOARD || result == KBD_ADD_FAILED;
}

static const char *builtin_add_failure_reason(int open_errno)
{
    if (open_errno == ENOENT) return "device node does not exist";
    if (open_errno == ENODEV) return "not a character device";
    if (open_errno != 0) return strerror(open_errno);
    return "root permissions may be required";
}

static bool report_builtin_identity_mismatch(struct builtin_error_log *log, const char *path)
{
    char key[PATH_MAX + 16];
    snprintf(key, sizeof(key), "mismatch:%s", path);
    if (!builtin_error_log_should_report(log, key)) return false;
    SLOGW("[KBD] %s does not match the known built-in keyboard hardware; skipping built-in add", path);
    return true;
}

static bool report_builtin_add_failure(struct builtin_error_log *log, const char *path,
                                       enum kbd_add_result result, int open_errno)
{
    if (!builtin_error_log_should_report(log, path)) return false;
    if (result == KBD_ADD_NOT_KEYBOARD) {
        SLOGW("[KBD] %s is not a keyboard device", path);
    } else if (result == KBD_ADD_TABLE_FULL) {
        SLOGW("[KBD] failed to add %s: keyboard table full", path);
    } else {
        SLOGW("[KBD] failed to add %s: %s", path, builtin_add_failure_reason(open_errno));
    }
    return true;
}

static void stop_monitor_if_builtin_ready(struct kbd_ctx *kc,
                                          struct udev_monitor **mon,
                                          int *mon_fd,
                                          uint64_t *udev_retry_at_ms)
{
    if (!kc || !mon || !mon_fd || !udev_retry_at_ms) return;
    if (kc->external_enabled || !kbd_has_builtin_device(kc)) return;
    if (*mon) udev_monitor_unref(*mon);
    *mon = NULL;
    *mon_fd = -1;
    *udev_retry_at_ms = 0;
    kc->rescan_pending = false;
    kc->rescan_on_remove = false;
    kc->hotplug_retry_attempts = 0;
}

/* ============================================================
 *  Thread main loop
 * ============================================================ */
void *keyboard_read_thread(void *argv) {
    char *device_path_arg = argv ? (char *)argv : NULL;
    const char *device_path = device_path_arg;
    struct udev *udev = NULL;
    struct udev_monitor *mon = NULL;
    int mon_fd = -1;

    struct kbd_ctx kc = {0};
    kc.repeat_fd = -1;
    kc.external_enabled = cp0_external_keyboard_config_enabled() != 0;
    kc.explicit_override = env_has_explicit_keyboard_device();
    bool builtin_added = false;
    struct builtin_error_log error_log = {0};
    kc.error_log = &error_log;

    if (device_path != NULL) {
        resolve_builtin_sysname(device_path, kc.builtin_sysname, sizeof(kc.builtin_sysname));
        const bool by_path = strstr(device_path, "/by-path/") != NULL;
        if (!by_path || device_path_is_default_candidate(device_path)) {
            resolve_builtin_syspath_marker(
                device_path, kc.builtin_syspath_marker,
                sizeof(kc.builtin_syspath_marker));
            kc.builtin_identity_established = kc.builtin_syspath_marker[0] != '\0';
        }
    } else {
        size_t candidate_count = 0;
        const char *const *candidates = cp0_keyboard_device_candidates(&candidate_count);
        if (candidates != NULL && candidate_count > 0) {
            resolve_builtin_syspath_marker(
                candidates[0], kc.builtin_syspath_marker, sizeof(kc.builtin_syspath_marker));
        }
        SLOGI("No keyboard device found at startup; retrying built-in every %u ms",
              (unsigned)CP0_KEYBOARD_DEVICE_POLL_INTERVAL_MS);
    }

    /* ---------- 1. libinput path backend + libudev multi-seat discovery ---------- */
    kc.li = libinput_path_create_context(&interface, NULL);
    if (!kc.li) {
        fprintf(stderr, "failed to create libinput path context\n");
        goto out;
    }

    /* Always add the built-in keypad when one was resolved at startup (it may
     * live on seat1 without ID_INPUT_KEYBOARD). A missing node is retried from
     * the event loop so external hotplug is never blocked by it. */
    if (device_path != NULL) {
        const enum kbd_add_result builtin_result =
            kbd_add_device_path(&kc, device_path, NULL, NULL, true);
        builtin_added = builtin_result == KBD_ADD_OK;
        if (!builtin_added) {
            const char *failed_path = device_path;
            report_builtin_add_failure(&error_log, failed_path, builtin_result,
                                       kc.last_open_errno);
            if (builtin_failure_rejects_candidate(builtin_result)) {
                cp0_keyboard_device_reject_candidate(failed_path);
                if (!kc.explicit_override) {
                    kc.builtin_identity_established = false;
                    kc.builtin_syspath_marker[0] = '\0';
                }
            }
            free(device_path_arg);
            device_path_arg = NULL;
            device_path = NULL;
            SLOGW("[KBD] built-in keyboard unavailable; continuing with %s",
                  kc.external_enabled ? "external hotplug" : "builtin recovery");
            fflush(stdout);
        }
    } else {
        SLOGW("[KBD] built-in keyboard unavailable; continuing with %s",
              kc.external_enabled ? "external hotplug" : "builtin recovery");
        fflush(stdout);
    }

    /* Discover existing USB/Bluetooth keyboards across all seats and watch hotplug. */
    uint64_t udev_retry_at_ms = 0;
    if (kc.external_enabled || !builtin_added) {
        if (!start_udev_monitor(&udev, &mon, &mon_fd)) {
            SLOGW("[KBD] udev monitor unavailable; retrying");
            fflush(stdout);
            udev_retry_at_ms = monotonic_ms() + 5000u;
        }
        if (udev) kbd_scan_udev_keyboards(&kc, udev);
        if (!builtin_added && kbd_has_builtin_device(&kc)) builtin_added = true;
        stop_monitor_if_builtin_ready(&kc, &mon, &mon_fd, &udev_retry_at_ms);
    }

    /* ---------- 2. xkbcommon ---------- */
    if (init_xkb(&kc, "us", NULL) < 0) goto out;

    /* ---------- 3. key repeat timerfd ---------- */
    kc.repeat_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    if (kc.repeat_fd < 0) { perror("timerfd_create"); goto out; }

    /* ---------- 4. event loop ---------- */
    const char *builtin_label = "unavailable";
    if (builtin_added) {
        if (kc.builtin_sysname[0])
            builtin_label = kc.builtin_sysname;
        else if (device_path)
            builtin_label = device_path;
        else
            builtin_label = "recovered";
    }
    const bool external_hotplug_enabled = kc.external_enabled && mon_fd >= 0;
    SLOGI("[KBD] Listening on %zu keyboard device(s) (built-in: %s, external: %s, hotplug: %s)",
          kc.device_count,
          builtin_label,
          kc.external_enabled ? "enabled" : "disabled",
          external_hotplug_enabled ? "enabled" : "disabled");
    fflush(stdout);
    if (!drain_libinput_events(&kc, true)) goto out;

    bool paused = false;
    bool fatal = false;
    uint64_t next_config_check_ms =
        cp0_keyboard_next_config_check_ms(monotonic_ms());
    uint64_t next_builtin_probe_ms = 0;
    while (!fatal && !atomic_load_explicit(&keyboard_shutdown_requested,
                                           memory_order_acquire)) {
        if (device_path != NULL && !kbd_has_builtin_device(&kc)) {
            free(device_path_arg);
            device_path_arg = NULL;
            device_path = NULL;
            builtin_added = false;
            next_builtin_probe_ms = 0;
        }
        uint64_t now = monotonic_ms();
        if (cp0_keyboard_config_check_due(now, next_config_check_ms)) {
            next_config_check_ms = cp0_keyboard_next_config_check_ms(now);
            const bool enabled_now = cp0_external_keyboard_config_enabled() != 0;
            struct external_keyboard_control control = {
                &kc, &udev, &mon, &mon_fd, &udev_retry_at_ms, now,
            };
            const cp0_keyboard_external_transition_t transition =
                cp0_keyboard_apply_external_transition(
                    &kc.external_enabled, enabled_now, enable_external_keyboard,
                    disable_external_keyboard, &control);
            if (transition != CP0_KEYBOARD_EXTERNAL_UNCHANGED) fflush(stdout);
        }
        bool probe_attempted = false;
        if (device_path == NULL && !kbd_has_builtin_device(&kc) &&
            now >= next_builtin_probe_ms) {
            next_builtin_probe_ms = now + CP0_KEYBOARD_DEVICE_POLL_INTERVAL_MS;
            bool rejected_before_probe = false;
            size_t probe_candidate_count = 0;
            const char *const *probe_candidates =
                cp0_keyboard_device_candidates(&probe_candidate_count);
            for (size_t i = 0; probe_candidates != NULL && i < probe_candidate_count; ++i) {
                if (cp0_keyboard_device_candidate_is_rejected(probe_candidates[i])) {
                    rejected_before_probe = true;
                    break;
                }
            }
            const char *found = cp0_keyboard_device_resolve_retry();
            bool reportable = false;
            if (found == NULL && rejected_before_probe && !kc.explicit_override)
                schedule_hotplug_rescan(&kc, 0);
            if (found != NULL) {
                char *copy = strdup(found);
                if (copy == NULL) {
                    perror("strdup keyboard_device");
                } else {
                    probe_attempted = true;
                    bool identity_ok = true;
                    const bool from_by_path = strstr(copy, "/by-path/") != NULL;
                    const bool default_candidate = device_path_is_default_candidate(copy);
                    if (from_by_path && default_candidate) {
                        char resolved_marker[512];
                        resolve_builtin_syspath_marker(copy, resolved_marker,
                                                       sizeof(resolved_marker));
                        if (resolved_marker[0] != '\0') {
                            snprintf(kc.builtin_syspath_marker,
                                     sizeof(kc.builtin_syspath_marker), "%s",
                                     resolved_marker);
                            kc.builtin_identity_established = true;
                        }
                    } else if (!from_by_path && !kc.builtin_identity_established) {
                        char resolved_marker[512];
                        resolve_builtin_syspath_marker(copy, resolved_marker,
                                                       sizeof(resolved_marker));
                        if (resolved_marker[0] != '\0') {
                            if (builtin_hardware_matches_known_candidate(copy)) {
                                snprintf(kc.builtin_syspath_marker,
                                         sizeof(kc.builtin_syspath_marker), "%s",
                                         resolved_marker);
                                kc.builtin_identity_established = true;
                            } else {
                                identity_ok = false;
                            }
                        }
                    }
                    if (identity_ok && kc.builtin_syspath_marker[0] != '\0') {
                        char actual[PATH_MAX];
                        if (resolve_device_syspath(copy, actual, sizeof(actual)) &&
                            !syspath_matches_marker(actual, kc.builtin_syspath_marker)) {
                            identity_ok = false;
                        }
                    }
                    if (!identity_ok) {
                        reportable = report_builtin_identity_mismatch(&error_log, found);
                        free(copy);
                        device_path_arg = NULL;
                        device_path = NULL;
                    } else {
                        resolve_builtin_sysname(copy, kc.builtin_sysname, sizeof(kc.builtin_sysname));
                        if (kbd_mark_tracked_builtin(&kc, copy)) {
                            cp0_keyboard_device_clear_rejected_for_path(copy);
                            cp0_keyboard_device_clear_rejected_for_marker(kc.builtin_syspath_marker);
                            device_path_arg = copy;
                            device_path = copy;
                            builtin_added = true;
                            builtin_error_log_reset(&error_log);
                            reportable = true;
                            SLOGI("[KBD] keyboard device already active: %s", copy);
                        } else {
                            const enum kbd_add_result result =
                                kbd_add_device_path(&kc, copy, NULL, NULL, true);
                            if (result == KBD_ADD_OK) {
                                device_path_arg = copy;
                                device_path = copy;
                                builtin_added = true;
                                builtin_error_log_reset(&error_log);
                                reportable = true;
                                SLOGI("[KBD] keyboard device found after startup: %s", copy);
                            } else {
                                free(copy);
                                device_path_arg = NULL;
                                device_path = NULL;
                                if (builtin_failure_rejects_candidate(result)) {
                                    cp0_keyboard_device_reject_candidate(found);
                                    if (!kc.explicit_override) {
                                        kc.builtin_identity_established = false;
                                        kc.builtin_syspath_marker[0] = '\0';
                                    }
                                }
                                reportable = report_builtin_add_failure(
                                    &error_log, found, result, kc.last_open_errno);
                            }
                        }
                    }
                    if (kbd_has_builtin_device(&kc) || reportable) {
                        stop_monitor_if_builtin_ready(&kc, &mon, &mon_fd, &udev_retry_at_ms);
                        fflush(stdout);
                    }
                }
            }
        }
        if (probe_attempted && !drain_libinput_events(&kc, !paused)) {
            fatal = true;
            break;
        }
        if (kc.rescan_pending && now >= kc.rescan_at_ms) {
            kc.rescan_pending = false;
            if (udev) {
                kbd_scan_udev_keyboards(&kc, udev);
                if (!drain_libinput_events(&kc, !paused)) {
                    fatal = true;
                    break;
                }
            }
            stop_monitor_if_builtin_ready(&kc, &mon, &mon_fd, &udev_retry_at_ms);
            if (cp0_keyboard_monitor_recovery_needed(
                    kc.external_enabled, kbd_has_builtin_device(&kc)) &&
                mon_fd < 0 && udev_retry_at_ms == 0) {
                udev_retry_at_ms = now;
            }
        }
        if (cp0_keyboard_monitor_recovery_needed(
                kc.external_enabled, kbd_has_builtin_device(&kc)) &&
            mon_fd < 0 && udev_retry_at_ms != 0 && now >= udev_retry_at_ms) {
            if (start_udev_monitor(&udev, &mon, &mon_fd)) {
                udev_retry_at_ms = 0;
                if (udev) kbd_scan_udev_keyboards(&kc, udev);
                stop_monitor_if_builtin_ready(&kc, &mon, &mon_fd, &udev_retry_at_ms);
            } else {
                udev_retry_at_ms = now + 5000u;
            }
        }

        const int li_fd = libinput_get_fd(kc.li);
        if (li_fd < 0) {
            SLOGE("[KBD] libinput_get_fd failed");
            fflush(stdout);
            break;
        }
        struct pollfd pfds[3] = {
            { .fd = li_fd,        .events = POLLIN, .revents = 0 },
            { .fd = kc.repeat_fd, .events = POLLIN, .revents = 0 },
            { .fd = mon_fd,       .events = POLLIN, .revents = 0 },
        };
        const nfds_t nfds = (mon_fd >= 0) ? 3 : 2;
        int pr = poll(pfds, nfds, 100);
        if (pr < 0) {
            if (errno == EINTR) continue;
            perror("poll");
            break;
        }

        const bool now_paused = atomic_load_explicit(
            &keyboard_paused_flag, memory_order_acquire);
        const bool resume_reset = atomic_exchange_explicit(
            &keyboard_resume_reset_requested, false, memory_order_acq_rel);
        if (now_paused && !paused) {
            kbd_reset_state(&kc);
            kc.fn_pressed = false;
            repeat_stop(&kc);
        } else if (resume_reset) {
            kbd_reset_state(&kc);
            kc.fn_pressed = false;
            repeat_stop(&kc);
        }
        paused = now_paused;
        if (pr == 0) continue;

        /* keyboard event */
        if (pfds[0].revents & POLLIN) {
            if (!drain_libinput_events(&kc, !paused)) {
                fatal = true;
                break;
            }
        }
        if (pfds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            SLOGE("[KBD] libinput fd error 0x%x", (unsigned)pfds[0].revents);
            fflush(stdout);
            fatal = true;
            break;
        }

        /* repeat timer triggered */
        if (kc.repeat_fd >= 0) {
            if (pfds[1].revents & POLLIN) {
                bool repeat_fd_error = false;
                for (;;) {
                    uint64_t exp;
                    const ssize_t read_result = read(kc.repeat_fd, &exp, sizeof(exp));
                    if (read_result == (ssize_t)sizeof(exp)) {
                        if (!paused && kc.repeating) {
                            recover_stale_fn(&kc);
                            /* refresh mods (prevents Shift, etc. from changing during repeat) */
                            kc.repeat_template.mods = get_mods(kc.state) |
                                ((kc.fn_pressed && kc.repeat_builtin) ? KBD_MOD_FN : 0);
                            enqueue_key(&kc.repeat_template);
                        }
                        continue;
                    }
                    if (read_result < 0 && errno == EINTR) continue;
                    if (read_result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                        break;
                    repeat_fd_error = true;
                    break;
                }
                if (repeat_fd_error) {
                    SLOGW("[KBD] repeat timer read failed; disabling key repeat");
                    fflush(stdout);
                    disable_repeat_fd(&kc);
                }
            } else if (pfds[1].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                SLOGW("[KBD] repeat timer fd error 0x%x; disabling key repeat",
                      (unsigned)pfds[1].revents);
                fflush(stdout);
                disable_repeat_fd(&kc);
            }
        }

        /* udev hotplug event */
        if (nfds == 3 && pfds[2].revents) {
            if (pfds[2].revents & POLLIN) {
                if (!drain_libinput_events(&kc, !paused)) {
                    fatal = true;
                    break;
                }
                while (handle_udev_monitor_event(&kc, mon, device_path)) {
                }
                stop_monitor_if_builtin_ready(&kc, &mon, &mon_fd, &udev_retry_at_ms);
                if (!drain_libinput_events(&kc, !paused)) {
                    fatal = true;
                    break;
                }
            }
            if (pfds[2].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                SLOGW("[KBD] udev monitor fd error 0x%x; recreating monitor",
                      (unsigned)pfds[2].revents);
                fflush(stdout);
                if (mon) udev_monitor_unref(mon);
                mon = NULL;
                mon_fd = -1;
                udev_retry_at_ms = monotonic_ms() + 1000u;
            }
        }
    }

out:
    kbd_remove_all_devices(&kc);
    if (kc.repeat_fd >= 0) close(kc.repeat_fd);
    free_xkb(&kc);
    if (mon) udev_monitor_unref(mon);
    if (kc.li) libinput_unref(kc.li);
    if (udev) udev_unref(udev);
    free(device_path_arg);
    return NULL;
}

void init_input(void)
{
    pthread_mutex_lock(&keyboard_thread_mutex);
    if (!cp0_keyboard_thread_can_init(&keyboard_thread_lifecycle)) {
        pthread_mutex_unlock(&keyboard_thread_mutex);
        return;
    }

    cp0_keyboard_queue_init();

    if (LV_EVENT_KEYBOARD == 0)
        LV_EVENT_KEYBOARD = lv_event_register_id();

    const char *app_keyboard_override = getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
    const char *lv_keyboard_override = getenv("LV_LINUX_KEYBOARD_DEVICE");
    const bool explicit_override =
        (app_keyboard_override && app_keyboard_override[0] != '\0') ||
        (lv_keyboard_override && lv_keyboard_override[0] != '\0');
    if (!explicit_override) {
        unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
        unsetenv("LV_LINUX_KEYBOARD_DEVICE");
    }
    const char *resolved_keyboard_device = cp0_keyboard_device_resolve();
    char *keyboard_device_arg = NULL;
    if (resolved_keyboard_device != NULL) {
        keyboard_device_arg = strdup(resolved_keyboard_device);
        if (keyboard_device_arg == NULL) {
            perror("strdup keyboard_device");
            pthread_mutex_unlock(&keyboard_thread_mutex);
            return;
        }
    }

    cp0_keyboard_keymap_load();

    atomic_store_explicit(&keyboard_shutdown_requested, false,
                          memory_order_release);
    if (pthread_create(&keyboard_read_thread_id, NULL, keyboard_read_thread, keyboard_device_arg) != 0) {
        perror("pthread_create keyboard_read_thread");
        free(keyboard_device_arg);
        pthread_mutex_unlock(&keyboard_thread_mutex);
        return;
    }

    cp0_keyboard_thread_mark_started(&keyboard_thread_lifecycle);
    cp0_keyboard_create_lvgl_input_devices();
    pthread_mutex_unlock(&keyboard_thread_mutex);
}

void deinit_input(void)
{
    pthread_t thread;
    int should_join = 0;
    atomic_store_explicit(&keyboard_shutdown_requested, true,
                          memory_order_release);
    pthread_mutex_lock(&keyboard_thread_mutex);
    should_join = cp0_keyboard_thread_begin_deinit(
        &keyboard_thread_lifecycle);
    if (should_join) thread = keyboard_read_thread_id;
    pthread_mutex_unlock(&keyboard_thread_mutex);
    if (!should_join) return;
    const int joined = !pthread_equal(thread, pthread_self()) &&
                       pthread_join(thread, NULL) == 0;
    pthread_mutex_lock(&keyboard_thread_mutex);
    if (joined)
        cp0_keyboard_thread_finish_deinit(&keyboard_thread_lifecycle);
    else
        cp0_keyboard_thread_cancel_deinit(&keyboard_thread_lifecycle);
    pthread_mutex_unlock(&keyboard_thread_mutex);
}
