/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_camera_api_contract.hpp"

#include <climits>

TEST_CASE("camera api defaults")
{
    CHECK(cp0_camera_api::DEFAULT_WIDTH == 320);
    CHECK(cp0_camera_api::DEFAULT_HEIGHT == 150);
}

TEST_CASE("camera api parse_integer_argument")
{
    using cp0_camera_api::parse_integer_argument;

    CHECK(parse_integer_argument("42", 7) == 42);
    CHECK(parse_integer_argument("-3", 7) == -3);
    CHECK(parse_integer_argument("", 7) == 7);
    CHECK(parse_integer_argument("12px", 7) == 7);
    CHECK(parse_integer_argument(" 12", 7) == 12);
    CHECK(parse_integer_argument("\t+12", 7) == 12);
    CHECK(parse_integer_argument("12 ", 7) == 7);
    CHECK(parse_integer_argument("   ", 7) == 7);
    CHECK(parse_integer_argument("999999999999999999999", 7) == 7);
    CHECK(parse_integer_argument(std::to_string(INT_MAX), 7) == INT_MAX);
    CHECK(parse_integer_argument(std::to_string(INT_MIN), 7) == INT_MIN);
}
