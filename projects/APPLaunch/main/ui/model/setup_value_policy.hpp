/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string_view>

namespace setup_values {

inline constexpr char kBrightnessConfigKey[] = "brightness";
inline constexpr int kBrightnessMaxPercent = 100;
inline constexpr int kBrightnessMinPercent = 10;
inline constexpr int kBrightnessStepPercent = 10;
inline constexpr int kBrightnessStepCount =
    (kBrightnessMaxPercent - kBrightnessMinPercent) / kBrightnessStepPercent + 1;

enum class VolumeMetric : int {
    MinPercent = 0,
    MaxPercent = 100,
    StepPercent = 10,
    OptionCount = (MaxPercent - MinPercent) / StepPercent + 1,
};

constexpr int volume_metric(VolumeMetric metric)
{
    return static_cast<int>(metric);
}

struct CameraResolution {
    int width;
    int height;
};

int brightness_index(int value, int maximum);
int brightness_value(int index, int maximum);
int brightness_step_percent(int index);
int brightness_step_index(int percent);
int brightness_step_value(int index, int maximum);
int brightness_step_index_from_raw(int value, int maximum);
int brightness_step_percent_from_raw(int value, int maximum);
int brightness_step_percent_after(int current_percent, int direction);
bool parse_nonnegative_int(std::string_view text, int &value);
bool parse_volume_read(std::string_view text, int &value);

struct VolumeReadFallback {
    bool valid = false;
    bool from_cache = false;
    int value = -1;
};
VolumeReadFallback select_volume_read_fallback(bool has_cache, int cached_value, bool config_ok, int config_value);

// Screen -> DarkTime presets, in menu order. This is the single source of truth:
// dark_time_index()/dark_time_seconds() derive from it, screensaver_timeout_from_config()
// accepts exactly these values, and settings_page.cpp lists them in the same order.
inline constexpr int kDarkTimePresets[] = {0, 10, 30, 60, 120, 180, 300};
inline constexpr int kDarkTimeDefaultSeconds = 30;

constexpr int dark_time_option_count()
{
    return static_cast<int>(sizeof(kDarkTimePresets) / sizeof(kDarkTimePresets[0]));
}

// Index of `seconds` in kDarkTimePresets, or -1 when it is not a preset.
constexpr int dark_time_preset_index(int seconds)
{
    for (int i = 0; i < dark_time_option_count(); ++i) {
        if (kDarkTimePresets[i] == seconds) return i;
    }
    return -1;
}

// The preset an unsupported value falls back to.
inline constexpr int kDarkTimeDefaultIndex = dark_time_preset_index(kDarkTimeDefaultSeconds);
static_assert(kDarkTimeDefaultIndex >= 0, "kDarkTimeDefaultSeconds must be a preset");

int dark_time_index(int seconds);
int dark_time_seconds(int index);

int round_volume_percent(int percent);
int volume_index(int percent);
int volume_percent(int index);
bool volume_value_valid(int percent);

int camera_resolution_index(int width, int height);
CameraResolution camera_resolution(int index);
bool camera_resolution_supported(int width, int height);
bool camera_available_from_status(bool callback_received, int status_code);

} // namespace setup_values
