/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_status_component_contract.hpp"

#include <stdexcept>
#include <vector>

TEST_CASE("release_before_destroy releases deactivate then unmount")
{
    std::vector<int> order;
    cp0::status::release_before_destroy(
        [&] { order.push_back(1); },
        [&] { order.push_back(2); });
    CHECK((order == std::vector<int>{1, 2}));

    order.clear();
    cp0::status::release_before_destroy(
        [&] {
            order.push_back(1);
            throw std::runtime_error("deactivate");
        },
        [&] { order.push_back(2); });
    CHECK((order == std::vector<int>{1, 2}));

    order.clear();
    cp0::status::release_before_destroy(
        [&] { order.push_back(1); },
        [&] {
            order.push_back(2);
            throw std::runtime_error("unmount");
        });
    CHECK((order == std::vector<int>{1, 2}));
}
