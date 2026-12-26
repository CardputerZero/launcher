/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_battery_lifecycle.hpp"

#include <stdexcept>

TEST_CASE("battery release_timer_if_runtime_active only releases active timers")
{
    int timer = 0;
    int deletes = 0;
    CHECK(cp0::battery::release_timer_if_runtime_active(
        &timer, true, [&](int *handle) {
            CHECK(handle == &timer);
            ++deletes;
        }));
    CHECK(deletes == 1);

    CHECK(!cp0::battery::release_timer_if_runtime_active(
        &timer, false, [&](int *) { ++deletes; }));
    CHECK(!cp0::battery::release_timer_if_runtime_active(
        static_cast<int *>(nullptr), true, [&](int *) { ++deletes; }));
    CHECK(deletes == 1);

    CHECK(cp0::battery::release_timer_if_runtime_active(
        &timer, true, [](int *) { throw std::runtime_error("delete"); }));
}
