/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_request_id.h"

#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

TEST_CASE("request id generator produces a fixed prefix and increments sequence")
{
    zclaw::RequestIdGenerator fixed([] { return 1234567890U; });
    CHECK(fixed.next() == "zclaw-ui-1234567890-0");
    CHECK(fixed.next() == "zclaw-ui-1234567890-1");
}

TEST_CASE("request id generator produces unique ids under concurrent use")
{
    constexpr int kThreadCount = 8;
    constexpr int kIdsPerThread = 500;
    zclaw::RequestIdGenerator concurrent([] { return 42U; });
    std::mutex ids_mutex;
    std::vector<std::string> ids;
    ids.reserve(kThreadCount * kIdsPerThread);
    std::vector<std::thread> threads;
    threads.reserve(kThreadCount);
    for (int thread = 0; thread < kThreadCount; ++thread) {
        threads.emplace_back([&] {
            std::vector<std::string> local;
            local.reserve(kIdsPerThread);
            for (int index = 0; index < kIdsPerThread; ++index)
                local.push_back(concurrent.next());
            std::lock_guard<std::mutex> lock(ids_mutex);
            ids.insert(ids.end(), local.begin(), local.end());
        });
    }
    for (std::thread &thread : threads)
        thread.join();

    const std::set<std::string> unique(ids.begin(), ids.end());
    CHECK(ids.size() == kThreadCount * kIdsPerThread);
    CHECK(unique.size() == ids.size());
    for (const std::string &id : ids)
        CHECK(id.rfind("zclaw-ui-42-", 0) == 0);
}
