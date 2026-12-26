/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
// Forked children must keep the default signal dispositions: this test leaves
// the child paused while the watchdog exits it with its recovery exit code.
#define DOCTEST_CONFIG_NO_POSIX_SIGNALS
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/esc_ui_watchdog.h"

#include "keyboard_input.h"
#include "cp0_esc_state.h"

#include <chrono>
#include <sys/wait.h>
#include <unistd.h>

TEST_CASE("EscUiWatchdog exits with the recovery code after ESC is held for 3.5 seconds")
{
    const auto start = std::chrono::steady_clock::now();
    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        EscUiWatchdog watchdog;
        watchdog.start();
        watchdog.arm();
        cp0_esc_state_write(KBD_KEY_PRESSED);
        for (;;) pause();
    }

    int status = 0;
    CHECK(waitpid(pid, &status, 0) == pid);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    CHECK(WIFEXITED(status));
    CHECK(WEXITSTATUS(status) == 75);
    CHECK((elapsed >= std::chrono::milliseconds(3500)));
    CHECK((elapsed < std::chrono::milliseconds(4000)));
}
