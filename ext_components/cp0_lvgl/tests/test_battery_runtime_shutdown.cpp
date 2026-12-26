/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_battery_runtime.hpp"

#include <stdexcept>
#include <vector>

TEST_CASE("battery runtime shutdown runs both steps in order")
{
    std::vector<int> order;
    cp0::battery::shutdown_runtime(
        [&] { order.push_back(1); },
        [&] { order.push_back(2); });
    CHECK((order == std::vector<int>{1, 2}));

    order.clear();
    cp0::battery::shutdown_runtime(
        [&] {
            order.push_back(1);
            throw std::runtime_error("stop battery");
        },
        [&] { order.push_back(2); });
    CHECK((order == std::vector<int>{1, 2}));

    order.clear();
    cp0::battery::shutdown_runtime(
        [&] { order.push_back(1); },
        [&] {
            order.push_back(2);
            throw std::runtime_error("deinit LVGL");
        });
    CHECK((order == std::vector<int>{1, 2}));
}
