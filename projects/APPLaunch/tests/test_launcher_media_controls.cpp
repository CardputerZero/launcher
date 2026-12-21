/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/launcher_media_controls.h"

#include "hal_lvgl_bsp.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <iterator>
#include <list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_audio_api;
eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_config_api;
eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_settings_api;

namespace {

struct TestVolume
{
    TestVolume &operator=(int next)
    {
        value.store(next);
        return *this;
    }

    operator int() const { return value.load(); }

    std::atomic<int> value{63};
};

std::mutex audio_commands_mutex;
std::mutex read_gate_mutex;
std::condition_variable read_gate_cv;
bool read_gate_enabled = false;
bool read_entered      = false;
bool read_release      = false;
bool volume_read_failed = false;
std::mutex read_sequence_mutex;
bool read_sequence_enabled = false;
std::vector<int> read_sequence;
std::size_t read_sequence_index = 0;

TestVolume sink_volume;
int configured_volume = 80;
int backlight_maximum = 255;
int backlight_value = 102;
int configured_brightness = 102;
bool brightness_config_missing = false;
bool backlight_write_failed = false;
bool backlight_read_failed = false;
int config_writes = 0;
bool sink_muted = true;
bool volume_write_failed       = false;
int mute_toggles = 0;
std::vector<std::string> audio_commands;

std::size_t count_commands(const std::string &command)
{
    std::lock_guard<std::mutex> lock(audio_commands_mutex);
    return static_cast<std::size_t>(
        std::count(audio_commands.begin(), audio_commands.end(), command));
}

bool wait_for_cached_volume(int expected, int timeout_ms = 3000)
{
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (launcher_media_controls::cached_volume() != expected) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

void reply(const std::function<void(int, std::string)> &callback,
           int code, const std::string &data)
{
    if (callback)
        callback(code, data);
}

} // namespace

int main()
{
    cp0_signal_audio_api.append(
        [](std::list<std::string> arguments,
           std::function<void(int, std::string)> callback) {
            assert(!arguments.empty());
            const std::string command = arguments.front();
            {
                std::lock_guard<std::mutex> lock(audio_commands_mutex);
                audio_commands.push_back(command);
            }
            int read_value = 0;
            if (command == "VolumeRead") {
                if (volume_read_failed) {
                    reply(callback, -1, "read failed");
                    return;
                }
                {
                    std::lock_guard<std::mutex> sequence_lock(read_sequence_mutex);
                    if (read_sequence_enabled && read_sequence_index < read_sequence.size())
                        read_value = read_sequence[read_sequence_index++];
                    else
                        read_value = sink_volume;
                }
                std::unique_lock<std::mutex> lock(read_gate_mutex);
                if (read_gate_enabled) {
                    read_entered = true;
                    read_gate_cv.notify_all();
                    read_gate_cv.wait(lock, [] { return read_release; });
                }
            }

            if (command == "MuteRead") {
                reply(callback, 0, sink_muted ? "1" : "0");
            } else if (command == "MuteToggle") {
                sink_muted = !sink_muted;
                ++mute_toggles;
                reply(callback, 0, sink_muted ? "1" : "0");
            } else if (command == "VolumeRead") {
                reply(callback, 0, std::to_string(read_value));
            } else if (command == "VolumeWrite") {
                if (volume_write_failed) {
                    reply(callback, -1, "write failed");
                    return;
                }
                assert(arguments.size() == 2);
                sink_volume = std::stoi(*std::next(arguments.begin()));
                reply(callback, 0, std::to_string(sink_volume));
            } else {
                assert(false);
            }
        });

    cp0_signal_config_api.append(
        [](std::list<std::string> arguments,
           std::function<void(int, std::string)> callback) {
            assert(!arguments.empty());
            const std::string command = arguments.front();
            if (command == "GetInt") {
                const std::string key = *std::next(arguments.begin());
                if (key == "brightness" && brightness_config_missing) {
                    reply(callback, 0, *std::next(arguments.begin(), 2));
                    return;
                }
                reply(callback, 0, std::to_string(
                    key == "brightness" ? configured_brightness : configured_volume));
            } else if (command == "SetInt") {
                ++config_writes;
                assert(arguments.size() == 3);
                const std::string key = *std::next(arguments.begin());
                const int value = std::stoi(*std::next(arguments.begin(), 2));
                if (key == "brightness")
                    configured_brightness = value;
                else
                    configured_volume = value;
                reply(callback, 0, "");
            } else if (command == "Save") {
                reply(callback, 0, "");
            } else {
                assert(false);
            }
        });

    cp0_signal_settings_api.append(
        [](std::list<std::string> arguments,
           std::function<void(int, std::string)> callback) {
            assert(!arguments.empty());
            const std::string command = arguments.front();
            if (command == "BacklightMax") {
                reply(callback, 0, std::to_string(backlight_maximum));
            } else if (command == "BacklightRead") {
                if (backlight_read_failed) {
                    reply(callback, -1, "read failed");
                    return;
                }
                reply(callback, 0, std::to_string(backlight_value));
            } else if (command == "BacklightWrite") {
                assert(arguments.size() == 2);
                if (backlight_write_failed) {
                    reply(callback, -1, "write failed");
                    return;
                }
                backlight_value = std::stoi(*std::next(arguments.begin()));
                reply(callback, 0, std::to_string(backlight_value));
            } else {
                assert(false);
            }
        });

    assert(launcher_media_controls::VOLUME_STEP_PERCENT == 10);

    // The launcher reads the mixer once at startup and caches it. The worker
    // waits for two equal readings so a pre-settle level cannot be captured.
    sink_volume = 63;
    launcher_media_controls::start_volume_cache();
    assert(wait_for_cached_volume(63));
    launcher_media_controls::stop_volume_cache();
    assert(launcher_media_controls::has_cached_volume());
    const std::size_t startup_reads = count_commands("VolumeRead");
    assert(startup_reads >= 2);

    // A shortcut steps from the cached value; it must not issue a fresh read.
    assert(launcher_media_controls::adjust_volume(-10) == 50);
    assert(!sink_muted);
    assert(sink_volume == 50);
    assert(configured_volume == 50);
    assert(launcher_media_controls::cached_volume() == 50);
    assert(mute_toggles == 1);
    assert(count_commands("VolumeRead") == startup_reads);
    assert(audio_commands[0] == "VolumeRead");
    assert(audio_commands[1] == "VolumeRead");
    assert(audio_commands[2] == "MuteRead");
    assert(audio_commands[3] == "VolumeWrite");
    assert(audio_commands[4] == "MuteToggle");

    // An external mixer change does not reach the shortcut until something
    // publishes it (the Settings read or a write does).
    sink_volume = 90;
    sink_muted = true;
    assert(launcher_media_controls::adjust_volume(10) == 60);
    assert(!sink_muted);
    assert(sink_volume == 60);
    assert(configured_volume == 60);
    assert(launcher_media_controls::cached_volume() == 60);
    assert(mute_toggles == 2);
    assert(count_commands("VolumeRead") == startup_reads);

    launcher_media_controls::update_cached_volume(82);
    assert(launcher_media_controls::cached_volume() == 82);
    assert(launcher_media_controls::adjust_volume(-10) == 70);
    assert(sink_volume == 70);
    assert(configured_volume == 70);
    assert(launcher_media_controls::cached_volume() == 70);

    launcher_media_controls::update_cached_volume(150);
    assert(launcher_media_controls::cached_volume() == 100);
    launcher_media_controls::update_cached_volume(-10);
    assert(launcher_media_controls::cached_volume() == 0);

    // A launcher restart re-reads the mixer and replaces the cache.
    sink_volume = 63;
    launcher_media_controls::start_volume_cache();
    assert(wait_for_cached_volume(63));
    assert(launcher_media_controls::cached_volume() == 63);

    // Returning home after an external app changes the mixer must refresh the
    // cache. Without the refresh the next volume-down would step from 63.
    sink_volume = 20;
    launcher_media_controls::refresh_volume_cache();
    assert(wait_for_cached_volume(20));
    launcher_media_controls::stop_volume_cache();
    assert(launcher_media_controls::cached_volume() == 20);

    assert(launcher_media_controls::adjust_volume(-10) == 10);
    assert(sink_volume == 10);
    assert(configured_volume == 10);
    assert(launcher_media_controls::cached_volume() == 10);

    // A second refresh while the first read is in flight must not join the
    // worker; it coalesces and returns immediately.
    launcher_media_controls::stop_volume_cache();
    {
        std::lock_guard<std::mutex> lock(read_gate_mutex);
        read_gate_enabled = true;
        read_entered      = false;
        read_release      = false;
    }
    sink_volume = 20;
    launcher_media_controls::start_volume_cache();
    {
        std::unique_lock<std::mutex> lock(read_gate_mutex);
        assert(read_gate_cv.wait_for(lock, std::chrono::seconds(1), [] { return read_entered; }));
    }
    std::thread releaser([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        {
            std::lock_guard<std::mutex> lock(read_gate_mutex);
            read_release = true;
        }
        read_gate_cv.notify_all();
    });
    const auto refresh_start = std::chrono::steady_clock::now();
    launcher_media_controls::refresh_volume_cache();
    const auto refresh_elapsed = std::chrono::steady_clock::now() - refresh_start;
    releaser.join();
    assert(refresh_elapsed < std::chrono::milliseconds(200));

    assert(wait_for_cached_volume(20));
    {
        std::lock_guard<std::mutex> lock(read_gate_mutex);
        read_gate_enabled = false;
        read_release      = true;
    }
    read_gate_cv.notify_all();
    launcher_media_controls::stop_volume_cache();
    assert(launcher_media_controls::cached_volume() == 20);

    // A boosted mixer value above 100% must be clamped, not treated as a read
    // failure; otherwise the refresh silently leaves the cache stale.
    sink_volume = 120;
    launcher_media_controls::start_volume_cache();
    assert(wait_for_cached_volume(100));
    launcher_media_controls::stop_volume_cache();
    assert(launcher_media_controls::cached_volume() == 100);

    sink_muted = false;
    assert(launcher_media_controls::adjust_volume(10) == 100);
    assert(sink_volume == 100);
    assert(configured_volume == 100);
    assert(launcher_media_controls::cached_volume() == 100);

    assert(launcher_media_controls::adjust_volume(-10) == 90);
    assert(sink_volume == 90);
    assert(configured_volume == 90);
    assert(launcher_media_controls::cached_volume() == 90);

    // A write during an in-flight read must not be overwritten by the stale
    // snapshot the worker is about to publish.
    {
        std::lock_guard<std::mutex> lock(read_gate_mutex);
        read_gate_enabled = true;
        read_entered      = false;
        read_release      = false;
    }
    sink_volume = 63;
    const std::size_t stale_reads_before = count_commands("VolumeRead");
    launcher_media_controls::start_volume_cache();
    {
        std::unique_lock<std::mutex> lock(read_gate_mutex);
        assert(read_gate_cv.wait_for(lock, std::chrono::seconds(1), [] { return read_entered; }));
    }
    launcher_media_controls::update_cached_volume(50);
    {
        std::lock_guard<std::mutex> lock(read_gate_mutex);
        read_gate_enabled = false;
        read_release      = true;
    }
    read_gate_cv.notify_all();
    const auto stale_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (count_commands("VolumeRead") < stale_reads_before + 2 &&
           std::chrono::steady_clock::now() < stale_deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    launcher_media_controls::stop_volume_cache();
    assert(launcher_media_controls::cached_volume() == 50);

    // After stop_volume_cache(), a late refresh must not restart the reader.
    {
        const auto reads_before = count_commands("VolumeRead");
        sink_volume = 40;
        launcher_media_controls::refresh_volume_cache();
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        assert(count_commands("VolumeRead") == reads_before);
        assert(launcher_media_controls::cached_volume() == 50);
    }

    // A failed read leaves the cache, mixer and saved config untouched.
    launcher_media_controls::update_cached_volume(50);
    sink_volume = 40;
    const int configured_before_failed_read = configured_volume;
    volume_read_failed = true;
    launcher_media_controls::start_volume_cache();
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    launcher_media_controls::stop_volume_cache();
    volume_read_failed = false;
    assert(launcher_media_controls::cached_volume() == 50);
    assert(sink_volume == 40);
    assert(configured_volume == configured_before_failed_read);

    // A cycle that never settles and partly fails still publishes its last valid read.
    launcher_media_controls::stop_volume_cache();
    launcher_media_controls::update_cached_volume(10);
    {
        std::lock_guard<std::mutex> lock(read_sequence_mutex);
        read_sequence_enabled = true;
        read_sequence = {20, -1, 30, -1, 40};
        read_sequence_index = 0;
    }
    launcher_media_controls::start_volume_cache();
    assert(wait_for_cached_volume(40, 4000));
    launcher_media_controls::stop_volume_cache();
    {
        std::lock_guard<std::mutex> lock(read_sequence_mutex);
        read_sequence_enabled = false;
        read_sequence.clear();
        read_sequence_index = 0;
    }
    assert(launcher_media_controls::cached_volume() == 40);

    // A second start stops and replaces the first worker instead of assigning
    // to a joinable std::thread.
    launcher_media_controls::stop_volume_cache();
    sink_volume = 63;
    launcher_media_controls::start_volume_cache();
    launcher_media_controls::start_volume_cache();
    assert(wait_for_cached_volume(63));
    launcher_media_controls::stop_volume_cache();

    // A refresh requested during the first read must run another read after the
    // first cycle settles, not be silently dropped.
    {
        std::lock_guard<std::mutex> lock(read_gate_mutex);
        read_gate_enabled = true;
        read_entered      = false;
        read_release      = false;
    }
    sink_volume = 20;
    launcher_media_controls::start_volume_cache();
    {
        std::unique_lock<std::mutex> lock(read_gate_mutex);
        assert(read_gate_cv.wait_for(lock, std::chrono::seconds(1), [] { return read_entered; }));
    }
    launcher_media_controls::refresh_volume_cache();
    {
        std::lock_guard<std::mutex> lock(read_gate_mutex);
        read_gate_enabled = false;
        read_release      = true;
    }
    read_gate_cv.notify_all();
    assert(wait_for_cached_volume(20));
    sink_volume = 40;
    assert(wait_for_cached_volume(40));
    launcher_media_controls::stop_volume_cache();
    assert(launcher_media_controls::cached_volume() == 40);

    // A shortcut pressed while a refresh read is in flight steps from the
    // previous cached value; the stale read must not overwrite the write.
    launcher_media_controls::stop_volume_cache();
    sink_volume = 63;
    sink_muted = false;
    launcher_media_controls::start_volume_cache();
    assert(wait_for_cached_volume(63));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    launcher_media_controls::update_cached_volume(100);
    sink_volume = 20;
    sink_muted = false;
    {
        std::lock_guard<std::mutex> lock(read_sequence_mutex);
        read_sequence_enabled = true;
        read_sequence = {20, 20};
        read_sequence_index = 0;
    }
    {
        std::lock_guard<std::mutex> lock(read_gate_mutex);
        read_gate_enabled = true;
        read_entered      = false;
        read_release      = false;
    }
    const std::size_t stale_shortcut_reads_before = count_commands("VolumeRead");
    launcher_media_controls::refresh_volume_cache();
    {
        std::unique_lock<std::mutex> lock(read_gate_mutex);
        assert(read_gate_cv.wait_for(lock, std::chrono::seconds(1), [] { return read_entered; }));
    }
    assert(launcher_media_controls::cached_volume() == 100);
    assert(launcher_media_controls::adjust_volume(-10) == 90);
    assert(sink_volume == 90);
    assert(configured_volume == 90);
    assert(launcher_media_controls::cached_volume() == 90);
    {
        std::lock_guard<std::mutex> lock(read_gate_mutex);
        read_gate_enabled = false;
        read_release      = true;
    }
    read_gate_cv.notify_all();
    const auto stale_shortcut_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (count_commands("VolumeRead") < stale_shortcut_reads_before + 2 &&
           std::chrono::steady_clock::now() < stale_shortcut_deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    {
        std::lock_guard<std::mutex> lock(read_sequence_mutex);
        read_sequence_enabled = false;
        read_sequence.clear();
        read_sequence_index = 0;
    }
    launcher_media_controls::stop_volume_cache();
    assert(launcher_media_controls::cached_volume() == 90);

    assert(launcher_media_controls::adjust_brightness(-10) == 30);
    assert(backlight_value == 76);
    assert(configured_brightness == 76);

    // Simulate Settings changing the shared hardware/config value after the shortcut cache exists.
    backlight_value = 178;
    configured_brightness = 178;
    assert(launcher_media_controls::adjust_brightness(-10) == 60);
    assert(backlight_value == 153);
    assert(configured_brightness == 153);
    assert(launcher_media_controls::adjust_brightness(10) == 70);
    assert(backlight_value == 178);

    backlight_value = 25;
    configured_brightness = 25;
    assert(launcher_media_controls::adjust_brightness(-10) == 10);
    assert(backlight_value == 25);
    assert(backlight_value > 0);

    backlight_value = 255;
    configured_brightness = 255;
    assert(launcher_media_controls::adjust_brightness(10) == 100);
    assert(backlight_value == 255);

    // Screen-off suspends the panel without touching the persisted brightness.
    backlight_value = 178;
    configured_brightness = 178;
    const int suspended = launcher_media_controls::suspend_backlight();
    assert(suspended == 178);
    assert(backlight_value == 0);
    assert(configured_brightness == 178);

    launcher_media_controls::restore_backlight(suspended);
    assert(backlight_value == 178);
    assert(configured_brightness == 178);

    // Nothing captured means there is nothing to restore.
    launcher_media_controls::restore_backlight(0);
    launcher_media_controls::restore_backlight(-1);
    assert(backlight_value == 178);

    // A zero reading carries no restore information, so the persisted step is
    // used instead of leaving the panel dark after wake-up.
    backlight_value = 0;
    const int fallback = launcher_media_controls::suspend_backlight();
    assert(fallback > 0 && fallback <= backlight_maximum);
    assert(backlight_value == 0);
    launcher_media_controls::restore_backlight(fallback);
    assert(backlight_value == fallback);
    assert(configured_brightness == 178);

    // Restart after screen-off must restore the saved raw value, even when it
    // comes from a legacy brightness level outside the current 10% steps.
    const int previous_config_writes = config_writes;
    configured_brightness = 64;
    backlight_value = 0;
    assert(launcher_media_controls::restore_startup_backlight());
    assert(backlight_value == 64);
    assert(configured_brightness == 64);

    for (int saved : {0, -1, 999}) {
        configured_brightness = saved;
        backlight_value = 0;
        assert(launcher_media_controls::restore_startup_backlight());
        assert(backlight_value == backlight_maximum);
        assert(configured_brightness == saved);
    }
    brightness_config_missing = true;
    backlight_value = 0;
    assert(launcher_media_controls::restore_startup_backlight());
    assert(backlight_value == backlight_maximum);
    brightness_config_missing = false;

    backlight_write_failed = true;
    backlight_value = 0;
    assert(!launcher_media_controls::restore_startup_backlight());
    assert(backlight_value == 0);
    backlight_write_failed = false;
    assert(config_writes == previous_config_writes);

    const int writes_before_handover = config_writes;
    backlight_value = 178;
    configured_brightness = 178;
    assert(backlight_value == 178);
    assert(configured_brightness == 178);
    assert(config_writes == writes_before_handover);

    backlight_value = 40;
    int hardware_raw = -1;
    assert(launcher_media_controls::try_capture_backlight_raw(&hardware_raw) && hardware_raw == 40);
    assert(!launcher_media_controls::try_capture_backlight_raw(nullptr));
    assert(launcher_media_controls::working_backlight_raw() == 178);
    backlight_read_failed = true;
    hardware_raw = -2;
    assert(!launcher_media_controls::try_capture_backlight_raw(&hardware_raw) && hardware_raw == -2);
    backlight_read_failed = false;
    launcher_media_controls::restore_backlight_raw(178);
    assert(backlight_value == 178);
    assert(configured_brightness == 178);
    assert(config_writes == writes_before_handover);

    launcher_media_controls::restore_backlight_raw(0);
    assert(backlight_value == 0);
    assert(configured_brightness == 178);
    assert(config_writes == writes_before_handover);

    launcher_media_controls::restore_backlight_raw(-1);
    assert(backlight_value == 0);
    assert(config_writes == writes_before_handover);

    launcher_media_controls::update_cached_volume(50);
    sink_volume                           = 50;
    sink_muted                            = true;
    volume_write_failed                   = true;
    const int toggles_before_failed_write = mute_toggles;
    const std::size_t writes_before_failed_write = count_commands("VolumeWrite");
    assert(launcher_media_controls::adjust_volume(-10) == 50);
    assert(sink_muted);
    assert(mute_toggles == toggles_before_failed_write);
    assert(count_commands("VolumeWrite") == writes_before_failed_write + 1);
    volume_write_failed = false;

    launcher_media_controls::update_cached_volume(100);
    sink_volume                           = 100;
    sink_muted                            = true;
    const int toggles_before_limit        = mute_toggles;
    const std::size_t writes_before_limit = count_commands("VolumeWrite");
    assert(launcher_media_controls::adjust_volume(10) == 100);
    assert(!sink_muted);
    assert(mute_toggles == toggles_before_limit + 1);
    assert(count_commands("VolumeWrite") == writes_before_limit + 1);

    launcher_media_controls::update_cached_volume(0);
    sink_volume                          = 0;
    sink_muted                           = true;
    const int toggles_before_zero        = mute_toggles;
    const std::size_t writes_before_zero = count_commands("VolumeWrite");
    assert(launcher_media_controls::adjust_volume(-10) == 0);
    assert(!sink_muted);
    assert(mute_toggles == toggles_before_zero + 1);
    assert(count_commands("VolumeWrite") == writes_before_zero + 1);

    launcher_media_controls::update_cached_volume(50);
    sink_volume                             = 50;
    sink_muted                              = false;
    const int toggles_before_unmuted        = mute_toggles;
    const std::size_t writes_before_unmuted = count_commands("VolumeWrite");
    assert(launcher_media_controls::adjust_volume(10) == 60);
    assert(!sink_muted);
    assert(mute_toggles == toggles_before_unmuted);
    assert(count_commands("VolumeWrite") == writes_before_unmuted + 1);

    launcher_media_controls::update_cached_volume(100);
    sink_volume                                   = 100;
    sink_muted                                    = false;
    const int toggles_before_limit_unmuted        = mute_toggles;
    const std::size_t writes_before_limit_unmuted = count_commands("VolumeWrite");
    assert(launcher_media_controls::adjust_volume(10) == 100);
    assert(!sink_muted);
    assert(mute_toggles == toggles_before_limit_unmuted);
    assert(count_commands("VolumeWrite") == writes_before_limit_unmuted + 1);

    launcher_media_controls::update_cached_volume(96);
    sink_volume                              = 96;
    sink_muted                               = true;
    const int toggles_before_round_up        = mute_toggles;
    const std::size_t writes_before_round_up = count_commands("VolumeWrite");
    assert(launcher_media_controls::adjust_volume(10) == 100);
    assert(!sink_muted);
    assert(mute_toggles == toggles_before_round_up + 1);
    assert(count_commands("VolumeWrite") == writes_before_round_up + 1);

    return 0;
}
