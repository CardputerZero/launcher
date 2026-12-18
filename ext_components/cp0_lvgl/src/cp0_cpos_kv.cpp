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

namespace {

/* Process-wide runtime KV database.  The map and its lock live here; callers
 * only see the C ABI declared in cp0_cpos_kv.h. */
std::mutex g_cpos_kv_mutex;
std::unordered_map<std::string, any> g_cpos_kv_store;

/* NOTE: anyany's header declares `constexpr any() noexcept;` but only any.cpp
 * defines it, so default-constructing an `any` in this translation unit does
 * not link.  Keep using insert_or_assign/emplace with an explicitly built value
 * and avoid map::operator[] or default-constructed any values. */

bool valid_key(const char *key)
{
    return key != nullptr && key[0] != '\0';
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

} // namespace

int cp0_cpos_kv_set_any(const char *key, const any &value)
{
    if (!valid_key(key) || !value.has_value()) return 0;
    /* Copy into a local first: passing a const any& straight to
     * unordered_map::insert_or_assign trips anyany's constructor overload
     * SFINAE on libstdc++ tuple internals. */
    any stored(value);
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    g_cpos_kv_store.insert_or_assign(std::string(key), std::move(stored));
    return 1;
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
    if (!valid_key(key)) return 0;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    g_cpos_kv_store.insert_or_assign(std::string(key), any(static_cast<int64_t>(value)));
    return 1;
}

extern "C" int cp0_cpos_kv_set_double(const char *key, double value)
{
    if (!valid_key(key)) return 0;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    g_cpos_kv_store.insert_or_assign(std::string(key), any(static_cast<double>(value)));
    return 1;
}

extern "C" int cp0_cpos_kv_set_bool(const char *key, int value)
{
    if (!valid_key(key)) return 0;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    g_cpos_kv_store.insert_or_assign(std::string(key), any(value != 0));
    return 1;
}

extern "C" int cp0_cpos_kv_set_str(const char *key, const char *value)
{
    if (!valid_key(key) || value == nullptr) return 0;
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    g_cpos_kv_store.insert_or_assign(std::string(key), any(std::string(value)));
    return 1;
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
    const any &value = found->second;
    if (any_cast<bool>(&value) != nullptr) return CP0_CPOS_KV_TYPE_BOOL;
    if (any_cast<int64_t>(&value) != nullptr) return CP0_CPOS_KV_TYPE_INT;
    if (any_cast<double>(&value) != nullptr) return CP0_CPOS_KV_TYPE_DOUBLE;
    if (any_cast<std::string>(&value) != nullptr) return CP0_CPOS_KV_TYPE_STRING;
    return CP0_CPOS_KV_TYPE_OTHER;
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
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    return g_cpos_kv_store.erase(key) > 0 ? 1 : 0;
}

extern "C" void cp0_cpos_kv_clear(void)
{
    std::lock_guard<std::mutex> lock(g_cpos_kv_mutex);
    g_cpos_kv_store.clear();
}
