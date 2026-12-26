/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_init_plan.h"

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace {

std::vector<cp0_init_step_t> build(std::uint64_t features)
{
    std::array<cp0_init_step_t, CP0_INIT_STEP_SOUNDCARD + 1> storage{};
    const std::size_t count = cp0_build_init_plan(features, storage.data(), storage.size());
    REQUIRE(count <= storage.size());
    return {storage.begin(), storage.begin() + static_cast<std::ptrdiff_t>(count)};
}

std::size_t position(const std::vector<cp0_init_step_t> &plan, cp0_init_step_t step)
{
    const auto found = std::find(plan.begin(), plan.end(), step);
    REQUIRE(found != plan.end());
    return static_cast<std::size_t>(found - plan.begin());
}

TEST_CASE("core init plan has environment, event, display and input steps")
{
    const auto plan = build(0);
    CHECK((plan == std::vector<cp0_init_step_t>{
        CP0_INIT_STEP_ENV,
        CP0_INIT_STEP_EVENT,
        CP0_INIT_STEP_DISPLAY,
        CP0_INIT_STEP_INPUT,
    }));
}

TEST_CASE("feature steps keep the documented init order")
{
    const std::uint64_t all_features =
        (CP0_INIT_FEATURE_SOUNDCARD << 1) - 1;
    const auto plan = build(all_features);
    CHECK(plan.size() == static_cast<std::size_t>(CP0_INIT_STEP_SOUNDCARD + 1));
    CHECK(plan.front() == CP0_INIT_STEP_ENV);
    CHECK(plan.back() == CP0_INIT_STEP_SOUNDCARD);
    CHECK(position(plan, CP0_INIT_STEP_EVENT) < position(plan, CP0_INIT_STEP_FILESYSTEM));
    CHECK(position(plan, CP0_INIT_STEP_PTY) < position(plan, CP0_INIT_STEP_DISPLAY));
    CHECK(position(plan, CP0_INIT_STEP_DISPLAY) < position(plan, CP0_INIT_STEP_INPUT));
    CHECK(position(plan, CP0_INIT_STEP_INPUT) < position(plan, CP0_INIT_STEP_RPC));
    CHECK(position(plan, CP0_INIT_STEP_RPC) < position(plan, CP0_INIT_STEP_AUDIO));
    CHECK(position(plan, CP0_INIT_STEP_BQ27220) < position(plan, CP0_INIT_STEP_SAVED_SETTINGS));
    CHECK(position(plan, CP0_INIT_STEP_BATTERY) < position(plan, CP0_INIT_STEP_CAMERA));
}

TEST_CASE("selected features are included and capacity is honoured")
{
    const auto plan = build(CP0_INIT_FEATURE_CONFIG | CP0_INIT_FEATURE_WIFI |
        CP0_INIT_FEATURE_SCREENSHOT);
    CHECK((plan == std::vector<cp0_init_step_t>{
        CP0_INIT_STEP_ENV,
        CP0_INIT_STEP_EVENT,
        CP0_INIT_STEP_CONFIG,
        CP0_INIT_STEP_DISPLAY,
        CP0_INIT_STEP_INPUT,
        CP0_INIT_STEP_SCREENSHOT,
        CP0_INIT_STEP_WIFI,
    }));

    cp0_init_step_t first_two[2]{};
    const std::size_t count = cp0_build_init_plan(CP0_INIT_FEATURE_AUDIO, first_two, 2);
    CHECK(count == 5);
    CHECK((first_two[0] == CP0_INIT_STEP_ENV && first_two[1] == CP0_INIT_STEP_EVENT));
    CHECK(cp0_build_init_plan(CP0_INIT_FEATURE_AUDIO, nullptr, 0) == 5);
}

} // namespace
