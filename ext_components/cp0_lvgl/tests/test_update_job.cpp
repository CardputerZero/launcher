/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/cp0_update_job.hpp"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

TEST_CASE("update job tracks lifecycle, progress, failure, cancellation and teardown")
{
    cp0::update::Jobs jobs;
    const std::string success = jobs.start([] { return cp0::update::Result{0, "installed"}; });
    const std::string failure = jobs.start([] { return cp0::update::Result{7, "checksum"}; });
    std::string state;
    for (int attempt = 0; attempt < 100; ++attempt) {
        CHECK(jobs.status(success, state));
        if (state != "running") break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(state == "succeeded:installed");
    CHECK(!jobs.status(success, state));

    std::atomic<bool> progress_started{false};
    const std::string progressing = jobs.start(
        [&](const std::atomic<bool> &) {
            progress_started.store(true);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            return cp0::update::Result{0, "installed"};
        },
        [&] { return progress_started.load() ? "downloading" : std::string(); });
    for (int attempt = 0; attempt < 100; ++attempt) {
        CHECK(jobs.status(progressing, state));
        if (state == "downloading") break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(state == "downloading");
    for (int attempt = 0; attempt < 100; ++attempt) {
        CHECK(jobs.status(progressing, state));
        if (state != "downloading" && state != "running") break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(state == "succeeded:installed");
    CHECK(!jobs.status(progressing, state));

    for (int attempt = 0; attempt < 100; ++attempt) {
        CHECK(jobs.status(failure, state));
        if (state != "running") break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(state == "failed:checksum:7");
    CHECK(!jobs.status(failure, state));
    CHECK(!jobs.status("missing", state));

    std::atomic<bool> cancellation_observed{false};
    const std::string abandoned = jobs.start([&](const std::atomic<bool> &cancel) {
        while (!cancel.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        cancellation_observed.store(true);
        return cp0::update::Result{-ECANCELED, "cancelled"};
    });
    CHECK(jobs.cancel(abandoned));
    for (int attempt = 0; attempt < 100 && !cancellation_observed.load(); ++attempt)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(cancellation_observed.load());
    CHECK(jobs.status(abandoned, state));
    CHECK(state == "cancelled");
    CHECK(!jobs.status(abandoned, state));
    CHECK(!jobs.cancel(abandoned));

    std::atomic<bool> teardown_finished{false};
    {
        cp0::update::Jobs owned;
        owned.start([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            teardown_finished.store(true);
            return cp0::update::Result{0, "owned"};
        });
    }
    CHECK(teardown_finished.load());
}
