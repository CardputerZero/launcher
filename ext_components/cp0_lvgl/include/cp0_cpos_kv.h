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

#ifdef __cplusplus
}

#include "any.h"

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
#endif
