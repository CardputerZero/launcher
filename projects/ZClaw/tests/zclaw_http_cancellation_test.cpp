/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_http_cancellation.h"

#include <atomic>
#include <thread>
#include <utility>

TEST_CASE("zclaw::HttpCancellationRegistry shutdown and registration lifecycle")
{
    zclaw::HttpCancellationRegistry registry;
    std::atomic<int> stopped{0};

    {
        zclaw::HttpCancellationRegistration completed =
            registry.register_request([&stopped] { ++stopped; });
        CHECK(completed.active());
    }
    registry.shutdown();
    CHECK(stopped == 0);
    registry.shutdown();

    zclaw::HttpCancellationRegistration rejected =
        registry.register_request([&stopped] { ++stopped; });
    CHECK(!rejected.active());
    CHECK(registry.shutdown_requested());
    CHECK(stopped == 0);

    zclaw::HttpCancellationRegistry active_registry;
    auto first = active_registry.register_request([&stopped] { ++stopped; });
    auto second = active_registry.register_request([&stopped] { ++stopped; });
    CHECK(first.active());
    CHECK(second.active());
    zclaw::HttpCancellationRegistration moved = std::move(first);
    CHECK(!first.active());
    CHECK(moved.active());
    second.reset();
    active_registry.shutdown();
    CHECK(stopped == 1);
    moved.reset();

    for (int iteration = 0; iteration < 100; ++iteration) {
        zclaw::HttpCancellationRegistry racing_registry;
        std::atomic<int> racing_stops{0};
        auto registration = racing_registry.register_request(
            [&racing_stops] { ++racing_stops; });
        std::thread unregister([registration = std::move(registration)]() mutable {
            registration.reset();
        });
        std::thread shutdown([&racing_registry] { racing_registry.shutdown(); });
        unregister.join();
        shutdown.join();
        CHECK(racing_stops >= 0);
        CHECK(racing_stops <= 1);
    }
}
