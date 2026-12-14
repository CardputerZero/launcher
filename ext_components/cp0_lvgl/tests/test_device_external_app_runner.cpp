// SPDX-License-Identifier: MIT
#include "../include/cp0_esc_state.h"
#include "../src/cp0/cp0_external_app_runner.hpp"
#include "../src/cp0/cp0_process_commands.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <string>
#include <thread>
#include <unistd.h>

namespace cp0_process_commands {
void exec_shell_as_configured_user(const char *) { std::abort(); }
}

namespace {
std::atomic<long long> g_hint_ns{0};
long long now_ns()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
}

extern "C" void ui_external_esc_hint(int visible)
{
    if (visible) g_hint_ns.store(now_ns());
}

int main()
{
    // No keyboard events: both a direct exit and a later orphan exit must wake the runner.
    alarm(25);
    int keys[2];
    assert(pipe2(keys, O_CLOEXEC) == 0);
    const std::string keyboard = "/proc/self/fd/" + std::to_string(keys[0]);
    assert(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", keyboard.c_str(), 1) == 0);
    assert(cp0_external_app_runner::run("exit 17", true) == 17);

    int marker[2];
    assert(pipe(marker) == 0);
    const std::string command = "(sleep 0.2; printf x > /proc/self/fd/" + std::to_string(marker[1]) + ") & exit 7";
    assert(cp0_external_app_runner::run(command.c_str(), true) == 7);
    pollfd ready{marker[0], POLLIN, 0};
    assert(poll(&ready, 1, 0) == 1 && (ready.revents & POLLIN));
    char byte;
    assert(read(marker[0], &byte, 1) == 1);
    std::thread press([&] {
        // The new app signals after setting its TERM disposition.
        assert(read(marker[0], &byte, 1) == 1);
        input_event esc{};
        esc.type = EV_KEY;
        esc.code = KEY_ESC;
        esc.value = 1;
        assert(write(keys[1], &esc, sizeof(esc)) == sizeof(esc));
    });
    const auto before = std::chrono::steady_clock::now();
    const std::string ignore_term = "trap '' TERM; printf R > /proc/self/fd/" +
        std::to_string(marker[1]) + "; exec sleep 60";
    assert(cp0_external_app_runner::run(ignore_term.c_str(), true) == -1);
    press.join();
    const auto held = std::chrono::steady_clock::now() - before;
    assert(held >= std::chrono::seconds(6) && held < std::chrono::seconds(10));

    // ESC forwarded only through cp0_esc_state (no keyboard-fd event): the
    // runner must see it within 100 ms and apply the 500 ms hint / 3 s policy.
    cp0_esc_state_reset();
    g_hint_ns.store(0);
    int keys2[2];
    assert(pipe2(keys2, O_CLOEXEC) == 0);
    const std::string keyboard2 = "/proc/self/fd/" + std::to_string(keys2[0]);
    assert(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", keyboard2.c_str(), 1) == 0);
    int marker2[2];
    assert(pipe(marker2) == 0);
    const std::string ignore_term2 = "trap '' TERM; printf R > /proc/self/fd/" +
        std::to_string(marker2[1]) + "; exec sleep 60";
    std::atomic<long long> written_ns{0};
    std::thread forward([&] {
        char byte2;
        assert(read(marker2[0], &byte2, 1) == 1);
        written_ns.store(now_ns());
        cp0_esc_state_write(1);
    });
    const auto before2 = std::chrono::steady_clock::now();
    assert(cp0_external_app_runner::run(ignore_term2.c_str(), true) == -1);
    forward.join();
    const auto held2 = std::chrono::steady_clock::now() - before2;
    const long long hint_ns = g_hint_ns.load();
    const long long wrote_ns = written_ns.load();
    assert(hint_ns > wrote_ns && hint_ns - wrote_ns < 800000000LL);
    assert(held2 >= std::chrono::seconds(5) && held2 < std::chrono::milliseconds(6800));
    close(marker2[0]);
    close(marker2[1]);
    close(keys2[0]);
    close(keys2[1]);
    close(marker[0]);
    close(marker[1]);
    close(keys[0]);
    close(keys[1]);
}
