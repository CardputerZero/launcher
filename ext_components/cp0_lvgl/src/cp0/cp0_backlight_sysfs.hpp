/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "../cp0_cpos_config.h"
#include "../cp0_settings_policy.hpp"

#include <string>
#include <unistd.h>
#include <vector>

namespace cp0::backlight {

inline std::vector<std::string> candidates()
{
    std::vector<std::string> list;
    const size_t count = cp0_cpos_backlight_device_count();
    list.reserve(count);
    for (size_t index = 0; index < count; ++index)
        list.emplace_back(cp0_cpos_backlight_device_at(index));
    return list;
}

// Resolve the backlight class device on every call: the candidate list comes
// from cpos.conf (loaded lazily once) and probing keeps a device that appears
// late (driver load ordering) visible instead of caching an empty result.
inline std::string device_dir()
{
    return cp0::settings::select_backlight_device_dir(
        candidates(), [](const std::string &dir) { return ::access(dir.c_str(), F_OK) == 0; });
}

inline std::string brightness_path()
{
    const std::string dir = device_dir();
    return dir.empty() ? std::string() : dir + "/brightness";
}

inline std::string max_brightness_path()
{
    const std::string dir = device_dir();
    return dir.empty() ? std::string() : dir + "/max_brightness";
}

} // namespace cp0::backlight
