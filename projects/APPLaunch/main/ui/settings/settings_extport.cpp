/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "settings_extport.hpp"

#include "hal_lvgl_bsp.h"
#include "settings_tree_types.hpp"

#include <tuple>

namespace {

const std::vector<ExtPortEntry> kLegacyEntries = {
    {"Ext 5V", "EXT5V"},
    {"Grove 5V", "GROVE5V"},
};

const std::vector<ExtPortEntry> kCardputerQEntries = {
    {"Ext 5V", "ext_5v_out"},
    {"Grove 5V UART", "grove_5v_out_uart"},
    {"Grove 5V IIC", "grove_5v_out_iic"},
    {"Qwiic Out", "qwiic_out"},
};

} // namespace

const std::vector<ExtPortEntry> &ext_port_entries(launcher_board_info::BoardType board_type)
{
    return board_type == launcher_board_info::BoardType::CardputerQ ? kCardputerQEntries : kLegacyEntries;
}

void ext_port_com(const std::string &port, int cmd, void *data)
{
    bool value = false;
    if (cmd == SettingApiReadFlag && data) value = *static_cast<bool *>(data);
    if (cmd == SettingApiReadFlagTimeStart && data)
        value = std::get<0>(*static_cast<SettingApiReadFlagTimeStartData *>(data));

    if (cmd == SettingApiReadFlag || cmd == SettingApiReadFlagTimeStart) {
        bool valid = false;
        try {
            cp0_signal_settings_api({"GpioGet", port}, [&value, &valid](int code, std::string response) {
                if (code == 0 && (response == "0" || response == "1")) {
                    value = response == "1";
                    valid = true;
                }
            });
        } catch (...) {
        }
        if (cmd == SettingApiReadFlag && data && valid) *static_cast<bool *>(data) = value;
        if (cmd == SettingApiReadFlagTimeStart && data) {
            auto *result = static_cast<SettingApiReadFlagTimeStartData *>(data);
            if (valid) std::get<0>(*result) = value;
            if (std::get<1>(*result)) std::get<1>(*result)->store(false);
        }
        return;
    }

    if (cmd != SettingApiActivate) return;
    bool current = false;
    bool valid   = false;
    try {
        cp0_signal_settings_api({"GpioGet", port}, [&current, &valid](int code, std::string response) {
            if (code == 0 && (response == "0" || response == "1")) {
                current = response == "1";
                valid   = true;
            }
        });
        if (valid) cp0_signal_settings_api({"GpioSet", port, current ? "0" : "1"}, nullptr);
    } catch (...) {
    }
}
