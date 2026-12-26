/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_text.h"

TEST_CASE("zclaw text trims ASCII whitespace")
{
    CHECK(zclaw::trim_ascii_whitespace("").empty());
    CHECK(zclaw::trim_ascii_whitespace(" \t\r\n").empty());
    CHECK(zclaw::trim_ascii_whitespace("plain") == "plain");
    CHECK(zclaw::trim_ascii_whitespace(" \t value with spaces \r\n") ==
          "value with spaces");
    CHECK(zclaw::trim_ascii_whitespace("a\tb") == "a\tb");
}
