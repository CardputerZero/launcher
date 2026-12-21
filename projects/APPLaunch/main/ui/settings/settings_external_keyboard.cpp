/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "settings_external_keyboard.hpp"

#include "cp0_lvgl_app.h"
#include "hal_lvgl_bsp.h"
#include "settings_tree_types.hpp"

#include <tuple>

namespace {

bool read_external_keyboard_config()
{
    return cp0_external_keyboard_config_enabled() != 0;
}

bool write_external_keyboard_config(bool enabled)
{
    bool succeeded = false;
    try {
        cp0_signal_config_api(
            {"SetManyAndSave", CP0_EXTERNAL_KEYBOARD_CONFIG_KEY, enabled ? "1" : "0"},
            [&](int code, std::string) { succeeded = code == 0; });
    } catch (...) {
    }
    return succeeded;
}

}  // namespace

void external_keyboard_api(int cmd, void *data)
{
    if ((cmd == SettingApiReadFlag || cmd == SettingApiReadFlagTimeStart) && data) {
        const bool enabled = read_external_keyboard_config();
        if (cmd == SettingApiReadFlag)
            *static_cast<bool *>(data) = enabled;
        else
            std::get<0>(*static_cast<SettingApiReadFlagTimeStartData *>(data)) = enabled;
        return;
    }
    if (cmd != SettingApiActivate) return;

    const bool previous = read_external_keyboard_config();
    (void)write_external_keyboard_config(!previous);
}
