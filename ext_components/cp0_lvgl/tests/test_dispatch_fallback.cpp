/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_dispatch_testable.hpp"

#include <stdexcept>

TEST_CASE("run_on_dispatch_failure runs the fallback only when dispatch failed")
{
    int fallbacks = 0;
    CHECK(!cp0_testable::run_on_dispatch_failure(
        true, [&] { ++fallbacks; }));
    CHECK(fallbacks == 0);

    CHECK(cp0_testable::run_on_dispatch_failure(
        false, [&] { ++fallbacks; }));
    CHECK(fallbacks == 1);

    CHECK(cp0_testable::run_on_dispatch_failure(false, [&] {
        ++fallbacks;
        throw std::runtime_error("fallback");
    }));
    CHECK(fallbacks == 2);
}
