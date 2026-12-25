/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>

namespace sdl_bluetooth_settings {

struct SimulatedRfkill {
    int status_code = 0;
    std::string status_data = "unblocked";
    int unblock_code = 0;
    std::string unblock_data;
};

void register_api();

// Inject deterministic BtRfkillStatus / BtRfkillUnblock results for the SDL
// simulator.  These commands have no system side effects.
void set_simulated_rfkill(const SimulatedRfkill &value);
void reset_simulated_rfkill();

} // namespace sdl_bluetooth_settings
