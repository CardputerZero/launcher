/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/cp0_battery_testable.hpp"

TEST_CASE("battery testable predicates")
{
    using cp0_battery_testable::measurement_is_valid;
    using cp0_battery_testable::power_supply_type_is_battery;
    using cp0_battery_testable::power_supply_status_is_known;

    CHECK(measurement_is_valid(1, 4, -250, 250));
    CHECK(measurement_is_valid(1, 4, 0, -400));
    CHECK(measurement_is_valid(1, 4, 0, 1000));
    CHECK(!measurement_is_valid(0, 4, 0, 250));
    CHECK(!measurement_is_valid(1, 101, -250, 250));
    CHECK(!measurement_is_valid(1, 4, 0, -527));
    CHECK(!measurement_is_valid(1, 4, 0, 1001));
    CHECK(power_supply_type_is_battery("Battery"));
    CHECK(!power_supply_type_is_battery("USB"));
    CHECK(!power_supply_type_is_battery(nullptr));
    CHECK(power_supply_status_is_known("Charging"));
    CHECK(power_supply_status_is_known("Discharging"));
    CHECK(power_supply_status_is_known("Not charging"));
    CHECK(power_supply_status_is_known("Full"));
    CHECK(!power_supply_status_is_known("Unknown"));
    CHECK(!power_supply_status_is_known(nullptr));
}
