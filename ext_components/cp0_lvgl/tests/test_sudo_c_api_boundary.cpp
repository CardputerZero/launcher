/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_sudo_c_api_boundary.hpp"

#include <cerrno>
#include <new>

struct Operation {
    int operator()() const { return 0; }
};

TEST_CASE("cp0_sudo::invoke_c_api boundary")
{
    static_assert(noexcept(cp0_sudo::invoke_c_api(Operation{})));
    CHECK(cp0_sudo::invoke_c_api([] { return 17; }) == 17);
    CHECK(cp0_sudo::invoke_c_api([]() -> int { throw std::bad_alloc(); }) == -ENOMEM);
    CHECK(cp0_sudo::invoke_c_api([]() -> int { throw 1; }) == -EIO);
}
