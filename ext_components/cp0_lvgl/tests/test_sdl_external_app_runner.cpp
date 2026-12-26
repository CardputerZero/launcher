/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/sdl/sdl_external_app_runner.hpp"
#include "cp0_esc_state.h"

#include <chrono>

namespace {
int hint_shown = 0;
int hint_hidden = 0;
std::chrono::steady_clock::time_point hint_shown_at;
}

extern "C" void ui_external_esc_hint(int visible)
{
    if (visible) {
        ++hint_shown;
        hint_shown_at = std::chrono::steady_clock::now();
    } else {
        ++hint_hidden;
    }
}

TEST_CASE("sdl_external_app_runner runs external app command, esc hint and termination policy")
{
    CHECK(sdl_external_app_runner::run("exit 7") == 7);

    cp0_esc_state_write(1);
    const auto start = std::chrono::steady_clock::now();
    CHECK(sdl_external_app_runner::run("trap '' TERM; while :; do sleep 1; done") == -1);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    CHECK(elapsed >= std::chrono::seconds(6));
    CHECK(elapsed < std::chrono::seconds(9));
    const auto hint_delay = hint_shown_at - start;
    CHECK(hint_shown == 1);
    CHECK(hint_hidden == 1);
    CHECK(hint_delay >= std::chrono::milliseconds(500));
    CHECK(hint_delay < std::chrono::milliseconds(800));
    CHECK(cp0_esc_state_read() == 0);
}
