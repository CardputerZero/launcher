/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_cpos_kv.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Sample {
    int id;
    std::string name;
};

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

    /* ---------- concurrent access smoke test ---------- */
    constexpr int kThreads = 4;
    constexpr int kPerThread = 100;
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
    cp0_cpos_kv_clear();
    assert(cp0_cpos_kv_count() == 0);

    return 0;
}
