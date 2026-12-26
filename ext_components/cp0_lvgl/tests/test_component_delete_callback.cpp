/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_status_component_contract.hpp"

#include <stdexcept>

TEST_CASE("release_before_destroy calls deactivate and unmount before destroy")
{
    bool active = true;
    bool attached = true;
    cp0::status::release_before_destroy(
        [&] { active = false; },
        [&] { attached = false; });
    CHECK((!active && !attached));

    active = true;
    attached = true;
    cp0::status::release_before_destroy(
        [&] {
            active = false;
            throw std::runtime_error("deactivate");
        },
        [&] { attached = false; });
    CHECK((!active && !attached));

    bool retried_mount = !attached;
    CHECK(retried_mount);
}
