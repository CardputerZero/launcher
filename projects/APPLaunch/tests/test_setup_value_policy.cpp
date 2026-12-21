/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/model/setup_value_policy.hpp"
#include "../main/ui/model/screensaver_runtime_contract.hpp"

#include <cassert>
#include <climits>
#include <string>

int main()
{
    assert(setup_values::brightness_index(100, 100) == 0);
    assert(setup_values::brightness_index(86, 100) == 1);
    assert(setup_values::brightness_index(61, 100) == 2);
    assert(setup_values::brightness_index(36, 100) == 3);
    assert(setup_values::brightness_index(20, 0) == 0);
    assert(setup_values::brightness_value(0, 200) == 200);
    assert(setup_values::brightness_value(2, 200) == 100);
    assert(setup_values::brightness_value(99, 3) == 1);
    assert(setup_values::brightness_value(-1, 0) == 1);
    assert(setup_values::brightness_index(INT_MAX, INT_MAX) == 0);
    assert(setup_values::brightness_value(2, INT_MAX) == INT_MAX / 2);

    assert(setup_values::kBrightnessStepCount == 10);
    assert(setup_values::brightness_step_percent(0) == 100);
    assert(setup_values::brightness_step_percent(9) == 10);
    assert(setup_values::brightness_step_index(100) == 0);
    assert(setup_values::brightness_step_index(95) == 0);
    assert(setup_values::brightness_step_index(94) == 1);
    assert(setup_values::brightness_step_index(0) == 9);
    assert(setup_values::brightness_step_value(9, 100) == 10);
    assert(setup_values::brightness_step_percent_from_raw(64, 255) == 30);
    assert(setup_values::brightness_step_percent_after(100, 1) == 100);
    assert(setup_values::brightness_step_percent_after(100, -1) == 90);
    assert(setup_values::brightness_step_percent_after(10, -1) == 10);

    int parsed = -1;
    assert(setup_values::parse_nonnegative_int("0", parsed) && parsed == 0);
    assert(setup_values::parse_nonnegative_int("2147483647", parsed) && parsed == INT_MAX);
    assert(!setup_values::parse_nonnegative_int("", parsed));
    assert(!setup_values::parse_nonnegative_int("12junk", parsed));
    assert(!setup_values::parse_nonnegative_int(" 12", parsed));
    assert(!setup_values::parse_nonnegative_int("+12", parsed));
    assert(!setup_values::parse_nonnegative_int("-1", parsed));
    assert(!setup_values::parse_nonnegative_int("2147483648", parsed));

    int read_volume = -1;
    assert(setup_values::parse_volume_read("0", read_volume) && read_volume == 0);
    assert(setup_values::parse_volume_read("100", read_volume) && read_volume == 100);
    assert(setup_values::parse_volume_read("120", read_volume) && read_volume == 100);
    assert(setup_values::parse_volume_read("2147483647", read_volume) && read_volume == 100);
    assert(!setup_values::parse_volume_read("", read_volume));
    assert(!setup_values::parse_volume_read("-1", read_volume));
    assert(!setup_values::parse_volume_read("12junk", read_volume));
    assert(!setup_values::parse_volume_read("2147483648", read_volume));

    const auto cached_fallback = setup_values::select_volume_read_fallback(true, 20, true, 50);
    assert(cached_fallback.valid && cached_fallback.from_cache && cached_fallback.value == 20);
    const auto cached_only = setup_values::select_volume_read_fallback(true, 20, false, -1);
    assert(cached_only.valid && cached_only.from_cache && cached_only.value == 20);
    const auto config_fallback = setup_values::select_volume_read_fallback(false, -1, true, 50);
    assert(config_fallback.valid && !config_fallback.from_cache && config_fallback.value == 50);
    const auto invalid_fallback = setup_values::select_volume_read_fallback(false, -1, false, -1);
    assert(!invalid_fallback.valid && !invalid_fallback.from_cache && invalid_fallback.value == -1);

    assert(setup_values::dark_time_index(0) == 0);
    assert(setup_values::dark_time_index(10) == 1);
    assert(setup_values::dark_time_index(30) == 2);
    assert(setup_values::dark_time_index(60) == 3);
    assert(setup_values::dark_time_index(120) == 4);
    assert(setup_values::dark_time_index(180) == 5);
    assert(setup_values::dark_time_index(300) == 6);
    assert(setup_values::dark_time_index(150) == 2);
    assert(setup_values::dark_time_seconds(1) == 10);
    assert(setup_values::dark_time_seconds(2) == 30);
    assert(setup_values::dark_time_seconds(3) == 60);
    assert(setup_values::dark_time_seconds(4) == 120);
    assert(setup_values::dark_time_seconds(5) == 180);
    assert(setup_values::dark_time_option_count() == 7);
    assert(setup_values::dark_time_index(17) == 2);
    assert(setup_values::dark_time_seconds(-1) == 0);
    assert(setup_values::dark_time_seconds(99) == 300);

    // The preset an unsupported value falls back to must stay the default the settings
    // page and the lock screen use, whatever order the presets are listed in.
    assert(setup_values::kDarkTimeDefaultIndex == setup_values::dark_time_index(30));
    assert(setup_values::dark_time_seconds(setup_values::kDarkTimeDefaultIndex) ==
           setup_values::kDarkTimeDefaultSeconds);

    // Every preset must survive the config read the lock screen performs, so the
    // contract can never accept a value the preset list does not contain.
    for (int i = 0; i < setup_values::dark_time_option_count(); ++i) {
        const int seconds = setup_values::dark_time_seconds(i);
        assert(screensaver_timeout_from_config(true, std::to_string(seconds)) == seconds);
        assert(setup_values::dark_time_preset_index(seconds) == i);
    }

    assert(setup_values::round_volume_percent(-1) == 0);
    assert(setup_values::round_volume_percent(4) == 0);
    assert(setup_values::round_volume_percent(5) == 10);
    assert(setup_values::round_volume_percent(63) == 60);
    assert(setup_values::round_volume_percent(65) == 70);
    assert(setup_values::round_volume_percent(71) == 70);
    assert(setup_values::round_volume_percent(82) == 80);
    assert(setup_values::round_volume_percent(96) == 100);
    assert(setup_values::round_volume_percent(101) == 100);
    assert(setup_values::volume_index(100) == 0);
    assert(setup_values::volume_index(96) == 0);
    assert(setup_values::volume_index(82) == 2);
    assert(setup_values::volume_index(63) == 4);
    assert(setup_values::volume_index(5) == 9);
    assert(setup_values::volume_index(4) == 10);
    assert(setup_values::volume_percent(-1) == 100);
    assert(setup_values::volume_percent(99) == 0);
    assert(setup_values::volume_percent(4) == 60);
    assert(setup_values::volume_value_valid(0));
    assert(setup_values::volume_value_valid(100));
    assert(!setup_values::volume_value_valid(-1));
    assert(!setup_values::volume_value_valid(101));

    assert(setup_values::camera_resolution_index(640, 480) == 1);
    assert(setup_values::camera_resolution_index(1280, 720) == 0);
    assert(setup_values::camera_resolution_index(640, 720) == 0);
    assert(setup_values::camera_resolution_supported(1280, 720));
    assert(setup_values::camera_resolution_supported(640, 480));
    assert(!setup_values::camera_resolution_supported(640, 720));
    assert(setup_values::camera_available_from_status(true, 0));
    assert(setup_values::camera_available_from_status(true, 1));
    assert(!setup_values::camera_available_from_status(true, -10));
    assert(!setup_values::camera_available_from_status(false, 0));
    const auto hd = setup_values::camera_resolution(-1);
    assert(hd.width == 1280 && hd.height == 720);
    const auto vga = setup_values::camera_resolution(99);
    assert(vga.width == 640 && vga.height == 480);
}
