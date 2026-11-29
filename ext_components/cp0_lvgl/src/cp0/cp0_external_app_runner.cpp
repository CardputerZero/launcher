/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_external_app_runner.hpp"

#include "cp0_esc_exit_policy.hpp"
#include "cp0_esc_state.h"
#include "../cp0_external_process_group.hpp"
#include "cp0_process_commands.hpp"
#include "cp0_lvgl_app.h"
#include "hal_lvgl_bsp.h"
#include "../cp0_sync_signal.hpp"

#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#if !defined(_WIN32)
#include <fcntl.h>
#include <linux/input.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

extern "C" void __attribute__((weak)) keyboard_pause(void) {}
extern "C" void __attribute__((weak)) keyboard_resume(void) {}
extern "C" void __attribute__((weak)) ui_external_esc_hint(int visible) { (void)visible; }

namespace cp0_external_app_runner {
namespace {

const char *keyboard_device()
{
    const char *configured = std::getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
    return configured ? configured : "/dev/input/by-path/platform-3f804000.i2c-event";
}

std::uint64_t monotonic_ms()
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

} // namespace

#if !defined(_WIN32)
namespace {

/* ---- app-idle backlight staging ------------------------------------------
 * The LVGL thread blocks inside ExecBlocking for the whole app lifetime, so
 * the launcher's own screensaver cannot run while a child owns the screen.
 * This supervision loop is the only launcher-side code that stays alive, so
 * it carries the idle staging: after the configured dark_time with no key
 * activity and no audio rendering, the backlight goes dark.  Stage 1 only -
 * deep sleep stays launcher-home-only, because the keyboard queue drops
 * events while an app is foreground, so a deep-sleeping launcher could never
 * be woken by a key.  Audio actually rendering (radio/music/TV through the
 * app) suppresses the staging entirely so the panel stays on for the
 * session, and any key press lights the panel back up. */

constexpr std::uint64_t kSinkProbePeriodMs = 5000;

constexpr const char *kBacklightBrightness = "/sys/class/backlight/backlight/brightness";
constexpr const char *kBacklightMax = "/sys/class/backlight/backlight/max_brightness";

int read_int_sysfile(const char *path, int fallback)
{
    FILE *f = std::fopen(path, "r");
    if (!f) return fallback;
    int value = fallback;
    if (std::fscanf(f, "%d", &value) != 1) value = fallback;
    std::fclose(f);
    return value;
}

int backlight_read_raw()
{
    return read_int_sysfile(kBacklightBrightness, -1);
}

int backlight_write_raw(int val)
{
    if (val < 0) val = 0;
    const int maximum = read_int_sysfile(kBacklightMax, 100);
    if (val > maximum) val = maximum;
    FILE *f = std::fopen(kBacklightBrightness, "w");
    if (!f) return -1;
    const int written = std::fprintf(f, "%d", val);
    const int close_result = std::fclose(f);
    return written > 0 && close_result == 0 ? val : -1;
}

/* One pactl spawn scanned for a sink that is actively rendering; this is the
 * "radio/music/TV is playing" signal.  A failed probe counts as idle, so the
 * staging still applies when no mixer can be reached. */
bool any_sink_rendering()
{
    FILE *probe = ::popen("pactl list sinks 2>/dev/null", "r");
    if (!probe) return false;
    char line[256] = {};
    bool rendering = false;
    while (std::fgets(line, sizeof(line), probe) != nullptr) {
        if (std::strstr(line, "State: RUNNING") != nullptr) {
            rendering = true;
            break;
        }
    }
    ::pclose(probe);
    return rendering;
}

/* dark_time drives the screen-off staging on the launcher home; the same
 * whitelist (0/10/30/60/300, 0 = disabled) applies here.  The config service
 * is mutex-guarded, so reading it from this supervision thread is safe. */
int app_dark_time_seconds()
{
    constexpr int kDefaultSeconds = 30;
    int value = kDefaultSeconds;
    try {
        cp0::signal::invoke_noexcept([&] {
            cp0_signal_config_api({"GetInt", "dark_time", std::to_string(kDefaultSeconds)},
                                  [&](int code, std::string data) {
                                      if (code != 0) return;
                                      int parsed = 0;
                                      const char *begin = data.data();
                                      const char *end = begin + data.size();
                                      const auto result = std::from_chars(begin, end, parsed);
                                      if (result.ec == std::errc{} && result.ptr == end &&
                                          (parsed == 0 || parsed == 10 || parsed == 30 ||
                                           parsed == 60 || parsed == 300))
                                          value = parsed;
                                  });
        });
    } catch (...) {
    }
    return value;
}

} // namespace
#endif

int run(const char *command, bool keep_root)
{
#if defined(_WIN32)
    (void)command;
    (void)keep_root;
    return -1;
#else
    keyboard_pause();
    const bool subreaper = cp0_process_group::enable_subreaper();

    const int keyboard_fd = open(keyboard_device(), O_RDONLY | O_NONBLOCK);
    if (keyboard_fd < 0) {
        std::perror("[cp0] open evdev");
        keyboard_resume();
        return -1;
    }
    std::printf("[cp0] Opened evdev %s (no EVIOCGRAB; shared with child)\n", keyboard_device());
    std::fflush(stdout);

    const pid_t pid = fork();
    if (pid < 0) {
        close(keyboard_fd);
        keyboard_resume();
        return -1;
    }
    if (pid == 0) {
        close(keyboard_fd);
        setpgid(0, 0);
        if (keep_root)
            execlp("/bin/sh", "sh", "-c", command, static_cast<char *>(nullptr));
        else
            cp0_process_commands::exec_shell_as_configured_user(command);
        _exit(127);
    }

    setpgid(pid, pid);
    std::fprintf(stderr,
                 "[process] external app leader=%d pgid=%d subreaper=%d\n",
                 static_cast<int>(pid),
                 static_cast<int>(pid),
                 subreaper ? 1 : 0);

    cp0_esc_exit_policy::StateMachine esc_policy;
    bool leader_reaped = false;
    int status = 0;

    const int dark_time_seconds = app_dark_time_seconds();
    const bool staging_enabled = dark_time_seconds > 0;
    std::uint64_t last_activity_ms = monotonic_ms();
    std::uint64_t last_probe_ms = 0;
    bool staged = false;
    int staged_prev_raw = -1;
    auto restore_stage = [&]() {
        if (!staged) return;
        if (staged_prev_raw > 0) (void)backlight_write_raw(staged_prev_raw);
        staged = false;
        staged_prev_raw = -1;
        (void)cp0_status_led_restore();
    };

    while (true) {
        cp0_process_group::reap_available(pid, pid, status, leader_reaped);
        if (!cp0_process_group::exists(pid)) break;

        struct input_event event;
        while (read(keyboard_fd, &event, sizeof(event)) == static_cast<ssize_t>(sizeof(event))) {
            if (event.type == EV_KEY) {
                if (event.code == KEY_ESC) {
                    if (event.value == 1)
                        cp0_esc_state_write(1);
                    else if (event.value == 0)
                        cp0_esc_state_write(0);
                }
                if (event.value == 1) {
                    last_activity_ms = monotonic_ms();
                    restore_stage();
                }
            }
        }

        const bool esc_now = cp0_esc_state_read() != 0;
        const auto decision = esc_policy.update(monotonic_ms(), esc_now);
        if (decision.show_hint) ui_external_esc_hint(1);
        if (decision.hide_hint) ui_external_esc_hint(0);
        if (decision.send_terminate) {
            std::fprintf(stderr, "[process] ESC timeout: SIGTERM pgid=%d\n", static_cast<int>(pid));
            killpg(pid, SIGTERM);
        }
        if (decision.send_kill) {
            std::fprintf(stderr, "[process] grace timeout: SIGKILL pgid=%d\n", static_cast<int>(pid));
            killpg(pid, SIGKILL);
        }

        if (staging_enabled) {
            const std::uint64_t now_ms = monotonic_ms();
            if (now_ms - last_probe_ms >= kSinkProbePeriodMs) {
                last_probe_ms = now_ms;
                if (any_sink_rendering()) {
                    /* Radio/music/TV rendering: media suppresses the sleep
                     * staging, so the panel stays on for the whole session. */
                    last_activity_ms = now_ms;
                    restore_stage();
                } else if (!staged &&
                           now_ms - last_activity_ms >=
                               static_cast<std::uint64_t>(dark_time_seconds) * 1000ULL) {
                    const int previous = backlight_read_raw();
                    if (previous > 0 && backlight_write_raw(0) == 0) {
                        staged_prev_raw = previous;
                        staged = true;
                        (void)cp0_status_led_suspend();
                    }
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    restore_stage();
    if (esc_policy.finish().hide_hint) ui_external_esc_hint(0);
    cp0_process_group::reap_available(pid, pid, status, leader_reaped);
    std::fprintf(stderr,
                 "[process] external app group drained pgid=%d leader_reaped=%d\n",
                 static_cast<int>(pid),
                 leader_reaped ? 1 : 0);
    close(keyboard_fd);
    keyboard_resume();
    cp0_esc_state_reset();
    std::printf("[cp0] Returned to launcher\n");
    std::fflush(stdout);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

} // namespace cp0_external_app_runner
