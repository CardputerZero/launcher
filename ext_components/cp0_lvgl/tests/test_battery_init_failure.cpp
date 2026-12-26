/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_battery_lifecycle.hpp"

#include <vector>

TEST_CASE("battery lifecycle start rejects invalid handler and releases it")
{
    int invalid_handler_releases = 0;
    cp0::battery::Lifecycle invalid_handler;
    CHECK(!invalid_handler.start(
        [&] {
            return cp0::battery::LifecycleResource{
                false, [&] { ++invalid_handler_releases; }};
        },
        [] { return cp0::battery::LifecycleResource{true, {}}; }));
    CHECK(invalid_handler_releases == 1);
    CHECK(!invalid_handler.active());
}

TEST_CASE("battery lifecycle start rejects invalid timer and releases in order")
{
    std::vector<int> release_order;
    cp0::battery::Lifecycle invalid_timer;
    CHECK(!invalid_timer.start(
        [&] {
            return cp0::battery::LifecycleResource{
                true, [&] { release_order.push_back(2); }};
        },
        [&] {
            return cp0::battery::LifecycleResource{
                false, [&] { release_order.push_back(1); }};
        }));
    CHECK((release_order == std::vector<int>{1, 2}));
    CHECK(!invalid_timer.active());
}
