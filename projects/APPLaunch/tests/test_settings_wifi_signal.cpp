/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_wifi_signal_model.hpp"

TEST_CASE("settings wifi signal converts quality and clamps dBm")
{
    using settings_wifi_signal::display_dbm;
    using settings_wifi_signal::quality_to_dbm;

    // NetworkManager quality percentages convert to the conventional RSSI
    // range instead of being shown as positive "dBm" values.
    CHECK(quality_to_dbm(100) == -50);
    CHECK(quality_to_dbm(99) == -51);
    CHECK(quality_to_dbm(84) == -58);
    CHECK(quality_to_dbm(50) == -75);
    CHECK(quality_to_dbm(1) == -100);
    CHECK(quality_to_dbm(0) == -100);

    // The Settings column always shows a minus sign, never a positive value.
    for (int quality = 0; quality <= 100; ++quality) CHECK(display_dbm(quality) < 0);

    // Out-of-range values from a misbehaving backend stay in the usable range.
    CHECK(display_dbm(150) == -50);
    CHECK(display_dbm(-1) == -1);

    // A backend that already reports RSSI in dBm is passed through untouched.
    CHECK(display_dbm(-42) == -42);
    CHECK(display_dbm(-100) == -100);
    CHECK(display_dbm(-120) == -100);
}
