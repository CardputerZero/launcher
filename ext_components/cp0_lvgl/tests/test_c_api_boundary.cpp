/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_c_api_boundary.hpp"

#include <new>

namespace {
struct Operation {
    int operator()() const { return 1; }
};
} // namespace

static_assert(noexcept(cp0::invoke_c_api_or(0, Operation{})));

TEST_CASE("invoke_c_api_or returns the callable result and the fallback on exceptions")
{
    CHECK(cp0::invoke_c_api_or(-1, [] { return 7; }) == 7);
    CHECK(cp0::invoke_c_api_or(-1, []() -> int { throw std::bad_alloc(); }) == -1);
    CHECK(cp0::invoke_c_api_or(-1, []() -> int { throw 1; }) == -1);

    const char *fallback = "";
    CHECK(cp0::invoke_c_api_or(fallback, []() -> const char * {
              throw std::bad_alloc();
          }) == fallback);
}
