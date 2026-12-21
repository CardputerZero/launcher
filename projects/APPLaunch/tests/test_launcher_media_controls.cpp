/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/launcher_media_controls.h"

#include "cp0_cpos_kv.h"
#include "hal_lvgl_bsp.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <functional>
#include <iterator>
#include <list>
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

int sink_volume = 63;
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
std::atomic<bool> block_volume_read{false};
std::atomic<bool> volume_read_entered{false};
std::atomic<bool> release_volume_read{false};
std::vector<std::string> audio_commands;

std::size_t count_commands(const std::string &command)
{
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
            audio_commands.push_back(command);

            if (command == "MuteRead") {
                reply(callback, 0, sink_muted ? "1" : "0");
            } else if (command == "MuteToggle") {
                sink_muted = !sink_muted;
                ++mute_toggles;
                reply(callback, 0, sink_muted ? "1" : "0");
            } else if (command == "VolumeRead") {
                if (block_volume_read.load()) {
                    volume_read_entered.store(true);
                    while (!release_volume_read.load())
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                reply(callback, 0, std::to_string(sink_volume));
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
    assert(cp0_cpos_kv_get_int(launcher_media_controls::kVolumeKvKey, -1) == 63);

    // Teardown keeps the cache stopped: a late refresh must not restart the
    // worker or issue another mixer read.
    launcher_media_controls::refresh_volume_cache();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    assert(count_commands("VolumeRead") == startup_reads);
    assert(cp0_cpos_kv_get_int(launcher_media_controls::kVolumeKvKey, -1) == 63);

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
    // Regaining output refreshes the KV cache without restarting the launcher.
    sink_volume = 37;
    launcher_media_controls::refresh_volume_cache();
    assert(wait_for_cached_volume(37));
    assert(cp0_cpos_kv_get_int(launcher_media_controls::kVolumeKvKey, -1) == 37);
    launcher_media_controls::stop_volume_cache();
    assert(launcher_media_controls::cached_volume() == 37);

    // An in-flight refresh must not overwrite a newer KV value published by a
    // shortcut or the Settings page.
    sink_volume = 30;
    block_volume_read.store(true);
    volume_read_entered.store(false);
    release_volume_read.store(false);
    const std::size_t reads_before_stale_publish = count_commands("VolumeRead");
    launcher_media_controls::start_volume_cache();
    for (int wait = 0; wait < 300 && !volume_read_entered.load(); ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    assert(volume_read_entered.load());
    launcher_media_controls::update_cached_volume(77);
    release_volume_read.store(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    launcher_media_controls::stop_volume_cache();
    block_volume_read.store(false);
    assert(count_commands("VolumeRead") > reads_before_stale_publish);
    assert(launcher_media_controls::cached_volume() == 77);
    assert(cp0_cpos_kv_get_int(launcher_media_controls::kVolumeKvKey, -1) == 77);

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
