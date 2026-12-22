/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "ui_screensaver.h"
#include "ui_low_battery.h"

#include "cp0_lvgl_app.h"
#include "cp0_lvgl_app_runner.hpp"
#include "cp0_enum_cast.h"
#include "cp0_esc_state.h"
#include "cp0_status_pause.h"
#include "hal_lvgl_bsp.h"
#include "keyboard_input.h"
#include "keyboard_text_input.hpp"
#include "launcher_media_controls.h"
#include "launcher_platform.hpp"
#include "launcher_toast.h"
#include "lvgl/lvgl.h"
#include "lvgl/src/draw/lv_image_decoder_private.h"
#include "model/lockscreen_pin.hpp"
#include "model/lockscreen_state_model.hpp"
#include "model/lockscreen_wallpaper.hpp"
#include "model/screensaver_model.hpp"
#include "model/screensaver_runtime_contract.hpp"
#include "sample_log.h"
#include "ui_app_page.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <future>
#include <string>
#include <utility>

namespace {

constexpr uint32_t kIdleCheckMs = 500;
constexpr uint32_t kHoldPollMs = 100;
constexpr uint32_t kExitAnimationMs = 350;
/* Shown once the idle TAB hold matures past the model's hint delay. */
constexpr const char *kHoldHintText = "Hold TAB for 3s to lock";
#if defined(__linux__) && !defined(HAL_PLATFORM_SDL)
constexpr const char *kLvglWallpaperRoot = "/usr/share/APPLaunch/";
#else
constexpr const char *kLvglWallpaperRoot = "";
#endif

class LockscreenBackgroundCache
{
public:
    LockscreenBackgroundCache() = default;
    LockscreenBackgroundCache(const LockscreenBackgroundCache &) = delete;
    LockscreenBackgroundCache &operator=(const LockscreenBackgroundCache &) = delete;
    ~LockscreenBackgroundCache() { reset(); }

    /* max_pixels is 0 for the packaged wallpaper; a per-user override is held
     * to a bounded source size so a full-resolution photo cannot exhaust the
     * device.  The header is checked before the decoder allocates pixels. */
    bool load(const std::string &path, uint64_t max_pixels = 0)
    {
        if (attempted_) return buffer_ != nullptr;
        attempted_ = true;
        if (path.empty()) return false;
        if (max_pixels > 0) {
            lv_image_header_t header{};
            if (lv_image_decoder_get_info(path.c_str(), &header) != LV_RESULT_OK)
                return false;
            if (static_cast<uint64_t>(header.w) * header.h > max_pixels)
                return false;
        }
        lv_image_decoder_dsc_t decoder{};
        lv_image_decoder_args_t args{};
        args.no_cache = true;
        if (lv_image_decoder_open(&decoder, path.c_str(), &args) != LV_RESULT_OK)
            return false;
        if (decoder.decoded)
            buffer_ = lv_draw_buf_dup(decoder.decoded);
        lv_image_decoder_close(&decoder);
        if (buffer_) lv_draw_buf_to_image(buffer_, &image_);
        return buffer_ != nullptr;
    }

    const lv_image_dsc_t *image() const { return buffer_ ? &image_ : nullptr; }

    /* The wallpaper is resolved once per process; this keeps a failed decode
     * from being retried on every lock entry. */
    bool attempted() const { return attempted_; }

    void reset()
    {
        if (buffer_) {
            lv_image_cache_drop(&image_);
            lv_draw_buf_destroy(buffer_);
        }
        buffer_ = nullptr;
        image_ = {};
        attempted_ = false;
    }

private:
    lv_draw_buf_t *buffer_ = nullptr;
    lv_image_dsc_t image_{};
    bool attempted_ = false;
};

lv_obj_t *s_overlay = nullptr;
lv_obj_t *s_hint = nullptr;
lv_timer_t *s_timer = nullptr;
ScreensaverModel s_model;
LockscreenStateModel s_lock;
bool s_exiting = false;
std::future<bool> s_audio_prepare_future;
LockscreenBackgroundCache s_background_cache;
/* Raw backlight value captured when the panel is forced dark, or -1 while the
 * backlight is under normal control. */
int s_screen_off_backlight_raw = -1;
/* Deep panel sleep stage: once the black state has held for the configured
 * panel-sleep delay, the SPI panel itself is blanked (display off + MIPI
 * sleep), the CPU governor is pinned to powersave and every LVGL timer is
 * stopped, so the process sleeps on the input semaphore until a key arrives.
 * Any key reverses the whole stage. */
bool s_deep_asleep = false;
/* Tick when the current black state began, or 0 while the panel is lit. */
uint32_t s_black_since = 0;

/* ---- page UI lock hand-over (C3) ----------------------------------------
 * Another program owns the framebuffer through the page UI lock for an
 * unknown duration.  Unlike the explicit external-app launch path
 * (ui_screensaver_set_foreground()), the lock screen, deep sleep and backlight
 * state are not torn down: begin snapshots and freezes them, end restores
 * them.  Only one hand-over can be active; duplicate begin/end calls are
 * harmless so the runner can report transitions idempotently. */
struct ExternalHandoverSnapshot
{
    bool active = false;
    uint32_t start_tick = 0;
    bool lock_active = false;
    LockscreenState lock_state = LockscreenState::Locked;
    bool foreground = true;
    bool deep_asleep = false;
    /* The process-local status pause flag captured at begin. */
    bool status_paused = false;
    /* Raw backlight at begin and the screen-off stage's remembered value
     * (-1 while the backlight is under normal control). */
    int backlight_raw = -1;
    int screen_off_backlight_raw = -1;
    uint32_t black_since = 0;
};
ExternalHandoverSnapshot s_handover;

constexpr size_t kHandoverSwallowedKeyCodes = 768;
unsigned char s_handover_swallowed_keys[2][kHandoverSwallowedKeyCodes];

void clear_handover_swallowed_keys()
{
    std::memset(s_handover_swallowed_keys, 0, sizeof(s_handover_swallowed_keys));
}

void note_handover_swallowed_key(uint32_t code, bool builtin, bool pressed)
{
    if (code >= kHandoverSwallowedKeyCodes) return;
    s_handover_swallowed_keys[builtin ? 1 : 0][code] = pressed ? 1u : 0u;
}

bool consume_handover_swallowed_key(uint32_t code, bool builtin)
{
    if (code >= kHandoverSwallowedKeyCodes) return false;
    unsigned char &slot = s_handover_swallowed_keys[builtin ? 1 : 0][code];
    if (!slot) return false;
    slot = 0;
    return true;
}

/* ---- per-user wallpaper override ---------------------------------------
 * The optional ~/.config/APPLaunch/config.json entry replaces the packaged
 * lockscreen.png.  It is read while the launcher starts; edits take effect on
 * the next start.  Every failure mode (no file, bad JSON, missing entry,
 * unreadable path, undecodable image) falls back to the packaged asset. */
std::string read_wallpaper_config(const std::string &path)
{
    std::string text;
    if (path.empty()) return text;
    cp0_signal_filesystem_api(
        {"ReadFile", path, std::to_string(lockscreen_wallpaper::kMaxConfigBytes)},
        [&](int code, std::string data) {
            if (code == 0) text = std::move(data);
        });
    return text;
}

bool wallpaper_file_is_readable(const std::string &path)
{
    std::string answer;
    cp0_signal_filesystem_api({"Exists", path}, [&](int code, std::string data) {
        if (code == 0) answer = std::move(data);
    });
    return answer == "1";
}

lockscreen_wallpaper::Choice select_lockscreen_wallpaper(const std::string &fallback_path)
{
    const std::string home = lockscreen_wallpaper::home_directory();
    const std::string config_path = lockscreen_wallpaper::config_file_path(home);
    const lockscreen_wallpaper::Choice choice = lockscreen_wallpaper::choose(
        read_wallpaper_config(config_path), home, wallpaper_file_is_readable,
        fallback_path);

    if (choice.status == lockscreen_wallpaper::ConfigStatus::Invalid) {
        SLOGW("[LOCK] ignoring the unreadable wallpaper config: %s", config_path.c_str());
    } else if (!choice.candidate.empty() && !choice.overridden) {
        SLOGW("[LOCK] the configured wallpaper is not readable: %s (from %s)",
              choice.candidate.c_str(), config_path.c_str());
    }
    return choice;
}

void prepare_lockscreen_background()
{
    const std::string default_path = launcher_platform::path("lockscreen.png");
    const lockscreen_wallpaper::Choice choice =
        select_lockscreen_wallpaper(default_path);
    const std::string decode_path = lockscreen_wallpaper::to_lvgl_path(choice.path, kLvglWallpaperRoot);

    if (choice.overridden) {
        if (s_background_cache.load(decode_path, lockscreen_wallpaper::kMaxPixels)) {
            SLOGI("[LOCK] using the configured wallpaper: %s", choice.path.c_str());
            return;
        }
        SLOGW("[LOCK] the configured wallpaper could not be decoded or is too large: %s",
              choice.path.c_str());
        /* A rejected override must never leave the lock screen without a
         * wallpaper: drop the failed attempt and load the packaged asset. */
        s_background_cache.reset();
    }

    if (!s_background_cache.load(lockscreen_wallpaper::to_lvgl_path(default_path, kLvglWallpaperRoot))) {
        SLOGW("[LOCK] failed to decode the packaged wallpaper: %s",
              default_path.c_str());
    }
}

struct ScreensaverPanel
{
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool black = false;
};

/* While the screensaver is up the panel is pure black over the whole display, so
 * it reads as a black screen on every backend - including the ones whose
 * backlight write is a stub that reports success without dimming anything.
 * Driving the backlight down is a power optimisation on top of that, never the
 * reason the screen looks black. */
ScreensaverPanel full_screen_panel()
{
    ScreensaverPanel panel;
    lv_display_t *display = lv_display_get_default();
    panel.width = display ? lv_display_get_horizontal_resolution(display) : 0;
    panel.height = display ? lv_display_get_vertical_resolution(display) : 0;
    panel.black = true;
    return panel;
}

/* The cached wallpaper fills the application area below the page's top bar. */
ScreensaverPanel wake_panel()
{
    ScreensaverPanel panel = full_screen_panel();
    const int top = std::min<int>(AppPageRoot::kTopBarHeightPx, panel.height);
    panel.y = top;
    panel.height -= top;
    panel.black = false;
    return panel;
}

/* Panel currently in effect.  Animation must use these numbers rather than read
 * the object's geometry: the model is activated with them, and an object that
 * has not been through a layout pass reports stale (zero) dimensions. */
ScreensaverPanel s_panel;

void apply_panel(const ScreensaverPanel &panel)
{
    if (!s_overlay) return;
    s_panel = panel;
    lv_obj_set_pos(s_overlay, panel.x, panel.y);
    lv_obj_set_size(s_overlay, panel.width, panel.height);
    lv_obj_set_style_bg_color(s_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_image_src(s_overlay,
                                 panel.black ? nullptr : s_background_cache.image(), 0);
}

/* The title mask is a top-layer sibling: the wallpaper's application-area
 * bounds must not clip text in the status bar above it. */
void hide_hint()
{
    if (s_hint) lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
}

void show_hint(const char *text)
{
    if (!s_hint || !text) return;
    lv_label_set_text(s_hint, text);
    /* Size the mask from the rendered text. A fixed width leaves a large black
     * block after the short TAB/ENTER instruction. */
    lv_obj_set_size(s_hint, LV_SIZE_CONTENT, AppPageRoot::kTopBarHeightPx);
    lv_obj_update_layout(s_hint);
    lv_obj_set_pos(s_hint, 0, 0);
    lv_obj_move_foreground(s_hint);
    lv_obj_clear_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
}

/* The launcher toast is shared with the other global hints, so only clear it
 * while this gesture owns it.  The following activate()/deactivate() resets the
 * model flag; hiding here is what stops the persistent hint outliving the hold. */
void hide_hold_hint()
{
    if (!s_model.hold_hint_visible()) return;
    launcher_toast().hide();
}

/* ---- lock-screen sounds ------------------------------------------------
 * The platform's system-sound player decodes each registered sound once, keeps
 * the decoded PCM and a warm engine, and plays it on its own worker thread.  So
 * the assets are registered by name once and then played through the by-name
 * signal: the unregistered fallback would instead re-open the audio device on
 * every play, which also swallows the start of a short sound while the sink
 * settles.  Registration appends after the platform's indexed sounds, so the
 * launcher's own startup/switch/enter slots are untouched. */
bool s_sounds_registered = false;
/* Last asset asked for, kept for diagnostics and for tests to observe the
 * request without racing the player's worker. */
const char *s_last_sound_asset = "";

void register_lockscreen_sounds()
{
    if (s_sounds_registered) return;
    s_sounds_registered = true;
    cp0_signal_audio_api({"RegisterSystemSounds", "lock.mp3", "blocked.mp3",
                          "select.mp3", "unlock.mp3"},
                         nullptr);
}

void play_lockscreen_sound(const char *asset) noexcept
{
    if (!asset) return;
    try {
        register_lockscreen_sounds();
        s_last_sound_asset = asset;
        cp0_signal_system_play(asset);
    } catch (...) {
    }
}

void update_timer_period()
{
    if (!s_timer) return;
    /* The panel is static in every state, so no animation frames are needed;
     * only a maturing hold is polled faster than the idle check. */
    lv_timer_set_period(s_timer, s_model.hold_pending() ? kHoldPollMs : kIdleCheckMs);
}

/* Stage 2 of the screen-off sequence, after the black state has held for the
 * configured delay: blank the panel itself, pin the CPU governor and stop
 * every LVGL timer - including this file's own - so the process sleeps on the
 * input semaphore until a key posts it.  Key input does not depend on timers,
 * so wake-up stays instant. */
void deep_sleep_enter() noexcept
{
    if (s_deep_asleep) return;
    try {
        if (cp0_panel_fb_blank(1) != 0)
            SLOGW("[POWER] panel blank failed; continuing with the idle stage");
        if (cp0_cpufreq_powersave_set(1) != 0)
            SLOGW("[POWER] cpufreq powersave unavailable");
    } catch (...) {
    }
    s_deep_asleep = true;
    lv_timer_enable(false);
    cp0_lvgl_set_idle(true);
}

/* Reverse of deep_sleep_enter(); idempotent, called from every exit path. */
void deep_sleep_exit() noexcept
{
    if (!s_deep_asleep) return;
    s_deep_asleep = false;
    cp0_lvgl_set_idle(false);
    lv_timer_enable(true);
    try {
        (void)cp0_cpufreq_powersave_set(0);
        (void)cp0_panel_fb_blank(0);
    } catch (...) {
    }
}

void suspend_screen_off_backlight() noexcept
{
    if (s_screen_off_backlight_raw >= 0) return;
    try {
        s_screen_off_backlight_raw = launcher_media_controls::suspend_backlight();
    } catch (...) {
        s_screen_off_backlight_raw = -1;
    }
    /* Stage 1: with the backlight gone, the periodic UI refreshers (clock,
     * status, battery) and the network status polling stand down for the whole
     * dark period, and the red status LED follows the panel dark.  Wi-Fi
     * itself stays connected. */
    cp0_status_pause_set(1);
    (void)cp0_status_led_suspend();
}

void release_screen_off_backlight() noexcept
{
    deep_sleep_exit();
    if (s_screen_off_backlight_raw >= 0) {
        /* Waking the panel comes first so the restored frame lands on a lit panel. */
        const int raw = s_screen_off_backlight_raw;
        /* Clear first so a throwing backend cannot latch the panel dark. */
        s_screen_off_backlight_raw = -1;
        s_black_since = 0;
        try {
            launcher_media_controls::restore_backlight(raw);
        } catch (...) {
        }
    }
    (void)cp0_status_led_restore();
    cp0_status_pause_set(0);
}

void suspend_system_sound() noexcept
{
    try {
        cp0_signal_audio_api({"SystemSoundSuspend"}, nullptr);
    } catch (...) {
    }
}

bool prepare_system_sound() noexcept
{
    int code = -1;
    try {
        cp0_signal_audio_api({"SystemSoundPrepare"},
                             [&](int result, std::string) { code = result; });
    } catch (...) {
    }
    return code == 0;
}

void start_system_sound_prepare() noexcept
{
#if defined(__EMSCRIPTEN__)
    return;
#else
    try {
        if (s_audio_prepare_future.valid())
            (void)s_audio_prepare_future.get();
        s_audio_prepare_future = std::async(
            std::launch::async, [] { return prepare_system_sound(); });
    } catch (...) {
    }
#endif
}

bool finish_system_sound_prepare() noexcept
{
    if (!s_audio_prepare_future.valid())
        return false;
    try {
        return s_audio_prepare_future.get();
    } catch (...) {
        return false;
    }
}

void curtain_exit_anim_exec(void *object, int32_t y) noexcept
{
    try {
        if (s_exiting && object && object == s_overlay)
            lv_obj_set_y(static_cast<lv_obj_t *>(object), y);
    } catch (...) {
    }
}

void finish_screensaver_exit() noexcept
{
    deep_sleep_exit();
    (void)finish_system_sound_prepare();
    release_screen_off_backlight();
    s_black_since = 0;
    try {
        if (s_overlay) {
            lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_y(s_overlay, 0);
        }
        if (lv_obj_t *active_screen = lv_screen_active())
            lv_obj_invalidate(active_screen);
        // Start a full idle interval once the working screen is usable again.
        s_model.reset(lv_tick_get());
        update_timer_period();
    } catch (...) {
    }
    s_exiting = false;
    launcher_battery_ui::refresh_visibility();
}

void curtain_exit_anim_completed(lv_anim_t *animation) noexcept
{
    try {
        if (!animation || lv_anim_get_user_data(animation) != s_overlay || !s_exiting)
            return;
        finish_screensaver_exit();
    } catch (...) {
        finish_screensaver_exit();
    }
}

void cancel_exit_animation() noexcept
{
    if (s_overlay)
        lv_anim_delete(s_overlay, curtain_exit_anim_exec);
    s_exiting = false;
}

void overlay_delete_cb(lv_event_t *event) noexcept
{
    try {
        if (!event || !screensaver_delete_is_tracked(
                lv_event_get_target(event), lv_event_get_current_target(event), s_overlay))
            return;
        s_overlay = nullptr;
        if (s_hint) lv_obj_delete(s_hint);
        s_hint = nullptr;
        s_exiting = false;
        s_model.deactivate();
        deep_sleep_exit();
        release_screen_off_backlight();
        s_black_since = 0;
        update_timer_period();
    } catch (...) {
        s_overlay = nullptr;
        if (s_hint) lv_obj_delete(s_hint);
        s_hint = nullptr;
        s_exiting = false;
        deep_sleep_exit();
        release_screen_off_backlight();
        s_black_since = 0;
        update_timer_period();
        try {
            s_model.deactivate();
        } catch (...) {
        }
    }
}

void hint_delete_cb(lv_event_t *event) noexcept
{
    try {
        if (!event || !screensaver_delete_is_tracked(
                lv_event_get_target(event), lv_event_get_current_target(event), s_hint))
            return;
        s_hint = nullptr;
    } catch (...) {
        s_hint = nullptr;
    }
}

void load_pin_config()
{
    bool succeeded = false;
    std::string record;
    try {
        cp0_signal_config_api({"GetStr", lockscreen_pin::kConfigKey, ""},
                              [&](int code, std::string data) {
                                  succeeded = code == 0;
                                  if (succeeded) record = std::move(data);
                              });
    } catch (...) {
        succeeded = false;
        lockscreen_pin::wipe(record);
    }
    if (!succeeded) {
        SLOGW("[LOCK] failed to read the lockscreen PIN config");
        lockscreen_pin::wipe(record);
    } else if (!record.empty() && !lockscreen_pin::record_valid(record)) {
        SLOGW("[LOCK] ignoring the invalid lockscreen PIN config");
        lockscreen_pin::wipe(record);
    }
    s_lock.set_pin_record(record);
    lockscreen_pin::wipe(record);
}

int timeout_seconds() noexcept
{
    try {
    bool succeeded = false;
    std::string response;
    cp0_signal_config_api({"GetInt", "dark_time", "30"},
                          [&](int code, std::string data) {
                              succeeded = code == 0;
                              response = std::move(data);
                          });
    return screensaver_timeout_from_config(succeeded, response);
    } catch (...) {
        return screensaver_timeout_from_config(false, {});
    }
}

/* Delay before the black state deepens into the panel-sleep stage; 0 keeps the
 * device on the backlit-dark stage indefinitely. */
int panel_sleep_seconds() noexcept
{
    try {
    bool succeeded = false;
    std::string response;
    cp0_signal_config_api({"GetInt", "panel_sleep_time", "30"},
                          [&](int code, std::string data) {
                              succeeded = code == 0;
                              response = std::move(data);
                          });
    return screensaver_timeout_from_config(succeeded, response);
    } catch (...) {
        return screensaver_timeout_from_config(false, {});
    }
}

void create_objects()
{
    lv_display_t *display = lv_display_get_default();
    if (!display)
        return;

    if (!s_background_cache.attempted())
        prepare_lockscreen_background();

    if (!s_overlay) {
        lv_obj_t *parent = lv_layer_top();
        if (!parent)
            return;
        s_overlay = lv_obj_create(parent);
        if (!s_overlay)
            return;
        lv_obj_add_event_cb(s_overlay, overlay_delete_cb, LV_EVENT_DELETE, nullptr);
        lv_obj_remove_style_all(s_overlay);
        apply_panel(full_screen_panel());
        lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_IGNORE_LAYOUT);
    }

    if (!s_hint) {
        s_hint = lv_label_create(lv_layer_top());
        if (s_hint) {
            lv_obj_add_event_cb(s_hint, hint_delete_cb, LV_EVENT_DELETE, nullptr);
            lv_obj_remove_style_all(s_hint);
            lv_label_set_long_mode(s_hint, LV_LABEL_LONG_CLIP);
            lv_obj_set_style_bg_color(s_hint, lv_color_black(), 0);
            lv_obj_set_style_bg_opa(s_hint, LV_OPA_COVER, 0);
            lv_obj_set_style_pad_left(s_hint, 5, 0);
            lv_obj_set_style_pad_top(s_hint, 2, 0);
            lv_obj_set_style_text_color(s_hint, lv_color_hex(0xCCAA00), 0);
            lv_obj_set_style_text_font(s_hint, &lv_font_montserrat_14, 0);
            lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
        }
    }

    lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
}

void stop_screensaver(bool was_active = false, bool animated = false)
{
    const bool active = was_active || s_model.active();
    if (active)
        start_system_sound_prepare();

    /* Bring the panel back before the exit animation so wake-up is visible, and
     * drop the lock so the next entry starts black. */
    release_screen_off_backlight();
    hide_hint();
    hide_hold_hint();
    s_lock.reset(lv_tick_get());
    s_model.deactivate();
    update_timer_period();

    if (active && animated && s_overlay) {
        /* Slide the wallpaper away while keeping the page's status bar in place. */
        apply_panel(wake_panel());
        if (s_panel.height > 0) {
            cancel_exit_animation();
            s_exiting = true;
            lv_anim_t animation;
            lv_anim_init(&animation);
            lv_anim_set_var(&animation, s_overlay);
            lv_anim_set_values(&animation, s_panel.y, -s_panel.height);
            lv_anim_set_duration(&animation, kExitAnimationMs);
            lv_anim_set_path_cb(&animation, lv_anim_path_ease_in_out);
            lv_anim_set_exec_cb(&animation, curtain_exit_anim_exec);
            lv_anim_set_user_data(&animation, s_overlay);
            lv_anim_set_completed_cb(&animation, curtain_exit_anim_completed);
            if (lv_anim_start(&animation))
                return;
            s_exiting = false;
        }
    }

    cancel_exit_animation();
    finish_screensaver_exit();
}

/* (1) locked: pure black over the whole display.  Every entry point (idle
 * timeout, long-press gesture, and startup PIN lock) starts here, so they
 * behave identically.  The backlight goes down as a power optimisation, never
 * as the reason the screen looks black. */
void enter_lockscreen_loaded()
{
    create_objects();
    if (!s_overlay)
        return;

    const ScreensaverPanel panel = full_screen_panel();
    if (panel.width <= 0 || panel.height <= 0) return;

    cancel_exit_animation();
    apply_panel(panel);
    hide_hint();
    hide_hold_hint();

    const uint32_t now = lv_tick_get();
    s_model.activate();
    s_lock.reset(now);
    launcher_battery_ui::refresh_visibility();

    suspend_system_sound();
    suspend_screen_off_backlight();
    s_black_since = now;
    play_lockscreen_sound("lock.mp3");

    lv_obj_move_foreground(s_overlay);
    lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
    update_timer_period();
    if (s_timer) lv_timer_reset(s_timer);
}

void enter_lockscreen()
{
    load_pin_config();
    enter_lockscreen_loaded();
}

std::string pin_entry_hint()
{
    if (s_lock.pin_error()) return "Wrong PIN";
    std::string hint = "PIN: ";
    const std::size_t entered = std::min<std::size_t>(s_lock.pin_digits_entered(), lockscreen_pin::kPinLength);
    for (std::size_t index = 0; index < lockscreen_pin::kPinLength; ++index)
        hint.push_back(index < entered ? '*' : '_');
    return hint;
}

/* (2)/(3)/(4): restore the backlight and replace the top-bar title with the hint. */
void show_lockscreen_panel()
{
    apply_panel(wake_panel());
    lv_obj_move_foreground(s_overlay);
    lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
    release_screen_off_backlight();
    s_black_since = 0;
    if (s_lock.state() == LockscreenState::PinEntry) {
        const std::string hint = pin_entry_hint();
        show_hint(hint.c_str());
        return;
    }
    show_hint(s_lock.state() == LockscreenState::Armed
                  ? "Press ENTER to unlock"
                  : "Press TAB to unlock");
}

/* Back to (1) after the visible state timed out. */
void sleep_lockscreen()
{
    apply_panel(full_screen_panel());
    hide_hint();
    suspend_screen_off_backlight();
    s_black_since = lv_tick_get();
    play_lockscreen_sound("lock.mp3");
}

void timer_cb(lv_timer_t *timer) noexcept
{
    try {
    if (!screensaver_timer_is_current(timer, s_timer)) return;
    /* The lock-screen countdown is frozen while another program owns the
     * screen; release shifts the timestamps by the takeover duration. */
    if (s_handover.active) return;
    if (!s_model.foreground() || LVGL_RUN_FLAGE != 1 || s_exiting)
        return;

    const uint32_t now = lv_tick_get();
    if (s_model.active()) {
        /* The visible lock states fall back to the black screen when idle. */
        if (s_lock.poll(now).sleep) {
            sleep_lockscreen();
            /* Do not evaluate the panel-sleep countdown with the `now` captured
             * before sleep_lockscreen(): if the tick advanced inside it,
             * now - s_black_since underflows and deep sleep would start
             * immediately instead of after the configured black stage. */
            return;
        }
        /* While the black state holds, count towards the deep panel sleep. */
        if (!s_deep_asleep && s_black_since != 0) {
            const int seconds = panel_sleep_seconds();
            if (seconds > 0 && now - s_black_since >= static_cast<uint32_t>(seconds) * 1000u)
                deep_sleep_enter();
        }
        return;
    }

    const ScreensaverHoldDecision hold = s_model.poll_hold(now);
    if (hold.show_hint)
        launcher_toast().show_persistent(kHoldHintText);
    if (hold.fire) {
        enter_lockscreen();
        return;
    }

    const int seconds = timeout_seconds();
    if (s_model.should_activate(now, static_cast<uint32_t>(seconds) * 1000u, true))
        enter_lockscreen();
    } catch (...) {
        stop_screensaver();
    }
}

} // namespace

extern "C" void ui_screensaver_init(void)
{
    try {
    if (s_timer)
        return;
    create_objects();
    s_model.set_foreground(true, lv_tick_get());
    s_timer = lv_timer_create(timer_cb, kIdleCheckMs, nullptr);
    load_pin_config();
    if (s_lock.pin_required()) enter_lockscreen_loaded();
    } catch (...) {
        if (s_timer) {
            lv_timer_delete(s_timer);
            s_timer = nullptr;
        }
        s_model.set_foreground(false, 0);
    }
}

extern "C" void ui_screensaver_deinit(void)
{
    s_handover = ExternalHandoverSnapshot{};
    cp0_keyboard_set_external_handover(false);
    clear_handover_swallowed_keys();
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = nullptr;
    }
    cancel_exit_animation();
    (void)finish_system_sound_prepare();
    deep_sleep_exit();
    release_screen_off_backlight();
    s_black_since = 0;
    if (s_overlay)
        lv_obj_delete(s_overlay);
    if (s_hint)
        lv_obj_delete(s_hint);
    s_overlay = nullptr;
    s_hint = nullptr;
    s_background_cache.reset();
    s_lock.set_pin_record("");
    s_lock.reset(0);
    s_model.reset(0);
    s_model.set_foreground(false, 0);
}

extern "C" int ui_screensaver_filter_key(const struct key_item *item)
{
    try {
    if (!item)
        return 0;

    /* Another program owns the screen: swallow every key so the freeze cannot
     * leak a press/release into the lock flow or the page underneath. */
    if (s_handover.active) {
        const bool pressed = item->key_state != KBD_KEY_RELEASED;
        note_handover_swallowed_key(item->key_code, item->builtin, pressed);
        return 1;
    }
    if (item->key_state == KBD_KEY_RELEASED &&
        consume_handover_swallowed_key(item->key_code, item->builtin))
        return 1;

    const uint32_t now = lv_tick_get();
    const bool pressed = item->key_state == KBD_KEY_PRESSED;
    const bool released = item->key_state == KBD_KEY_RELEASED;

    /* The exit animation owns every key until the working screen is back. */
    if (s_exiting)
        return 1;

    if (s_model.active()) {
        /* Any key wakes the panel first (and reverses the deep-sleep stage);
         * the lock flow then decides what the key means. */
        deep_sleep_exit();
        /* The lock screen owns every key while it is up. */
        const LockscreenDecision decision =
            s_lock.handle_key(item->key_code, pressed, released, now,
                              launcher_ui::text_input::key_text(item->key_code, item));
        if (decision.unlock) {
            play_lockscreen_sound("unlock.mp3");
            stop_screensaver(true, true);
        } else if (decision.sleep) {
            sleep_lockscreen();
        } else {
            if (decision.blocked)
                play_lockscreen_sound("blocked.mp3");
            else if (decision.show_panel)
                play_lockscreen_sound("select.mp3");
            if (decision.show_panel) show_lockscreen_panel();
        }
        return decision.consumed ? 1 : 0;
    }

    /* Idle: watch the long-press gesture without consuming the key, so that a
     * short press still reaches the pages that use this key themselves. */
    s_model.note_activity(now);
    const ScreensaverHoldDecision hold =
        s_model.observe_hold_key(item->key_code, released, now);
    if (hold.hide_hint)
        launcher_toast().hide();
    update_timer_period();
    return 0;
    } catch (...) {
        stop_screensaver();
        return 0;
    }
}

extern "C" int ui_screensaver_is_active(void)
{
    return s_model.active() || s_exiting;
}

extern "C" void ui_screensaver_set_foreground(int foreground)
{
    try {
    stop_screensaver();
    s_model.set_foreground(foreground != 0, lv_tick_get());
    } catch (...) {
        stop_screensaver();
        s_model.set_foreground(false, 0);
    }
}

extern "C" void ui_screensaver_external_handover_begin(void)
{
    try {
    if (s_handover.active)
        return;
    cp0_keyboard_set_external_handover(true);
    clear_handover_swallowed_keys();

    /* A pending TAB long-press must not resume after the takeover: its release
     * can be dropped while the runner is paused or swallowed by the key filter,
     * so keeping the gesture would show a stale hint or lock the screen
     * unexpectedly. Hide the toast while the model still owns it, then cancel. */
    hide_hold_hint();
    s_model.cancel_pending_hold();
    cp0_esc_state_reset();

    ExternalHandoverSnapshot snapshot;
    snapshot.start_tick = lv_tick_get();
    snapshot.lock_active = s_model.active();
    snapshot.lock_state = s_lock.state();
    snapshot.foreground = s_model.foreground();
    snapshot.deep_asleep = s_deep_asleep;
    snapshot.status_paused = cp0_status_pause_get() != 0;
    snapshot.backlight_raw = launcher_media_controls::working_backlight_raw();
    snapshot.screen_off_backlight_raw = s_screen_off_backlight_raw;
    snapshot.black_since = s_black_since;
    snapshot.active = true;
    s_handover = snapshot;
    if (s_timer) lv_timer_pause(s_timer);
    } catch (...) {
        SLOGW("[UI_LOCK] failed to snapshot launcher state for hand-over");
        s_handover = ExternalHandoverSnapshot{};
        cp0_keyboard_set_external_handover(false);
    }
}

extern "C" void ui_screensaver_external_handover_end(void)
{
    if (!s_handover.active)
        return;
    try {
    const ExternalHandoverSnapshot snapshot = s_handover;
    s_handover = ExternalHandoverSnapshot{};

    /* Takeover time must not count toward idle, hold, lock or black-panel
     * countdowns: shift every stored timestamp by the hand-over duration. */
    const uint32_t elapsed = lv_tick_get() - snapshot.start_tick;
    s_model.shift_timestamps(elapsed);
    s_lock.shift_timestamps(elapsed);
    s_black_since = snapshot.black_since == 0 ? 0 : snapshot.black_since + elapsed;

    int current_backlight = -1;
    const bool current_backlight_known =
        launcher_media_controls::try_capture_backlight_raw(&current_backlight);
    const bool screen_off_suspended = snapshot.screen_off_backlight_raw >= 0;
    /* The status pause and LED suspend always accompany the screen-off stage;
     * keep them restored even if the backlight write had failed at entry. */
    const bool status_suspended = snapshot.status_paused || screen_off_suspended;

    if (snapshot.deep_asleep) {
        /* deep_sleep_enter() early-returns when already asleep, so re-assert
         * the hardware explicitly: the external program may have unblanked
         * the panel, changed the governor or lit the backlight. */
        try {
            if (cp0_panel_fb_blank(1) != 0)
                SLOGW("[POWER] panel blank failed while restoring the hand-over snapshot");
            if (cp0_cpufreq_powersave_set(1) != 0)
                SLOGW("[POWER] cpufreq powersave unavailable while restoring the hand-over snapshot");
        } catch (...) {
        }
        const int deep_sleep_backlight = screen_off_suspended ? 0 : snapshot.backlight_raw;
        if (deep_sleep_backlight >= 0 &&
            (!current_backlight_known || current_backlight != deep_sleep_backlight))
            launcher_media_controls::restore_backlight_raw(deep_sleep_backlight);
        if (cp0_status_pause_get() == 0)
            cp0_status_pause_set(1);
        if (cp0_status_led_suspend() != 0)
            SLOGW("[POWER] status LED suspend failed while restoring the hand-over snapshot");
        s_deep_asleep = true;
        cp0_lvgl_set_idle(true);
        lv_timer_enable(false);
    } else {
        try {
            bool cpufreq_ok = cp0_cpufreq_powersave_set(0) == 0;
            if (cpufreq_ok && cp0_cpufreq_wake_reset() < 0) cpufreq_ok = false;
            if (!cpufreq_ok)
                SLOGW("[POWER] cpufreq powersave restore failed after hand-over");
            if (cp0_panel_fb_blank(0) != 0)
                SLOGW("[POWER] panel unblank failed after hand-over");
        } catch (...) {
            SLOGW("[POWER] power-state restore failed after hand-over");
        }
        if (screen_off_suspended) {
            /* The lock screen was black (or its backlight was suspended): keep
             * the panel dark and the status/LED staging cold. */
            if (!current_backlight_known || current_backlight != 0)
                launcher_media_controls::restore_backlight_raw(0);
            if (cp0_status_pause_get() == 0)
                cp0_status_pause_set(1);
            if (cp0_status_led_suspend() != 0)
                SLOGW("[POWER] status LED suspend failed after hand-over");
        } else {
            /* Restore the exact pre-takeover hardware state, including a dark
             * raw value if the screen legitimately had no light. */
            if (snapshot.backlight_raw >= 0 &&
                (!current_backlight_known || current_backlight != snapshot.backlight_raw))
                launcher_media_controls::restore_backlight_raw(snapshot.backlight_raw);
            if (status_suspended) {
                if (cp0_status_pause_get() == 0)
                    cp0_status_pause_set(1);
                if (cp0_status_led_suspend() != 0)
                    SLOGW("[POWER] status LED suspend failed after hand-over");
            } else {
                if (cp0_status_pause_get() != 0)
                    cp0_status_pause_set(0);
                cp0_status_led_restore();
            }
        }
        s_deep_asleep = false;
        cp0_lvgl_set_idle(false);
        lv_timer_enable(true);
    }

    /* Preserve the screen-off bookkeeping so the lock flow's later wake or
     * unlock restores the same backlight value it would have without the
     * takeover. */
    s_screen_off_backlight_raw = snapshot.screen_off_backlight_raw;

    /* The lock flow and foreground flag are never mutated during a take-over;
     * a mismatch means some other path touched them and needs investigation. */
    if (s_model.active() != snapshot.lock_active ||
        s_lock.state() != snapshot.lock_state ||
        s_model.foreground() != snapshot.foreground)
        SLOGW("[UI_LOCK] lock-screen state changed during hand-over");

    if (s_timer)
        lv_timer_resume(s_timer);
    update_timer_period();
    cp0_keyboard_set_external_handover(false);
    } catch (...) {
        SLOGW("[UI_LOCK] failed to restore launcher state after hand-over");
        s_handover = ExternalHandoverSnapshot{};
        cp0_keyboard_set_external_handover(false);
        if (s_timer)
            lv_timer_resume(s_timer);
    }
}
