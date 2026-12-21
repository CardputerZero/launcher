/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "launcher_media_controls.h"

#include "cp0_cpos_kv.h"
#include "hal_lvgl_bsp.h"
#include "model/brightness_operation.hpp"
#include "model/launcher_media_model.hpp"
#include "model/setup_value_policy.hpp"
#include "sample_log.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace {

LauncherMediaControlsModel model;

/* The system volume lives in the process-wide cp0_lvgl KV database under
 * launcher_media_controls::kVolumeKvKey. The launcher reads the mixer at
 * startup and whenever it regains output; shortcuts and Settings -> Speaker
 * render from KV. A generation guards the KV entry so an in-flight read cannot
 * overwrite a newer value published by a shortcut or the Settings page. */
/* Recursive: KV change listeners run synchronously inside the setter, so a
 * listener that writes the volume back must not deadlock this guard. */
std::recursive_mutex g_volume_cache_mutex;
uint64_t g_volume_cache_generation = 0;

void store_cached_volume(int percent)
{
    std::lock_guard<std::recursive_mutex> lock(g_volume_cache_mutex);
    ++g_volume_cache_generation;
    cp0_cpos_kv_set_int(launcher_media_controls::kVolumeKvKey,
                        LauncherMediaControlsModel::clamp_percent(percent));
}

uint64_t volume_cache_generation()
{
    std::lock_guard<std::recursive_mutex> lock(g_volume_cache_mutex);
    return g_volume_cache_generation;
}

void publish_cached_volume(int percent, uint64_t generation)
{
    std::lock_guard<std::recursive_mutex> lock(g_volume_cache_mutex);
    if (g_volume_cache_generation != generation) return;
    cp0_cpos_kv_set_int(launcher_media_controls::kVolumeKvKey,
                        LauncherMediaControlsModel::clamp_percent(percent));
}

constexpr int kStartupVolumeReadAttempts = 5;
constexpr std::chrono::milliseconds kStartupVolumeReadInterval{400};

int read_mixer_volume()
{
    int volume = -1;
    try {
        cp0_signal_audio_api({"VolumeRead"}, [&](int code, std::string data) {
            int parsed = 0;
            if (code == 0 && LauncherMediaControlsModel::parse_int(data, parsed) && parsed >= 0)
                volume = parsed;
        });
    } catch (...) {
        return -1;
    }
    return volume;
}

/* Reads the mixer on a worker thread because a PulseAudio session can take up
 * to two seconds to answer, and the startup path must not block the first
 * frame. WirePlumber applies the speaker port's stored/default volume while
 * the card comes up, which can land after the first successful read, so the
 * value is published only once two consecutive reads agree. If that never
 * happens, the last valid reading is used rather than leaving the cache empty.
 * The worker is joinable: launcher teardown joins it before the audio signal
 * is released, and the static destructor joins as a last resort. */
#if defined(__EMSCRIPTEN__)
class StartupVolumeCache
{
public:
    void start() {}
    void refresh() {}
    void stop() {}
};

StartupVolumeCache g_startup_volume_cache;
#else
class StartupVolumeCache
{
public:
    ~StartupVolumeCache() { stop(); }

    void start()
    {
        stop();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_            = false;
            running_         = true;
            refresh_pending_ = false;
            enabled_         = true;
        }
        spawn_worker_locked();
    }

    /* Re-read the mixer after the launcher regains output. Coalesces with an
     * in-flight read instead of joining it, so the LVGL thread never blocks. */
    void refresh()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!enabled_) return;
        if (running_) {
            refresh_pending_ = true;
            return;
        }
        if (worker_.joinable()) worker_.join();
        stop_            = false;
        running_         = true;
        refresh_pending_ = false;
        spawn_worker_locked();
    }

    void stop()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_            = true;
            refresh_pending_ = false;
            enabled_         = false;
        }
        wake_.notify_all();
        if (worker_.joinable())
            worker_.join();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            running_         = false;
            refresh_pending_ = false;
        }
    }

private:
    void spawn_worker_locked()
    {
        try {
            worker_ = std::thread([this] { worker_main(); });
        } catch (...) {
            running_         = false;
            refresh_pending_ = false;
        }
    }

    void worker_main()
    {
        try {
            run();
        } catch (...) {
            std::lock_guard<std::mutex> lock(mutex_);
            running_         = false;
            refresh_pending_ = false;
        }
    }

    bool stop_requested()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return stop_;
    }

    bool wait_for_next_attempt()
    {
        std::unique_lock<std::mutex> lock(mutex_);
        wake_.wait_for(lock, kStartupVolumeReadInterval, [this] { return stop_; });
        return stop_;
    }

    void publish(int volume, uint64_t generation)
    {
        publish_cached_volume(volume, generation);
    }

    void run()
    {
        for (;;) {
            const uint64_t generation = volume_cache_generation();
            bool published            = false;
            int previous              = -1;
            int last_valid            = -1;
            for (int attempt = 0; attempt < kStartupVolumeReadAttempts; ++attempt) {
                if (attempt > 0 && wait_for_next_attempt()) break;
                if (stop_requested()) break;

                const int volume = read_mixer_volume();
                if (volume < 0) {
                    previous = -1;
                    continue;
                }
                last_valid = volume;
                if (volume == previous) {
                    publish(volume, generation);
                    published = true;
                    break;
                }
                previous = volume;
            }
            if (!published && last_valid >= 0 && !stop_requested())
                publish(last_valid, generation);

            std::lock_guard<std::mutex> lock(mutex_);
            if (stop_) {
                running_ = false;
                return;
            }
            if (refresh_pending_) {
                refresh_pending_ = false;
                continue;
            }
            running_ = false;
            return;
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_            = false;
    bool running_         = false;
    bool refresh_pending_ = false;
    bool enabled_         = false;
    std::thread worker_;
};

StartupVolumeCache g_startup_volume_cache;
#endif

int read_config_int(const char *key, int fallback)
{
    int value = fallback;
    cp0_signal_config_api({"GetInt", key, std::to_string(fallback)},
                          [&](int code, std::string data) {
                              int parsed = 0;
                              if (code == 0 && LauncherMediaControlsModel::parse_int(data, parsed))
                                  value = parsed;
                          });
    return value;
}

bool call_config(const std::list<std::string> &arguments)
{
    bool succeeded = false;
    cp0_signal_config_api(arguments, [&](int code, std::string) { succeeded = code == 0; });
    return succeeded;
}

bool write_config_int(const char *key, int value, int fallback)
{
    const int previous = read_config_int(key, fallback);
    if (!call_config({"SetInt", key, std::to_string(value)})) return false;
    if (call_config({"Save"})) return true;

    if (call_config({"SetInt", key, std::to_string(previous)})) call_config({"Save"});
    return false;
}

int read_volume()
{
    const int cached = launcher_media_controls::cached_volume();
    if (cached >= 0) return LauncherMediaControlsModel::clamp_percent(cached);

    int volume = read_mixer_volume();
    if (volume < 0)
        volume = read_config_int("volume", model.volume_or(50));
    volume = LauncherMediaControlsModel::clamp_percent(volume);
    /* The first authoritative value becomes the KV cache, so a shortcut pressed
     * before the startup read completed cannot disagree with Settings. */
    store_cached_volume(volume);
    return volume;
}

bool read_mute()
{
    bool muted = model.muted();
    cp0_signal_audio_api({"MuteRead"}, [&](int code, std::string data) {
        int parsed = 0;
        if (code == 0 && LauncherMediaControlsModel::parse_int(data, parsed) &&
            (parsed == 0 || parsed == 1)) {
            muted = parsed != 0;
            model.set_mute(muted);
        }
    });
    return muted;
}

int write_volume(int previous, int percent, bool *success = nullptr)
{
    if (success) *success = false;
    percent = LauncherMediaControlsModel::clamp_percent(percent);
    int written = -1;
    cp0_signal_audio_api({"VolumeWrite", std::to_string(percent)}, [&](int code, std::string data) {
        int parsed = 0;
        if (code == 0 && LauncherMediaControlsModel::parse_percent(data, parsed)) written = parsed;
    });
    if (written < 0) return previous;
    if (!write_config_int("volume", written, previous)) {
        cp0_signal_audio_api({"VolumeWrite", std::to_string(previous)}, nullptr);
        return previous;
    }
    model.set_volume(written);
    store_cached_volume(written);
    if (success) *success = true;
    return written;
}

int backlight_max()
{
    int maximum = 100;
    cp0_signal_settings_api({"BacklightMax"}, [&](int code, std::string data) {
        int parsed = 0;
        if (code == 0 && LauncherMediaControlsModel::parse_int(data, parsed) && parsed > 0)
            maximum = parsed;
    });
    return maximum > 0 ? maximum : 100;
}

int read_hardware_backlight_raw()
{
    int raw = -1;
    cp0_signal_settings_api({"BacklightRead"}, [&](int code, std::string data) {
        int parsed = 0;
        if (code == 0 && LauncherMediaControlsModel::parse_int(data, parsed) && parsed >= 0)
            raw = parsed;
    });
    return raw;
}

int read_backlight_raw(int maximum)
{
    int raw = read_hardware_backlight_raw();
    if (raw < 0) {
        const int fallback_index = setup_values::brightness_step_index(
            model.brightness_or(setup_values::kBrightnessMaxPercent));
        const int fallback = setup_values::brightness_step_value(fallback_index, maximum);
        raw = read_config_int(setup_values::kBrightnessConfigKey, fallback);
    }
    return raw;
}

int write_backlight_raw(int raw)
{
    int written = -1;
    cp0_signal_settings_api({"BacklightWrite", std::to_string(raw)}, [&](int code, std::string data) {
        int parsed = 0;
        if (code == 0 && LauncherMediaControlsModel::parse_int(data, parsed) && parsed >= 0)
            written = parsed;
    });
    return written;
}

int read_brightness()
{
    const int maximum = backlight_max();
    const int raw = read_backlight_raw(maximum);
    const int percent = setup_values::brightness_step_percent_from_raw(raw, maximum);
    model.set_brightness(percent);
    return percent;
}

int write_brightness(int previous_percent, int percent)
{
    const int target_index = setup_values::brightness_step_index(percent);
    const int maximum = backlight_max();
    const int raw = setup_values::brightness_step_value(target_index, maximum);

    const int written = write_backlight_raw(raw);
    if (written < 0) return previous_percent;
    const int previous_raw = setup_values::brightness_step_value(
        setup_values::brightness_step_index(previous_percent), maximum);
    if (!write_config_int(setup_values::kBrightnessConfigKey, written, previous_raw)) {
        cp0_signal_settings_api({"BacklightWrite", std::to_string(previous_raw)}, nullptr);
        return previous_percent;
    }
    const int applied_percent = setup_values::brightness_step_percent_from_raw(written, maximum);
    model.set_brightness(applied_percent);
    return applied_percent;
}

} // namespace

namespace launcher_media_controls {

bool has_cached_volume()
{
    return cached_volume() >= 0;
}

int cached_volume()
{
    const int value = cp0_cpos_kv_get_int(kVolumeKvKey, -1);
    if (value < 0) return -1;
    return LauncherMediaControlsModel::clamp_percent(value);
}

void start_volume_cache()
{
    g_startup_volume_cache.start();
}

void refresh_volume_cache()
{
    g_startup_volume_cache.refresh();
}

void stop_volume_cache()
{
    g_startup_volume_cache.stop();
}

void update_cached_volume(int percent)
{
    store_cached_volume(percent);
}

int adjust_volume(int delta_percent)
{
    const int current = read_volume();
    const int base = setup_values::round_volume_percent(current);
    const int delta = delta_percent > 0 ? VOLUME_STEP_PERCENT
                                       : delta_percent < 0 ? -VOLUME_STEP_PERCENT : 0;
    const bool was_muted = read_mute();
    bool written         = false;
    const int result     = write_volume(current, base + delta, &written);
    if (written && was_muted) (void)toggle_mute();
    return result;
}

int adjust_brightness(int delta_percent)
{
    std::unique_lock<std::mutex> operation_lock(
        brightness_control::operation_mutex(), std::try_to_lock);
    if (!operation_lock.owns_lock()) {
        return setup_values::brightness_step_percent(
            setup_values::brightness_step_index(
                model.brightness_or(setup_values::kBrightnessMaxPercent)));
    }

    const int current = read_brightness();
    const int target = setup_values::brightness_step_percent_after(current, delta_percent);
    return write_brightness(current, target);
}

bool toggle_mute()
{
    const bool previous = model.muted();
    bool muted = previous;
    cp0_signal_audio_api({"MuteToggle"}, [&](int code, std::string data) {
        int parsed = 0;
        if (code == 0 && LauncherMediaControlsModel::parse_int(data, parsed) &&
            (parsed == 0 || parsed == 1)) {
            muted = parsed != 0;
            model.set_mute(muted);
        }
    });
    return muted;
}

bool restore_startup_backlight()
{
    std::lock_guard<std::mutex> operation_lock(brightness_control::operation_mutex());
    const int maximum = backlight_max();
    const int saved = read_config_int(setup_values::kBrightnessConfigKey, maximum);
    const int target = saved > 0 ? std::min(saved, maximum) : maximum;
    const int written = write_backlight_raw(target);
    if (written <= 0 || written > maximum) return false;
    model.set_brightness(setup_values::brightness_step_percent_from_raw(written, maximum));
    return written == target;
}

int suspend_backlight()
{
    std::lock_guard<std::mutex> operation_lock(brightness_control::operation_mutex());
    const int maximum = backlight_max();
    int previous = read_backlight_raw(maximum);
    if (previous <= 0) {
        /* A zero reading carries no restore information; fall back to the
         * persisted step so waking up cannot leave the panel dark. */
        const int fallback_index = setup_values::brightness_step_index(
            model.brightness_or(setup_values::kBrightnessMaxPercent));
        previous = setup_values::brightness_step_value(fallback_index, maximum);
    }
    if (write_backlight_raw(0) < 0) return -1;
    return previous;
}

void restore_backlight(int raw)
{
    if (raw <= 0) return;
    std::lock_guard<std::mutex> operation_lock(brightness_control::operation_mutex());
    (void)write_backlight_raw(raw);
}

bool try_capture_backlight_raw(int *raw)
{
    if (raw == nullptr) return false;
    std::lock_guard<std::mutex> operation_lock(brightness_control::operation_mutex());
    (void)backlight_max();
    const int value = read_hardware_backlight_raw();
    if (value < 0) return false;
    *raw = value;
    return true;
}

int working_backlight_raw()
{
    std::lock_guard<std::mutex> operation_lock(brightness_control::operation_mutex());
    const int maximum = backlight_max();
    const int fallback_index = setup_values::brightness_step_index(
        model.brightness_or(setup_values::kBrightnessMaxPercent));
    const int fallback = setup_values::brightness_step_value(fallback_index, maximum);
    const int saved = read_config_int(setup_values::kBrightnessConfigKey, fallback);
    return saved > 0 ? std::min(saved, maximum) : fallback;
}

void restore_backlight_raw(int raw)
{
    if (raw < 0) return;
    std::lock_guard<std::mutex> operation_lock(brightness_control::operation_mutex());
    const int written = write_backlight_raw(raw);
    if (written < 0)
        SLOGW("[POWER] failed to restore raw backlight %d", raw);
}

} // namespace launcher_media_controls
