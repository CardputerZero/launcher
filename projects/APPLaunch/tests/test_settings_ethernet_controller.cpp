/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "settings_ethernet_controller.hpp"

#include <atomic>
#include <chrono>
#include <future>
#include <list>
#include <mutex>
#include <string>
#include <vector>

namespace {

using settings_ethernet::CommandResult;
using settings_ethernet::Controller;
using settings_ethernet::Operation;

TEST_CASE("settings_ethernet parse_general_state")
{
    bool connected = false;
    CHECK(settings_ethernet::parse_general_state("100 (connected)\n", connected));
    CHECK(connected);

    connected = true;
    CHECK(settings_ethernet::parse_general_state("30 (disconnected)\n", connected));
    CHECK(!connected);

    connected = true;
    CHECK(settings_ethernet::parse_general_state("110 (deactivating)\n", connected));
    CHECK(!connected);

    CHECK(settings_ethernet::parse_general_state("  120 (failed)  \n", connected));
    CHECK(!connected);

    CHECK(!settings_ethernet::parse_general_state("", connected));
    CHECK(!settings_ethernet::parse_general_state("connected", connected));
    CHECK(!settings_ethernet::parse_general_state("0 (unknown)", connected));
    CHECK(!settings_ethernet::parse_general_state("35 (invalid)", connected));
    CHECK(!settings_ethernet::parse_general_state("130 (out of range)", connected));
    CHECK(!settings_ethernet::parse_general_state("100 connected", connected));
    CHECK(!settings_ethernet::parse_general_state("100 (connected) trailing", connected));
}

TEST_CASE("settings_ethernet process_request is bounded")
{
    const std::list<std::string> query{
        "CaptureArgv", "nmcli", "--wait", "5", "-g", "GENERAL.STATE", "device", "show", "eth0"};
    CHECK(settings_ethernet::process_request(Operation::QueryState) == query);

    const std::list<std::string> connect{
        "CaptureArgv", "nmcli", "--wait", "10", "device", "connect", "eth0"};
    CHECK(settings_ethernet::process_request(Operation::Connect) == connect);

    const std::list<std::string> disconnect{
        "CaptureArgv", "nmcli", "--wait", "10", "device", "disconnect", "eth0"};
    CHECK(settings_ethernet::process_request(Operation::Disconnect) == disconnect);
}

TEST_CASE("settings_ethernet refresh is asynchronous")
{
    std::promise<void> entered;
    auto entered_future = entered.get_future();
    std::promise<void> release;
    auto release_future = release.get_future().share();

    Controller controller([&](Operation operation) {
        CHECK(operation == Operation::QueryState);
        entered.set_value();
        release_future.wait();
        return CommandResult{0, "100 (connected)\n"};
    });

    auto request = std::async(std::launch::async, [&] { return controller.request_refresh(); });
    CHECK(entered_future.wait_for(std::chrono::seconds(1)) == std::future_status::ready);
    const bool returned_while_blocked =
        request.wait_for(std::chrono::seconds(1)) == std::future_status::ready;
    CHECK(controller.snapshot().pending);

    release.set_value();
    CHECK(returned_while_blocked);
    CHECK(request.get());
    controller.wait_for_idle();

    const auto state = controller.snapshot();
    CHECK(!state.pending);
    CHECK(state.known);
    CHECK(state.connected);
    CHECK(state.last_request_succeeded);
    CHECK(!controller.request_refresh());
    CHECK(controller.snapshot().connected);
}

TEST_CASE("settings_ethernet failed refresh is unknown")
{
    Controller controller([](Operation operation) {
        CHECK(operation == Operation::QueryState);
        return CommandResult{1, "NetworkManager unavailable"};
    });
    CHECK(controller.request_refresh());
    controller.wait_for_idle();
    const auto state = controller.snapshot();
    CHECK(!state.pending);
    CHECK(!state.known);
    CHECK(!state.connected);
    CHECK(!state.last_request_succeeded);
}

TEST_CASE("settings_ethernet toggle is asynchronous and rejects duplicates")
{
    std::mutex mutex;
    std::promise<void> entered;
    auto entered_future = entered.get_future();
    std::promise<void> release;
    auto release_future = release.get_future().share();
    std::vector<Operation> operations;

    Controller controller([&](Operation operation) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            operations.push_back(operation);
        }
        if (operation == Operation::Connect) {
            entered.set_value();
            release_future.wait();
        }
        if (operation == Operation::QueryState) return CommandResult{0, "100 (connected)\n"};
        return CommandResult{0, {}};
    });

    auto request = std::async(std::launch::async, [&] { return controller.toggle(); });
    CHECK(entered_future.wait_for(std::chrono::seconds(1)) == std::future_status::ready);
    const bool returned_while_blocked =
        request.wait_for(std::chrono::seconds(1)) == std::future_status::ready;
    const auto pending = controller.snapshot();
    CHECK(pending.pending);
    CHECK(pending.connected);
    CHECK(!controller.toggle());

    release.set_value();
    CHECK(returned_while_blocked);
    CHECK(request.get());
    controller.wait_for_idle();

    const auto complete = controller.snapshot();
    CHECK(!complete.pending);
    CHECK(complete.connected);
    CHECK(complete.known);
    CHECK(complete.last_request_succeeded);
    CHECK((operations == std::vector<Operation>{Operation::Connect, Operation::QueryState}));
}

TEST_CASE("settings_ethernet failed action rolls back to verified state")
{
    int query_count = 0;
    Controller controller([&](Operation operation) {
        if (operation == Operation::QueryState) {
            ++query_count;
            return CommandResult{0, "30 (disconnected)\n"};
        }
        CHECK(operation == Operation::Connect);
        return CommandResult{10, "connect failed"};
    });

    CHECK(controller.request_refresh());
    controller.wait_for_idle();
    CHECK(controller.snapshot().known);
    CHECK(!controller.snapshot().connected);

    CHECK(controller.toggle());
    controller.wait_for_idle();
    const auto state = controller.snapshot();
    CHECK(query_count == 2);
    CHECK(!state.connected);
    CHECK(state.known);
    CHECK(!state.pending);
    CHECK(!state.last_request_succeeded);
}

TEST_CASE("settings_ethernet unknown verification fails closed")
{
    int query_count = 0;
    Controller controller([&](Operation operation) {
        if (operation == Operation::QueryState) {
            ++query_count;
            return query_count == 1 ? CommandResult{0, "100 (connected)\n"}
                                    : CommandResult{0, "0 (unknown)\n"};
        }
        CHECK(operation == Operation::Disconnect);
        return CommandResult{0, {}};
    });

    CHECK(controller.request_refresh());
    controller.wait_for_idle();
    CHECK(controller.snapshot().connected);
    CHECK(controller.toggle());
    controller.wait_for_idle();
    const auto state = controller.snapshot();
    CHECK(!state.pending);
    CHECK(!state.known);
    CHECK(!state.connected);
    CHECK(!state.last_request_succeeded);
}

TEST_CASE("settings_ethernet failed verification is unknown")
{
    int query_count = 0;
    Controller controller([&](Operation operation) {
        if (operation == Operation::QueryState) {
            ++query_count;
            if (query_count == 1) return CommandResult{0, "30 (disconnected)\n"};
            return CommandResult{1, "query failed"};
        }
        CHECK(operation == Operation::Connect);
        return CommandResult{0, {}};
    });

    CHECK(controller.request_refresh());
    controller.wait_for_idle();
    CHECK(controller.toggle());
    controller.wait_for_idle();

    const auto state = controller.snapshot();
    CHECK(!state.connected);
    CHECK(!state.known);
    CHECK(!state.pending);
    CHECK(!state.last_request_succeeded);
}

TEST_CASE("settings_ethernet failed action and verification are unknown")
{
    int query_count = 0;
    Controller controller([&](Operation operation) {
        if (operation == Operation::QueryState) {
            ++query_count;
            if (query_count == 1) return CommandResult{0, "30 (disconnected)\n"};
            return CommandResult{1, "query failed"};
        }
        CHECK(operation == Operation::Connect);
        return CommandResult{10, "connect failed"};
    });

    CHECK(controller.request_refresh());
    controller.wait_for_idle();
    CHECK(controller.snapshot().known);
    CHECK(!controller.snapshot().connected);

    CHECK(controller.toggle());
    controller.wait_for_idle();

    const auto state = controller.snapshot();
    CHECK(query_count == 2);
    CHECK(!state.connected);
    CHECK(!state.known);
    CHECK(!state.pending);
    CHECK(!state.last_request_succeeded);
}

TEST_CASE("settings_ethernet verified actual state wins")
{
    int query_count = 0;
    Controller controller([&](Operation operation) {
        if (operation == Operation::QueryState) {
            ++query_count;
            return CommandResult{0, "30 (disconnected)\n"};
        }
        CHECK(operation == Operation::Connect);
        return CommandResult{0, {}};
    });

    CHECK(controller.request_refresh());
    controller.wait_for_idle();
    CHECK(controller.toggle());
    controller.wait_for_idle();

    const auto state = controller.snapshot();
    CHECK(query_count == 2);
    CHECK(!state.connected);
    CHECK(state.known);
    CHECK(!state.last_request_succeeded);
}

TEST_CASE("settings_ethernet destructor joins an active worker")
{
    std::atomic_bool finished{false};
    {
        Controller controller([&](Operation operation) {
            CHECK(operation == Operation::QueryState);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            finished.store(true, std::memory_order_release);
            return CommandResult{0, "30 (disconnected)\n"};
        });
        CHECK(controller.request_refresh());
    }
    CHECK(finished.load(std::memory_order_acquire));
}

}  // namespace
