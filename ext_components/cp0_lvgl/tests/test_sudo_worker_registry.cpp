/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_sudo_worker_registry.hpp"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>

TEST_CASE("sudo worker registry cancels and joins workers")
{
    using cp0_sudo::JoinResult;
    using cp0_sudo::WorkerRegistry;

    WorkerRegistry registry;
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic<int> cancellations{0};
    std::atomic<int> completions{0};
    bool cancelled = false;

    for (int i = 0; i < 2; ++i) {
        CHECK(registry.start(
            [&] {
                ++cancellations;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    cancelled = true;
                }
                wake.notify_all();
            },
            [&] {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [&] { return cancelled; });
                ++completions;
            }));
    }
    CHECK(registry.active() > 0);
    registry.request_shutdown();
    registry.request_shutdown();
    CHECK(!registry.accepting());
    CHECK(cancellations.load() == 2);
    CHECK(!registry.start([] {}, [] {}));
    CHECK(registry.join() == JoinResult::Joined);
    CHECK(registry.active() == 0);
    CHECK(completions.load() == 2);
}

TEST_CASE("sudo worker registry detects self join from a worker")
{
    using cp0_sudo::JoinResult;
    using cp0_sudo::WorkerRegistry;

    WorkerRegistry self_join_registry;
    std::mutex self_mutex;
    std::condition_variable self_wake;
    bool allow_exit = false;
    std::atomic<JoinResult> self_result{JoinResult::Joined};
    std::atomic<bool> recognized_worker{false};
    REQUIRE(self_join_registry.start(
        [&] {
            {
                std::lock_guard<std::mutex> lock(self_mutex);
                allow_exit = true;
            }
            self_wake.notify_all();
        },
        [&] {
            recognized_worker.store(self_join_registry.is_current_worker());
            self_result.store(self_join_registry.join());
            std::unique_lock<std::mutex> lock(self_mutex);
            self_wake.wait(lock, [&] { return allow_exit; });
        }));
    while (self_result.load() == JoinResult::Joined) std::this_thread::yield();
    CHECK(self_result.load() == JoinResult::SelfJoin);
    CHECK(recognized_worker.load());
    self_join_registry.request_shutdown();
    CHECK(self_join_registry.join() == JoinResult::Joined);
}

TEST_CASE("sudo worker registry counts worker failures")
{
    using cp0_sudo::JoinResult;
    using cp0_sudo::WorkerRegistry;

    WorkerRegistry throwing_registry;
    std::atomic<int> failures{0};
    CHECK(throwing_registry.start(
        [] {}, [] { throw std::runtime_error("worker failed"); },
        [&] { ++failures; }));
    throwing_registry.request_shutdown();
    CHECK(throwing_registry.join() == JoinResult::Joined);
    CHECK(failures.load() == 1);
}

TEST_CASE("sudo worker registry stays bounded across repeated starts")
{
    using cp0_sudo::JoinResult;
    using cp0_sudo::WorkerRegistry;

    WorkerRegistry bounded_registry;
    for (int i = 0; i < 200; ++i) {
        CHECK(bounded_registry.start([] {}, [] {}));
        while (bounded_registry.active() != 0) std::this_thread::yield();
        CHECK(bounded_registry.tracked() <= 2);
    }
    bounded_registry.request_shutdown();
    CHECK(bounded_registry.join() == JoinResult::Joined);
}
