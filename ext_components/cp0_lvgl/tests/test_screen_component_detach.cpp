/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_status_component_contract.hpp"

#include <stdexcept>

TEST_CASE("screen component detach releases the component before destroying it")
{
    bool first_attached = true;
    bool second_attached = true;

    cp0::status::release_before_destroy(
        [] { throw std::runtime_error("first deactivate"); },
        [&] { first_attached = false; });
    cp0::status::release_before_destroy(
        [] {}, [&] { second_attached = false; });

    CHECK(!first_attached);
    CHECK(!second_attached);
}
