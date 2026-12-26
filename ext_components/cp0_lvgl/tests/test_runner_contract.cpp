/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_runner_contract.hpp"

#include <atomic>
#include <thread>
#include <vector>

TEST_CASE("runner lifetime claim and release")
{
    cp0::RunnerLifetime lifetime;
    REQUIRE(lifetime.claim());
    CHECK(!lifetime.claim());

    lifetime.initialization_failed();
    REQUIRE(lifetime.claim());
    lifetime.finish();
    CHECK(!lifetime.claim());

    lifetime.initialization_failed();
    CHECK(!lifetime.claim());
}

TEST_CASE("runner lifetime allows exactly one concurrent claim")
{
    cp0::RunnerLifetime concurrent;
    std::atomic<int> successful_claims{0};
    std::vector<std::thread> threads;
    for (int index = 0; index < 32; ++index) {
        threads.emplace_back([&] {
            if (concurrent.claim()) ++successful_claims;
        });
    }
    for (auto &thread : threads) thread.join();
    REQUIRE(successful_claims.load() == 1);

    concurrent.initialization_failed();
    REQUIRE(concurrent.claim());
    concurrent.finish();
    CHECK(!concurrent.claim());
}
