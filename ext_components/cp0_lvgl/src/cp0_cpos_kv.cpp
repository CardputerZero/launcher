/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_cpos_kv.h"

#include "any.h"

#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

/* Process-wide runtime KV database.  The map and its lock live here; callers
 * only see the C ABI declared in cp0_cpos_kv.h. */
std::mutex g_cpos_kv_mutex;
std::unordered_map<std::string, any> g_cpos_kv_store;

/* C-ABI subscriptions: map the opaque subscription id to the event bus key and
 * the eventpp listener handle.  The event key is "" for a wildcard
 * subscription and the KV key otherwise. */
struct kv_c_subscription {
    std::string event_key;
    cp0_cpos_kv_event_bus_t::Handle handle;
};

std::mutex g_cpos_kv_subscription_mutex;
std::unordered_map<cp0_cpos_kv_subscription_t, kv_c_subscription> g_cpos_kv_c_subscriptions;
cp0_cpos_kv_subscription_t g_cpos_kv_next_subscription = 1;

/* NOTE: anyany's header declares `constexpr any() noexcept;` but only any.cpp
 * defines it, so default-constructing an `any` in this translation unit does
 * not link.  Keep using insert_or_assign/emplace with an explicitly built value
 * and avoid map::operator[] or default-constructed any values. */

bool valid_key(const char *key)
{
    return key != nullptr && key[0] != '\0';
}

cp0_cpos_kv_type_t value_type_of(const any &value)
{
    if (any_cast<bool>(&value) != nullptr) return CP0_CPOS_KV_TYPE_BOOL;
    if (any_cast<int64_t>(&value) != nullptr) return CP0_CPOS_KV_TYPE_INT;
    if (any_cast<double>(&value) != nullptr) return CP0_CPOS_KV_TYPE_DOUBLE;
    if (any_cast<std::string>(&value) != nullptr) return CP0_CPOS_KV_TYPE_STRING;
    return CP0_CPOS_KV_TYPE_OTHER;
}

void write_cstring(char *out, int out_size, const char *value)
{
    if (out == nullptr || out_size <= 0) return;
    const std::size_t capacity = static_cast<std::size_t>(out_size);
    const std::size_t length = value != nullptr ? std::strlen(value) : 0;
    const std::size_t copied = length < capacity ? length : capacity - 1;
    if (copied > 0) std::memcpy(out, value, copied);
    out[copied] = '\0';
}

void write_bytes(char *out, int out_size, const char *data, std::size_t length)
{
    if (out == nullptr || out_size <= 0) return;
    const std::size_t capacity = static_cast<std::size_t>(out_size);
    const std::size_t copied = length < capacity ? length : capacity - 1;
    if (copied > 0 && data != nullptr) std::memcpy(out, data, copied);
    out[copied] = '\0';
}

/* Publish one change to the event bus.  The store lock is never held here and
 * listeners may call back into any cp0_cpos_kv_* function.  Exact-key listeners
 * run before wildcard ("" event key) listeners. */
void publish_event(const std::string &key, cp0_cpos_kv_event_type_t type,
                   cp0_cpos_kv_type_t previous_type, cp0_cpos_kv_type_t current_type)
{
    cp0_cpos_kv_event_t event{};
    event.key = key.c_str();
    event.type = type;
    event.previous_type = previous_type;
    event.current_type = current_type;
    cp0_cpos_kv_event_bus().publish(key, event);
}

/* Shared upsert path: store the value under the lock, then publish SET. */
int set_entry(const char *key, any &&stored, cp0_cpos_kv_type_t current_type)
{
    if (!valid_key(key)) return 0;
    const std::string key_copy(key);
    cp0_cpos_kv_type_t previous_type = CP0_CPOS_KV_TYPE_NONE;
    {
        std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
        const auto found = g_cpos_kv_store.find(key_copy);
        if (found != g_cpos_kv_store.end()) previous_type = value_type_of(found->second);
        g_cpos_kv_store.insert_or_assign(key_copy, std::move(stored));
    }
    publish_event(key_copy, CP0_CPOS_KV_EVENT_SET, previous_type, current_type);
    return 1;
}

} // namespace

cp0_cpos_kv_event_bus_t &cp0_cpos_kv_event_bus()
{
    static cp0_cpos_kv_event_bus_t bus;
    return bus;
}

cp0_cpos_kv_event_bus_t::Handle cp0_cpos_kv_event_bus_t::appendListener(const std::string &event, Callback callback)
{
    auto state = std::make_shared<listener_state>();
    state->callback = std::move(callback);
    dispatcher_type::Handle internal;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        internal = dispatcher_.appendListener(event, [state](const cp0_cpos_kv_event_t &event_data) {
            if (state->active.load(std::memory_order_acquire)) state->callback(event_data);
        });
    }
    return Handle(internal, std::move(state));
}

bool cp0_cpos_kv_event_bus_t::removeListener(const std::string &event, Handle handle)
{
    bool removed = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        removed = dispatcher_.removeListener(event, handle.internal_);
        if (removed && handle.state_) handle.state_->active.store(false, std::memory_order_release);
    }
    return removed;
}

bool cp0_cpos_kv_event_bus_t::hasAnyListener(const std::string &event) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return dispatcher_.hasAnyListener(event);
}

void cp0_cpos_kv_event_bus_t::publish(const std::string &key, const cp0_cpos_kv_event_t &event_data)
{
    std::vector<Callback> callbacks;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        dispatcher_.forEach(key, [&callbacks](const dispatcher_type::Handle &, const Callback &callback) {
            callbacks.push_back(callback);
        });
        if (!key.empty()) {
            dispatcher_.forEach(std::string(), [&callbacks](const dispatcher_type::Handle &, const Callback &callback) {
                callbacks.push_back(callback);
            });
        }
    }
    for (const auto &callback : callbacks) {
        try {
            callback(event_data);
        } catch (...) {
        }
    }
}

int cp0_cpos_kv_set_any(const char *key, const any &value)
{
    if (!valid_key(key) || !value.has_value()) return 0;
    /* Copy into a local first: passing a const any& straight to
     * unordered_map::insert_or_assign trips anyany's constructor overload
     * SFINAE on libstdc++ tuple internals. */
    any stored(value);
    const cp0_cpos_kv_type_t current_type = value_type_of(stored);
    return set_entry(key, std::move(stored), current_type);
}

bool cp0_cpos_kv_get_any(const char *key, any &out)
{
    if (!valid_key(key)) return false;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    const auto found = g_cpos_kv_store.find(key);
    if (found == g_cpos_kv_store.end()) return false;
    out = found->second;
    return true;
}

extern "C" int cp0_cpos_kv_set_int(const char *key, int value)
{
    return cp0_cpos_kv_set_int64(key, static_cast<int64_t>(value));
}

extern "C" int cp0_cpos_kv_set_int64(const char *key, int64_t value)
{
    return set_entry(key, any(static_cast<int64_t>(value)), CP0_CPOS_KV_TYPE_INT);
}

extern "C" int cp0_cpos_kv_set_double(const char *key, double value)
{
    return set_entry(key, any(static_cast<double>(value)), CP0_CPOS_KV_TYPE_DOUBLE);
}

extern "C" int cp0_cpos_kv_set_bool(const char *key, int value)
{
    return set_entry(key, any(value != 0), CP0_CPOS_KV_TYPE_BOOL);
}

extern "C" int cp0_cpos_kv_set_str(const char *key, const char *value)
{
    if (!valid_key(key) || value == nullptr) return 0;
    return set_entry(key, any(std::string(value)), CP0_CPOS_KV_TYPE_STRING);
}

extern "C" int cp0_cpos_kv_has(const char *key)
{
    if (!valid_key(key)) return 0;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    return g_cpos_kv_store.find(key) != g_cpos_kv_store.end() ? 1 : 0;
}

extern "C" cp0_cpos_kv_type_t cp0_cpos_kv_type(const char *key)
{
    if (!valid_key(key)) return CP0_CPOS_KV_TYPE_NONE;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    const auto found = g_cpos_kv_store.find(key);
    if (found == g_cpos_kv_store.end()) return CP0_CPOS_KV_TYPE_NONE;
    return value_type_of(found->second);
}

extern "C" size_t cp0_cpos_kv_count(void)
{
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    return g_cpos_kv_store.size();
}

extern "C" int cp0_cpos_kv_get_int(const char *key, int fallback)
{
    if (!valid_key(key)) return fallback;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    const auto found = g_cpos_kv_store.find(key);
    if (found == g_cpos_kv_store.end()) return fallback;
    const int64_t *value = any_cast<int64_t>(&found->second);
    if (value == nullptr) return fallback;
    if (*value < static_cast<int64_t>(std::numeric_limits<int>::min()) ||
        *value > static_cast<int64_t>(std::numeric_limits<int>::max()))
        return fallback;
    return static_cast<int>(*value);
}

extern "C" int64_t cp0_cpos_kv_get_int64(const char *key, int64_t fallback)
{
    if (!valid_key(key)) return fallback;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    const auto found = g_cpos_kv_store.find(key);
    if (found == g_cpos_kv_store.end()) return fallback;
    const int64_t *value = any_cast<int64_t>(&found->second);
    return value != nullptr ? *value : fallback;
}

extern "C" double cp0_cpos_kv_get_double(const char *key, double fallback)
{
    if (!valid_key(key)) return fallback;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    const auto found = g_cpos_kv_store.find(key);
    if (found == g_cpos_kv_store.end()) return fallback;
    if (const double *value = any_cast<double>(&found->second)) return *value;
    if (const int64_t *value = any_cast<int64_t>(&found->second)) return static_cast<double>(*value);
    return fallback;
}

extern "C" int cp0_cpos_kv_get_bool(const char *key, int fallback)
{
    if (!valid_key(key)) return fallback;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    const auto found = g_cpos_kv_store.find(key);
    if (found == g_cpos_kv_store.end()) return fallback;
    const bool *value = any_cast<bool>(&found->second);
    if (value == nullptr) return fallback;
    return *value ? 1 : 0;
}

extern "C" int cp0_cpos_kv_get_str(const char *key, const char *fallback, char *out, int out_size)
{
    if (out == nullptr || out_size <= 0) return -1;
    const char *const fallback_text = fallback != nullptr ? fallback : "";
    if (!valid_key(key)) {
        write_cstring(out, out_size, fallback_text);
        return -1;
    }
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    const auto found = g_cpos_kv_store.find(key);
    if (found == g_cpos_kv_store.end()) {
        write_cstring(out, out_size, fallback_text);
        return -1;
    }
    const std::string *value = any_cast<std::string>(&found->second);
    if (value == nullptr) {
        write_cstring(out, out_size, fallback_text);
        return -1;
    }
    if (value->size() >= static_cast<std::size_t>(out_size)) {
        write_bytes(out, out_size, value->data(), value->size());
        return -1;
    }
    write_bytes(out, out_size, value->data(), value->size());
    return 0;
}

extern "C" int cp0_cpos_kv_remove(const char *key)
{
    if (!valid_key(key)) return 0;
    const std::string key_copy(key);
    cp0_cpos_kv_type_t previous_type = CP0_CPOS_KV_TYPE_NONE;
    {
        std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
        const auto found = g_cpos_kv_store.find(key_copy);
        if (found == g_cpos_kv_store.end()) return 0;
        previous_type = value_type_of(found->second);
        g_cpos_kv_store.erase(found);
    }
    publish_event(key_copy, CP0_CPOS_KV_EVENT_REMOVE, previous_type, CP0_CPOS_KV_TYPE_NONE);
    return 1;
}

extern "C" void cp0_cpos_kv_clear(void)
{
    std::vector<std::pair<std::string, cp0_cpos_kv_type_t>> removed;
    {
        std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
        removed.reserve(g_cpos_kv_store.size());
        for (const auto &entry : g_cpos_kv_store) {
            removed.emplace_back(entry.first, value_type_of(entry.second));
        }
        g_cpos_kv_store.clear();
    }
    for (const auto &entry : removed) {
        publish_event(entry.first, CP0_CPOS_KV_EVENT_REMOVE, entry.second, CP0_CPOS_KV_TYPE_NONE);
    }
}

extern "C" cp0_cpos_kv_subscription_t cp0_cpos_kv_subscribe(const char *key,
                                                             cp0_cpos_kv_listener_t listener,
                                                             void *user_data)
{
    if (listener == nullptr) return 0;
    if (key != nullptr && key[0] == '\0') return 0;
    const std::string event_key = key != nullptr ? std::string(key) : std::string();

    const cp0_cpos_kv_event_bus_t::Handle handle = cp0_cpos_kv_event_bus().appendListener(
        event_key, [listener, user_data](const cp0_cpos_kv_event_t &event) { listener(&event, user_data); });

    std::lock_guard<std::mutex> lock(g_cpos_kv_subscription_mutex);
    cp0_cpos_kv_subscription_t id = 0;
    do {
        id = g_cpos_kv_next_subscription++;
    } while (id == 0);
    g_cpos_kv_c_subscriptions.emplace(id, kv_c_subscription{event_key, handle});
    return id;
}

extern "C" int cp0_cpos_kv_unsubscribe(cp0_cpos_kv_subscription_t subscription)
{
    if (subscription == 0) return 0;
    kv_c_subscription record;
    {
        std::lock_guard<std::mutex> lock(g_cpos_kv_subscription_mutex);
        const auto found = g_cpos_kv_c_subscriptions.find(subscription);
        if (found == g_cpos_kv_c_subscriptions.end()) return 0;
        record = found->second;
        g_cpos_kv_c_subscriptions.erase(found);
    }
    return cp0_cpos_kv_event_bus().removeListener(record.event_key, record.handle) ? 1 : 0;
}
