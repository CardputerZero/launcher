// SPDX-License-Identifier: MIT
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"
#include "../include/cp0_esc_state.h"
#include "../src/cp0/cp0_external_app_runner.hpp"
#include "../src/cp0/cp0_process_commands.hpp"

#include <atomic>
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
std::atomic<long long> g_hide_ns{0};
std::atomic<int> g_hint_count{0};
std::atomic<int> g_keyboard_pause_count{0};
std::atomic<int> g_keyboard_resume_count{0};
long long now_ns()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
}

extern "C" void keyboard_pause(void)
{
    g_keyboard_pause_count.fetch_add(1);
}

extern "C" void keyboard_resume(void)
{
    g_keyboard_resume_count.fetch_add(1);
}

extern "C" void ui_external_esc_hint(int visible)
{
    if (visible) {
        g_hint_count.fetch_add(1);
        g_hint_ns.store(now_ns());
    } else {
        g_hide_ns.store(now_ns());
    }
}

TEST_CASE("device external app runner")
{
    {
        const char *old_device = std::getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
        const std::string saved = old_device ? old_device : "";
        REQUIRE(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/cp0-missing-keyboard", 1) == 0);
        const int pauses = g_keyboard_pause_count.load();
        const int resumes = g_keyboard_resume_count.load();
        CHECK(cp0_external_app_runner::run("exit 17", true) == 17);
        CHECK(g_keyboard_pause_count.load() == pauses + 1);
        CHECK(g_keyboard_resume_count.load() == resumes + 1);
        if (old_device)
            REQUIRE(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", saved.c_str(), 1) == 0);
        else
            REQUIRE(unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == 0);
    }

    {
        const char *old_app = std::getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
        const std::string saved_app = old_app ? old_app : "";
        const char *old_lv = std::getenv("LV_LINUX_KEYBOARD_DEVICE");
        const std::string saved_lv = old_lv ? old_lv : "";
        cp0_esc_state_reset();
        g_hint_ns.store(0);
        g_hint_count.store(0);
        int lv_keys[2];
        REQUIRE(pipe2(lv_keys, O_CLOEXEC) == 0);
        const std::string lv_path = "/proc/self/fd/" + std::to_string(lv_keys[0]);
        REQUIRE(unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == 0);
        REQUIRE(setenv("LV_LINUX_KEYBOARD_DEVICE", lv_path.c_str(), 1) == 0);
        CHECK(cp0_external_app_runner::run("exit 19", true) == 19);
        int marker_lv[2];
        REQUIRE(pipe(marker_lv) == 0);
        const std::string short_lv = "printf R > /proc/self/fd/" +
            std::to_string(marker_lv[1]) + "; exec sleep 2";
        std::thread press_lv([&] {
            char byte_lv;
            CHECK(read(marker_lv[0], &byte_lv, 1) == 1);
            input_event esc{};
            esc.type = EV_KEY;
            esc.code = KEY_ESC;
            esc.value = 1;
            CHECK(write(lv_keys[1], &esc, sizeof(esc)) == sizeof(esc));
        });
        CHECK(cp0_external_app_runner::run(short_lv.c_str(), true) == 0);
        press_lv.join();
        CHECK(g_hint_count.load() >= 1);
        close(marker_lv[0]);
        close(marker_lv[1]);
        close(lv_keys[0]);
        close(lv_keys[1]);
        if (old_app)
            REQUIRE(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", saved_app.c_str(), 1) == 0);
        else
            REQUIRE(unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == 0);
        if (old_lv)
            REQUIRE(setenv("LV_LINUX_KEYBOARD_DEVICE", saved_lv.c_str(), 1) == 0);
        else
            REQUIRE(unsetenv("LV_LINUX_KEYBOARD_DEVICE") == 0);
    }

    // No keyboard events: both a direct exit and a later orphan exit must wake the runner.
    alarm(25);
    int keys[2];
    REQUIRE(pipe2(keys, O_CLOEXEC) == 0);
    const std::string keyboard = "/proc/self/fd/" + std::to_string(keys[0]);
    REQUIRE(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", keyboard.c_str(), 1) == 0);
    CHECK(cp0_external_app_runner::run("exit 17", true) == 17);

    int marker[2];
    REQUIRE(pipe(marker) == 0);
    const std::string command = "(sleep 0.2; printf x > /proc/self/fd/" + std::to_string(marker[1]) + ") & exit 7";
    CHECK(cp0_external_app_runner::run(command.c_str(), true) == 7);
    pollfd ready{marker[0], POLLIN, 0};
    CHECK(poll(&ready, 1, 0) == 1);
    CHECK((ready.revents & POLLIN) != 0);
    char byte;
    REQUIRE(read(marker[0], &byte, 1) == 1);
    std::thread press([&] {
        // The new app signals after setting its TERM disposition.
        CHECK(read(marker[0], &byte, 1) == 1);
        input_event esc{};
        esc.type = EV_KEY;
        esc.code = KEY_ESC;
        esc.value = 1;
        CHECK(write(keys[1], &esc, sizeof(esc)) == sizeof(esc));
    });
    const auto before = std::chrono::steady_clock::now();
    const std::string ignore_term = "trap '' TERM; printf R > /proc/self/fd/" +
        std::to_string(marker[1]) + "; exec sleep 60";
    CHECK(cp0_external_app_runner::run(ignore_term.c_str(), true) == -1);
    press.join();
    const auto held = std::chrono::steady_clock::now() - before;
    CHECK(held >= std::chrono::seconds(6));
    CHECK(held < std::chrono::seconds(10));

    // ESC forwarded only through cp0_esc_state (no keyboard-fd event): the
    // runner must see it within 100 ms and apply the 500 ms hint / 3 s policy.
    cp0_esc_state_reset();
    g_hint_ns.store(0);
    int keys2[2];
    REQUIRE(pipe2(keys2, O_CLOEXEC) == 0);
    const std::string keyboard2 = "/proc/self/fd/" + std::to_string(keys2[0]);
    REQUIRE(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", keyboard2.c_str(), 1) == 0);
    int marker2[2];
    REQUIRE(pipe(marker2) == 0);
    const std::string ignore_term2 = "trap '' TERM; printf R > /proc/self/fd/" +
        std::to_string(marker2[1]) + "; exec sleep 60";
    std::atomic<long long> written_ns{0};
    std::thread forward([&] {
        char byte2;
        CHECK(read(marker2[0], &byte2, 1) == 1);
        written_ns.store(now_ns());
        cp0_esc_state_write(1);
    });
    const auto before2 = std::chrono::steady_clock::now();
    CHECK(cp0_external_app_runner::run(ignore_term2.c_str(), true) == -1);
    forward.join();
    const auto held2 = std::chrono::steady_clock::now() - before2;
    const long long hint_ns = g_hint_ns.load();
    const long long wrote_ns = written_ns.load();
    CHECK(hint_ns > wrote_ns);
    CHECK(hint_ns - wrote_ns < 1500000000LL);
    CHECK(held2 >= std::chrono::seconds(5));
    CHECK(held2 < std::chrono::seconds(8));
    close(marker2[0]);
    close(marker2[1]);
    close(keys2[0]);
    close(keys2[1]);

    // Forwarded ESC release and re-press: the hint must hide within 300 ms of
    // the release and reappear on the next press.
    cp0_esc_state_reset();
    g_hint_ns.store(0);
    g_hide_ns.store(0);
    g_hint_count.store(0);
    int keys3[2];
    REQUIRE(pipe2(keys3, O_CLOEXEC) == 0);
    const std::string keyboard3 = "/proc/self/fd/" + std::to_string(keys3[0]);
    REQUIRE(setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE", keyboard3.c_str(), 1) == 0);
    int marker3[2];
    REQUIRE(pipe(marker3) == 0);
    const std::string short_app = "printf R > /proc/self/fd/" + std::to_string(marker3[1]) +
        "; exec sleep 2";
    std::atomic<long long> release_ns{0};
    std::atomic<long long> first_hide_ns{0};
    std::thread sequence([&] {
        char byte3;
        CHECK(read(marker3[0], &byte3, 1) == 1);
        cp0_esc_state_write(1);
        for (int i = 0; i < 200 && g_hint_count.load() < 1; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(g_hint_count.load() >= 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        release_ns.store(now_ns());
        cp0_esc_state_write(0);
        for (int i = 0; i < 100; ++i) {
            const long long hidden = g_hide_ns.load();
            if (hidden >= release_ns.load()) {
                first_hide_ns.store(hidden);
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        cp0_esc_state_write(1);
        for (int i = 0; i < 100 && g_hint_count.load() < 2; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });
    CHECK(cp0_external_app_runner::run(short_app.c_str(), true) == 0);
    sequence.join();
    const long long hidden = first_hide_ns.load();
    const long long released = release_ns.load();
    CHECK(hidden >= released);
    CHECK(hidden - released < 600000000LL);
    CHECK(g_hint_count.load() >= 2);
    close(marker3[0]);
    close(marker3[1]);
    close(keys3[0]);
    close(keys3[1]);
    close(marker[0]);
    close(marker[1]);
    close(keys[0]);
    close(keys[1]);
}
