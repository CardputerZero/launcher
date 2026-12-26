/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/async_operation_lifecycle.hpp"

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

using setting::AsyncOperationLifecycle;

TEST_CASE("AsyncOperationLifecycle begin, activate, complete and generation advance")
{
    AsyncOperationLifecycle lifecycle;
    const auto first = lifecycle.begin();
    REQUIRE(first);
    CHECK(!lifecycle.begin());
    CHECK(lifecycle.activate(first, 42));
    CHECK(first.current());
    CHECK(lifecycle.active());
    CHECK(first.complete());
    CHECK(first.current());
    CHECK(!first.complete());
    CHECK(!lifecycle.active());

    const auto stale = lifecycle.begin();
    REQUIRE(stale);
    CHECK(lifecycle.abort(stale));
    CHECK(!stale.current());
    const auto current = lifecycle.begin();
    REQUIRE(current);
    CHECK(!first.current());
    CHECK(lifecycle.activate(current, 77));
    CHECK(!stale.complete());
    CHECK(lifecycle.active());
    CHECK(current.complete());

    const auto reentrant = lifecycle.begin();
    REQUIRE(reentrant);
    CHECK(reentrant.complete());
    CHECK(reentrant.current());
    CHECK(!lifecycle.activate(reentrant, 88));
    CHECK(!lifecycle.active());

    const auto next_generation = lifecycle.begin();
    REQUIRE(next_generation);
    CHECK(!reentrant.current());
    CHECK(!reentrant.complete());
    CHECK(next_generation.current());
    CHECK(next_generation.complete());
}

TEST_CASE("AsyncOperationLifecycle concurrent begin elects a single winner")
{
    AsyncOperationLifecycle concurrent;
    std::atomic<int> winners{0};
    std::vector<std::thread> threads;
    for (int index = 0; index < 16; ++index) {
        threads.emplace_back([&] {
            const auto token = concurrent.begin();
            if (token)
                ++winners;
        });
    }
    for (auto &thread : threads)
        thread.join();
    CHECK(winners.load() == 1);
    CHECK(concurrent.active());
}

TEST_CASE("AsyncOperationLifecycle shutdown cancels the active operation")
{
    AsyncOperationLifecycle cancellable;
    const auto cancel_token = cancellable.begin();
    REQUIRE(cancel_token);
    CHECK(cancellable.activate(cancel_token, 1234));
    CHECK(cancellable.shutdown() == 1234);
    CHECK(cancellable.shutdown() == 0);
    CHECK(!cancel_token.complete());
    CHECK(!cancel_token.current());
    CHECK(!cancellable.begin());
}

TEST_CASE("AsyncOperationLifecycle destroyed before completion invalidates tokens")
{
    AsyncOperationLifecycle destroyed_before_completion;
    const auto queued_completion = destroyed_before_completion.begin();
    REQUIRE(queued_completion);
    destroyed_before_completion.shutdown();
    CHECK(!queued_completion.current());
    CHECK(!queued_completion.complete());
}

TEST_CASE("AsyncOperationLifecycle token outliving its owner is not completable")
{
    AsyncOperationLifecycle::Token late;
    {
        auto owner = std::make_unique<AsyncOperationLifecycle>();
        late = owner->begin();
        REQUIRE(late);
        CHECK(owner->activate(late, 9));
    }
    CHECK(!late.complete());
    CHECK(!late.current());
}
