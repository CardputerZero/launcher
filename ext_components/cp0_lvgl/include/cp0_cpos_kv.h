/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Global runtime key-value database for cp0_lvgl.
 *
 * The database lives in cp0_cpos_kv.cpp as a single process-wide hash map
 * (std::unordered_map<std::string, any>, backed by anyany's `any`), so every
 * key keeps a typed value and is reachable from any module through the C ABI
 * below.  All functions are thread-safe; the map and its mutex are private to
 * cp0_cpos_kv.cpp.
 *
 * Keys are non-empty strings.  Dotted keys such as "wifi.ssid" are recommended
 * for structured data, but the database itself treats them as plain strings.
 * `set_*` is an upsert: it adds a new key or replaces an existing value (and
 * its type).  The C ABI exposes bool, signed 64-bit integer, double and string
 * values; values of other C++ types can live in the map internally, and are
 * reported as CP0_CPOS_KV_TYPE_OTHER by cp0_cpos_kv_type().
 *
 * Example:
 *   cp0_cpos_kv_set_int("brightness", 80);
 *   cp0_cpos_kv_set_str("wifi.ssid", "lab");
 *   const int brightness = cp0_cpos_kv_get_int("brightness", 50);
 *   char ssid[32];
 *   if (cp0_cpos_kv_get_str("wifi.ssid", "", ssid, sizeof(ssid)) == 0) {
 *       ...
 *   }
 *
 * Change notifications: successful writes, removals and clears also publish to
 * a process-wide eventpp EventDispatcher keyed by the changed KV key.  Stored
 * values stay plain `any`; the per-key publishers live in that bus, not in the
 * map value.  C callers subscribe through cp0_cpos_kv_subscribe() /
 * cp0_cpos_kv_unsubscribe(); C++ callers can use the same bus via
 * cp0_cpos_kv_event_bus().
 */

typedef enum cp0_cpos_kv_value_type {
    CP0_CPOS_KV_TYPE_NONE = 0,   /* key is not present */
    CP0_CPOS_KV_TYPE_BOOL = 1,   /* stored as bool */
    CP0_CPOS_KV_TYPE_INT = 2,    /* stored as int64_t */
    CP0_CPOS_KV_TYPE_DOUBLE = 3, /* stored as double */
    CP0_CPOS_KV_TYPE_STRING = 4, /* stored as std::string */
    CP0_CPOS_KV_TYPE_OTHER = 5,  /* other C++ type held by anyany */
} cp0_cpos_kv_type_t;

/* ---- create / update (upsert) ------------------------------------------- */

/* Store an integer value.  `set_int` is the convenience int entry point;
 * `set_int64` stores the full signed 64-bit value. */
int cp0_cpos_kv_set_int(const char *key, int value);
int cp0_cpos_kv_set_int64(const char *key, int64_t value);

/* Store a double value. */
int cp0_cpos_kv_set_double(const char *key, double value);

/* Store a bool value; zero is false and every non-zero value is true. */
int cp0_cpos_kv_set_bool(const char *key, int value);

/* Store a string value.  `value` must not be NULL; use "" for an empty string. */
int cp0_cpos_kv_set_str(const char *key, const char *value);

/* All set_* functions return 1 on success and 0 for invalid arguments
 * (NULL/empty key, NULL string value). */

/* ---- query --------------------------------------------------------------- */

/* 1 when the key exists, 0 otherwise. */
int cp0_cpos_kv_has(const char *key);

/* Type of the stored value, CP0_CPOS_KV_TYPE_NONE when the key is absent. */
cp0_cpos_kv_type_t cp0_cpos_kv_type(const char *key);

/* Number of keys currently stored. */
size_t cp0_cpos_kv_count(void);

/* Read a scalar value; return `fallback` when the key is missing or its stored
 * type is incompatible.  `get_double` also accepts an integer value, and
 * `get_int` / `get_int64` return `fallback` when the stored integer does not
 * fit in the requested type. */
int cp0_cpos_kv_get_int(const char *key, int fallback);
int64_t cp0_cpos_kv_get_int64(const char *key, int64_t fallback);
double cp0_cpos_kv_get_double(const char *key, double fallback);
int cp0_cpos_kv_get_bool(const char *key, int fallback);

/* Copy a string value into `out` (always NUL terminated when out_size > 0).
 * Returns 0 on success.  Returns -1 when the key is missing, its value is not
 * a string, the arguments are invalid (out is NULL or out_size <= 0), or the
 * buffer is too small; in the missing/mismatch cases `fallback` (or "" when
 * fallback is NULL) is written instead, and a truncated value is written when
 * the buffer is too small. */
int cp0_cpos_kv_get_str(const char *key, const char *fallback, char *out, int out_size);

/* ---- delete -------------------------------------------------------------- */

/* Remove a key.  Returns 1 when a key was removed, 0 when it was absent or the
 * key is invalid. */
int cp0_cpos_kv_remove(const char *key);

/* Remove every key from the database. */
void cp0_cpos_kv_clear(void);

/* ---- change notifications ------------------------------------------------- */

/* Kind of change carried by cp0_cpos_kv_event_t::type. */
typedef enum cp0_cpos_kv_event_type {
    CP0_CPOS_KV_EVENT_SET = 1,    /* key was created, or its value/type was replaced */
    CP0_CPOS_KV_EVENT_REMOVE = 2, /* key was removed (single remove or clear) */
} cp0_cpos_kv_event_type_t;

/*
 * Payload passed to change listeners.  `key` and the event itself are valid
 * only for the duration of the listener call; copy them if they must outlive
 * it.  The event describes the change but does not carry a value snapshot:
 * read the current value through cp0_cpos_kv_get_*() / has() / type().  Under
 * concurrent writes a listener may therefore observe a newer value than the
 * change it was notified about.
 */
typedef struct cp0_cpos_kv_event {
    const char *key;                   /* affected key; never NULL */
    cp0_cpos_kv_event_type_t type;     /* SET or REMOVE */
    cp0_cpos_kv_type_t previous_type;  /* type before the change; NONE if absent */
    cp0_cpos_kv_type_t current_type;   /* type after the change; NONE on REMOVE */
} cp0_cpos_kv_event_t;

/* Listener invoked synchronously on the thread that changed the database. */
typedef void (*cp0_cpos_kv_listener_t)(const cp0_cpos_kv_event_t *event, void *user_data);

typedef uint64_t cp0_cpos_kv_subscription_t;

/*
 * Subscribe to changes of one key, or to every key when `key` is NULL.
 * Returns a non-zero subscription id, or 0 for invalid arguments (NULL
 * listener, or an empty non-NULL key).  Listeners for the changed key run
 * before wildcard listeners; both run after the store lock is released, so a
 * listener may call any cp0_cpos_kv_* function, including set/remove and
 * subscribe/unsubscribe.  Listener exceptions are caught and discarded per
 * listener so a throwing listener cannot break the write or skip the remaining
 * listeners.  Subscribe before reading the initial state to avoid missing a
 * change.
 */
cp0_cpos_kv_subscription_t cp0_cpos_kv_subscribe(const char *key,
                                                 cp0_cpos_kv_listener_t listener,
                                                 void *user_data);

/* Cancel a subscription.  Returns 1 when removed, 0 for an unknown id. */
int cp0_cpos_kv_unsubscribe(cp0_cpos_kv_subscription_t subscription);

#ifdef __cplusplus
}

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include "any.h"
#include "eventpp/eventdispatcher.h"

/*
 * C++ extension: store and retrieve arbitrary copyable C++ values through
 * anyany's `any`.  Keys share the same database as the C ABI above; such
 * values are reported as CP0_CPOS_KV_TYPE_OTHER by cp0_cpos_kv_type() and are
 * ignored by the scalar getters.  An empty `any` is rejected by set_any().
 * Note: the current anyany headers declare `constexpr any() noexcept` without
 * an inline definition, so avoid default-constructing `any`; initialize it
 * from a value, or prefer cp0_cpos_kv_get_value<T>().
 */
/* Returns 1 on success, 0 for an invalid key or an empty any. */
int cp0_cpos_kv_set_any(const char *key, const any &value);
/* Returns true and overwrites `out` when the key exists. */
bool cp0_cpos_kv_get_any(const char *key, any &out);

/* Convenience helper: copy the stored value into `out` when its exact C++
 * type matches T.  Returns false when the key is missing or holds another
 * type. */
template <typename T>
bool cp0_cpos_kv_get_value(const char *key, T &out)
{
    any value = int64_t{0};
    if (!cp0_cpos_kv_get_any(key, value)) return false;
    const T *found = any_cast<T>(&value);
    if (found == nullptr) return false;
    out = *found;
    return true;
}

/*
 * Change-notification bus.
 *
 * Thin thread-safe front over an eventpp EventDispatcher keyed by the changed
 * KV key (Event is std::string); listeners receive the cp0_cpos_kv_event_t
 * payload.  Publishing happens synchronously from the thread that changed the
 * database, after the store lock is released, with exact-key listeners before
 * wildcard listeners.
 *
 * The empty-string event key "" is the wildcard for every key and can never be
 * a KV key (KV keys are non-empty).  cp0_cpos_kv_subscribe(NULL, ...) attaches
 * to that same wildcard channel; a non-NULL C subscription uses its key.
 *
 * Delivery snapshots the exact-key and wildcard listeners under an internal
 * mutex and then invokes them after releasing the lock.  A listener may
 * therefore call any cp0_cpos_kv_* function (including another write or
 * subscribe/unsubscribe), concurrent subscribe/unsubscribe cannot race with
 * delivery, and a listener blocked on another thread cannot deadlock with a
 * writer.  A listener added during a publish starts with the next publish; one
 * removed before its turn is skipped; an invocation already in flight is not
 * waited for.  Listener exceptions are caught per listener so the remaining
 * listeners still run.  The event map uses std::map to keep listener-list
 * addresses stable, and the eventpp dispatcher runs single-threaded because
 * this class serialises all access to it.
 *
 * Example:
 *   auto &bus = cp0_cpos_kv_event_bus();
 *   auto handle = bus.appendListener("brightness", [](const cp0_cpos_kv_event_t &event) {
 *       if (event.type == CP0_CPOS_KV_EVENT_SET) {
 *           const int brightness = cp0_cpos_kv_get_int("brightness", 0);
 *           ...
 *       }
 *   });
 *   ...
 *   bus.removeListener("brightness", handle);
 */
struct cp0_cpos_kv_event_policies {
    template <typename Event, typename CallbackList>
    using Map = std::map<Event, CallbackList>;
    using Threading = eventpp::SingleThreading;
};

class cp0_cpos_kv_event_bus_t {
private:
    using dispatcher_type =
        eventpp::EventDispatcher<std::string, void(const cp0_cpos_kv_event_t &), cp0_cpos_kv_event_policies>;
    struct listener_state {
        std::atomic<bool> active{true};
        std::function<void(const cp0_cpos_kv_event_t &)> callback;
    };

public:
    using Callback = std::function<void(const cp0_cpos_kv_event_t &)>;

    /* Opaque listener handle; false when empty/default constructed. */
    class Handle {
    public:
        Handle() = default;
        explicit operator bool() const noexcept { return static_cast<bool>(internal_); }

    private:
        friend class cp0_cpos_kv_event_bus_t;
        Handle(dispatcher_type::Handle internal, std::shared_ptr<listener_state> state)
            : internal_(std::move(internal)), state_(std::move(state))
        {
        }
        dispatcher_type::Handle internal_;
        std::shared_ptr<listener_state> state_;
    };

    /* Register a listener for one event key, or for "" (all keys). */
    Handle appendListener(const std::string &event, Callback callback);
    /* Remove a listener; false when it was already removed or belongs to
     * another event or bus. */
    bool removeListener(const std::string &event, Handle handle);
    bool hasAnyListener(const std::string &event) const;

    /* Publish one KV change to the exact-key listeners and then to the
     * wildcard listeners.  Used by the KV setters; public for tests. */
    void publish(const std::string &key, const cp0_cpos_kv_event_t &event_data);

private:
    mutable std::mutex mutex_;
    dispatcher_type dispatcher_;
};

/* Process-wide event bus shared by the C ABI and C++ listeners. */
cp0_cpos_kv_event_bus_t &cp0_cpos_kv_event_bus();
#endif
