/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "ui_low_battery.h"
#include "ui_screensaver.h"

#include "low_battery_flow.hpp"
#include "keyboard_input.h"
#include "input_keys.h"
#include "hal_lvgl_bsp.h"
#include "lvgl/lvgl.h"
#include "sample_log.h"

#include <atomic>
#include <cstring>
#include <exception>
#include <mutex>
#include <set>
#include <string>
#include <time.h>

namespace launcher_battery_ui {
namespace {

constexpr int kScreenWidth = 320;
constexpr int kScreenHeight = 240;
constexpr uint32_t kFlashMs = 500;
constexpr uint32_t kBatteryRefreshMs = 3000;
// Boot guard contract: pi-gen writes this marker and config.txt's first line;
// both must match for the counted-down shutdown to reboot into guard waiting.
constexpr const char *kGuardMarkerPath = "/etc/cardputerzero-guard";
constexpr const char *kGuardBootConfigPath = "/boot/firmware/config.txt";
constexpr const char *kGuardKernelLine = "kernel=cardputerzero-guard.img";

uint32_t monotonic_battery_time_ms()
{
#if defined(HAL_PLATFORM_SDL)
    return lv_tick_get();
#else
    struct timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return static_cast<uint32_t>(static_cast<uint64_t>(now.tv_sec) * 1000u +
                                 static_cast<uint64_t>(now.tv_nsec) / 1000000u);
#endif
}

uint32_t (*battery_clock_ms)() = monotonic_battery_time_ms;

uint32_t battery_now_ms()
{
    return battery_clock_ms();
}

LowBatteryFlow flow;
std::mutex flow_mutex;
std::atomic<bool> background_monitor_active{false};
LowBatteryWarning rendered_warning = LowBatteryWarning::None;
lv_obj_t *overlay = nullptr;
lv_obj_t *tint = nullptr;
lv_obj_t *panel = nullptr;
lv_obj_t *countdown_label = nullptr;
lv_obj_t *message_label = nullptr;
lv_timer_t *warning_timer = nullptr;
uint32_t flash_tick = 0;
uint32_t rendered_seconds = 0;
uint32_t battery_refresh_tick = 0;
cp0_keyboard_key_filter_t previous_key_filter = nullptr;
std::set<uint32_t> swallowed_keys;

void render(uint32_t now, bool force = false);

/* ---- low-battery sounds ------------------------------------------------
 * The assets are appended to the platform's system-sound list on first play so
 * the device decodes them once and keeps a warm engine; the by-name request
 * then reuses that player.  Registration appends after the platform's indexed
 * sounds, so the launcher's startup/switch/enter slots are untouched. */
constexpr const char *kReminderSound = "applaunch-arcade-refund.mp3";
constexpr const char *kCriticalSound = "applaunch-arcade-warning.mp3";
bool low_battery_sounds_registered = false;
/* One latch per cue.  Low and ShutdownCountdown share the critical latch so the
 * 4% -> 3% promotion does not repeat the warning. */
bool reminder_sound_played = false;
bool critical_sound_played = false;

void register_low_battery_sounds()
{
    if (low_battery_sounds_registered) return;
    /* Latch first: a failing backend must not retry on every 250 ms frame. */
    low_battery_sounds_registered = true;
    cp0_signal_audio_api({"RegisterSystemSounds", kReminderSound, kCriticalSound}, nullptr);
}

void play_low_battery_sound(const char *asset) noexcept
{
    if (!asset) return;
    try {
        register_low_battery_sounds();
        cp0_signal_system_play(asset);
    } catch (...) {
    }
}

int reminder_key_filter(const struct key_item *item) noexcept
{
    try {
        if (!item) return 0;
        // Consume the whole key gesture, even after Enter has hidden the popup.
        const auto held = swallowed_keys.find(item->key_code);
        if (held != swallowed_keys.end()) {
            if (item->key_state == KBD_KEY_RELEASED) {
                swallowed_keys.erase(held);
                return 1;
            }
            if (item->key_state != KBD_KEY_PRESSED) return 1;
            swallowed_keys.erase(held);
        }
        bool reminder_open = false;
        {
            std::lock_guard<std::mutex> lock(flow_mutex);
            reminder_open = flow.warning() == LowBatteryWarning::Reminder;
        }
        if (reminder_open && overlay &&
            !lv_obj_has_flag(overlay, LV_OBJ_FLAG_HIDDEN)) {
            if (item->key_state != KBD_KEY_RELEASED)
                swallowed_keys.insert(item->key_code);
            if (item->key_state == KBD_KEY_PRESSED &&
                (item->key_code == KEY_ENTER || item->key_code == KEY_KPENTER)) {
                {
                    std::lock_guard<std::mutex> lock(flow_mutex);
                    flow.dismiss_reminder();
                }
                render(battery_now_ms());
            }
            return 1;
        }
        return previous_key_filter ? previous_key_filter(item) : 0;
    } catch (...) {
        return 1;
    }
}

void restore_key_filter()
{
    if (cp0_keyboard_get_key_filter() == reminder_key_filter)
        cp0_keyboard_set_key_filter(previous_key_filter);
    previous_key_filter = nullptr;
    swallowed_keys.clear();
}

void overlay_deleted_cb(lv_event_t *event) noexcept
{
    try {
        if (lv_event_get_code(event) != LV_EVENT_DELETE ||
            lv_event_get_target(event) != lv_event_get_current_target(event) ||
            lv_event_get_target(event) != overlay)
            return;
        overlay = nullptr;
        tint = nullptr;
        panel = nullptr;
        countdown_label = nullptr;
        message_label = nullptr;
        rendered_warning = LowBatteryWarning::None;
        rendered_seconds = 0;
    } catch (...) {
        overlay = nullptr;
        tint = nullptr;
        panel = nullptr;
        countdown_label = nullptr;
        message_label = nullptr;
        rendered_warning = LowBatteryWarning::None;
        rendered_seconds = 0;
    }
}

void critical_child_deleted_cb(lv_event_t *event) noexcept
{
    try {
        if (lv_event_get_code(event) != LV_EVENT_DELETE ||
            lv_event_get_target(event) != lv_event_get_current_target(event)) return;
        lv_obj_t *deleted = static_cast<lv_obj_t *>(lv_event_get_target(event));
        if (deleted != tint && deleted != panel && deleted != countdown_label &&
            deleted != message_label) return;
        if (deleted == tint) tint = nullptr;
        if (deleted == panel) panel = nullptr;
        if (deleted == countdown_label) countdown_label = nullptr;
        if (deleted == message_label) message_label = nullptr;
        if (overlay)
            lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
        rendered_warning = LowBatteryWarning::None;
        rendered_seconds = 0;
    } catch (...) {
        tint = nullptr;
        panel = nullptr;
        countdown_label = nullptr;
        message_label = nullptr;
        rendered_warning = LowBatteryWarning::None;
        rendered_seconds = 0;
    }
}

void create_overlay()
{
    if (overlay && tint && panel && countdown_label && message_label) return;
    if (overlay) lv_obj_delete(overlay);
    if (!lv_layer_top()) return;

    overlay = lv_obj_create(lv_layer_top());
    if (!overlay)
        return;
    lv_obj_add_event_cb(overlay, overlay_deleted_cb, LV_EVENT_DELETE, nullptr);
    lv_obj_remove_style_all(overlay);
    lv_obj_set_pos(overlay, 0, 0);
    lv_obj_set_size(overlay, kScreenWidth, kScreenHeight);
    lv_obj_clear_flag(overlay, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_IGNORE_LAYOUT);

    tint = lv_obj_create(overlay);
    if (!tint) {
        lv_obj_delete(overlay);
        return;
    }
    lv_obj_add_event_cb(tint, critical_child_deleted_cb, LV_EVENT_DELETE, nullptr);
    lv_obj_remove_style_all(tint);
    lv_obj_set_size(tint, kScreenWidth, kScreenHeight);
    lv_obj_set_style_bg_color(tint, lv_color_hex(0xFF0000), 0);
    lv_obj_set_style_bg_opa(tint, LV_OPA_20, 0);
    lv_obj_clear_flag(tint, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));

    panel = lv_obj_create(overlay);
    if (!panel) {
        lv_obj_delete(overlay);
        return;
    }
    lv_obj_add_event_cb(panel, critical_child_deleted_cb, LV_EVENT_DELETE, nullptr);
    lv_obj_remove_style_all(panel);
    lv_obj_clear_flag(panel, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_pos(panel, 18, 73);
    lv_obj_set_size(panel, 284, 94);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x160000), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_80, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0xFF3030), 0);
    lv_obj_set_style_border_width(panel, 2, 0);

    lv_obj_t *title = lv_label_create(panel);
    if (!title) {
        lv_obj_delete(overlay);
        return;
    }
    lv_label_set_text(title, "LOW BATTERY");
    lv_obj_set_width(title, 260);
    lv_obj_set_pos(title, 12, 10);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);

    countdown_label = lv_label_create(panel);
    if (!countdown_label) {
        lv_obj_delete(overlay);
        return;
    }
    lv_obj_add_event_cb(
        countdown_label, critical_child_deleted_cb, LV_EVENT_DELETE, nullptr);
    lv_obj_set_width(countdown_label, 260);
    lv_obj_set_pos(countdown_label, 12, 36);
    lv_obj_set_style_text_align(countdown_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(countdown_label, lv_color_hex(0xFF4444), 0);
    lv_obj_set_style_text_font(countdown_label, &lv_font_montserrat_14, 0);

    message_label = lv_label_create(panel);
    if (!message_label) {
        lv_obj_delete(overlay);
        return;
    }
    lv_obj_add_event_cb(message_label, critical_child_deleted_cb, LV_EVENT_DELETE, nullptr);
    lv_obj_set_width(message_label, 260);
    lv_obj_set_pos(message_label, 12, 64);
    lv_label_set_long_mode(message_label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(message_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(message_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(message_label, &lv_font_montserrat_10, 0);

    lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
}

void render(uint32_t now, bool force)
{
    LowBatteryFlow snapshot;
    {
        std::lock_guard<std::mutex> lock(flow_mutex);
        snapshot = flow;
    }
    const LowBatteryWarning warning = snapshot.warning();
    if (ui_screensaver_is_active()) {
        /* Recovery has no deferred cue to protect, so re-arm right away even
         * though the render is postponed; a phase entered while locked keeps its
         * latch instead and is played once when the overlay is visible again. */
        if (warning == LowBatteryWarning::None || warning == LowBatteryWarning::Undefined) {
            reminder_sound_played = false;
            critical_sound_played = false;
        }
        if (overlay)
            lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
        rendered_warning = LowBatteryWarning::None;
        rendered_seconds = 0;
        return;
    }
    if (warning == LowBatteryWarning::None || warning == LowBatteryWarning::Undefined) {
        /* Recovery re-arms both cues for the next low-battery cycle. */
        reminder_sound_played = false;
        critical_sound_played = false;
        if (overlay)
            lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
        rendered_warning = warning;
        rendered_seconds = 0;
        return;
    }

    create_overlay();
    if (!overlay || !tint || !panel || !countdown_label || !message_label)
        return;
    lv_obj_move_foreground(overlay);
    lv_obj_clear_flag(overlay, LV_OBJ_FLAG_HIDDEN);

    /* Trigger from the phase, not warning_changed: the render bookkeeping is
     * reset when the overlay is rebuilt, and a replay there would be audible.
     * The latches keep the cues one-shot for as long as the phase lasts. */
    if (warning == LowBatteryWarning::Reminder) {
        if (!reminder_sound_played) {
            reminder_sound_played = true;
            play_low_battery_sound(kReminderSound);
        }
    } else if (!critical_sound_played) {
        critical_sound_played = true;
        play_low_battery_sound(kCriticalSound);
    }

    const bool warning_changed = warning != rendered_warning;
    if (warning_changed) {
        const bool reminder = warning == LowBatteryWarning::Reminder;
        if (reminder) lv_obj_add_flag(overlay, LV_OBJ_FLAG_CLICKABLE);
        else lv_obj_clear_flag(overlay, LV_OBJ_FLAG_CLICKABLE);
        flash_tick = now;
        lv_obj_set_style_bg_opa(tint, reminder ? LV_OPA_TRANSP : LV_OPA_20, 0);
        lv_obj_set_style_bg_color(panel, lv_color_hex(reminder ? 0x171717 : 0x160000), 0);
        lv_obj_set_style_bg_opa(panel, reminder ? LV_OPA_COVER : LV_OPA_80, 0);
        lv_obj_set_style_border_color(panel, lv_color_hex(reminder ? 0xFFAA00 : 0xFF3030), 0);
        lv_obj_set_style_text_color(countdown_label,
                                    lv_color_hex(reminder ? 0xFFAA00 : 0xFF4444), 0);
        lv_label_set_text(message_label, reminder ? "Connect a charger. Press Enter to close."
                                                 : "Shut down now or connect a charger.");
    }
    const uint32_t seconds = snapshot.seconds_until_shutdown(now);
    if (force || warning_changed || seconds != rendered_seconds) {
        const std::string text = warning == LowBatteryWarning::ShutdownCountdown
            ? "Power off in " + std::to_string(seconds) + "s"
            : warning == LowBatteryWarning::Reminder
            ? "Battery: " + std::to_string(snapshot.reminder_soc()) + "%"
            : "Battery below 5%";
        lv_label_set_text(countdown_label, text.c_str());
        rendered_warning = warning;
        rendered_seconds = seconds;
    }
}

bool guard_reboot_available()
{
    char marker[8] = {};
    if (cp0_file_read_first_line(kGuardMarkerPath, marker, sizeof(marker)) != 0)
        return false;
    if (std::strcmp(marker, "1") != 0)
        return false;
    char boot_config[64] = {};
    if (cp0_file_read_first_line(kGuardBootConfigPath, boot_config, sizeof(boot_config)) != 0)
        return false;
    return std::strcmp(boot_config, kGuardKernelLine) == 0;
}

void trigger_shutdown() noexcept
{
    try {
        if (guard_reboot_available()) {
            const int backlight = cp0_backlight_write(0);
            if (backlight < 0)
                SLOGW("[BAT] failed to turn off backlight: %d", backlight);
            if (cp0_panel_fb_blank(1) != 0)
                SLOGW("[BAT] failed to blank panel");
            cp0_system_reboot();
        } else {
            SLOGI("[BAT] boot guard unavailable; shutting down");
            cp0_system_shutdown();
        }
    } catch (const std::exception &error) {
        SLOGE("[BAT] shutdown failed: %s", error.what());
    } catch (...) {
        SLOGE("[BAT] shutdown failed: unknown exception");
    }
}

void timer_cb(lv_timer_t *timer) noexcept
{
    try {
    if (timer != warning_timer) return;
    const uint32_t now = battery_now_ms();
    bool refresh_due = false;
    bool due = false;
    {
        std::lock_guard<std::mutex> lock(flow_mutex);
        refresh_due = flow.shutdown_due(now) ||
            static_cast<uint32_t>(now - battery_refresh_tick) >= kBatteryRefreshMs;
        if (refresh_due) {
            battery_refresh_tick = now;
            const cp0_battery_info_t info = cp0_battery_read();
            flow.update(info.valid != 0, info.soc, (info.flags & 1) != 0, now);
        }
        due = flow.take_shutdown_due(now);
    }
    if (due) {
        trigger_shutdown();
        return;
    }
    render(now, refresh_due);
    LowBatteryWarning warning_now = LowBatteryWarning::None;
    {
        std::lock_guard<std::mutex> lock(flow_mutex);
        warning_now = flow.warning();
    }
    if (overlay && tint && !lv_obj_has_flag(overlay, LV_OBJ_FLAG_HIDDEN) &&
        (warning_now == LowBatteryWarning::Low ||
         warning_now == LowBatteryWarning::ShutdownCountdown) &&
        static_cast<uint32_t>(now - flash_tick) >= kFlashMs) {
        flash_tick = now;
        const lv_opa_t opacity = lv_obj_get_style_bg_opa(tint, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(tint, opacity == LV_OPA_20 ? LV_OPA_50 : LV_OPA_20, 0);
    }
    } catch (...) {
        if (overlay)
            lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    }
}

} // namespace

void background_battery_sample(const cp0_battery_info_t &info) noexcept
{
    if (!background_monitor_active.load(std::memory_order_acquire)) return;
    try {
        const uint32_t now = battery_now_ms();
        bool due = false;
        {
            std::lock_guard<std::mutex> lock(flow_mutex);
            flow.update(info.valid != 0, info.soc, (info.flags & 1) != 0, now);
            due = flow.take_shutdown_due(now);
        }
        if (due) trigger_shutdown();
    } catch (...) {
    }
}

void init_warning()
{
    try {
    if (warning_timer)
        return;
    reminder_sound_played = false;
    critical_sound_played = false;
    {
        std::lock_guard<std::mutex> lock(flow_mutex);
        flow.reset();
    }
    battery_refresh_tick = battery_now_ms();
    warning_timer = lv_timer_create(timer_cb, 250, nullptr);
    if (!warning_timer) return;
    previous_key_filter = cp0_keyboard_get_key_filter();
    cp0_keyboard_set_key_filter(reminder_key_filter);
    background_monitor_active.store(true, std::memory_order_release);
    update_warning(cp0_battery_read());
    } catch (...) {
        background_monitor_active.store(false, std::memory_order_release);
        restore_key_filter();
        if (warning_timer) {
            lv_timer_delete(warning_timer);
            warning_timer = nullptr;
        }
        if (overlay)
            lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
        {
            std::lock_guard<std::mutex> lock(flow_mutex);
            flow.reset();
        }
    }
}

void update_warning(const cp0_battery_info_t &info)
{
    try {
    const uint32_t now = battery_now_ms();
    {
        std::lock_guard<std::mutex> lock(flow_mutex);
        flow.update(info.valid != 0, info.soc, (info.flags & 1) != 0, now);
    }
    render(now, true);
    } catch (...) {
        if (overlay)
            lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    }
}

void refresh_visibility() noexcept
{
    try {
        if (warning_timer)
            render(battery_now_ms(), true);
    } catch (...) {
        if (overlay)
            lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    }
}

void shutdown_warning()
{
    background_monitor_active.store(false, std::memory_order_release);
    restore_key_filter();
    if (warning_timer) {
        lv_timer_delete(warning_timer);
        warning_timer = nullptr;
    }
    if (overlay)
        lv_obj_delete(overlay);
    overlay = nullptr;
    tint = nullptr;
    panel = nullptr;
    countdown_label = nullptr;
    message_label = nullptr;
    {
        std::lock_guard<std::mutex> lock(flow_mutex);
        flow.reset();
    }
    reminder_sound_played = false;
    critical_sound_played = false;
    rendered_warning = LowBatteryWarning::None;
    rendered_seconds = 0;
    battery_refresh_tick = 0;
}

} // namespace launcher_battery_ui
