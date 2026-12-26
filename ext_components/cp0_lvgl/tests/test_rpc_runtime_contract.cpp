/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_rpc_runtime_contract.hpp"

#include <stdexcept>
#include <vector>

namespace {
struct ThrowingFuture {
    bool get() { throw std::runtime_error("broken promise"); }
};
}

TEST_CASE("rpc runtime contract")
{
    cp0::rpc::RuntimeState state;
    CHECK(state.can_start());
    state.mark_started();
    CHECK(state.running());
    state.mark_stopping();
    CHECK(state.stopping());
    CHECK(!state.can_start());
    state.mark_stopped();

    ThrowingFuture broken;
    CHECK(!cp0::rpc::await_readiness(broken));
    CHECK(state.can_start());
    state.mark_started();
    CHECK(state.running());
    state.mark_stopped();

    std::vector<int> order;
    const auto successful = cp0::rpc::shutdown_runtime(
        [&] { order.push_back(1); },
        [&] { order.push_back(2); },
        [&] { order.push_back(3); },
        [&] { order.push_back(4); });
    CHECK(successful.context_shutdown);
    CHECK(successful.workers_joined());
    CHECK((order == std::vector<int>{1, 2, 3, 4}));

    order.clear();
    const auto failed = cp0::rpc::shutdown_runtime(
        [&] { order.push_back(1); throw std::runtime_error("stop"); },
        [&] { order.push_back(2); throw std::runtime_error("context"); },
        [&] { order.push_back(3); throw std::runtime_error("subscriber"); },
        [&] { order.push_back(4); throw std::runtime_error("broker"); });
    CHECK(!failed.context_shutdown);
    CHECK(!failed.workers_joined());
    CHECK((order == std::vector<int>{1, 2, 3, 4}));
}
