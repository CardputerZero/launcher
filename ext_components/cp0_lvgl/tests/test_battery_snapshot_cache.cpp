/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/cp0_battery_snapshot_cache.hpp"

TEST_CASE("battery snapshot cache")
{
    using Cache = cp0::battery::SnapshotCache;
    const auto start = Cache::Clock::time_point{};
    Cache cache;
    CHECK(cache.read(start).valid == 0);

    cp0_battery_info_t info{};
    info.soc = 73;
    info.valid = 1;
    cache.update(info, start);
    CHECK(cache.read(start).soc == 73);
    CHECK(cache.read(start + Cache::kStaleAfter - std::chrono::seconds(1)).soc == 73);
    CHECK(cache.read(start + Cache::kStaleAfter).valid == 0);

    cp0_battery_info_t invalid{};
    cache.update(invalid, start + Cache::kStaleAfter);
    CHECK(cache.read(start + Cache::kStaleAfter).valid == 0);
}
