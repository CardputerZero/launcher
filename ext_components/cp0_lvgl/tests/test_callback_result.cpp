/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_callback_result.hpp"

#include <stdexcept>
#include <string>
#include <utility>

TEST_CASE("cp0_callback_result")
{
    int calls = 0;
    int code = 0;
    std::string data;
    cp0::CallbackResult result([&](int value, std::string text) {
        ++calls;
        code = value;
        data = std::move(text);
    });
    CHECK(!result.completed());
    CHECK(result.complete(7, "ready"));
    CHECK(result.completed());
    CHECK((calls == 1 && code == 7 && data == "ready"));
    CHECK(!result.complete(-1, "duplicate"));
    CHECK((calls == 1 && code == 7 && data == "ready"));

    cp0::CallbackResult throwing([](int, std::string) {
        throw std::runtime_error("callback failure");
    });
    CHECK(throwing.complete(0, "ok"));
    CHECK(throwing.completed());
    CHECK(!throwing.complete(-1, "retry"));

    cp0::CallbackResult empty({});
    CHECK(empty.complete(0, "ok"));
    CHECK(empty.completed());

    calls = 0;
    cp0::CallbackResult failed_operation([&](int value, std::string text) {
        ++calls;
        code = value;
        data = std::move(text);
    });
    failed_operation.guard(-1, "api failure", [] {
        throw std::runtime_error("backend failure");
    });
    CHECK((calls == 1 && code == -1 && data == "api failure"));

    cp0::CallbackResult completed_operation([&](int, std::string) { ++calls; });
    completed_operation.guard(-1, "must not retry", [&] {
        completed_operation.complete(0, "ok");
        throw std::runtime_error("after completion");
    });
    CHECK(calls == 2);
}
