/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_status_component_contract.hpp"

TEST_CASE("status component contract: resources_ready")
{
    int first = 1;
    int second = 2;
    int *complete[] = {&first, &second};
    int *partial[] = {&first, nullptr};
    int *single[] = {&first};

    CHECK(cp0::status::resources_ready<int *>(nullptr, 0));
    CHECK(!cp0::status::resources_ready<int *>(nullptr, 1));
    CHECK(cp0::status::resources_ready(single, 1));
    single[0] = nullptr;
    CHECK(!cp0::status::resources_ready(single, 1));
    CHECK(cp0::status::resources_ready(complete, 2));
    CHECK(!cp0::status::resources_ready(partial, 2));
}
