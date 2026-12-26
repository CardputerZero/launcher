/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/setup_value_policy.hpp"
#include "../main/ui/model/screensaver_runtime_contract.hpp"

#include <climits>
#include <string>

TEST_CASE("setup_values brightness, dark time, volume and camera policies")
{
    CHECK(setup_values::brightness_index(100, 100) == 0);
    CHECK(setup_values::brightness_index(86, 100) == 1);
    CHECK(setup_values::brightness_index(61, 100) == 2);
    CHECK(setup_values::brightness_index(36, 100) == 3);
    CHECK(setup_values::brightness_index(20, 0) == 0);
    CHECK(setup_values::brightness_value(0, 200) == 200);
    CHECK(setup_values::brightness_value(2, 200) == 100);
    CHECK(setup_values::brightness_value(99, 3) == 1);
    CHECK(setup_values::brightness_value(-1, 0) == 1);
    CHECK(setup_values::brightness_index(INT_MAX, INT_MAX) == 0);
    CHECK(setup_values::brightness_value(2, INT_MAX) == INT_MAX / 2);

    CHECK(setup_values::kBrightnessStepCount == 10);
    CHECK(setup_values::brightness_step_percent(0) == 100);
    CHECK(setup_values::brightness_step_percent(9) == 10);
    CHECK(setup_values::brightness_step_index(100) == 0);
    CHECK(setup_values::brightness_step_index(95) == 0);
    CHECK(setup_values::brightness_step_index(94) == 1);
    CHECK(setup_values::brightness_step_index(0) == 9);
    CHECK(setup_values::brightness_step_value(9, 100) == 10);
    CHECK(setup_values::brightness_step_percent_from_raw(64, 255) == 30);
    CHECK(setup_values::brightness_step_percent_after(100, 1) == 100);
    CHECK(setup_values::brightness_step_percent_after(100, -1) == 90);
    CHECK(setup_values::brightness_step_percent_after(10, -1) == 10);

    int parsed = -1;
    CHECK((setup_values::parse_nonnegative_int("0", parsed) && parsed == 0));
    CHECK((setup_values::parse_nonnegative_int("2147483647", parsed) && parsed == INT_MAX));
    CHECK(!setup_values::parse_nonnegative_int("", parsed));
    CHECK(!setup_values::parse_nonnegative_int("12junk", parsed));
    CHECK(!setup_values::parse_nonnegative_int(" 12", parsed));
    CHECK(!setup_values::parse_nonnegative_int("+12", parsed));
    CHECK(!setup_values::parse_nonnegative_int("-1", parsed));
    CHECK(!setup_values::parse_nonnegative_int("2147483648", parsed));

    CHECK(setup_values::dark_time_index(0) == 0);
    CHECK(setup_values::dark_time_index(10) == 1);
    CHECK(setup_values::dark_time_index(30) == 2);
    CHECK(setup_values::dark_time_index(60) == 3);
    CHECK(setup_values::dark_time_index(120) == 4);
    CHECK(setup_values::dark_time_index(180) == 5);
    CHECK(setup_values::dark_time_index(300) == 6);
    CHECK(setup_values::dark_time_index(150) == 2);
    CHECK(setup_values::dark_time_seconds(1) == 10);
    CHECK(setup_values::dark_time_seconds(2) == 30);
    CHECK(setup_values::dark_time_seconds(3) == 60);
    CHECK(setup_values::dark_time_seconds(4) == 120);
    CHECK(setup_values::dark_time_seconds(5) == 180);
    CHECK(setup_values::dark_time_option_count() == 7);
    CHECK(setup_values::dark_time_index(17) == 2);
    CHECK(setup_values::dark_time_seconds(-1) == 0);
    CHECK(setup_values::dark_time_seconds(99) == 300);

    // The preset an unsupported value falls back to must stay the default the settings
    // page and the lock screen use, whatever order the presets are listed in.
    CHECK(setup_values::kDarkTimeDefaultIndex == setup_values::dark_time_index(30));
    CHECK(setup_values::dark_time_seconds(setup_values::kDarkTimeDefaultIndex) ==
          setup_values::kDarkTimeDefaultSeconds);

    // Every preset must survive the config read the lock screen performs, so the
    // contract can never accept a value the preset list does not contain.
    for (int i = 0; i < setup_values::dark_time_option_count(); ++i) {
        const int seconds = setup_values::dark_time_seconds(i);
        CHECK(screensaver_timeout_from_config(true, std::to_string(seconds)) == seconds);
        CHECK(setup_values::dark_time_preset_index(seconds) == i);
    }

    CHECK(setup_values::round_volume_percent(-1) == 0);
    CHECK(setup_values::round_volume_percent(4) == 0);
    CHECK(setup_values::round_volume_percent(5) == 10);
    CHECK(setup_values::round_volume_percent(63) == 60);
    CHECK(setup_values::round_volume_percent(65) == 70);
    CHECK(setup_values::round_volume_percent(71) == 70);
    CHECK(setup_values::round_volume_percent(82) == 80);
    CHECK(setup_values::round_volume_percent(96) == 100);
    CHECK(setup_values::round_volume_percent(101) == 100);
    CHECK(setup_values::volume_index(100) == 0);
    CHECK(setup_values::volume_index(96) == 0);
    CHECK(setup_values::volume_index(82) == 2);
    CHECK(setup_values::volume_index(63) == 4);
    CHECK(setup_values::volume_index(5) == 9);
    CHECK(setup_values::volume_index(4) == 10);
    CHECK(setup_values::volume_percent(-1) == 100);
    CHECK(setup_values::volume_percent(99) == 0);
    CHECK(setup_values::volume_percent(4) == 60);
    CHECK(setup_values::volume_value_valid(0));
    CHECK(setup_values::volume_value_valid(100));
    CHECK(!setup_values::volume_value_valid(-1));
    CHECK(!setup_values::volume_value_valid(101));

    CHECK(setup_values::camera_resolution_index(640, 480) == 1);
    CHECK(setup_values::camera_resolution_index(1280, 720) == 0);
    CHECK(setup_values::camera_resolution_index(640, 720) == 0);
    CHECK(setup_values::camera_resolution_supported(1280, 720));
    CHECK(setup_values::camera_resolution_supported(640, 480));
    CHECK(!setup_values::camera_resolution_supported(640, 720));
    CHECK(setup_values::camera_available_from_status(true, 0));
    CHECK(setup_values::camera_available_from_status(true, 1));
    CHECK(!setup_values::camera_available_from_status(true, -10));
    CHECK(!setup_values::camera_available_from_status(false, 0));
    const auto hd = setup_values::camera_resolution(-1);
    CHECK((hd.width == 1280 && hd.height == 720));
    const auto vga = setup_values::camera_resolution(99);
    CHECK((vga.width == 640 && vga.height == 480));
}
