/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_dispatch_shutdown_gate.hpp"

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

TEST_CASE("dispatch shutdown gate")
{
    cp0::dispatch::ShutdownGate gate;
    const uint64_t first_generation = gate.generation();

    auto failed_enqueue = gate.reserve();
    REQUIRE((failed_enqueue && gate.pending() == 1));
    failed_enqueue->release();
    CHECK(gate.pending() == 0);

    auto old_callback = gate.reserve();
    REQUIRE(old_callback);
    CHECK(gate.begin_shutdown() == first_generation + 1);
    CHECK(!gate.accepting());
    CHECK(!gate.reserve());
    {
        auto lease = gate.acquire(std::move(*old_callback));
        CHECK(!lease);
        CHECK(gate.pending() == 1);
    }
    gate.wait_for_drain();
    CHECK(gate.pending() == 0);

    gate.resume();
    auto current_callback = gate.reserve();
    REQUIRE(current_callback);
    {
        auto lease = gate.acquire(std::move(*current_callback));
        CHECK(lease);
    }
    CHECK(gate.pending() == 0);

    constexpr int kCallbacks = 32;
    std::vector<cp0::dispatch::ShutdownGate::Reservation> reservations;
    reservations.reserve(kCallbacks);
    for (int index = 0; index < kCallbacks; ++index) {
        auto reservation = gate.reserve();
        REQUIRE(reservation);
        reservations.push_back(std::move(*reservation));
    }

    std::atomic<bool> release_callbacks{false};
    std::atomic<int> acquired{0};
    std::vector<std::thread> workers;
    for (auto &reservation : reservations) {
        workers.emplace_back([&gate, &release_callbacks, &acquired,
                              reservation = std::move(reservation)]() mutable {
            auto lease = gate.acquire(std::move(reservation));
            if (lease) ++acquired;
            while (!release_callbacks.load()) std::this_thread::yield();
        });
    }
    while (acquired.load() != kCallbacks) std::this_thread::yield();

    std::atomic<bool> drained{false};
    std::thread shutdown([&] {
        gate.begin_shutdown();
        gate.wait_for_drain();
        drained.store(true);
    });
    while (gate.accepting()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(!drained.load());
    CHECK(!gate.reserve());

    release_callbacks.store(true);
    for (auto &worker : workers) worker.join();
    shutdown.join();
    CHECK(drained.load());
    CHECK(gate.pending() == 0);
}
