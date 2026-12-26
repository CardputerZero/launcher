/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_status_lifecycle.hpp"

#include <atomic>
#include <stdexcept>
#include <thread>
#include <vector>

TEST_CASE("status lifecycle start is idempotent and stop releases in reverse")
{
    cp0::status::Lifecycle lifecycle;
    int creates = 0;
    std::vector<int> releases;
    std::vector<cp0::status::Lifecycle::Factory> factories;
    for (int id = 1; id <= 3; ++id) {
        factories.push_back([&, id] {
            ++creates;
            return cp0::status::Resource{
                true, [&, id] { releases.push_back(id); }};
        });
    }
    CHECK(lifecycle.start(factories));
    CHECK(lifecycle.start(factories));
    CHECK((lifecycle.active() && creates == 3));
    lifecycle.stop();
    lifecycle.stop();
    CHECK(!lifecycle.active());
    CHECK((releases == std::vector<int>{3, 2, 1}));
}

TEST_CASE("status lifecycle rolls back already created resources when a factory fails")
{
    cp0::status::Lifecycle rollback;
    std::vector<int> releases;
    CHECK(!rollback.start({
        [&] { return cp0::status::Resource{true, [&] { releases.push_back(1); }}; },
        [&] { return cp0::status::Resource{true, [&] { releases.push_back(2); }}; },
        [] { return cp0::status::Resource{}; },
    }));
    CHECK(!rollback.active());
    CHECK((releases == std::vector<int>{2, 1}));
}

TEST_CASE("status lifecycle rolls back when a factory throws")
{
    cp0::status::Lifecycle throwing_factory;
    std::vector<int> releases;
    CHECK(!throwing_factory.start({
        [&] { return cp0::status::Resource{true, [&] {
            CHECK(!throwing_factory.active());
            releases.push_back(1);
        }}; },
        []() -> cp0::status::Resource { throw std::runtime_error("factory"); },
    }));
    CHECK(!throwing_factory.active());
    CHECK((releases == std::vector<int>{1}));
}

TEST_CASE("status lifecycle continues releasing when a release throws")
{
    cp0::status::Lifecycle throwing_release;
    std::vector<int> releases;
    CHECK(throwing_release.start({
        [&] { return cp0::status::Resource{true, [&] { releases.push_back(1); }}; },
        [] { return cp0::status::Resource{true, [] { throw std::runtime_error("release"); }}; },
        [&] { return cp0::status::Resource{true, [&] { releases.push_back(3); }}; },
    }));
    throwing_release.stop();
    CHECK(!throwing_release.active());
    CHECK((releases == std::vector<int>{3, 1}));
}

TEST_CASE("status lifecycle creates resources once under concurrent start")
{
    std::atomic<int> concurrent_creates{0};
    cp0::status::Lifecycle concurrent;
    std::vector<std::thread> threads;
    for (int index = 0; index < 12; ++index) {
        threads.emplace_back([&] {
            CHECK(concurrent.start({[&] {
                ++concurrent_creates;
                return cp0::status::Resource{true, [] {}};
            }}));
        });
    }
    for (auto &thread : threads) {
        thread.join();
    }
    CHECK(concurrent_creates.load() == 1);
}

TEST_CASE("status lifecycle handles reentrant stop from a factory")
{
    cp0::status::Lifecycle reentrant_factory;
    int reentrant_releases = 0;
    CHECK(!reentrant_factory.start({[&] {
        CHECK(!reentrant_factory.active());
        reentrant_factory.stop();
        return cp0::status::Resource{
            true, [&] { ++reentrant_releases; }};
    }}));
    CHECK(!reentrant_factory.active());
    CHECK(reentrant_releases == 1);
}

TEST_CASE("status lifecycle can be restarted after stop")
{
    cp0::status::Lifecycle externally_deleted;
    int timer_creates = 0;
    int timer_releases = 0;
    auto enable = [&] {
        return externally_deleted.start({[&] {
            ++timer_creates;
            return cp0::status::Resource{
                true, [&] { ++timer_releases; }};
        }});
    };
    CHECK(enable());
    externally_deleted.stop();
    CHECK(!externally_deleted.active());
    CHECK((timer_creates == 1 && timer_releases == 1));
    CHECK(enable());
    externally_deleted.stop();
    CHECK((timer_creates == 2 && timer_releases == 2));
}
