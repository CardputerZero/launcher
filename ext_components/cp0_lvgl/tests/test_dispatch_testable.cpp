/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_dispatch_testable.hpp"

#include <functional>
#include <vector>

TEST_CASE("dispatch_task forwards the scheduler result and only runs scheduled tasks")
{
    int calls = 0;
    auto success = [&](auto task) { task(); return true; };
    auto failure = [&](auto) { return false; };
    CHECK(cp0_testable::dispatch_task(success, [&] { ++calls; }));
    CHECK(calls == 1);
    CHECK_FALSE(cp0_testable::dispatch_task(failure, [&] { ++calls; }));
    CHECK(calls == 1);

    std::vector<std::function<void()>> scheduled;
    int attempts = 0;
    auto fake_async = [&](auto task) {
        if (++attempts == 1) return false;
        scheduled.emplace_back(task);
        return true;
    };
    CHECK_FALSE(cp0_testable::dispatch_task(fake_async, [&] { calls += 10; }));
    REQUIRE(cp0_testable::dispatch_task(fake_async, [&] { calls += 100; }));
    CHECK(calls == 1);
    // A failed scheduler must not retain or execute the task.
    scheduled.front()();
    CHECK(calls == 101);
}
