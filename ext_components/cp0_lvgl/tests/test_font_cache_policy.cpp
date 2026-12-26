/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_font_cache_policy.hpp"

TEST_CASE("font cache policy caches only non-null fonts")
{
    int font = 0;
    CHECK(cp0::font::should_cache(&font));
    CHECK(!cp0::font::should_cache(static_cast<int *>(nullptr)));
}
