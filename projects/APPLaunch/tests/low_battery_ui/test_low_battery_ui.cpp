/* SPDX-License-Identifier: MIT */
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "../../main/ui/ui_low_battery.cpp"
#include "../../main/ui/ui_screensaver.cpp"
#include "../../../../ext_components/cp0_lvgl/src/cp0_keyboard_queue.h"
#include "cp0_esc_state.h"
#include "lvgl/src/indev/lv_indev_private.h"
#ifdef TEST_SDL_BACKEND
#include <SDL.h>
#include <sys/wait.h>
#include <unistd.h>
#include "lvgl/src/drivers/sdl/lv_sdl_window.h"
#include "lvgl/src/drivers/sdl/lv_sdl_mouse.h"
#include "lvgl/src/drivers/sdl/lv_sdl_private.h"
extern "C" void init_sdl_input(void);
#endif

extern "C" void test_keyboard_read(lv_indev_t *, lv_indev_data_t *);
#ifdef TEST_SDL_BACKEND
extern "C" lv_indev_t *test_sdl_keyboard_indev_create(void);
extern "C" void test_sdl_keyboard_indev_destroy(lv_indev_t *);
#else
extern "C" void cp0_keyboard_create_lvgl_input_devices(void);
extern "C" void test_device_keyboard_discard_pending_events(void);
#endif

/* ui_screensaver.cpp announces the idle TAB hold through the shared launcher
 * toast.  This harness renders no toast, so record the transitions instead of
 * building the real object. */
static int hold_hint_shows;
static int hold_hint_hides;
static const char *hold_hint_text;

void LauncherToast::show(const char *text) noexcept { (void)text; }

void LauncherToast::show_persistent(const char *text) noexcept
{
    hold_hint_text = text;
    ++hold_hint_shows;
}

void LauncherToast::hide() { ++hold_hint_hides; }

void LauncherToast::shutdown() {}

LauncherToast &launcher_toast()
{
    static LauncherToast toast;
    return toast;
}

static cp0_battery_info_t battery{};
static int shutdown_calls;
static int custom_events;
static int global_events;
static int previous_filter_calls;
static int battery_reads;
static int backlight_maximum = 255;
static int backlight_raw = 128;
static int brightness_config_raw = 128;
static int backlight_suspends;
static int backlight_restores;
static bool fail_backlight_write;
static bool fail_backlight_read;
static std::string screensaver_timeout = "0";
static std::string panel_sleep_time = "30";
/* Power staging stubs for the deep-sleep stage and the page UI lock hand-over.
 * They mirror the platform contract: the status pause flag is process-local,
 * the LED suspend/restore pair and hardware states are idempotent. */
static int status_pause;
static int status_led_suspended;
static int status_led_hw_off;
static int panel_blanked;
static int cpufreq_powersave;
static int cpufreq_saved;
static bool lvgl_idle;
/* The lock screen reads its per-user wallpaper override through the filesystem
 * API.  An empty text means "no override file"; exists_path is the only path
 * the harness reports as readable. */
static std::string wallpaper_config_text;
static std::string wallpaper_exists_path;
static int wallpaper_config_reads;

decltype(cp0_signal_config_api) cp0_signal_config_api;
decltype(cp0_signal_audio_api) cp0_signal_audio_api;
decltype(cp0_signal_filesystem_api) cp0_signal_filesystem_api;
decltype(cp0_signal_settings_api) cp0_signal_settings_api;
decltype(cp0_signal_system_play) cp0_signal_system_play;

/* The sound worker runs off the LVGL thread; the last requested asset is
 * recorded synchronously so expectations do not race it. */
static void assert_sound(const char *expected)
{
    assert(std::strcmp(s_last_sound_asset, expected) == 0);
}

/* Every asset handed to the platform player, in request order.  The lock-screen
 * tests keep using s_last_sound_asset; this records the low-battery cues. */
static std::vector<std::string> played_sounds;

static int sound_plays(const char *asset)
{
    int plays = 0;
    for (const std::string &played : played_sounds)
        if (played == asset) ++plays;
    return plays;
}

extern "C" cp0_battery_info_t cp0_battery_read() { ++battery_reads; return battery; }
extern "C" void cp0_system_shutdown() { ++shutdown_calls; }

extern "C" void cp0_status_pause_set(int paused) { status_pause = paused ? 1 : 0; }
extern "C" int cp0_status_pause_get(void) { return status_pause; }

extern "C" int cp0_status_led_suspend(void)
{
    if (!status_led_suspended) status_led_suspended = 1;
    status_led_hw_off = 1;
    return 0;
}

extern "C" void cp0_status_led_restore(void)
{
    if (!status_led_suspended) return;
    status_led_suspended = 0;
    status_led_hw_off = 0;
}

extern "C" int cp0_panel_fb_blank(int blank)
{
    panel_blanked = blank ? 1 : 0;
    return 0;
}

extern "C" int cp0_cpufreq_powersave_set(int enable)
{
    if (enable) {
        cpufreq_saved = 1;
        cpufreq_powersave = 1;
    } else if (cpufreq_saved) {
        cpufreq_saved = 0;
        cpufreq_powersave = 0;
    }
    return 0;
}

extern "C" int cp0_cpufreq_wake_reset(void)
{
    if (!cpufreq_powersave) return 0;
    cpufreq_powersave = 0;
    return 1;
}

void cp0_lvgl_set_idle(bool idle) { lvgl_idle = idle; }

static void set_battery(int soc, bool charging = false, bool valid = true)
{
    battery.soc = soc;
    battery.flags = charging ? 1 : 0;
    battery.valid = valid ? 1 : 0;
}

static void advance(uint32_t ms)
{
    lv_tick_inc(ms);
    launcher_battery_ui::timer_cb(launcher_battery_ui::warning_timer);
}

static bool visible()
{
    return launcher_battery_ui::overlay &&
        !lv_obj_has_flag(launcher_battery_ui::overlay, LV_OBJ_FLAG_HIDDEN);
}

static void key(uint32_t code, int state, bool consumed, bool builtin = false)
{
    key_item item{};
    item.key_code = code;
    item.key_state = state;
    item.builtin = builtin;
    const int custom_before = custom_events;
    const int global_before = global_events;
    assert(cp0_keyboard_queue_push(&item) == 0);
    lv_indev_data_t data{};
    test_keyboard_read(nullptr, &data);
    assert(custom_events == custom_before + (consumed ? 0 : 1));
    assert(global_events == global_before + (consumed ? 0 : 1));
    assert(consumed ? data.key == 0 : data.key != 0);
}

static int previous_filter(const key_item *)
{
    ++previous_filter_calls;
    return 0;
}

static void snapshot_if_requested(const char *variable = "BATTERY_UI_SNAPSHOT")
{
    const char *path = std::getenv(variable);
    if (!path) return;
    auto *buf = lv_snapshot_take(lv_layer_top(), LV_COLOR_FORMAT_RGB888);
    assert(buf);
    FILE *file = std::fopen(path, "wb");
    assert(file);
    std::fprintf(file, "P6\n%u %u\n255\n", buf->header.w, buf->header.h);
    for (unsigned y = 0; y < buf->header.h; ++y) {
        const auto *row = buf->data + y * buf->header.stride;
        for (unsigned x = 0; x < buf->header.w; ++x) {
            const unsigned char rgb[] = {row[x * 3 + 2], row[x * 3 + 1], row[x * 3]};
            std::fwrite(rgb, 1, 3, file);
        }
    }
    std::fclose(file);
    lv_draw_buf_destroy(buf);
}

/* Unlock the way a user does: any key brings the visible screen up, TAB arms the
 * unlock, ENTER confirms it and the panel slides away. */
static void unlock_screensaver()
{
    assert(ui_screensaver_is_active());
    assert(s_lock.state() == LockscreenState::Locked);

    key(KEY_ESC, KBD_KEY_PRESSED, true);            // (1) -> (2)
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    key(KEY_TAB, KBD_KEY_PRESSED, true);            // (2) -> (3)
    assert(s_lock.state() == LockscreenState::Armed);
    key(KEY_TAB, KBD_KEY_RELEASED, true);

    key(KEY_ENTER, KBD_KEY_PRESSED, true);          // (3) -> unlock
    assert(s_exiting && ui_screensaver_is_active() && !visible());
    advance(100);
    lv_anim_refr_now();
    assert(ui_screensaver_is_active() && !visible());
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    advance(400);
    lv_anim_refr_now();
    assert(!ui_screensaver_is_active());
    assert(lv_obj_has_flag(s_overlay, LV_OBJ_FLAG_HIDDEN));
}

/* (2) -> (3) -> unlock, for callers that already reached (2). */
static void unlock_screensaver_from_pending_unlock()
{
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    key(KEY_TAB, KBD_KEY_PRESSED, true);
    assert(s_lock.state() == LockscreenState::Armed);
    key(KEY_TAB, KBD_KEY_RELEASED, true);
    key(KEY_ENTER, KBD_KEY_PRESSED, true);
    assert(s_exiting && ui_screensaver_is_active());
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    advance(400);
    lv_anim_refr_now();
    assert(!ui_screensaver_is_active());
}

static void test_hold_gesture_enters_lock()
{
    /* A healthy pack keeps the low-battery reminder quiet: while a reminder is
     * up its own filter owns every key, so it would swallow the gesture. */
    set_battery(80);
    advance(3000);
    assert(!visible());

    // The idle timeout stays off so only the gesture can lock the panel.
    screensaver_timeout = "0";
    assert(!ui_screensaver_is_active());
    backlight_raw = 128;
    backlight_suspends = 0;
    backlight_restores = 0;

    // Until the threshold matures the key still belongs to the page; the gesture
    // announces itself first without taking the key over.
    hold_hint_shows = 0;
    hold_hint_hides = 0;
    key(KEY_TAB, KBD_KEY_PRESSED, false);
    advance(499);
    ::timer_cb(s_timer);
    assert(hold_hint_shows == 0);
    advance(1);
    ::timer_cb(s_timer);
    assert(hold_hint_shows == 1);
    assert(std::strcmp(hold_hint_text, "Hold TAB for 3s to lock") == 0);
    advance(2499);
    ::timer_cb(s_timer);
    assert(!ui_screensaver_is_active());
    assert(backlight_raw == 128 && backlight_suspends == 0);
    assert(hold_hint_hides == 0);

    // Auto-repeat keeps the original window instead of restarting it.
    key(KEY_TAB, KBD_KEY_REPEATED, false);
    advance(1);
    ::timer_cb(s_timer);
    assert(ui_screensaver_is_active());
    assert(s_lock.state() == LockscreenState::Locked);
    assert(s_panel.black);
    assert(backlight_raw == 0 && backlight_suspends == 1);
    assert(!s_model.hold_pending());
    // Entering the lock clears the persistent announcement.
    assert(hold_hint_hides == 1);
    assert(lv_obj_get_child_count(s_overlay) == 0);
    assert(s_hint && lv_obj_has_flag(s_hint, LV_OBJ_FLAG_HIDDEN));
    assert_sound("lock.mp3");

    /* The held key cannot walk the machine: its repeats and its release are not
     * fresh presses, so letting go leaves the panel black. */
    key(KEY_TAB, KBD_KEY_REPEATED, true);
    key(KEY_TAB, KBD_KEY_RELEASED, true);
    assert(s_lock.state() == LockscreenState::Locked);
    assert(s_panel.black && backlight_raw == 0);
    assert_sound("lock.mp3");

    // The next fresh press brings the visible screen up.
    key(KEY_ESC, KBD_KEY_PRESSED, true);
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    assert_sound("select.mp3");
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    unlock_screensaver_from_pending_unlock();
}

static void test_screensaver_panel()
{
    // Keep the low-battery reminder out of the way.
    set_battery(80);
    advance(3000);
    assert(!visible());

    lv_display_t *display = lv_display_get_default();
    assert(display);
    const int width = lv_display_get_horizontal_resolution(display);
    const int height = lv_display_get_vertical_resolution(display);
    const int top = AppPageRoot::kTopBarHeightPx;
    assert(top > 0 && height > top);

    backlight_raw = 128;
    backlight_suspends = 0;
    backlight_restores = 0;
    screensaver_timeout = "10";
    advance(10000);
    ::timer_cb(s_timer);

    /* (1) is pure black over the whole display, so it reads as a black screen on
     * every backend; the backlight going down is only a power optimisation. */
    assert(ui_screensaver_is_active());
    assert(!visible());
    assert(s_lock.state() == LockscreenState::Locked);
    assert(s_panel.black);
    assert(s_panel.x == 0 && s_panel.y == 0);
    assert(s_panel.width == width && s_panel.height == height);
    assert(lv_color_eq(lv_obj_get_style_bg_color(s_overlay, LV_PART_MAIN), lv_color_black()));
    assert(backlight_raw == 0 && backlight_suspends == 1);
    assert(s_screen_off_backlight_raw == 128);
    // No artwork is painted, and no frames are driven for a static panel.
    assert(lv_obj_get_child_count(s_overlay) == 0);
    assert(s_hint && lv_obj_has_flag(s_hint, LV_OBJ_FLAG_HIDDEN));
    assert_sound("lock.mp3");

    /* (2) shows the wallpaper with the page's top bar in place and
     * the backlight back, and asks for the first unlock step. */
    screensaver_timeout = "0";
    key(KEY_ESC, KBD_KEY_PRESSED, true);
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    assert(backlight_raw == 128 && backlight_restores == 1);
    assert(!s_panel.black);
    assert(s_panel.y == top && s_panel.height == height - top);
    assert(lv_obj_get_style_bg_image_src(s_overlay, LV_PART_MAIN) == s_background_cache.image());
    assert(s_hint && !lv_obj_has_flag(s_hint, LV_OBJ_FLAG_HIDDEN));
    assert(std::strcmp(lv_label_get_text(s_hint), "Press TAB to unlock") == 0);
    lv_obj_update_layout(s_overlay);
    assert(lv_obj_get_y(s_hint) == 0);
    assert(lv_obj_get_height(s_hint) == top);
    lv_point_t text_size{};
    lv_text_get_size(&text_size, lv_label_get_text(s_hint), &lv_font_montserrat_14,
                     0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    assert(lv_obj_get_width(s_hint) == text_size.x + 5);
    assert(lv_obj_get_style_bg_opa(s_hint, LV_PART_MAIN) == LV_OPA_COVER);
    assert(lv_color_eq(lv_obj_get_style_bg_color(s_hint, LV_PART_MAIN), lv_color_black()));
    auto *snapshot = lv_snapshot_take(lv_layer_top(), LV_COLOR_FORMAT_RGB888);
    assert(snapshot);
    int yellow_pixels = 0;
    for (int y = 0; y < top; ++y) {
        for (int x = 0; x < lv_obj_get_width(s_hint); ++x) {
            const auto *pixel = static_cast<const uint8_t *>(lv_draw_buf_goto_xy(snapshot, x, y));
            if (pixel[2] > 100 && pixel[1] > 70 && pixel[0] < 30) ++yellow_pixels;
        }
    }
    lv_draw_buf_destroy(snapshot);
    assert(yellow_pixels > 100);
    assert_sound("select.mp3");
    key(KEY_ESC, KBD_KEY_RELEASED, true);

    // (3) switches the hint to the confirmation step.
    key(KEY_TAB, KBD_KEY_PRESSED, true);
    assert(s_lock.state() == LockscreenState::Armed);
    assert(std::strcmp(lv_label_get_text(s_hint), "Press ENTER to unlock") == 0);
    lv_text_get_size(&text_size, lv_label_get_text(s_hint), &lv_font_montserrat_14,
                     0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    assert(lv_obj_get_width(s_hint) == text_size.x + 5);
    assert_sound("select.mp3");
    key(KEY_TAB, KBD_KEY_RELEASED, true);

    // A key that is not the confirmation steps back to (2).
    key(KEY_TAB, KBD_KEY_PRESSED, true);
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    assert(std::strcmp(lv_label_get_text(s_hint), "Press TAB to unlock") == 0);
    assert_sound("blocked.mp3");
    key(KEY_TAB, KBD_KEY_RELEASED, true);

    /* The 10 s timeout drops the visible state back to the black screen and puts
     * the backlight down again. */
    const uint32_t before_sleep = lv_tick_get();
    advance(9999);
    ::timer_cb(s_timer);
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    advance(1);
    ::timer_cb(s_timer);
    assert(s_lock.state() == LockscreenState::Locked);
    assert(s_panel.black);
    assert(lv_obj_get_style_bg_image_src(s_overlay, LV_PART_MAIN) == nullptr);
    assert(backlight_raw == 0);
    assert(lv_tick_get() > before_sleep);
    assert(s_hint && lv_obj_has_flag(s_hint, LV_OBJ_FLAG_HIDDEN));
    assert_sound("lock.mp3");

    // ...and the countdown starts over from the next press.
    key(KEY_ESC, KBD_KEY_PRESSED, true);
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    advance(5000);
    ::timer_cb(s_timer);
    key(KEY_ENTER, KBD_KEY_PRESSED, true);
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    advance(9999);
    ::timer_cb(s_timer);
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    advance(1);
    ::timer_cb(s_timer);
    assert(s_lock.state() == LockscreenState::Locked);

    // Full unlock slides the wallpaper away and hides the hint.
    key(KEY_ESC, KBD_KEY_PRESSED, true);
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    key(KEY_TAB, KBD_KEY_PRESSED, true);
    key(KEY_TAB, KBD_KEY_RELEASED, true);
    key(KEY_ENTER, KBD_KEY_PRESSED, true);
    assert_sound("unlock.mp3");
    assert(s_exiting && !s_panel.black);
    assert(s_hint && lv_obj_has_flag(s_hint, LV_OBJ_FLAG_HIDDEN));
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    advance(400);
    lv_anim_refr_now();
    assert(!ui_screensaver_is_active());
    assert(lv_obj_has_flag(s_overlay, LV_OBJ_FLAG_HIDDEN));
}

static void test_background_cache()
{
    LockscreenBackgroundCache cache;
    assert(cache.load(TEST_LOCKSCREEN_BACKGROUND));
    assert(cache.image()->header.w == 320 && cache.image()->header.h == 150);
    const uint8_t *pixels = cache.image()->data;
    // Further activations reuse the owned decoded pixels, without reopening a file.
    assert(cache.load("/missing-lockscreen.png"));
    assert(cache.image()->data == pixels);
    cache.reset();
    assert(!cache.image());
    assert(!cache.load("/missing-lockscreen.png"));
    assert(!cache.load(TEST_LOCKSCREEN_BACKGROUND));
    cache.reset();
    assert(cache.load(TEST_LOCKSCREEN_BACKGROUND));

    // The pixel cap rejects an oversized source from its header alone; the
    // exact boundary still decodes.
    LockscreenBackgroundCache capped;
    assert(!capped.load(TEST_CUSTOM_WALLPAPER, 100ull * 99ull));
    capped.reset();
    assert(capped.load(TEST_CUSTOM_WALLPAPER, 100ull * 100ull));
    assert(capped.image()->header.w == 100 && capped.image()->header.h == 100);
}

static void test_unlock_restarts_idle_timeout()
{
    set_battery(80);
    advance(3000);
    assert(!visible());
    screensaver_timeout = "10";
    backlight_raw = 128;

    for (bool poll_during_exit : {false, true}) {
        key(KEY_ESC, KBD_KEY_PRESSED, false);
        key(KEY_ESC, KBD_KEY_RELEASED, false);
        advance(10000);
        ::timer_cb(s_timer);
        assert(ui_screensaver_is_active() && s_panel.black);

        // Keep auto-lock enabled after a long stay on the lock screen.
        advance(30000);
        key(KEY_ESC, KBD_KEY_PRESSED, true);
        key(KEY_ESC, KBD_KEY_RELEASED, true);
        key(KEY_TAB, KBD_KEY_PRESSED, true);
        key(KEY_TAB, KBD_KEY_RELEASED, true);
        key(KEY_ENTER, KBD_KEY_PRESSED, true);
        key(KEY_ENTER, KBD_KEY_RELEASED, true);
        assert(s_exiting);

        advance(100);
        if (poll_during_exit) ::timer_cb(s_timer);
        assert(s_exiting && !s_panel.black && backlight_raw == 128);
        lv_anim_refr_now();
        advance(400);
        lv_anim_refr_now();
        assert(!ui_screensaver_is_active());

        // A timer firing immediately after the animation must not relock.
        ::timer_cb(s_timer);
        assert(!ui_screensaver_is_active());
        assert(lv_obj_has_flag(s_overlay, LV_OBJ_FLAG_HIDDEN));
        assert(backlight_raw == 128);
        advance(9999);
        ::timer_cb(s_timer);
        assert(!ui_screensaver_is_active());
        advance(1);
        ::timer_cb(s_timer);
        assert(ui_screensaver_is_active() && s_panel.black);

        unlock_screensaver();
        ::timer_cb(s_timer);
        assert(!ui_screensaver_is_active());
        key(KEY_ESC, KBD_KEY_PRESSED, false);
        key(KEY_ESC, KBD_KEY_RELEASED, false);
    }
    screensaver_timeout = "0";
}

static void test_screensaver_black_is_independent_of_backlight()
{
    set_battery(80);
    advance(3000);
    assert(!visible());

    /* The black screen must not depend on the backlight: the simulator, web and
     * win32 backends accept the write and dim nothing, so a panel that relied on
     * it would be fully visible there.  With the write failing outright the
     * panel is still pure black and the backlight is left alone. */
    fail_backlight_write = true;
    backlight_raw = 128;
    screensaver_timeout = "10";
    advance(10000);
    ::timer_cb(s_timer);

    assert(ui_screensaver_is_active());
    assert(s_lock.state() == LockscreenState::Locked);
    assert(s_screen_off_backlight_raw < 0);
    assert(backlight_raw == 128);
    assert(s_panel.black);
    assert(s_panel.x == 0 && s_panel.y == 0);
    assert(s_panel.width == lv_display_get_horizontal_resolution(lv_display_get_default()));
    assert(s_panel.height == lv_display_get_vertical_resolution(lv_display_get_default()));
    assert(lv_color_eq(lv_obj_get_style_bg_color(s_overlay, LV_PART_MAIN), lv_color_black()));

    // Unlocking still works and reveals the wallpaper.
    fail_backlight_write = false;
    screensaver_timeout = "0";
    key(KEY_ESC, KBD_KEY_PRESSED, true);
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    assert(!s_panel.black && s_panel.y == AppPageRoot::kTopBarHeightPx);
    unlock_screensaver_from_pending_unlock();
    assert(status_pause == 0 && !status_led_suspended && !status_led_hw_off);
}

/* Page UI lock hand-over (C3) helpers ------------------------------------- */
static void reset_power_stage()
{
    status_pause = 0;
    status_led_suspended = 0;
    status_led_hw_off = 0;
    panel_blanked = 0;
    cpufreq_powersave = 0;
    cpufreq_saved = 0;
    lvgl_idle = false;
}

static void reset_backlight_counters(int raw = 128)
{
    backlight_raw = raw;
    backlight_suspends = 0;
    backlight_restores = 0;
}

/* Time passes while another program owns the screen: the LVGL tick advances,
 * but no launcher timer is dispatched. */
static void hold_screen(uint32_t ms)
{
    lv_tick_inc(ms);
}

static void enter_lock_state(LockscreenState target)
{
    enter_lockscreen();
    assert(s_lock.state() == LockscreenState::Locked);
    if (target == LockscreenState::Locked) return;
    key(KEY_ESC, KBD_KEY_PRESSED, true);
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    if (target == LockscreenState::PendingUnlock) return;
    key(KEY_TAB, KBD_KEY_PRESSED, true);
    key(KEY_TAB, KBD_KEY_RELEASED, true);
    assert(s_lock.state() == LockscreenState::Armed);
}

/* An awake, unlocked launcher: the external program changes the backlight and
 * holds the screen; release restores the backlight and freezes the idle timer. */
static void test_external_handover_awake_unlocked()
{
    set_battery(80);
    advance(3000);
    assert(!visible());
    reset_power_stage();
    reset_backlight_counters(128);
    screensaver_timeout = "10";
    assert(!ui_screensaver_is_active() && !s_model.active());
    assert(!s_handover.active && !lv_timer_get_paused(s_timer));

    key(KEY_ESC, KBD_KEY_PRESSED, false);
    key(KEY_ESC, KBD_KEY_RELEASED, false);
    advance(9000);
    ::timer_cb(s_timer);
    assert(!ui_screensaver_is_active());
    assert(lv_tick_get() - s_model.last_activity_tick() == 9000);

    ui_screensaver_external_handover_begin();
    assert(s_handover.active && lv_timer_get_paused(s_timer));
    assert(!s_model.active() && !ui_screensaver_is_active());
    assert(s_model.foreground());
    // Begin must not tear down the lock screen or write any hardware.
    assert(backlight_raw == 128 && backlight_suspends == 0 && backlight_restores == 0);
    assert(status_pause == 0 && !status_led_suspended && !s_deep_asleep && !lvgl_idle);

    // The external program owns the screen, blanks the panel and lights it up.
    panel_blanked = 1;
    cpufreq_powersave = 1;
    backlight_raw = 200;
    hold_screen(60000);
    // A timer callback arriving during the hand-over must not advance the state.
    ::timer_cb(s_timer);
    assert(!ui_screensaver_is_active() && !s_model.active());
    assert(backlight_raw == 200);

    ui_screensaver_external_handover_end();
    assert(!s_handover.active && !lv_timer_get_paused(s_timer));
    assert(backlight_raw == 128);
    assert(panel_blanked == 0 && cpufreq_powersave == 0 && !lvgl_idle && !s_deep_asleep);
    assert(status_pause == 0 && !status_led_suspended);
    assert(!ui_screensaver_is_active());
    // 9 s had elapsed before the takeover; the 60 s hold consumes none of the
    // remaining second of the 10 s idle timeout.
    assert(lv_tick_get() - s_model.last_activity_tick() == 9000);
    ::timer_cb(s_timer);
    assert(!ui_screensaver_is_active());
    advance(999);
    ::timer_cb(s_timer);
    assert(!ui_screensaver_is_active());
    advance(1);
    ::timer_cb(s_timer);
    assert(ui_screensaver_is_active() && s_lock.state() == LockscreenState::Locked);
    assert(backlight_raw == 0);

    unlock_screensaver();
    screensaver_timeout = "0";
    assert(!ui_screensaver_is_active() && backlight_raw == 128);
}

/* A key pressed while another program owns the screen, or pressed before a
 * pause and released after it, must not leak its release into the page or
 * global handler once the screen comes back. */
static void test_external_handover_drops_stale_key_release()
{
    set_battery(80);
    advance(3000);
    assert(!ui_screensaver_is_active() && !s_model.active());
    assert(!s_handover.active);

    ui_screensaver_external_handover_begin();
    assert(s_handover.active);
    LVGL_RUN_FLAGE = 0;
    cp0_esc_state_write(KBD_KEY_PRESSED);
    key(KEY_ESC, KBD_KEY_PRESSED, true);
    assert(cp0_esc_state_read() == 0);
    key(KEY_ENTER, KBD_KEY_PRESSED, true);
    assert(!cp0_keyboard_queue_has_data());
    LVGL_RUN_FLAGE = 1;
    ui_screensaver_external_handover_end();
    assert(!s_handover.active);
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    assert(!cp0_keyboard_queue_has_data());

    // Press dispatched before the pause, release arrives after it.
    key(KEY_ENTER, KBD_KEY_PRESSED, false);
    ui_screensaver_external_handover_begin();
    LVGL_RUN_FLAGE = 0;
    cp0_keyboard_queue_clear();
    LVGL_RUN_FLAGE = 1;
    ui_screensaver_external_handover_end();
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    assert(!cp0_keyboard_queue_has_data());

    // Press reaches the key filter while the handover is active (flag still 1),
    // release arrives after the handover ends.
    ui_screensaver_external_handover_begin();
    key(KEY_ENTER, KBD_KEY_PRESSED, true);
    ui_screensaver_external_handover_end();
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    assert(!cp0_keyboard_queue_has_data());

    // More than 32 codes and both builtin/external buckets must be swallowed.
    ui_screensaver_external_handover_begin();
    for (uint32_t code = 2; code <= 45; ++code) {
        key(code, KBD_KEY_PRESSED, true, false);
        key(code, KBD_KEY_PRESSED, true, true);
    }
    ui_screensaver_external_handover_end();
    for (uint32_t code = 2; code <= 45; ++code) {
        key(code, KBD_KEY_RELEASED, true, false);
        key(code, KBD_KEY_RELEASED, true, true);
    }
}

/* An explicit external app launch (Launch::launch_Exec) also sets
 * LVGL_RUN_FLAGE = 0, but automation-injected ESC must still arm the exit
 * state; only the page-takeover hand-over suppresses it. */
static void test_explicit_external_app_injected_escape_state()
{
    LVGL_RUN_FLAGE = 0;
    cp0_esc_state_reset();
    key_item press{};
    press.key_code = KEY_ESC;
    press.key_state = KBD_KEY_PRESSED;
    press.builtin = true;
    assert(cp0_keyboard_queue_push(&press) == 0);
    assert(cp0_esc_state_read() == KBD_KEY_PRESSED);
    assert(!cp0_keyboard_queue_has_data());
    key_item release = press;
    release.key_state = KBD_KEY_RELEASED;
    assert(cp0_keyboard_queue_push(&release) == 0);
    assert(cp0_esc_state_read() == KBD_KEY_RELEASED);
    LVGL_RUN_FLAGE = 1;
    cp0_keyboard_queue_clear();
    assert(!s_handover.active);
    assert(!cp0_keyboard_queue_has_data());
}

/* The hand-over snapshot must not mistake an external program's backlight
 * change (made before the launcher observed the busy token) for the
 * launcher's own working brightness. */
static void test_external_handover_working_backlight()
{
    set_battery(80);
    advance(3000);
    assert(!ui_screensaver_is_active() && !s_model.active());
    screensaver_timeout = "0";
    backlight_raw = 200;
    ui_screensaver_external_handover_begin();
    assert(s_handover.active);
    assert(s_handover.backlight_raw == 128);
    ui_screensaver_external_handover_end();
    assert(backlight_raw == 128);
}

/* Restoring the hand-over snapshot must not depend on reading the hardware
 * backlight: a failed read still restores the captured value, both awake and
 * while keeping deep sleep blanked. */
static void test_external_handover_backlight_read_failure()
{
    set_battery(80);
    advance(3000);
    assert(!visible());
    reset_power_stage();
    reset_backlight_counters(128);
    screensaver_timeout = "0";
    panel_sleep_time = "30";
    assert(!ui_screensaver_is_active() && !s_model.active());

    ui_screensaver_external_handover_begin();
    assert(s_handover.active && s_handover.backlight_raw == 128);
    backlight_raw = 200;
    const int restores_before = backlight_restores;
    fail_backlight_read = true;
    ui_screensaver_external_handover_end();
    fail_backlight_read = false;
    assert(!s_handover.active && !s_deep_asleep && !lvgl_idle);
    assert(backlight_raw == 128 && backlight_restores == restores_before + 1);

    panel_sleep_time = "10";
    reset_power_stage();
    reset_backlight_counters(128);
    enter_lockscreen();
    hold_screen(10000);
    ::timer_cb(s_timer);
    assert(s_deep_asleep && lvgl_idle && panel_blanked == 1 && cpufreq_powersave == 1);
    assert(backlight_raw == 0 && status_pause == 1 && status_led_suspended == 1);

    const int suspends_before = backlight_suspends;
    const int restores_before_deep = backlight_restores;
    ui_screensaver_external_handover_begin();
    assert(s_handover.active && s_handover.deep_asleep && s_handover.backlight_raw == 128);
    panel_blanked = 0;
    cpufreq_powersave = 0;
    status_led_hw_off = 0;
    backlight_raw = 200;
    fail_backlight_read = true;
    ui_screensaver_external_handover_end();
    fail_backlight_read = false;
    assert(!s_handover.active && s_deep_asleep && lvgl_idle);
    assert(panel_blanked == 1 && cpufreq_powersave == 1);
    assert(backlight_raw == 0 && backlight_suspends == suspends_before + 1);
    assert(backlight_restores == restores_before_deep);
    assert(status_pause == 1 && status_led_suspended == 1 && status_led_hw_off == 1);

    key(KEY_ESC, KBD_KEY_PRESSED, true);
    assert(!s_deep_asleep && !lvgl_idle && panel_blanked == 0);
    assert(backlight_raw == 128 && status_pause == 0 && !status_led_suspended && !status_led_hw_off);
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    unlock_screensaver_from_pending_unlock();
    assert(!ui_screensaver_is_active() && backlight_raw == 128);
    panel_sleep_time = "30";
}


/* Lock screen in each state (black, visible, armed): state, overlay and
 * remaining timeout survive a hand-over longer than the 10 s lock timeout. */
static void test_external_handover_lock_states()
{
    set_battery(80);
    advance(3000);
    assert(!visible());
    screensaver_timeout = "0";
    panel_sleep_time = "30";

    for (LockscreenState target :
         {LockscreenState::Locked, LockscreenState::PendingUnlock, LockscreenState::Armed}) {
        reset_power_stage();
        reset_backlight_counters(128);
        assert(!ui_screensaver_is_active());

        enter_lock_state(target);
        assert(ui_screensaver_is_active() && s_model.active());
        assert(s_lock.state() == target);
        const bool black = target == LockscreenState::Locked;
        assert(s_panel.black == black);
        assert(backlight_raw == (black ? 0 : 128));
        assert(s_screen_off_backlight_raw == (black ? 128 : -1));
        assert(status_pause == (black ? 1 : 0));
        assert(status_led_suspended == (black ? 1 : 0));
        assert(status_led_hw_off == (black ? 1 : 0));

        std::string hint_text;
        uint32_t black_age_before = 0;
        if (black) {
            hold_screen(1000);
            black_age_before = lv_tick_get() - s_black_since;
            assert(black_age_before == 1000);
        } else {
            hint_text = lv_label_get_text(s_hint);
            assert(!hint_text.empty() && !lv_obj_has_flag(s_hint, LV_OBJ_FLAG_HIDDEN));
            // Let 2 s of the 10 s visible-state timeout elapse before the lock.
            hold_screen(2000);
        }

        cp0_esc_state_write(KBD_KEY_PRESSED);
        ui_screensaver_external_handover_begin();
        assert(s_handover.active && lv_timer_get_paused(s_timer));
        assert(cp0_esc_state_read() == 0);
        // Begin preserves the lock state, overlay, backlight and status staging.
        assert(ui_screensaver_is_active() && s_model.active());
        assert(s_lock.state() == target);
        assert(s_panel.black == black);
        assert(backlight_raw == (black ? 0 : 128));
        assert(s_screen_off_backlight_raw == (black ? 128 : -1));
        assert(status_pause == (black ? 1 : 0));
        assert(status_led_suspended == (black ? 1 : 0));
        assert(status_led_hw_off == (black ? 1 : 0));
        if (!black) {
            assert(std::strcmp(lv_label_get_text(s_hint), hint_text.c_str()) == 0);
            assert(!lv_obj_has_flag(s_hint, LV_OBJ_FLAG_HIDDEN));
        }

        // The external program takes over the panel, governor and LED stage and
        // lights up the backlight, then holds the screen for 15 s.
        panel_blanked = 1;
        cpufreq_powersave = 1;
        status_led_hw_off = 0;
        backlight_raw = 200;
        hold_screen(15000);
        ::timer_cb(s_timer);
        assert(s_lock.state() == target && ui_screensaver_is_active());
        assert(s_model.active());
        assert(backlight_raw == 200);
        // Keys are swallowed during the hand-over and do not advance the lock.
        key(KEY_ENTER, KBD_KEY_PRESSED, true);
        key(KEY_ENTER, KBD_KEY_RELEASED, true);
        assert(s_lock.state() == target && ui_screensaver_is_active());
        assert(s_model.active());

        ui_screensaver_external_handover_end();
        assert(!s_handover.active && !lv_timer_get_paused(s_timer));
        assert(ui_screensaver_is_active() && s_model.active());
        assert(s_lock.state() == target);
        assert(s_panel.black == black);
        assert(backlight_raw == (black ? 0 : 128));
        assert(s_screen_off_backlight_raw == (black ? 128 : -1));
        assert(status_pause == (black ? 1 : 0));
        assert(status_led_suspended == (black ? 1 : 0));
        assert(status_led_hw_off == (black ? 1 : 0));
        assert(panel_blanked == 0 && cpufreq_powersave == 0 && !lvgl_idle && !s_deep_asleep);
        if (!black) {
            assert(std::strcmp(lv_label_get_text(s_hint), hint_text.c_str()) == 0);
            assert(!lv_obj_has_flag(s_hint, LV_OBJ_FLAG_HIDDEN));
            // 2 s had elapsed; the remaining 8 s of the lock timeout is intact,
            // so the 15 s takeover does not time the visible state out.
            ::timer_cb(s_timer);
            assert(s_lock.state() == target);
            hold_screen(7999);
            ::timer_cb(s_timer);
            assert(s_lock.state() == target);
            hold_screen(1);
            ::timer_cb(s_timer);
            assert(s_lock.state() == LockscreenState::Locked);
            assert(s_panel.black && backlight_raw == 0);
            assert(status_pause == 1 && status_led_suspended == 1 && status_led_hw_off == 1);
            unlock_screensaver();
        } else {
            // The 1 s black age survives the 15 s takeover; after 29 s more the
            // panel sleep stage still fires on schedule.
            assert(lv_tick_get() - s_black_since == black_age_before);
            hold_screen(28999);
            ::timer_cb(s_timer);
            assert(!s_deep_asleep);
            hold_screen(1);
            ::timer_cb(s_timer);
            assert(s_deep_asleep && ui_screensaver_is_active());
            // A real key wakes the panel and returns to the visible lock states.
            key(KEY_ESC, KBD_KEY_PRESSED, true);
            assert(s_lock.state() == LockscreenState::PendingUnlock);
            assert(!s_deep_asleep && !lvgl_idle);
            assert(panel_blanked == 0 && cpufreq_powersave == 0);
            assert(backlight_raw == 128 && status_pause == 0 && !status_led_suspended && !status_led_hw_off);
            key(KEY_ESC, KBD_KEY_RELEASED, true);
            unlock_screensaver_from_pending_unlock();
        }
        assert(!ui_screensaver_is_active() && backlight_raw == 128);
    }
    panel_sleep_time = "30";
    screensaver_timeout = "0";
}

/* A TAB long-press pending when the page UI lock becomes busy is cancelled
 * instead of resumed: its release may be dropped while the runner is paused,
 * so keeping the hold could show a stale hint or lock the screen later. */
static void test_external_handover_cancels_pending_hold()
{
    set_battery(80);
    advance(3000);
    assert(!visible());
    screensaver_timeout = "0";
    panel_sleep_time = "30";
    reset_power_stage();
    reset_backlight_counters(128);
    assert(!ui_screensaver_is_active());

    hold_hint_shows = 0;
    hold_hint_hides = 0;
    // Press and hold TAB; the persistent hint appears after 500 ms.
    key(KEY_TAB, KBD_KEY_PRESSED, false);
    assert(s_model.hold_pending());
    hold_screen(600);
    ::timer_cb(s_timer);
    assert(hold_hint_shows == 1 && s_model.hold_hint_visible());

    // The takeover starts while TAB is still down and its hint is visible.
    ui_screensaver_external_handover_begin();
    assert(s_handover.active);
    assert(!s_model.hold_pending() && !s_model.hold_hint_visible());
    assert(hold_hint_hides == 1);
    // The release is lost/swallowed while the runner is paused.
    hold_screen(15000);
    key(KEY_TAB, KBD_KEY_RELEASED, true);
    ui_screensaver_external_handover_end();
    assert(!s_handover.active);
    assert(!ui_screensaver_is_active());
    assert(!s_model.hold_pending());

    // The old hold must neither show a hint nor fire after the release.
    ::timer_cb(s_timer);
    hold_screen(3000);
    ::timer_cb(s_timer);
    assert(!ui_screensaver_is_active() && s_lock.state() == LockscreenState::Locked);
    assert(hold_hint_shows == 1 && hold_hint_hides == 1);

    // A hold cancelled before its hint would have appeared also stays silent.
    hold_hint_shows = 0;
    hold_hint_hides = 0;
    key(KEY_TAB, KBD_KEY_PRESSED, false);
    hold_screen(200);
    ::timer_cb(s_timer);
    assert(s_model.hold_pending() && !s_model.hold_hint_visible());
    ui_screensaver_external_handover_begin();
    assert(!s_model.hold_pending());
    hold_screen(5000);
    ui_screensaver_external_handover_end();
    key(KEY_TAB, KBD_KEY_RELEASED, false);
    ::timer_cb(s_timer);
    hold_screen(3000);
    ::timer_cb(s_timer);
    assert(!ui_screensaver_is_active());
    assert(hold_hint_shows == 0 && hold_hint_hides == 0);
}

/* Deep-asleep snapshot: the external program unblanks and lights the panel,
 * then release re-asserts the whole deep-sleep hardware state without
 * deep_sleep_exit(), and a key still wakes the lock screen normally. */
static void test_external_handover_deep_sleep()
{
    set_battery(80);
    advance(3000);
    assert(!visible());
    reset_power_stage();
    reset_backlight_counters(128);
    screensaver_timeout = "0";
    panel_sleep_time = "10";

    enter_lockscreen();
    assert(ui_screensaver_is_active() && s_lock.state() == LockscreenState::Locked);
    assert(backlight_raw == 0 && status_pause == 1 && status_led_suspended == 1);
    hold_screen(10000);
    ::timer_cb(s_timer);
    assert(s_deep_asleep && lvgl_idle);
    assert(panel_blanked == 1 && cpufreq_powersave == 1);
    assert(backlight_raw == 0 && status_pause == 1 && status_led_suspended == 1);
    // Timers are disabled for the deep-sleep stage, so the handler bails out.
    assert(lv_timer_handler() == 1);
    const uint32_t black_age_before = lv_tick_get() - s_black_since;
    assert(black_age_before == 10000);

    const int suspends_before = backlight_suspends;
    const int restores_before = backlight_restores;
    ui_screensaver_external_handover_begin();
    assert(s_handover.active && s_handover.deep_asleep && lv_timer_get_paused(s_timer));
    assert(s_deep_asleep && lvgl_idle && panel_blanked == 1 && cpufreq_powersave == 1);
    assert(backlight_raw == 0 && status_pause == 1 && status_led_suspended == 1);
    assert(s_model.active() && s_lock.state() == LockscreenState::Locked);

    // The external program unblanks the panel, lifts powersave, wakes the LED
    // and lights the backlight, then holds the screen for a minute.
    panel_blanked = 0;
    cpufreq_powersave = 0;
    status_led_hw_off = 0;
    backlight_raw = 200;
    hold_screen(60000);
    ::timer_cb(s_timer);
    assert(s_deep_asleep && ui_screensaver_is_active() && backlight_raw == 200);

    ui_screensaver_external_handover_end();
    assert(!s_handover.active && !lv_timer_get_paused(s_timer));
    assert(s_deep_asleep && lvgl_idle);
    assert(panel_blanked == 1 && cpufreq_powersave == 1);
    assert(backlight_raw == 0 && backlight_suspends == suspends_before + 1);
    assert(backlight_restores == restores_before);
    assert(status_pause == 1 && status_led_suspended == 1 && status_led_hw_off == 1);
    assert(s_model.active() && s_lock.state() == LockscreenState::Locked);
    assert(s_panel.black && ui_screensaver_is_active());
    assert(s_screen_off_backlight_raw == 128);
    // The black-panel countdown kept its 10 s of age across the 60 s takeover.
    assert(lv_tick_get() - s_black_since == black_age_before);
    assert(lv_timer_handler() == 1);

    // A real key wakes the panel again and continues through the normal flow.
    key(KEY_ESC, KBD_KEY_PRESSED, true);
    assert(!s_deep_asleep && !lvgl_idle);
    assert(panel_blanked == 0 && cpufreq_powersave == 0);
    assert(backlight_raw == 128 && status_pause == 0 && !status_led_suspended && !status_led_hw_off);
    assert(s_screen_off_backlight_raw == -1);
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    unlock_screensaver_from_pending_unlock();
    assert(!ui_screensaver_is_active() && backlight_raw == 128);

    panel_sleep_time = "30";
    screensaver_timeout = "0";
}

/* Duplicate begin/end, keys during the hand-over and the elapsed-time base. */
static void test_external_handover_idempotence()
{
    set_battery(80);
    advance(3000);
    assert(!visible());
    reset_power_stage();
    reset_backlight_counters(128);
    screensaver_timeout = "10";

    // A hand-over that leaves the hardware alone does not rewrite the backlight.
    ui_screensaver_external_handover_begin();
    assert(s_handover.active && lv_timer_get_paused(s_timer));
    ui_screensaver_external_handover_end();
    assert(!s_handover.active && !lv_timer_get_paused(s_timer));
    assert(backlight_raw == 128 && backlight_suspends == 0 && backlight_restores == 0);
    assert(panel_blanked == 0 && cpufreq_powersave == 0 && !lvgl_idle && !s_deep_asleep);

    // End without a begin is a harmless no-op.
    ui_screensaver_external_handover_end();
    assert(!s_handover.active && !lv_timer_get_paused(s_timer));
    assert(backlight_raw == 128 && backlight_suspends == 0 && backlight_restores == 0);

    key(KEY_ESC, KBD_KEY_PRESSED, false);
    key(KEY_ESC, KBD_KEY_RELEASED, false);
    assert(lv_tick_get() - s_model.last_activity_tick() == 0);

    ui_screensaver_external_handover_begin();
    assert(s_handover.active && lv_timer_get_paused(s_timer));
    backlight_raw = 200;
    panel_blanked = 1;
    cpufreq_powersave = 1;
    hold_screen(5000);
    // A second begin while active must not overwrite the first snapshot/tick.
    ui_screensaver_external_handover_begin();
    assert(s_handover.active && lv_timer_get_paused(s_timer));
    // Keys are swallowed and do not leak to the page, custom events or lock flow.
    key(KEY_ESC, KBD_KEY_PRESSED, true);
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    assert(!s_model.active() && !s_lock.visible());
    hold_screen(5000);

    ui_screensaver_external_handover_end();
    assert(!s_handover.active && !lv_timer_get_paused(s_timer));
    assert(backlight_raw == 128 && panel_blanked == 0 && cpufreq_powersave == 0 && !lvgl_idle);
    // Elapsed is measured from the first begin (10 s), so the idle countdown
    // restarts from now instead of expiring immediately.
    assert(lv_tick_get() - s_model.last_activity_tick() == 0);
    ::timer_cb(s_timer);
    assert(!ui_screensaver_is_active());
    hold_screen(5000);
    ::timer_cb(s_timer);
    assert(!ui_screensaver_is_active());
    hold_screen(4999);
    ::timer_cb(s_timer);
    assert(!ui_screensaver_is_active());
    hold_screen(1);
    ::timer_cb(s_timer);
    assert(ui_screensaver_is_active());

    // A duplicate end after the snapshot is cleared does nothing, even if the
    // hardware changed in between.
    backlight_raw = 77;
    const int restores_before_end = backlight_restores;
    ui_screensaver_external_handover_end();
    assert(backlight_raw == 77);
    assert(backlight_restores == restores_before_end);
    assert(!s_handover.active && !lv_timer_get_paused(s_timer));
    unlock_screensaver();
    screensaver_timeout = "0";
    assert(backlight_raw == 128);
}

/* Hand-over time is not excluded from the low-battery shutdown countdown: it
 * still expires on time after the external program releases the screen. */
static void test_external_handover_does_not_freeze_low_battery_shutdown()
{
    using namespace launcher_battery_ui;
    shutdown_warning();
    reset_power_stage();
    reset_backlight_counters(128);
    screensaver_timeout = "0";
    set_battery(30);
    init_warning();
    assert(!visible());

    set_battery(3);
    advance(3000);
    assert(flow.warning() == LowBatteryWarning::ShutdownCountdown);
    assert(std::strcmp(lv_label_get_text(countdown_label), "Power off in 15s") == 0);
    const int shutdown_before = shutdown_calls;

    ui_screensaver_external_handover_begin();
    assert(s_handover.active);
    hold_screen(16000);
    ui_screensaver_external_handover_end();
    assert(!s_handover.active);
    launcher_battery_ui::timer_cb(launcher_battery_ui::warning_timer);
    assert(shutdown_calls == shutdown_before + 1);

    shutdown_warning();
    set_battery(80);
}

/* If suspending the backlight failed before deep sleep, a deep-sleep hand-over
 * restores the working backlight instead of forcing 0 with no saved value. */
static void test_external_handover_deep_sleep_failed_backlight_suspend()
{
    set_battery(80);
    advance(3000);
    assert(!visible());
    reset_power_stage();
    reset_backlight_counters(128);
    screensaver_timeout = "0";
    panel_sleep_time = "10";
    fail_backlight_write = true;

    enter_lockscreen();
    assert(ui_screensaver_is_active() && s_lock.state() == LockscreenState::Locked);
    assert(s_screen_off_backlight_raw < 0 && backlight_raw == 128);
    hold_screen(10000);
    ::timer_cb(s_timer);
    assert(s_deep_asleep && lvgl_idle && panel_blanked == 1 && cpufreq_powersave == 1);
    assert(backlight_raw == 128);

    const int restores_before = backlight_restores;
    ui_screensaver_external_handover_begin();
    assert(s_handover.active && s_handover.deep_asleep && s_handover.backlight_raw == 128);
    panel_blanked = 0;
    cpufreq_powersave = 0;
    status_led_hw_off = 0;
    backlight_raw = 200;
    hold_screen(5000);
    fail_backlight_write = false;

    ui_screensaver_external_handover_end();
    assert(!s_handover.active && s_deep_asleep && lvgl_idle);
    assert(panel_blanked == 1 && cpufreq_powersave == 1);
    assert(backlight_raw == 128 && backlight_restores == restores_before + 1);
    assert(s_screen_off_backlight_raw < 0 && status_pause == 1 && status_led_suspended == 1 &&
           status_led_hw_off == 1);

    key(KEY_ESC, KBD_KEY_PRESSED, true);
    assert(!s_deep_asleep && !lvgl_idle && panel_blanked == 0);
    assert(backlight_raw == 128);
    assert(s_lock.state() == LockscreenState::PendingUnlock);
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    unlock_screensaver_from_pending_unlock();
    assert(!ui_screensaver_is_active());
    assert(status_pause == 0 && !status_led_suspended && !status_led_hw_off);
    panel_sleep_time = "30";
}

/* The explicit external-app path (ui_screensaver_set_foreground) keeps its
 * semantics: clear the lock, restore the panel and restart the idle interval. */
static void test_explicit_foreground_path_unchanged()
{
    set_battery(80);
    advance(3000);
    assert(!visible());
    screensaver_timeout = "10";
    panel_sleep_time = "30";

    for (LockscreenState target :
         {LockscreenState::Locked, LockscreenState::PendingUnlock, LockscreenState::Armed}) {
        reset_power_stage();
        reset_backlight_counters(128);
        enter_lock_state(target);
        assert(ui_screensaver_is_active() && s_lock.state() == target);

        ui_screensaver_set_foreground(0);
        assert(!ui_screensaver_is_active() && !s_model.active());
        assert(!s_model.foreground());
        assert(s_lock.state() == LockscreenState::Locked);
        assert(lv_obj_has_flag(s_overlay, LV_OBJ_FLAG_HIDDEN));
        assert(s_hint && lv_obj_has_flag(s_hint, LV_OBJ_FLAG_HIDDEN));
        assert(backlight_raw == 128 && s_screen_off_backlight_raw == -1);
        assert(!s_deep_asleep && !lvgl_idle && panel_blanked == 0 && cpufreq_powersave == 0);
        assert(status_pause == 0 && !status_led_suspended);
        assert(!s_handover.active && !lv_timer_get_paused(s_timer));

        ui_screensaver_set_foreground(1);
        assert(s_model.foreground() && !ui_screensaver_is_active());
        assert(lv_tick_get() - s_model.last_activity_tick() == 0);
        hold_screen(9999);
        ::timer_cb(s_timer);
        assert(!ui_screensaver_is_active());
        hold_screen(1);
        ::timer_cb(s_timer);
        assert(ui_screensaver_is_active() && s_lock.state() == LockscreenState::Locked);
        unlock_screensaver();
        assert(!ui_screensaver_is_active() && backlight_raw == 128);
    }
    screensaver_timeout = "0";
}

/* Teardown while a hand-over is active clears the snapshot so a later end
 * cannot re-apply it to the hardware. */
static void test_external_handover_deinit_clears_snapshot()
{
    screensaver_timeout = "0";
    panel_sleep_time = "10";
    reset_power_stage();
    reset_backlight_counters(128);

    enter_lockscreen();
    hold_screen(10000);
    ::timer_cb(s_timer);
    assert(s_deep_asleep && lvgl_idle && panel_blanked == 1 && cpufreq_powersave == 1);
    ui_screensaver_external_handover_begin();
    assert(s_handover.active && s_handover.deep_asleep && lv_timer_get_paused(s_timer));

    // Teardown clears the snapshot and releases the hardware like every other
    // exit path; a later end must not apply the stale deep-sleep snapshot.
    ui_screensaver_deinit();
    assert(!s_handover.active);
    assert(!s_deep_asleep && !lvgl_idle && panel_blanked == 0 && cpufreq_powersave == 0);
    assert(backlight_raw == 128 && status_pause == 0 && !status_led_suspended);

    backlight_raw = 55;
    ui_screensaver_external_handover_end();
    assert(backlight_raw == 55);
    assert(!s_deep_asleep && !lvgl_idle && panel_blanked == 0 && cpufreq_powersave == 0);
    assert(!s_handover.active);

    // Restore the harness state for the remaining legacy tests.
    ui_screensaver_init();
    assert(s_timer && s_overlay && s_background_cache.image());
    assert(s_model.foreground() && !ui_screensaver_is_active());
    panel_sleep_time = "30";
    screensaver_timeout = "0";
    reset_power_stage();
    reset_backlight_counters(128);
}

static void test_screensaver_battery_interaction()
{
    using namespace launcher_battery_ui;
    shutdown_warning();
    set_battery(30);
    init_warning();
    assert(!visible());
    enter_lockscreen();
    assert(ui_screensaver_is_active());

    // An unseen reminder is deferred until the working screen is fully visible.
    const int reads_before = battery_reads;
    set_battery(20);
    advance(3000);
    assert(battery_reads > reads_before);
    assert(flow.warning() == LowBatteryWarning::Reminder && !visible());
    update_warning(battery);
    assert(!visible());
    advance(60000);
    assert(!visible());
    assert(lv_obj_get_child(lv_layer_top(), -1) == s_overlay);
    snapshot_if_requested("BATTERY_SCREENSAVER_SNAPSHOT");
    unlock_screensaver();
    assert(visible());
    snapshot_if_requested("BATTERY_WAKE_SNAPSHOT");
    key(KEY_ENTER, KBD_KEY_PRESSED, true);
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    assert(!visible());
    enter_lockscreen();
    advance(3000);
    unlock_screensaver();
    assert(!visible());

    // Charging and unplugging still rearm the reminder under the screensaver.
    enter_lockscreen();
    set_battery(15, true);
    advance(3000);
    set_battery(15);
    advance(3000);
    assert(flow.warning() == LowBatteryWarning::Reminder && !visible());
    unlock_screensaver();
    assert(visible());

    // Hidden warnings do not flash, steal the foreground, or pause a countdown.
    set_battery(4);
    advance(3000);
    assert(visible());
    enter_lockscreen();
    assert(!visible());
    const lv_opa_t hidden_opacity = lv_obj_get_style_bg_opa(tint, LV_PART_MAIN);
    advance(1000);
    assert(!visible() && lv_obj_get_style_bg_opa(tint, LV_PART_MAIN) == hidden_opacity);
    set_battery(3);
    advance(3000);
    assert(flow.warning() == LowBatteryWarning::ShutdownCountdown && !visible());
    advance(6000);
    unlock_screensaver();
    assert(visible());
    assert(flow.seconds_until_shutdown(lv_tick_get()) == 9);
    assert(std::strcmp(lv_label_get_text(countdown_label), "Power off in 9s") == 0);
    enter_lockscreen();
    assert(!visible());
    const int shutdown_before = shutdown_calls;
    advance(8500);
    assert(shutdown_calls == shutdown_before + 1 && !visible());
    assert(lv_obj_get_child(lv_layer_top(), -1) == s_overlay);
    advance(3000);
    assert(shutdown_calls == shutdown_before + 1);

    // All cancellation paths continue to apply even with every warning hidden.
    for (int recovery : {0, 1, 2, 3}) {
        set_battery(30);
        advance(3000);
        set_battery(3);
        advance(3000);
        advance(12000);
        if (recovery == 0) set_battery(3, true);
        else if (recovery == 1) set_battery(3, false, false);
        else if (recovery == 2) set_battery(4);
        else set_battery(25);
        const int shutdown_before_recovery = shutdown_calls;
        advance(3000);
        assert(!visible() && shutdown_calls == shutdown_before_recovery);
        assert(!flow.shutdown_due(lv_tick_get()));
        unlock_screensaver();
        assert(visible() == (recovery == 2));
        enter_lockscreen();
    }
    stop_screensaver();
    shutdown_warning();
}

/* The cues defer while the lock screen owns the panel: a warning that happens
 * behind the lock must stay silent and then sound exactly once when the overlay
 * is visible again. */
static void test_low_battery_sounds_respect_lockscreen()
{
    using namespace launcher_battery_ui;
    shutdown_warning();
    set_battery(30);
    init_warning();
    assert(!visible());

    const int reminder_before = sound_plays("applaunch-arcade-refund.mp3");
    const int critical_before = sound_plays("applaunch-arcade-warning.mp3");

    enter_lockscreen();
    assert(ui_screensaver_is_active());
    set_battery(20);
    advance(3000);
    assert(flow.warning() == LowBatteryWarning::Reminder && !visible());
    advance(3000);
    assert(sound_plays("applaunch-arcade-refund.mp3") == reminder_before);

    unlock_screensaver();
    assert(visible());
    assert(sound_plays("applaunch-arcade-refund.mp3") == reminder_before + 1);
    advance(3000);
    assert(sound_plays("applaunch-arcade-refund.mp3") == reminder_before + 1);

    // Jumping straight into the shutdown countdown is still a single cue.
    enter_lockscreen();
    set_battery(2);
    advance(3000);
    assert(flow.warning() == LowBatteryWarning::ShutdownCountdown && !visible());
    assert(sound_plays("applaunch-arcade-warning.mp3") == critical_before);
    advance(1000);
    assert(sound_plays("applaunch-arcade-warning.mp3") == critical_before);

    unlock_screensaver();
    assert(visible());
    assert(sound_plays("applaunch-arcade-warning.mp3") == critical_before + 1);
    advance(3000);
    assert(sound_plays("applaunch-arcade-warning.mp3") == critical_before + 1);

    stop_screensaver();
    shutdown_warning();
}

/* Recovery while locked must re-arm the cue even though the render is postponed:
 * a new low-battery cycle that starts behind the lock still announces itself
 * once the overlay returns. */
static void test_low_battery_sounds_rearm_while_locked()
{
    using namespace launcher_battery_ui;
    shutdown_warning();
    set_battery(15);
    init_warning();
    assert(visible());

    const int reminder_before = sound_plays("applaunch-arcade-refund.mp3");

    // Charge behind the lock, then unplug: the new Reminder is still deferred.
    enter_lockscreen();
    assert(ui_screensaver_is_active());
    set_battery(15, true);
    advance(3000);
    assert(flow.warning() == LowBatteryWarning::None);
    set_battery(15);
    advance(3000);
    assert(flow.warning() == LowBatteryWarning::Reminder && !visible());
    assert(sound_plays("applaunch-arcade-refund.mp3") == reminder_before);

    unlock_screensaver();
    assert(visible());
    assert(sound_plays("applaunch-arcade-refund.mp3") == reminder_before + 1);
    advance(3000);
    assert(sound_plays("applaunch-arcade-refund.mp3") == reminder_before + 1);

    // The critical cue re-arms the same way after charging behind the lock.
    set_battery(25);
    advance(3000);
    assert(!visible());
    set_battery(4);
    advance(3000);
    assert(visible());
    const int critical_before = sound_plays("applaunch-arcade-warning.mp3");

    enter_lockscreen();
    set_battery(4, true);
    advance(3000);
    assert(flow.warning() == LowBatteryWarning::None);
    set_battery(4);
    advance(3000);
    assert(flow.warning() == LowBatteryWarning::Low && !visible());
    assert(sound_plays("applaunch-arcade-warning.mp3") == critical_before);

    unlock_screensaver();
    assert(visible());
    assert(sound_plays("applaunch-arcade-warning.mp3") == critical_before + 1);
    set_battery(3);
    advance(3000);
    assert(flow.warning() == LowBatteryWarning::ShutdownCountdown);
    assert(sound_plays("applaunch-arcade-warning.mp3") == critical_before + 1);

    stop_screensaver();
    shutdown_warning();
}

/* The optional ~/.config/APPLaunch/config.json entry replaces the packaged
 * wallpaper; anything unreadable or undecodable keeps lockscreen.png. */
static void test_wallpaper_override()
{
    const int reads_before = wallpaper_config_reads;

    wallpaper_exists_path = TEST_CUSTOM_WALLPAPER;
    wallpaper_config_text = std::string("{\"lockscreen_wallpaper\": \"") +
                            TEST_CUSTOM_WALLPAPER + "\"}";
    ui_screensaver_init();
    assert(wallpaper_config_reads > reads_before);
    assert(s_background_cache.image());
    assert(s_background_cache.image()->header.w == 100);
    assert(s_background_cache.image()->header.h == 100);
    ui_screensaver_deinit();

    /* A configured path the filesystem reports as unreadable keeps the
     * packaged wallpaper and is still reported for logging. */
    wallpaper_exists_path = "/some-other-wallpaper.png";
    wallpaper_config_text =
        "{\"lockscreen_wallpaper\": \"/missing-custom-wallpaper.png\"}";
    ui_screensaver_init();
    assert(s_background_cache.image());
    assert(s_background_cache.image()->header.w == 320);
    assert(s_background_cache.image()->header.h == 150);
    ui_screensaver_deinit();

    /* A readable path that cannot be decoded falls back the same way. */
    wallpaper_exists_path = "/missing-custom-wallpaper.png";
    ui_screensaver_init();
    assert(s_background_cache.image());
    assert(s_background_cache.image()->header.w == 320);
    assert(s_background_cache.image()->header.h == 150);
    ui_screensaver_deinit();

    /* A malformed file is ignored the same way. */
    wallpaper_config_text = "not json";
    ui_screensaver_init();
    assert(s_background_cache.image());
    assert(s_background_cache.image()->header.w == 320);
    ui_screensaver_deinit();

    wallpaper_config_text.clear();
    wallpaper_exists_path.clear();
}

static void test_pointer_anim_cb(void *, int32_t) {}

#ifdef TEST_SDL_BACKEND
static int sdl_driver_mouse_presses;
static int sdl_driver_mouse_releases;
static int sdl_driver_mouse_clicks;
static int sdl_driver_mouse_long_presses;

static void count_sdl_driver_mouse_events(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) ++sdl_driver_mouse_presses;
    if (code == LV_EVENT_RELEASED) ++sdl_driver_mouse_releases;
    if (code == LV_EVENT_CLICKED) ++sdl_driver_mouse_clicks;
    if (code == LV_EVENT_LONG_PRESSED) ++sdl_driver_mouse_long_presses;
}

static int run_sdl_driver_mouse_handover_test()
{
    setenv("SDL_VIDEODRIVER", "dummy", 1);
    setenv("SDL_RENDER_DRIVER", "software", 1);
    lv_init();
    lv_display_t *disp = lv_sdl_window_create(320, 170);
    if (!disp) return 2;
    init_sdl_input();
    lv_obj_t *button = lv_button_create(lv_screen_active());
    if (!button) return 3;
    lv_obj_set_pos(button, 0, 0);
    lv_obj_set_size(button, 100, 60);
    lv_obj_add_event_cb(button, count_sdl_driver_mouse_events, LV_EVENT_ALL, nullptr);
    lv_obj_update_layout(button);
    lv_indev_t *mouse = nullptr;
    for (lv_indev_t *it = lv_indev_get_next(nullptr); it != nullptr;
         it = lv_indev_get_next(it)) {
        if (lv_indev_get_type(it) == LV_INDEV_TYPE_POINTER) {
            mouse = it;
            break;
        }
    }
    if (!mouse) return 4;
    SDL_Window *window = lv_sdl_window_get_window(disp);
    if (!window) return 5;
    const Uint32 window_id = SDL_GetWindowID(window);

    auto send_button = [&](Uint32 type) {
        SDL_Event ev{};
        ev.type = type;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.windowID = window_id;
        ev.button.clicks = 1;
        ev.button.x = 20;
        ev.button.y = 20;
        lv_sdl_mouse_handler(&ev);
    };

    send_button(SDL_MOUSEBUTTONDOWN);
    if (sdl_driver_mouse_presses != 1 || !lv_obj_has_state(button, LV_STATE_PRESSED)) return 6;
    cp0_keyboard_discard_pending_events();
    if (sdl_driver_mouse_presses != 1 || sdl_driver_mouse_clicks != 0 ||
        sdl_driver_mouse_long_presses != 0 ||
        lv_obj_has_state(button, LV_STATE_PRESSED) ||
        mouse->state != LV_INDEV_STATE_RELEASED || mouse->pointer.act_obj != nullptr)
        return 7;
    lv_indev_read(mouse);
    if (sdl_driver_mouse_presses != 1 || sdl_driver_mouse_long_presses != 0 ||
        sdl_driver_mouse_clicks != 0)
        return 8;
    send_button(SDL_MOUSEBUTTONDOWN);
    if (sdl_driver_mouse_presses != 2 || sdl_driver_mouse_long_presses != 0) return 9;
    send_button(SDL_MOUSEBUTTONUP);
    if (sdl_driver_mouse_clicks != 1 || sdl_driver_mouse_releases != 1) return 10;
    return 0;
}

static void test_sdl_mouse_driver_handover_first_click()
{
    const pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) _exit(run_sdl_driver_mouse_handover_test());
    int status = 0;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static int sdl_key_press_events;
static int sdl_key_click_events;

static void count_sdl_key_events(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) ++sdl_key_press_events;
    if (code == LV_EVENT_CLICKED) ++sdl_key_click_events;
}

/* A key pressed before a page takeover is released while the launcher is
 * paused; the next fresh press after resume must still reach the focused
 * object once. */
static void test_sdl_keyboard_handover_first_key()
{
    lv_obj_t *button = lv_button_create(lv_screen_active());
    assert(button != nullptr);
    lv_obj_add_event_cb(button, count_sdl_key_events, LV_EVENT_ALL, nullptr);
    lv_group_t *group = lv_group_create();
    assert(group != nullptr);
    lv_group_add_obj(group, button);
    lv_group_focus_obj(button);
    lv_indev_t *indev = test_sdl_keyboard_indev_create();
    assert(indev != nullptr);
    lv_indev_set_group(indev, group);

    cp0_keyboard_queue_clear();
    sdl_key_press_events = 0;
    sdl_key_click_events = 0;

    key_item press{};
    press.key_code = KEY_ENTER;
    press.key_state = KBD_KEY_PRESSED;
    press.builtin = true;
    assert(cp0_keyboard_queue_push(&press) == 0);
    lv_indev_read(indev);
    assert(sdl_key_press_events == 1);
    assert(lv_obj_has_state(button, LV_STATE_PRESSED));

    lv_indev_set_group(indev, nullptr);
    LVGL_RUN_FLAGE = 0;
    cp0_keyboard_queue_clear();
    cp0_keyboard_discard_pending_events();
    key_item release = press;
    release.key_state = KBD_KEY_RELEASED;
    assert(cp0_keyboard_queue_push(&release) == 0);
    lv_indev_set_group(indev, group);
    lv_indev_wait_release(indev);
    cp0_keyboard_queue_clear();
    cp0_keyboard_discard_pending_events();
    assert(indev->wait_until_release == 0);
    assert(!lv_obj_has_state(button, LV_STATE_PRESSED));
    LVGL_RUN_FLAGE = 1;

    const int before_next_press = sdl_key_press_events;
    assert(cp0_keyboard_queue_push(&press) == 0);
    lv_indev_read(indev);
    assert(sdl_key_press_events == before_next_press + 1);
    assert(cp0_keyboard_queue_push(&release) == 0);
    lv_indev_read(indev);
    cp0_keyboard_queue_clear();

    test_sdl_keyboard_indev_destroy(indev);
    lv_group_delete(group);
    lv_obj_delete(button);
}

static int sdl_pointer_press_events;
static int sdl_pointer_click_events;
static int sdl_pointer_long_events;
static bool sdl_pointer_is_down;

static void test_sdl_pointer_read(lv_indev_t *, lv_indev_data_t *data)
{
    data->point.x = 20;
    data->point.y = 20;
    data->state = sdl_pointer_is_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void count_sdl_pointer_events(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) ++sdl_pointer_press_events;
    if (code == LV_EVENT_CLICKED) ++sdl_pointer_click_events;
    if (code == LV_EVENT_LONG_PRESSED) ++sdl_pointer_long_events;
}

static void test_sdl_pointer_handover_first_click()
{
    lv_obj_t *button = lv_button_create(lv_screen_active());
    assert(button != nullptr);
    lv_obj_set_pos(button, 0, 0);
    lv_obj_set_size(button, 100, 60);
    lv_obj_add_event_cb(button, count_sdl_pointer_events, LV_EVENT_ALL, nullptr);
    lv_obj_update_layout(button);
    lv_indev_t *indev = lv_indev_create();
    assert(indev != nullptr);
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, test_sdl_pointer_read);
    lv_indev_set_mode(indev, LV_INDEV_MODE_EVENT);

    sdl_pointer_press_events = 0;
    sdl_pointer_click_events = 0;
    sdl_pointer_long_events = 0;
    sdl_pointer_is_down = true;
    lv_indev_read(indev);
    assert(sdl_pointer_press_events == 1);

    lv_tick_inc(5000);
    sdl_pointer_is_down = false;
    lv_indev_wait_release(indev);
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, indev);
    lv_anim_set_exec_cb(&anim, test_pointer_anim_cb);
    lv_anim_set_values(&anim, 0, 10);
    lv_anim_set_duration(&anim, 1000);
    lv_anim_t *started = lv_anim_start(&anim);
    assert(started != nullptr);
    indev->scroll_throw_anim = started;
    cp0_keyboard_discard_pending_events();
    assert(indev->wait_until_release == 0);
    assert(indev->scroll_throw_anim == nullptr);
    assert(lv_anim_get(indev, test_pointer_anim_cb) == nullptr);
    assert(sdl_pointer_long_events == 0);
    assert(sdl_pointer_click_events == 0);
    assert(!lv_obj_has_state(button, LV_STATE_PRESSED));

    sdl_pointer_is_down = true;
    lv_indev_read(indev);
    assert(sdl_pointer_press_events == 2);
    assert(sdl_pointer_long_events == 0);
    sdl_pointer_is_down = false;
    lv_indev_read(indev);
    assert(sdl_pointer_click_events == 1);

    lv_indev_delete(indev);
    lv_obj_delete(button);
}
#else
static int device_key_press_events;
static int device_key_click_events;

static void count_device_key_events(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) ++device_key_press_events;
    if (code == LV_EVENT_CLICKED) ++device_key_click_events;
}

static void test_device_keyboard_handover_first_key()
{
    cp0_keyboard_create_lvgl_input_devices();
    lv_indev_t *indev = nullptr;
    for (lv_indev_t *it = lv_indev_get_next(nullptr); it != nullptr;
         it = lv_indev_get_next(it)) {
        if (lv_indev_get_type(it) == LV_INDEV_TYPE_KEYPAD) {
            indev = it;
            break;
        }
    }
    assert(indev != nullptr);

    lv_obj_t *button = lv_button_create(lv_screen_active());
    assert(button != nullptr);
    lv_obj_add_event_cb(button, count_device_key_events, LV_EVENT_ALL, nullptr);
    lv_group_t *group = lv_group_create();
    assert(group != nullptr);
    lv_group_add_obj(group, button);
    lv_group_focus_obj(button);
    lv_indev_set_group(indev, group);

    cp0_keyboard_queue_clear();
    device_key_press_events = 0;
    device_key_click_events = 0;
    key_item press{};
    press.key_code = KEY_ENTER;
    press.key_state = KBD_KEY_PRESSED;
    press.builtin = true;
    assert(cp0_keyboard_queue_push(&press) == 0);
    lv_indev_read(indev);
    assert(device_key_press_events == 1);
    assert(lv_obj_has_state(button, LV_STATE_PRESSED));

    LVGL_RUN_FLAGE = 0;
    cp0_keyboard_queue_clear();
    lv_indev_wait_release(indev);
    test_device_keyboard_discard_pending_events();
    assert(indev->wait_until_release == 0);
    assert(!lv_obj_has_state(button, LV_STATE_PRESSED));
    LVGL_RUN_FLAGE = 1;
    lv_indev_read(indev);
    assert(device_key_click_events == 0);

    key_item fresh{};
    fresh.key_code = KEY_ENTER;
    fresh.key_state = KBD_KEY_PRESSED;
    fresh.builtin = true;
    assert(cp0_keyboard_queue_push(&fresh) == 0);
    lv_indev_read(indev);
    assert(device_key_press_events == 2);
    fresh.key_state = KBD_KEY_RELEASED;
    assert(cp0_keyboard_queue_push(&fresh) == 0);
    lv_indev_read(indev);
    assert(device_key_click_events == 1);

    lv_indev_set_group(indev, nullptr);
    lv_indev_delete(indev);
    lv_group_delete(group);
    lv_obj_delete(button);
}

static int device_pointer_press_events;
static int device_pointer_click_events;
static int device_pointer_long_events;
static bool device_pointer_is_down;

static void test_device_pointer_read(lv_indev_t *, lv_indev_data_t *data)
{
    data->point.x = 20;
    data->point.y = 20;
    data->state = device_pointer_is_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void count_device_pointer_events(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) ++device_pointer_press_events;
    if (code == LV_EVENT_CLICKED) ++device_pointer_click_events;
    if (code == LV_EVENT_LONG_PRESSED) ++device_pointer_long_events;
}

static void test_device_pointer_handover_first_click()
{
    lv_obj_t *button = lv_button_create(lv_screen_active());
    assert(button != nullptr);
    lv_obj_set_pos(button, 0, 0);
    lv_obj_set_size(button, 100, 60);
    lv_obj_add_event_cb(button, count_device_pointer_events, LV_EVENT_ALL, nullptr);
    lv_obj_update_layout(button);
    lv_indev_t *indev = lv_indev_create();
    assert(indev != nullptr);
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, test_device_pointer_read);
    lv_indev_set_mode(indev, LV_INDEV_MODE_EVENT);

    device_pointer_press_events = 0;
    device_pointer_click_events = 0;
    device_pointer_long_events = 0;
    device_pointer_is_down = true;
    lv_indev_read(indev);
    assert(device_pointer_press_events == 1);
    assert(lv_obj_has_state(button, LV_STATE_PRESSED));

    lv_tick_inc(5000);
    device_pointer_is_down = false;
    lv_indev_wait_release(indev);
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, indev);
    lv_anim_set_exec_cb(&anim, test_pointer_anim_cb);
    lv_anim_set_values(&anim, 0, 10);
    lv_anim_set_duration(&anim, 1000);
    lv_anim_t *started = lv_anim_start(&anim);
    assert(started != nullptr);
    indev->scroll_throw_anim = started;
    test_device_keyboard_discard_pending_events();
    assert(indev->wait_until_release == 0);
    assert(indev->scroll_throw_anim == nullptr);
    assert(lv_anim_get(indev, test_pointer_anim_cb) == nullptr);
    assert(device_pointer_long_events == 0);
    assert(device_pointer_click_events == 0);
    assert(!lv_obj_has_state(button, LV_STATE_PRESSED));

    device_pointer_is_down = true;
    lv_indev_read(indev);
    assert(device_pointer_press_events == 2);
    assert(device_pointer_long_events == 0);
    device_pointer_is_down = false;
    lv_indev_read(indev);
    assert(device_pointer_click_events == 1);

    lv_indev_delete(indev);
    lv_obj_delete(button);
}
#endif

int main()
{
    using namespace launcher_battery_ui;
#ifdef TEST_SDL_BACKEND
    test_sdl_mouse_driver_handover_first_click();
#endif
    lv_init();
    auto *display = lv_display_create(320, 170);
    assert(display);
    LV_EVENT_KEYBOARD = lv_event_register_id();
    lv_obj_add_event_cb(lv_screen_active(), [](lv_event_t *) { ++custom_events; },
                       static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD), nullptr);
    cp0_keyboard_set_global_key_handler([](const key_item *) { ++global_events; });
    cp0_keyboard_set_key_filter(previous_filter);
    cp0_signal_config_api.append([](std::list<std::string> arguments,
                                    std::function<void(int, std::string)> reply) {
        const std::string key =
            arguments.size() >= 2 ? *std::next(arguments.begin()) : std::string();
        if (reply) {
            if (key == "panel_sleep_time")
                reply(0, panel_sleep_time);
            else if (key == "brightness")
                reply(0, std::to_string(brightness_config_raw));
            else
                reply(0, screensaver_timeout);
        }
    });
    cp0_signal_audio_api.append([](std::list<std::string>, std::function<void(int, std::string)> reply) {
        if (reply) reply(0, "");
    });
    cp0_signal_system_play.append([](std::string asset) { played_sounds.push_back(asset); });
    cp0_signal_filesystem_api.append([](std::list<std::string> arguments,
                                        std::function<void(int, std::string)> reply) {
        assert(!arguments.empty());
        const std::string command = arguments.front();
        if (command == "ReadFile") {
            ++wallpaper_config_reads;
            if (reply) {
                if (wallpaper_config_text.empty()) reply(-1, "");
                else reply(0, wallpaper_config_text);
            }
            return;
        }
        if (command == "Exists") {
            const bool exists = arguments.size() >= 2 &&
                                *std::next(arguments.begin()) == wallpaper_exists_path;
            if (reply) reply(0, exists ? "1" : "0");
            return;
        }
        if (reply) reply(0, arguments.back() == "lockscreen.png"
                               ? TEST_LOCKSCREEN_BACKGROUND : "/missing-screensaver-test-image.png");
    });
    cp0_signal_settings_api.append([](std::list<std::string> arguments,
                                      std::function<void(int, std::string)> reply) {
        assert(!arguments.empty());
        const std::string command = arguments.front();
        if (command == "BacklightMax") {
            if (reply) reply(0, std::to_string(backlight_maximum));
        } else if (command == "BacklightRead") {
            if (fail_backlight_read) {
                if (reply) reply(-1, "backlight read failed");
            } else if (reply) {
                reply(0, std::to_string(backlight_raw));
            }
        } else if (command == "BacklightWrite") {
            if (fail_backlight_write) {
                if (reply) reply(-1, "backlight write failed");
            } else {
                backlight_raw = std::stoi(*std::next(arguments.begin()));
                if (backlight_raw == 0) ++backlight_suspends;
                else ++backlight_restores;
                if (reply) reply(0, std::to_string(backlight_raw));
            }
        } else {
            assert(false);
        }
    });
    ui_screensaver_init();
    assert(s_timer && s_overlay);
    assert(s_background_cache.image());
    test_background_cache();

    set_battery(20);
    init_warning();
    assert(visible());
    assert(std::strstr(lv_label_get_text(message_label), "Press Enter to close"));
    // One refund cue per low-battery cycle, even though the timer re-renders.
    assert(sound_plays("applaunch-arcade-refund.mp3") == 1);
    snapshot_if_requested();
    advance(60000);
    assert(visible());
    assert(sound_plays("applaunch-arcade-refund.mp3") == 1);
    set_battery(19);
    advance(3000);
    assert(std::strcmp(lv_label_get_text(countdown_label), "Battery: 19%") == 0);
    assert(lv_obj_get_style_bg_opa(tint, LV_PART_MAIN) == LV_OPA_TRANSP);
    assert(sound_plays("applaunch-arcade-refund.mp3") == 1);
    key(KEY_ESC, KBD_KEY_PRESSED, true);
    key(KEY_ESC, KBD_KEY_RELEASED, true);
    assert(visible());
    key(KEY_ENTER, KBD_KEY_REPEATED, true);
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    assert(visible());

    screensaver_timeout = "10";
    advance(10000);
    ::timer_cb(s_timer);
    assert(ui_screensaver_is_active() && !visible());
    screensaver_timeout = "0";
    unlock_screensaver();
    assert(visible());
    key(KEY_DOWN, KBD_KEY_PRESSED, true);
    key(KEY_ENTER, KBD_KEY_PRESSED, true);
    assert(!visible());
    key(KEY_ENTER, KBD_KEY_REPEATED, true);
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    key(KEY_DOWN, KBD_KEY_REPEATED, true);
    key(KEY_DOWN, KBD_KEY_RELEASED, true);
    key(KEY_ENTER, KBD_KEY_PRESSED, false);
    key(KEY_ENTER, KBD_KEY_RELEASED, false);
    assert(previous_filter_calls == 2);
    advance(60000);
    assert(!visible());

    set_battery(15, true);
    advance(3000);
    set_battery(15);
    advance(3000);
    assert(visible());
    // Recovery re-arms the reminder for the next low-battery cycle.
    assert(sound_plays("applaunch-arcade-refund.mp3") == 2);
    key(KEY_KPENTER, KBD_KEY_PRESSED, true);
    assert(!visible());
    key(KEY_KPENTER, KBD_KEY_RELEASED, true);
    advance(3000);
    assert(!visible());

    set_battery(10, true);
    advance(3000);
    set_battery(10);
    advance(3000);
    key(KEY_ENTER, KBD_KEY_REPEATED, true);
    set_battery(10, false, false);
    advance(3000);
    assert(!visible());
    key(KEY_ENTER, KBD_KEY_RELEASED, true);
    set_battery(10);
    advance(3000);
    assert(!visible());

    set_battery(4);
    advance(3000);
    assert(visible());
    assert(lv_obj_get_style_bg_opa(tint, LV_PART_MAIN) == LV_OPA_20);
    assert(sound_plays("applaunch-arcade-warning.mp3") == 1);
    advance(500);
    assert(lv_obj_get_style_bg_opa(tint, LV_PART_MAIN) == LV_OPA_50);
    key(KEY_ENTER, KBD_KEY_PRESSED, false);
    key(KEY_ENTER, KBD_KEY_RELEASED, false);
    assert(visible());
    advance(3000);
    assert(sound_plays("applaunch-arcade-warning.mp3") == 1);

    set_battery(3);
    advance(3000);
    assert(std::strcmp(lv_label_get_text(countdown_label), "Power off in 15s") == 0);
    // Low -> ShutdownCountdown promotes the same critical phase, not a new cue.
    assert(sound_plays("applaunch-arcade-warning.mp3") == 1);
    advance(12000);
    set_battery(3, true);
    advance(3000);
    assert(shutdown_calls == 0 && !visible());
    set_battery(3);
    advance(3000);
    assert(sound_plays("applaunch-arcade-warning.mp3") == 2);
    advance(15000);
    assert(shutdown_calls == 1);
    advance(3000);
    assert(shutdown_calls == 1);

    set_battery(10);
    advance(3000);
    lv_obj_delete(message_label);
    advance(250);
    assert(message_label && visible());
    test_hold_gesture_enters_lock();
    test_screensaver_panel();
    test_unlock_restarts_idle_timeout();
    test_screensaver_black_is_independent_of_backlight();
    test_external_handover_awake_unlocked();
    test_external_handover_working_backlight();
    test_external_handover_backlight_read_failure();
    test_external_handover_drops_stale_key_release();
    test_explicit_external_app_injected_escape_state();
    test_external_handover_cancels_pending_hold();
    test_external_handover_lock_states();
    test_external_handover_deep_sleep();
    test_external_handover_idempotence();
    test_external_handover_does_not_freeze_low_battery_shutdown();
    test_external_handover_deep_sleep_failed_backlight_suspend();
    test_explicit_foreground_path_unchanged();
    test_external_handover_deinit_clears_snapshot();
    shutdown_warning();
    assert(!overlay && !warning_timer);
    assert(cp0_keyboard_get_key_filter() == previous_filter);
    test_screensaver_battery_interaction();
    test_low_battery_sounds_respect_lockscreen();
    test_low_battery_sounds_rearm_while_locked();

    ui_screensaver_deinit();
    test_wallpaper_override();
    cp0_keyboard_set_key_filter(nullptr);
#ifdef TEST_SDL_BACKEND
    test_sdl_keyboard_handover_first_key();
    test_sdl_pointer_handover_first_click();
#else
    test_device_keyboard_handover_first_key();
    test_device_pointer_handover_first_click();
#endif
    lv_display_delete(display);
    lv_deinit();
    std::puts("Battery UI and keyboard dispatch checks passed");
}
