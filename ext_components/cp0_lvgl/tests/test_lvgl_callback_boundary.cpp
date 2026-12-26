/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_callback_contract.hpp"

#include <stdexcept>

namespace {

void throwing_event_handler(int *calls)
{
    ++*calls;
    throw std::runtime_error("event handler");
}

} // namespace

TEST_CASE("test_lvgl_callback_boundary: invoke_direct isolates throwing and null handlers")
{
    int calls = 0;
    cp0::callback::invoke_direct(throwing_event_handler, &calls);
    CHECK(calls == 1);

    cp0::callback::invoke_direct([&] { ++calls; });
    CHECK(calls == 2);

    void (*empty_handler)(int *) = nullptr;
    cp0::callback::invoke_direct(empty_handler, &calls);
    CHECK(calls == 2);
}
