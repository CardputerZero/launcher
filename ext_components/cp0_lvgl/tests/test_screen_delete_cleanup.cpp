/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_status_component_contract.hpp"

#include <stdexcept>

TEST_CASE("release_before_destroy still unmounts after deactivate throws")
{
    bool lifecycle_active = true;
    bool top_bar_attached = true;

    cp0::status::release_before_destroy(
        [&] {
            lifecycle_active = false;
            throw std::runtime_error("lifecycle mutex");
        },
        [&] { top_bar_attached = false; });

    CHECK(!lifecycle_active);
    CHECK(!top_bar_attached);
}
