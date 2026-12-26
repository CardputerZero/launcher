/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_init_once.hpp"

#include <atomic>
#include <future>
#include <thread>
#include <vector>

TEST_CASE("InitOnce retries a failing initializer until it succeeds")
{
    cp0::InitOnce retryable;
    int attempts = 0;
    CHECK(!retryable.run([&] { ++attempts; return false; }));
    CHECK(retryable.run([&] { ++attempts; return true; }));
    CHECK(retryable.run([&] { ++attempts; return true; }));
    CHECK(attempts == 2);
}

TEST_CASE("InitOnce supports asynchronous initialization")
{
    cp0::InitOnce asynchronous;
    std::atomic<int> asynchronous_attempts{0};
    auto asynchronous_result = [&](bool success) {
        return asynchronous.run([&] {
            ++asynchronous_attempts;
            std::promise<bool> ready;
            auto readiness = ready.get_future();
            std::thread([ready = std::move(ready), success]() mutable {
                ready.set_value(success);
            }).detach();
            return readiness.get();
        });
    };
    CHECK(!asynchronous_result(false));
    CHECK(asynchronous_result(true));
    CHECK(asynchronous_result(true));
    CHECK(asynchronous_attempts.load() == 2);
}

TEST_CASE("InitOnce initializes exactly once under concurrent callers")
{
    cp0::InitOnce concurrent;
    std::atomic<int> initializations{0};
    std::vector<std::thread> threads;
    for (int index = 0; index < 16; ++index) {
        threads.emplace_back([&] {
            CHECK(concurrent.run([&] { ++initializations; return true; }));
        });
    }
    for (auto &thread : threads) thread.join();
    CHECK(initializations == 1);
}

TEST_CASE("InitOnce retries a failed initializer under concurrent callers")
{
    cp0::InitOnce concurrent_retry;
    std::atomic<int> retry_attempts{0};
    std::atomic<int> successful_callers{0};
    std::vector<std::thread> threads;
    for (int index = 0; index < 16; ++index) {
        threads.emplace_back([&] {
            if (concurrent_retry.run([&] {
                    const bool success = retry_attempts.fetch_add(1) != 0;
                    std::promise<bool> ready;
                    auto readiness = ready.get_future();
                    std::thread([ready = std::move(ready), success]() mutable {
                        ready.set_value(success);
                    }).detach();
                    return readiness.get();
                })) {
                ++successful_callers;
            }
        });
    }
    for (auto &thread : threads) thread.join();
    CHECK(retry_attempts.load() == 2);
    CHECK(successful_callers.load() == 15);
}
