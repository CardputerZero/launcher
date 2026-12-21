/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_cpos_kv.h"

#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Sample {
    int id;
    std::string name;
};

struct RecordedEvent {
    std::string key;
    cp0_cpos_kv_event_type_t type;
    cp0_cpos_kv_type_t previous_type;
    cp0_cpos_kv_type_t current_type;
};

struct EventLog {
    std::vector<RecordedEvent> events;
};

void record_kv_event(const cp0_cpos_kv_event_t *event, void *user_data)
{
    auto *log = static_cast<EventLog *>(user_data);
    log->events.push_back(
        RecordedEvent{event->key != nullptr ? event->key : "", event->type, event->previous_type, event->current_type});
}

void count_kv_event(const cp0_cpos_kv_event_t * /*event*/, void *user_data)
{
    static_cast<std::atomic<int> *>(user_data)->fetch_add(1, std::memory_order_relaxed);
}

struct SelfUnsubscribeState {
    cp0_cpos_kv_subscription_t subscription = 0;
    int calls = 0;
};

void self_unsubscribe_listener(const cp0_cpos_kv_event_t * /*event*/, void *user_data)
{
    auto *state = static_cast<SelfUnsubscribeState *>(user_data);
    ++state->calls;
    assert(cp0_cpos_kv_unsubscribe(state->subscription) == 1);
}

} // namespace

int main()
{
    cp0_cpos_kv_clear();
    assert(cp0_cpos_kv_count() == 0);

    /* ---------- empty database / missing keys ---------- */
    assert(!cp0_cpos_kv_has("missing"));
    assert(cp0_cpos_kv_type("missing") == CP0_CPOS_KV_TYPE_NONE);
    assert(cp0_cpos_kv_get_int("missing", 5) == 5);
    assert(cp0_cpos_kv_get_int64("missing", 6) == 6);
    assert(cp0_cpos_kv_get_double("missing", 7.5) == 7.5);
    assert(cp0_cpos_kv_get_bool("missing", 1) == 1);
    assert(cp0_cpos_kv_get_bool("missing", 0) == 0);
    char buffer[16] = "unchanged";
    assert(cp0_cpos_kv_get_str("missing", "fallback", buffer, sizeof(buffer)) == -1);
    assert(std::strcmp(buffer, "fallback") == 0);
    assert(cp0_cpos_kv_get_str("missing", nullptr, buffer, sizeof(buffer)) == -1);
    assert(buffer[0] == '\0');
    assert(!cp0_cpos_kv_remove("missing"));

    /* ---------- typed create / update / query ---------- */
    assert(cp0_cpos_kv_set_int("int", 42) == 1);
    assert(cp0_cpos_kv_has("int"));
    assert(cp0_cpos_kv_type("int") == CP0_CPOS_KV_TYPE_INT);
    assert(cp0_cpos_kv_count() == 1);
    assert(cp0_cpos_kv_get_int("int", 0) == 42);
    assert(cp0_cpos_kv_get_int64("int", 0) == 42);
    assert(cp0_cpos_kv_get_double("int", 0.0) == 42.0);
    assert(cp0_cpos_kv_get_bool("int", 1) == 1);
    assert(cp0_cpos_kv_get_bool("int", 0) == 0);
    assert(cp0_cpos_kv_get_int("int", -1) == 42);

    assert(cp0_cpos_kv_set_int64("int64", std::numeric_limits<int64_t>::max()) == 1);
    assert(cp0_cpos_kv_get_int64("int64", 0) == std::numeric_limits<int64_t>::max());
    assert(cp0_cpos_kv_get_int("int64", -1) == -1);
    assert(cp0_cpos_kv_set_int64("int64", std::numeric_limits<int64_t>::min()) == 1);
    assert(cp0_cpos_kv_get_int64("int64", 0) == std::numeric_limits<int64_t>::min());
    assert(cp0_cpos_kv_get_int("int64", -1) == -1);
    assert(cp0_cpos_kv_set_int("int_small", -2147483647 - 1) == 1);
    assert(cp0_cpos_kv_get_int("int_small", 0) == -2147483647 - 1);
    assert(cp0_cpos_kv_get_int64("int_small", 0) == -2147483647 - 1);

    assert(cp0_cpos_kv_set_double("double", 2.5) == 1);
    assert(cp0_cpos_kv_type("double") == CP0_CPOS_KV_TYPE_DOUBLE);
    assert(cp0_cpos_kv_get_double("double", 0.0) == 2.5);
    assert(cp0_cpos_kv_get_int("double", 9) == 9);

    assert(cp0_cpos_kv_set_bool("bool_true", 7) == 1);
    assert(cp0_cpos_kv_set_bool("bool_false", 0) == 1);
    assert(cp0_cpos_kv_type("bool_true") == CP0_CPOS_KV_TYPE_BOOL);
    assert(cp0_cpos_kv_get_bool("bool_true", 0) == 1);
    assert(cp0_cpos_kv_get_bool("bool_false", 1) == 0);
    assert(cp0_cpos_kv_get_int("bool_true", 3) == 3);

    assert(cp0_cpos_kv_set_str("str", "hello") == 1);
    assert(cp0_cpos_kv_set_str("empty", "") == 1);
    assert(cp0_cpos_kv_type("str") == CP0_CPOS_KV_TYPE_STRING);
    assert(cp0_cpos_kv_get_int("str", 4) == 4);
    char text[32] = {};
    assert(cp0_cpos_kv_get_str("str", "fallback", text, sizeof(text)) == 0);
    assert(std::strcmp(text, "hello") == 0);
    assert(cp0_cpos_kv_get_str("empty", "fallback", text, sizeof(text)) == 0);
    assert(text[0] == '\0');

    /* ---------- upsert changes the stored type ---------- */
    assert(cp0_cpos_kv_set_str("morph", "text") == 1);
    assert(cp0_cpos_kv_type("morph") == CP0_CPOS_KV_TYPE_STRING);
    assert(cp0_cpos_kv_set_int("morph", 12) == 1);
    assert(cp0_cpos_kv_type("morph") == CP0_CPOS_KV_TYPE_INT);
    assert(cp0_cpos_kv_get_int("morph", 0) == 12);
    assert(cp0_cpos_kv_get_str("morph", "fallback", text, sizeof(text)) == -1);
    assert(std::strcmp(text, "fallback") == 0);
    assert(cp0_cpos_kv_set_bool("morph", 1) == 1);
    assert(cp0_cpos_kv_type("morph") == CP0_CPOS_KV_TYPE_BOOL);
    assert(cp0_cpos_kv_get_bool("morph", 0) == 1);

    /* ---------- string buffer handling ---------- */
    assert(cp0_cpos_kv_set_str("long", "0123456789abcdef") == 1);
    char short_buffer[8] = "xxxxxxx";
    assert(cp0_cpos_kv_get_str("long", "fallback", short_buffer, sizeof(short_buffer)) == -1);
    assert(std::strcmp(short_buffer, "0123456") == 0);
    char exact_buffer[17] = {};
    assert(cp0_cpos_kv_get_str("long", "fallback", exact_buffer, sizeof(exact_buffer)) == 0);
    assert(std::strcmp(exact_buffer, "0123456789abcdef") == 0);
    char one_byte[1] = {'x'};
    assert(cp0_cpos_kv_get_str("long", "fallback", one_byte, sizeof(one_byte)) == -1);
    assert(one_byte[0] == '\0');
    assert(cp0_cpos_kv_get_str("long", "fallback", nullptr, 10) == -1);
    assert(cp0_cpos_kv_get_str("long", "fallback", text, 0) == -1);
    assert(cp0_cpos_kv_get_str("missing", "long-fallback", short_buffer, sizeof(short_buffer)) == -1);
    assert(std::strcmp(short_buffer, "long-fa") == 0);

    /* ---------- invalid arguments ---------- */
    assert(cp0_cpos_kv_set_int(nullptr, 1) == 0);
    assert(cp0_cpos_kv_set_int("", 1) == 0);
    assert(cp0_cpos_kv_set_double(nullptr, 1.0) == 0);
    assert(cp0_cpos_kv_set_bool(nullptr, 1) == 0);
    assert(cp0_cpos_kv_set_str(nullptr, "x") == 0);
    assert(cp0_cpos_kv_set_str("null_value", nullptr) == 0);
    assert(!cp0_cpos_kv_has(nullptr));
    assert(!cp0_cpos_kv_has(""));
    assert(cp0_cpos_kv_type(nullptr) == CP0_CPOS_KV_TYPE_NONE);
    assert(cp0_cpos_kv_get_int(nullptr, 7) == 7);
    assert(cp0_cpos_kv_get_int64("", 8) == 8);
    assert(cp0_cpos_kv_get_double(nullptr, 9.5) == 9.5);
    assert(cp0_cpos_kv_get_bool(nullptr, 2) == 2);
    assert(!cp0_cpos_kv_remove(nullptr));
    assert(!cp0_cpos_kv_remove(""));
    assert(!cp0_cpos_kv_has("null_value"));

    /* ---------- remove / clear ---------- */
    const size_t before_remove = cp0_cpos_kv_count();
    assert(cp0_cpos_kv_remove("morph") == 1);
    assert(!cp0_cpos_kv_has("morph"));
    assert(!cp0_cpos_kv_remove("morph"));
    assert(cp0_cpos_kv_count() == before_remove - 1);
    cp0_cpos_kv_clear();
    assert(cp0_cpos_kv_count() == 0);
    assert(!cp0_cpos_kv_has("int"));
    assert(cp0_cpos_kv_get_int("int", 11) == 11);

    /* ---------- C++ extension: arbitrary anyany values ---------- */
    const Sample sample{7, "seven"};
    assert(cp0_cpos_kv_set_any("sample", sample) == 1);
    assert(cp0_cpos_kv_has("sample"));
    assert(cp0_cpos_kv_type("sample") == CP0_CPOS_KV_TYPE_OTHER);
    assert(cp0_cpos_kv_get_int("sample", 9) == 9);
    Sample stored{};
    assert(cp0_cpos_kv_get_value("sample", stored));
    assert(stored.id == 7 && stored.name == "seven");
    int wrong_type = 0;
    assert(!cp0_cpos_kv_get_value("sample", wrong_type));
    any raw = std::string("placeholder");
    assert(cp0_cpos_kv_get_any("sample", raw));
    const Sample *raw_sample = any_cast<Sample>(&raw);
    assert(raw_sample != nullptr && raw_sample->id == 7 && raw_sample->name == "seven");
    any none = int64_t{0};
    none.reset();
    assert(cp0_cpos_kv_set_any("empty_any", none) == 0);
    assert(!cp0_cpos_kv_has("empty_any"));
    assert(!cp0_cpos_kv_get_any("missing_any", raw));
    assert(cp0_cpos_kv_remove("sample") == 1);
    assert(!cp0_cpos_kv_has("sample"));

    /* ---------- change notifications: C per-key subscription ---------- */
    cp0_cpos_kv_clear();
    {
        EventLog log;
        const cp0_cpos_kv_subscription_t subscription =
            cp0_cpos_kv_subscribe("notify.key", &record_kv_event, &log);
        assert(subscription != 0);
        assert(cp0_cpos_kv_subscribe("notify.key", nullptr, nullptr) == 0);
        assert(cp0_cpos_kv_subscribe("", &record_kv_event, &log) == 0);
        assert(cp0_cpos_kv_unsubscribe(0) == 0);
        assert(cp0_cpos_kv_unsubscribe(subscription + 1) == 0);

        assert(cp0_cpos_kv_set_int("notify.key", 10) == 1);
        assert(log.events.size() == 1);
        assert(log.events[0].key == "notify.key");
        assert(log.events[0].type == CP0_CPOS_KV_EVENT_SET);
        assert(log.events[0].previous_type == CP0_CPOS_KV_TYPE_NONE);
        assert(log.events[0].current_type == CP0_CPOS_KV_TYPE_INT);

        assert(cp0_cpos_kv_set_str("notify.key", "text") == 1);
        assert(log.events.size() == 2);
        assert(log.events[1].type == CP0_CPOS_KV_EVENT_SET);
        assert(log.events[1].previous_type == CP0_CPOS_KV_TYPE_INT);
        assert(log.events[1].current_type == CP0_CPOS_KV_TYPE_STRING);

        /* writing another key must not notify this listener */
        assert(cp0_cpos_kv_set_int("notify.other", 1) == 1);
        assert(log.events.size() == 2);

        /* remove events carry the previous type and no current type */
        assert(cp0_cpos_kv_remove("notify.key") == 1);
        assert(log.events.size() == 3);
        assert(log.events[2].key == "notify.key");
        assert(log.events[2].type == CP0_CPOS_KV_EVENT_REMOVE);
        assert(log.events[2].previous_type == CP0_CPOS_KV_TYPE_STRING);
        assert(log.events[2].current_type == CP0_CPOS_KV_TYPE_NONE);

        /* removing an absent key does not notify */
        assert(cp0_cpos_kv_remove("notify.key") == 0);
        assert(log.events.size() == 3);

        /* invalid arguments never notify */
        assert(cp0_cpos_kv_set_int(nullptr, 1) == 0);
        assert(cp0_cpos_kv_set_int("", 1) == 0);
        assert(cp0_cpos_kv_set_str("notify.key", nullptr) == 0);
        assert(log.events.size() == 3);

        /* writing again after removal reports an absent previous value */
        assert(cp0_cpos_kv_set_double("notify.key", 1.5) == 1);
        assert(log.events.size() == 4);
        assert(log.events[3].previous_type == CP0_CPOS_KV_TYPE_NONE);
        assert(log.events[3].current_type == CP0_CPOS_KV_TYPE_DOUBLE);

        assert(cp0_cpos_kv_unsubscribe(subscription) == 1);
        assert(cp0_cpos_kv_unsubscribe(subscription) == 0);
        assert(cp0_cpos_kv_set_int("notify.key", 2) == 1);
        assert(log.events.size() == 4);
        cp0_cpos_kv_clear();
        assert(log.events.size() == 4);
    }

    /* ---------- change notifications: wildcard, clear, ordering ---------- */
    {
        EventLog key_log;
        EventLog wildcard_log;
        const cp0_cpos_kv_subscription_t key_sub = cp0_cpos_kv_subscribe("order.key", &record_kv_event, &key_log);
        const cp0_cpos_kv_subscription_t wildcard_sub =
            cp0_cpos_kv_subscribe(nullptr, &record_kv_event, &wildcard_log);
        assert(key_sub != 0 && wildcard_sub != 0);

        assert(cp0_cpos_kv_set_int("order.key", 3) == 1);
        assert(key_log.events.size() == 1);
        assert(wildcard_log.events.size() == 1);
        assert(wildcard_log.events[0].key == "order.key");
        assert(wildcard_log.events[0].type == CP0_CPOS_KV_EVENT_SET);

        assert(cp0_cpos_kv_set_int("order.other", 4) == 1);
        assert(key_log.events.size() == 1);
        assert(wildcard_log.events.size() == 2);
        assert(wildcard_log.events[1].key == "order.other");

        /* clear emits one REMOVE per removed key to both per-key and wildcard listeners */
        key_log.events.clear();
        wildcard_log.events.clear();
        cp0_cpos_kv_clear();
        assert(cp0_cpos_kv_count() == 0);
        assert(key_log.events.size() == 1);
        assert(key_log.events[0].key == "order.key");
        assert(key_log.events[0].type == CP0_CPOS_KV_EVENT_REMOVE);
        assert(key_log.events[0].previous_type == CP0_CPOS_KV_TYPE_INT);
        assert(key_log.events[0].current_type == CP0_CPOS_KV_TYPE_NONE);
        assert(wildcard_log.events.size() == 2);
        std::set<std::string> removed_keys;
        for (const auto &event : wildcard_log.events) {
            assert(event.type == CP0_CPOS_KV_EVENT_REMOVE);
            removed_keys.insert(event.key);
        }
        assert(removed_keys == std::set<std::string>({"order.key", "order.other"}));

        /* clearing an empty database emits nothing */
        wildcard_log.events.clear();
        cp0_cpos_kv_clear();
        assert(wildcard_log.events.empty());

        assert(cp0_cpos_kv_unsubscribe(key_sub) == 1);
        assert(cp0_cpos_kv_unsubscribe(wildcard_sub) == 1);
    }

    /* ---------- change notifications: C++ EventDispatcher bus ---------- */
    {
        auto &bus = cp0_cpos_kv_event_bus();
        std::vector<std::string> order;
        std::vector<RecordedEvent> key_events;
        const cp0_cpos_kv_event_bus_t::Handle key_handle =
            bus.appendListener("bus.key", [&](const cp0_cpos_kv_event_t &event) {
                order.push_back("key");
                key_events.push_back(
                    RecordedEvent{event.key, event.type, event.previous_type, event.current_type});
            });
        const cp0_cpos_kv_event_bus_t::Handle wildcard_handle =
            bus.appendListener("", [&](const cp0_cpos_kv_event_t &event) {
                order.push_back("wildcard:" + std::string(event.key));
            });

        /* exact-key listeners run before wildcard listeners */
        assert(cp0_cpos_kv_set_int("bus.key", 21) == 1);
        assert(order.size() == 2);
        assert(order[0] == "key");
        assert(order[1] == "wildcard:bus.key");
        assert(key_events.size() == 1);
        assert(key_events[0].type == CP0_CPOS_KV_EVENT_SET);
        assert(key_events[0].previous_type == CP0_CPOS_KV_TYPE_NONE);
        assert(key_events[0].current_type == CP0_CPOS_KV_TYPE_INT);

        order.clear();
        assert(cp0_cpos_kv_set_int("bus.other", 1) == 1);
        assert(order.size() == 1);
        assert(order[0] == "wildcard:bus.other");

        order.clear();
        assert(cp0_cpos_kv_remove("bus.key") == 1);
        assert(order.size() == 2);
        assert(order[0] == "key");
        assert(order[1] == "wildcard:bus.key");
        assert(key_events.size() == 2);
        assert(key_events[1].type == CP0_CPOS_KV_EVENT_REMOVE);
        assert(key_events[1].previous_type == CP0_CPOS_KV_TYPE_INT);
        assert(key_events[1].current_type == CP0_CPOS_KV_TYPE_NONE);

        /* removing a listener stops delivery; removing it twice returns false */
        assert(bus.removeListener("bus.key", key_handle));
        assert(!bus.removeListener("bus.key", key_handle));
        assert(bus.removeListener("", wildcard_handle));

        order.clear();
        assert(cp0_cpos_kv_set_int("bus.key", 22) == 1);
        assert(order.empty());
        assert(key_events.size() == 2);
        assert(cp0_cpos_kv_remove("bus.key") == 1);
        assert(cp0_cpos_kv_remove("bus.other") == 1);
    }

    /* ---------- change notifications: reentrant listeners and self-removal ---------- */
    {
        auto &bus = cp0_cpos_kv_event_bus();
        std::vector<std::string> reentrant_log;
        const cp0_cpos_kv_event_bus_t::Handle trigger_handle =
            bus.appendListener("reenter.trigger", [&](const cp0_cpos_kv_event_t &event) {
                if (event.type == CP0_CPOS_KV_EVENT_SET) {
                    assert(cp0_cpos_kv_get_int("reenter.trigger", -1) == 7);
                    reentrant_log.push_back("trigger-set-enter");
                    assert(cp0_cpos_kv_remove("reenter.trigger") == 1);
                    assert(cp0_cpos_kv_set_int("reenter.derived", 99) == 1);
                    reentrant_log.push_back("trigger-set-leave");
                } else {
                    reentrant_log.push_back("trigger-removed");
                }
            });
        const cp0_cpos_kv_event_bus_t::Handle derived_handle =
            bus.appendListener("reenter.derived", [&](const cp0_cpos_kv_event_t &event) {
                if (event.type == CP0_CPOS_KV_EVENT_SET) reentrant_log.push_back("derived-set");
            });

        assert(cp0_cpos_kv_set_int("reenter.trigger", 7) == 1);
        assert(cp0_cpos_kv_get_int("reenter.trigger", -1) == -1);
        assert(cp0_cpos_kv_get_int("reenter.derived", -1) == 99);
        assert((reentrant_log == std::vector<std::string>{
                                    "trigger-set-enter", "trigger-removed", "derived-set", "trigger-set-leave"}));

        assert(bus.removeListener("reenter.trigger", trigger_handle));
        assert(bus.removeListener("reenter.derived", derived_handle));
        cp0_cpos_kv_clear();

        /* a C listener may unsubscribe itself from inside its callback */
        SelfUnsubscribeState self_state;
        self_state.subscription = cp0_cpos_kv_subscribe("self.unsub", &self_unsubscribe_listener, &self_state);
        assert(self_state.subscription != 0);
        assert(cp0_cpos_kv_set_int("self.unsub", 1) == 1);
        assert(self_state.calls == 1);
        assert(cp0_cpos_kv_set_int("self.unsub", 2) == 1);
        assert(self_state.calls == 1);
        assert(cp0_cpos_kv_unsubscribe(self_state.subscription) == 0);
        cp0_cpos_kv_clear();

        /* a C++ listener may remove itself from inside its callback */
        cp0_cpos_kv_event_bus_t::Handle self_handle;
        int self_calls = 0;
        self_handle = bus.appendListener("self.cpp", [&](const cp0_cpos_kv_event_t & /*event*/) {
            ++self_calls;
            assert(bus.removeListener("self.cpp", self_handle));
        });
        assert(cp0_cpos_kv_set_int("self.cpp", 1) == 1);
        assert(self_calls == 1);
        assert(cp0_cpos_kv_set_int("self.cpp", 2) == 1);
        assert(self_calls == 1);
        cp0_cpos_kv_clear();
    }

    /* ---------- change notifications: throwing listener does not break writes ---------- */
    {
        auto &bus = cp0_cpos_kv_event_bus();
        std::vector<std::string> order;
        const cp0_cpos_kv_event_bus_t::Handle throw_handle =
            bus.appendListener("throw.key", [](const cp0_cpos_kv_event_t & /*event*/) {
                throw std::runtime_error("listener failure");
            });
        const cp0_cpos_kv_event_bus_t::Handle survivor_handle =
            bus.appendListener("throw.key", [&](const cp0_cpos_kv_event_t & /*event*/) {
                order.push_back("after-throw");
            });
        const cp0_cpos_kv_event_bus_t::Handle wildcard_handle =
            bus.appendListener("", [&](const cp0_cpos_kv_event_t &event) {
                if (event.key != nullptr && std::string(event.key) == "throw.key") order.push_back("wildcard");
            });

        assert(cp0_cpos_kv_set_int("throw.key", 5) == 1);
        assert(cp0_cpos_kv_get_int("throw.key", 0) == 5);
        assert((order == std::vector<std::string>{"after-throw", "wildcard"}));
        assert(bus.removeListener("throw.key", throw_handle));
        assert(bus.removeListener("throw.key", survivor_handle));
        assert(bus.removeListener("", wildcard_handle));
        cp0_cpos_kv_clear();
    }

    /* ---------- change notifications: snapshot and removal semantics ---------- */
    {
        auto &bus = cp0_cpos_kv_event_bus();
        std::vector<std::string> calls;
        assert(!cp0_cpos_kv_event_bus_t::Handle());

        /* a listener added during a publish starts with the next publish */
        cp0_cpos_kv_event_bus_t::Handle late_handle;
        const cp0_cpos_kv_event_bus_t::Handle adder_handle =
            bus.appendListener("snap.key", [&](const cp0_cpos_kv_event_t & /*event*/) {
                calls.push_back("adder");
                if (!late_handle) {
                    late_handle = bus.appendListener("snap.key", [&](const cp0_cpos_kv_event_t & /*event*/) {
                        calls.push_back("late");
                    });
                }
            });
        assert(adder_handle);
        assert(bus.hasAnyListener("snap.key"));
        assert(cp0_cpos_kv_set_int("snap.key", 1) == 1);
        assert((calls == std::vector<std::string>{"adder"}));
        calls.clear();
        assert(cp0_cpos_kv_set_int("snap.key", 2) == 1);
        assert((calls == std::vector<std::string>{"adder", "late"}));
        assert(bus.removeListener("snap.key", adder_handle));
        assert(bus.removeListener("snap.key", late_handle));
        assert(!bus.hasAnyListener("snap.key"));
        calls.clear();

        /* a listener removed by an earlier listener before its turn is skipped */
        cp0_cpos_kv_event_bus_t::Handle second_handle;
        const cp0_cpos_kv_event_bus_t::Handle remover_handle =
            bus.appendListener("snap2.key", [&](const cp0_cpos_kv_event_t & /*event*/) {
                calls.push_back("remover");
                assert(bus.removeListener("snap2.key", second_handle));
            });
        second_handle = bus.appendListener("snap2.key", [&](const cp0_cpos_kv_event_t & /*event*/) {
            calls.push_back("second");
        });
        assert(cp0_cpos_kv_set_int("snap2.key", 1) == 1);
        assert((calls == std::vector<std::string>{"remover"}));
        assert(bus.removeListener("snap2.key", remover_handle));
        assert(!bus.removeListener("snap2.key", second_handle));
        calls.clear();

        /* a wrong event key does not remove the listener */
        const cp0_cpos_kv_event_bus_t::Handle wrong_handle =
            bus.appendListener("wrong.event", [&](const cp0_cpos_kv_event_t & /*event*/) {
                calls.push_back("still-there");
            });
        assert(!bus.removeListener("other.event", wrong_handle));
        assert(bus.hasAnyListener("wrong.event"));
        assert(cp0_cpos_kv_set_int("wrong.event", 1) == 1);
        assert((calls == std::vector<std::string>{"still-there"}));
        assert(bus.removeListener("wrong.event", wrong_handle));
        assert(!bus.hasAnyListener("wrong.event"));
        cp0_cpos_kv_clear();
        calls.clear();
    }

    /* ---------- concurrent access smoke test ---------- */
    constexpr int kThreads = 4;
    constexpr int kPerThread = 100;
    std::atomic<int> notified{0};
    const cp0_cpos_kv_subscription_t count_sub = cp0_cpos_kv_subscribe(nullptr, &count_kv_event, &notified);
    assert(count_sub != 0);
    std::vector<std::thread> workers;
    workers.reserve(kThreads);
    for (int thread = 0; thread < kThreads; ++thread) {
        workers.emplace_back([&, thread] {
            for (int index = 0; index < kPerThread; ++index) {
                const std::string key =
                    "t" + std::to_string(thread) + "." + std::to_string(index);
                const int value = thread * kPerThread + index;
                assert(cp0_cpos_kv_set_int(key.c_str(), value) == 1);
                assert(cp0_cpos_kv_has(key.c_str()));
                assert(cp0_cpos_kv_get_int(key.c_str(), -1) == value);
                assert(cp0_cpos_kv_type(key.c_str()) == CP0_CPOS_KV_TYPE_INT);
            }
        });
    }
    for (auto &worker : workers) worker.join();
    assert(cp0_cpos_kv_count() == static_cast<size_t>(kThreads * kPerThread));
    assert(cp0_cpos_kv_get_int("t3.99", -1) == 399);
    assert(notified.load() == kThreads * kPerThread);
    assert(cp0_cpos_kv_unsubscribe(count_sub) == 1);
    cp0_cpos_kv_clear();
    assert(cp0_cpos_kv_count() == 0);

    /* ---------- concurrent writes to one key and late subscriptions ---------- */
    {
        constexpr int kSharedWriters = 4;
        constexpr int kSharedWrites = 50;
        notified.store(0);
        const cp0_cpos_kv_subscription_t shared_sub = cp0_cpos_kv_subscribe(nullptr, &count_kv_event, &notified);
        assert(shared_sub != 0);
        std::vector<std::thread> shared_workers;
        shared_workers.reserve(kSharedWriters);
        for (int writer = 0; writer < kSharedWriters; ++writer) {
            shared_workers.emplace_back([&, writer] {
                for (int index = 0; index < kSharedWrites; ++index) {
                    assert(cp0_cpos_kv_set_int("shared", writer * 1000 + index) == 1);
                }
            });
        }
        for (auto &worker : shared_workers) worker.join();
        assert(notified.load() == kSharedWriters * kSharedWrites);
        assert(cp0_cpos_kv_has("shared"));
        assert(cp0_cpos_kv_unsubscribe(shared_sub) == 1);
        cp0_cpos_kv_clear();
    }
    {
        constexpr int kSubscriptionLoops = 200;
        std::atomic<int> race_events{0};
        std::atomic<bool> stop_writer{false};
        std::thread writer([&] {
            int index = 0;
            while (!stop_writer.load(std::memory_order_relaxed)) {
                assert(cp0_cpos_kv_set_int("race.key", index) == 1);
                ++index;
            }
        });
        for (int index = 0; index < kSubscriptionLoops; ++index) {
            const std::string key = "race." + std::to_string(index);
            EventLog log;
            const cp0_cpos_kv_subscription_t key_sub =
                cp0_cpos_kv_subscribe(key.c_str(), &record_kv_event, &log);
            const cp0_cpos_kv_subscription_t wildcard_sub =
                cp0_cpos_kv_subscribe(nullptr, &count_kv_event, &race_events);
            assert(key_sub != 0 && wildcard_sub != 0);
            assert(cp0_cpos_kv_set_int(key.c_str(), index) == 1);
            assert(log.events.size() == 1);
            assert(log.events[0].key == key);
            assert(cp0_cpos_kv_unsubscribe(key_sub) == 1);
            assert(cp0_cpos_kv_unsubscribe(wildcard_sub) == 1);
        }
        stop_writer.store(true, std::memory_order_relaxed);
        writer.join();
        assert(cp0_cpos_kv_has("race.key"));
        /* every main-thread write happens while its wildcard listener is active */
        assert(race_events.load() >= kSubscriptionLoops);
        cp0_cpos_kv_clear();
    }

    return 0;
}
