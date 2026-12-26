/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_sync_signal.hpp"

#include <stdexcept>

TEST_CASE("cp0::signal::invoke_noexcept reports callback success and exception")
{
    int calls = 0;
    CHECK(cp0::signal::invoke_noexcept([&] { ++calls; }));
    CHECK(calls == 1);
    CHECK(!cp0::signal::invoke_noexcept([&] {
        ++calls;
        throw std::runtime_error("signal");
    }));
    CHECK(calls == 2);
}
