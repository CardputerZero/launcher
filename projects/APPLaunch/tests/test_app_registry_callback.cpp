/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/app_registry_callback.hpp"
#include "../main/ui/model/app_directory_watcher_contract.hpp"
#include "../main/ui/model/app_registry_descriptor_contract.hpp"
#include "../main/ui/app_registry.h"

#include <atomic>
#include <chrono>
#include <limits>
#include <string>
#include <thread>

namespace {

struct BlockingCallback {
    AppRegistryCallbackSlot *slot;
    std::atomic<bool> entered{false};
    std::atomic<bool> release{false};
    int calls = 0;
};

void block(void *user_data)
{
    auto &state = *static_cast<BlockingCallback *>(user_data);
    state.entered = true;
    while (!state.release) std::this_thread::yield();
    ++state.calls;
}

void unregister_self(void *user_data)
{
    auto *slot = static_cast<AppRegistryCallbackSlot *>(user_data);
    slot->set(nullptr, nullptr);
}

struct ReplacementState {
    AppRegistryCallbackSlot *slot;
    int old_calls = 0;
    int new_calls = 0;
};

void replacement_callback(void *user_data)
{
    ++static_cast<ReplacementState *>(user_data)->new_calls;
}

void count_int(void *user_data)
{
    ++*static_cast<int *>(user_data);
}

void replace_self(void *user_data)
{
    auto &state = *static_cast<ReplacementState *>(user_data);
    ++state.old_calls;
    state.slot->set(replacement_callback, &state);
}

} // namespace

TEST_CASE("app_registry_descriptor_ids_unique")
{
    const AppDescriptor unique_descriptors[] = {
        {"One", "one.png", "app_One", true, false},
        {"Two", "two.png", "app_Two", true, false},
    };
    const AppDescriptor duplicate_descriptors[] = {
        {"One", "one.png", "app_Duplicate", true, false},
        {"Two", "two.png", "app_Duplicate", true, false},
    };
    CHECK(app_registry_descriptor_ids_unique(unique_descriptors, 2));
    CHECK(!app_registry_descriptor_ids_unique(duplicate_descriptors, 2));
    CHECK(!app_registry_descriptor_ids_unique<AppDescriptor>(nullptr, 1));
}

TEST_CASE("parse_app_watcher_handle")
{
    uintptr_t handle = 0;
    CHECK((parse_app_watcher_handle("0x1234", handle) && handle == 0x1234));
    CHECK((parse_app_watcher_handle("0Xffff", handle) && handle == 0xffff));
    CHECK((parse_app_watcher_handle("1", handle) && handle == 1));
    CHECK(!parse_app_watcher_handle("", handle));
    CHECK(!parse_app_watcher_handle("0", handle));
    handle = 77;
    CHECK((!parse_app_watcher_handle("0x", handle) && handle == 77));
    CHECK((!parse_app_watcher_handle("0x0", handle) && handle == 77));
    CHECK((!parse_app_watcher_handle("+1", handle) && handle == 77));
    CHECK((!parse_app_watcher_handle(" 1", handle) && handle == 77));
    CHECK(!parse_app_watcher_handle("12garbage", handle));
    CHECK(handle == 77);
    CHECK(!parse_app_watcher_handle("184467440737095516160", handle));
    CHECK(handle == 77);
}

TEST_CASE("parse_app_watcher_change_count")
{
    int changes = -1;
    CHECK((parse_app_watcher_change_count("0", changes) && changes == 0));
    CHECK((parse_app_watcher_change_count("17", changes) && changes == 17));
    CHECK(parse_app_watcher_change_count(
        std::to_string(std::numeric_limits<int>::max()), changes));
    CHECK(changes == std::numeric_limits<int>::max());
    changes = 23;
    CHECK(!parse_app_watcher_change_count("-1", changes));
    CHECK(changes == 23);
    CHECK(!parse_app_watcher_change_count("+1", changes));
    CHECK(changes == 23);
    CHECK(!parse_app_watcher_change_count("1 ", changes));
    CHECK(changes == 23);
    CHECK(!parse_app_watcher_change_count("2147483648", changes));
    CHECK(changes == 23);
    CHECK(!parse_app_watcher_change_count("changed", changes));
    CHECK(changes == 23);
}

TEST_CASE("app_watcher_timer_is_current")
{
    int timer = 0;
    int stale_timer = 0;
    CHECK(app_watcher_timer_is_current(&timer, &timer));
    CHECK(!app_watcher_timer_is_current(&stale_timer, &timer));
    CHECK(!app_watcher_timer_is_current(nullptr, &timer));
}

TEST_CASE("AppDirectoryChangeCallbackSlot self-unregister and thread safety")
{
    AppDirectoryChangeCallbackSlot directory_callback;
    int directory_calls = 0;
    directory_callback.set([&]() {
        ++directory_calls;
        directory_callback.set(nullptr);
    });
    directory_callback.notify();
    directory_callback.notify();
    CHECK(directory_calls == 1);

    std::atomic<bool> directory_entered{false};
    std::atomic<bool> directory_release{false};
    directory_callback.set([&]() {
        directory_entered = true;
        while (!directory_release) std::this_thread::yield();
    });
    std::thread directory_notifier([&]() { directory_callback.notify(); });
    while (!directory_entered) std::this_thread::yield();
    std::atomic<bool> directory_cleared{false};
    std::thread directory_clearer([&]() {
        directory_callback.set(nullptr);
        directory_cleared = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(!directory_cleared);
    directory_release = true;
    directory_notifier.join();
    directory_clearer.join();
    CHECK(directory_cleared);
}

TEST_CASE("AppRegistryCallbackSlot notify lifecycle")
{
    AppRegistryCallbackSlot slot;
    BlockingCallback state{&slot};
    slot.set(block, &state);

    std::thread notifier([&slot]() { slot.notify(); });
    while (!state.entered) std::this_thread::yield();

    std::atomic<bool> unregistered{false};
    std::thread unregister_thread([&]() {
        slot.set(nullptr, nullptr);
        unregistered = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(!unregistered);

    state.release = true;
    notifier.join();
    unregister_thread.join();
    CHECK(unregistered);
    CHECK(state.calls == 1);
    slot.notify();
    CHECK(state.calls == 1);

    slot.set(unregister_self, &slot);
    slot.notify();
    slot.notify();

    ReplacementState replacement{&slot};
    slot.set(replace_self, &replacement);
    slot.notify();
    CHECK((replacement.old_calls == 1 && replacement.new_calls == 0));
    slot.notify();
    CHECK((replacement.old_calls == 1 && replacement.new_calls == 1));

    int old_owner = 0;
    int new_owner = 0;
    slot.set(count_int, &old_owner);
    slot.set(count_int, &new_owner);
    CHECK(!slot.clear_if_matches(count_int, &old_owner));
    slot.notify();
    CHECK(new_owner == 1);
    CHECK(slot.clear_if_matches(count_int, &new_owner));
    slot.notify();
    CHECK(new_owner == 1);
}
