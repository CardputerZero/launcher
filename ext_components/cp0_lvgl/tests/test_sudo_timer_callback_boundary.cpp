/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_callback_contract.hpp"

#include <stdexcept>
#include <vector>

TEST_CASE("sudo timer callback boundary absorbs exceptions")
{
    std::vector<int> actions;
    cp0::callback::invoke_direct([&] { actions.push_back(1); });
    CHECK((actions == std::vector<int>{1}));

    cp0::callback::invoke_direct([&] {
        actions.push_back(2);
        throw std::runtime_error("timer action");
    });
    CHECK((actions == std::vector<int>{1, 2}));
}
