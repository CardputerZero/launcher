/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_status_component_contract.hpp"

#include <stdexcept>

TEST_CASE("status initialize_with_rollback rolls back on failure")
{
    int rollbacks = 0;
    CHECK(cp0::status::initialize_with_rollback(
        [] {}, [] { return true; }, [&] { ++rollbacks; }));
    CHECK(rollbacks == 0);

    CHECK(!cp0::status::initialize_with_rollback(
        [] {}, [] { return false; }, [&] { ++rollbacks; }));
    CHECK(rollbacks == 1);

    CHECK(!cp0::status::initialize_with_rollback(
        [] { throw std::runtime_error("on_create"); },
        [] { return true; }, [&] { ++rollbacks; }));
    CHECK(rollbacks == 2);

    CHECK(!cp0::status::initialize_with_rollback(
        [] {}, []() -> bool { throw std::runtime_error("ready"); },
        [&] { ++rollbacks; }));
    CHECK(rollbacks == 3);

    CHECK(!cp0::status::initialize_with_rollback(
        [] {}, [] { return false; },
        [] { throw std::runtime_error("rollback"); }));
}
