/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_bounded_task_registry.hpp"

#include <atomic>
#include <chrono>
#include <thread>

using namespace std::chrono_literals;

TEST_CASE("bounded task registry reaps, joins and destroys cleanly")
{
    Cp0BoundedTaskRegistry registry;
    std::atomic<bool> release{false};
    CHECK(registry.start([&] {
        while (!release.load()) std::this_thread::sleep_for(1ms);
    }));
    const auto reap_started = std::chrono::steady_clock::now();
    registry.reap_finished();
    CHECK(std::chrono::steady_clock::now() - reap_started < 50ms);
    CHECK(registry.tracked() == 1);

    std::atomic<unsigned> generation{1};
    std::atomic<unsigned> observed{0};
    std::atomic<bool> generation_task_started{false};
    CHECK(registry.start([&] {
        const unsigned mine = generation.load();
        generation_task_started.store(true);
        while (generation.load() == mine) std::this_thread::sleep_for(1ms);
        observed.store(mine);
    }));
    while (!generation_task_started.load()) std::this_thread::sleep_for(1ms);
    generation.store(2);
    for (int attempt = 0; attempt < 100 && observed.load() != 1; ++attempt)
        std::this_thread::sleep_for(1ms);
    CHECK(observed.load() == 1);
    registry.reap_finished();
    CHECK(registry.tracked() == 1);

    release.store(true);
    registry.join_all();
    CHECK(registry.tracked() == 0);

    std::atomic<bool> teardown_finished{false};
    const auto teardown_started = std::chrono::steady_clock::now();
    {
        Cp0BoundedTaskRegistry teardown;
        CHECK(teardown.start([&] {
            std::this_thread::sleep_for(30ms);
            teardown_finished.store(true);
        }));
    }
    CHECK(teardown_finished.load());
    CHECK(std::chrono::steady_clock::now() - teardown_started < 1s);
}
