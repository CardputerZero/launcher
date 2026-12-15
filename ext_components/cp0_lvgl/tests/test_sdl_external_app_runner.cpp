/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../src/sdl/sdl_external_app_runner.hpp"
#include "../src/cp0_ui_lock.hpp"
#include "cp0_esc_state.h"

#include <cassert>
#include <chrono>

#if defined(__linux__)
#include <cstdlib>
#include <string>
#include <unistd.h>
#endif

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

int main()
{
    assert(sdl_external_app_runner::run("exit 7") == 7);

#if defined(__linux__)
    {
        char dir_pattern[] = "/tmp/cp0-sdl-runner-lock.XXXXXX";
        char *dir = mkdtemp(dir_pattern);
        assert(dir);
        const std::string lock_path = std::string(dir) + "/screen.lock";
        cp0::ui_lock::ScreenToken token(lock_path);
        cp0::ui_lock::ActiveScreenTokenScope scope(token);
        assert(token.try_acquire() == cp0::ui_lock::Acquire::acquired);
        const std::string child_command = "flock -n '" + lock_path + "' true";
        assert(sdl_external_app_runner::run(child_command.c_str()) == 0);
        assert(token.owns());
        token.release();
        assert(unlink(lock_path.c_str()) == 0);
        assert(rmdir(dir) == 0);
    }
#endif

    cp0_esc_state_write(1);
    const auto start = std::chrono::steady_clock::now();
    assert(sdl_external_app_runner::run("trap '' TERM; while :; do sleep 1; done") == -1);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    assert(elapsed >= std::chrono::seconds(6));
    assert(elapsed < std::chrono::seconds(9));
    const auto hint_delay = hint_shown_at - start;
    assert(hint_shown == 1);
    assert(hint_hidden == 1);
    assert(hint_delay >= std::chrono::milliseconds(500));
    assert(hint_delay < std::chrono::milliseconds(800));
    assert(cp0_esc_state_read() == 0);
}
