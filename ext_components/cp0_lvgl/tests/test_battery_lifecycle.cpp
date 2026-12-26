/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_battery_lifecycle.hpp"
#include "cp0_battery_publish_gate.hpp"

#include <atomic>
#include <mutex>
#include <thread>
#include <stdexcept>
#include <vector>

TEST_CASE("battery lifecycle start/stop and publish gate")
{
    int handlers_created = 0;
    int timers_created = 0;
    std::vector<int> release_order;
    cp0::battery::Lifecycle lifecycle;
    const auto handler_factory = [&] {
        ++handlers_created;
        return cp0::battery::LifecycleResource{
            true, [&] { release_order.push_back(2); }};
    };
    const auto timer_factory = [&] {
        ++timers_created;
        return cp0::battery::LifecycleResource{
            true, [&] { release_order.push_back(1); }};
    };

    CHECK(lifecycle.start(handler_factory, timer_factory));
    CHECK(lifecycle.start(handler_factory, timer_factory));
    CHECK(lifecycle.active());
    CHECK((handlers_created == 1 && timers_created == 1));
    lifecycle.stop();
    lifecycle.stop();
    CHECK(!lifecycle.active());
    CHECK((release_order == std::vector<int>{1, 2}));

    int rollback_releases = 0;
    cp0::battery::Lifecycle rollback;
    CHECK(!rollback.start(
        [&] {
            return cp0::battery::LifecycleResource{
                true, [&] { ++rollback_releases; }};
        },
        [] { return cp0::battery::LifecycleResource{false, {}}; }));
    CHECK((rollback_releases == 1 && !rollback.active()));

    cp0::battery::Lifecycle throwing;
    int exception_rollbacks = 0;
    CHECK(!throwing.start(
        [&] {
            return cp0::battery::LifecycleResource{
                true, [&] { ++exception_rollbacks; }};
        },
        []() -> cp0::battery::LifecycleResource {
            throw std::runtime_error("timer factory");
        }));
    CHECK((exception_rollbacks == 1 && !throwing.active()));

    cp0::battery::PublishGate gate;
    int publishes = 0;
    CHECK(gate.run([&] {
        ++publishes;
        CHECK(!gate.run([&] { ++publishes; }));
    }));
    CHECK(publishes == 1);
    CHECK(gate.run([] { throw std::runtime_error("event callback"); }));
    CHECK(gate.run([&] { ++publishes; }));
    CHECK(publishes == 2);

    std::atomic<int> concurrent_handlers{0};
    std::atomic<int> concurrent_timers{0};
    cp0::battery::Lifecycle concurrent;
    std::vector<std::thread> threads;
    for (int index = 0; index < 12; ++index) {
        threads.emplace_back([&] {
            CHECK(concurrent.start(
                [&] {
                    ++concurrent_handlers;
                    return cp0::battery::LifecycleResource{true, [] {}};
                },
                [&] {
                    ++concurrent_timers;
                    return cp0::battery::LifecycleResource{true, [] {}};
                }));
        });
    }
    for (auto &thread : threads)
        thread.join();
    CHECK(concurrent_handlers.load() == 1);
    CHECK(concurrent_timers.load() == 1);
}
