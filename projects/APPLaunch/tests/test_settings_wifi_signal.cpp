/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/settings/settings_wifi_signal_model.hpp"

#include <cassert>

int main()
{
    using settings_wifi_signal::display_dbm;
    using settings_wifi_signal::quality_to_dbm;

    // NetworkManager quality percentages convert to the conventional RSSI
    // range instead of being shown as positive "dBm" values.
    assert(quality_to_dbm(100) == -50);
    assert(quality_to_dbm(99) == -51);
    assert(quality_to_dbm(84) == -58);
    assert(quality_to_dbm(50) == -75);
    assert(quality_to_dbm(1) == -100);
    assert(quality_to_dbm(0) == -100);

    // The Settings column always shows a minus sign, never a positive value.
    for (int quality = 0; quality <= 100; ++quality) assert(display_dbm(quality) < 0);

    // Out-of-range values from a misbehaving backend stay in the usable range.
    assert(display_dbm(150) == -50);
    assert(display_dbm(-1) == -1);

    // A backend that already reports RSSI in dBm is passed through untouched.
    assert(display_dbm(-42) == -42);
    assert(display_dbm(-100) == -100);
    assert(display_dbm(-120) == -100);
    return 0;
}
