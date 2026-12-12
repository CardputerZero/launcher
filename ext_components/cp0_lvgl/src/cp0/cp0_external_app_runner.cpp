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

/* One pactl spawn collects the sinks in the RUNNING state; for each one a
 * short pw-record capture of the sink monitor (via stream.capture.sink)
 * measures the real output energy.  SDL and pygame keep their mixers open
 * forever and pump digital silence, which holds a sink in RUNNING without
 * any audible media, so only energy counts as "playing".  A failed capture
 * (no bytes at all) falls back to treating the sink as playing, so a broken
 * probe can never sleep the panel in the middle of real media. */

constexpr int kAudioPeakThreshold = 200;
constexpr int kMaxProbeSinks = 3;

int monitor_peak(const char *sink_name)
{
    char command[320];
    std::snprintf(command, sizeof(command),
                  "timeout 0.45 pw-record -a -P \"stream.capture.sink=true\" "
                  "--target '%s' --rate 16000 --channels 1 --format s16 - 2>/dev/null",
                  sink_name);
    FILE *capture = ::popen(command, "r");
    if (!capture) return -1;
    int peak = 0;
    std::size_t bytes = 0;
    for (;;) {
        unsigned char sample[2] = {};
        const std::size_t got = std::fread(sample, 1, 2, capture);
        if (got < 2) {
            bytes += got;
            break;
        }
        bytes += 2;
        const auto value = static_cast<std::int16_t>(
            static_cast<std::uint16_t>(sample[0]) |
            (static_cast<std::uint16_t>(sample[1]) << 8));
        const int magnitude = value < 0 ? -static_cast<int>(value) : value;
        if (magnitude > peak) peak = magnitude;
    }
    ::pclose(capture);
    if (bytes == 0) return -1;
    return peak;
}

bool any_media_rendering()
{
    bool playing = false;
    FILE *sinks = ::popen("pactl list sinks 2>/dev/null", "r");
    if (!sinks) return false;
    char line[256] = {};
    bool sink_running = false;
    int probed = 0;
    while (probed < kMaxProbeSinks && std::fgets(line, sizeof(line), sinks) != nullptr) {
        if (std::strstr(line, "State: ") != nullptr) {
            sink_running = std::strstr(line, "RUNNING") != nullptr;
        } else if (sink_running && std::strstr(line, "Name: ") != nullptr) {
            sink_running = false;
            const char *value = std::strchr(line, ':');
            if (!value) continue;
            ++value;
            while (*value == ' ' || *value == '\t') ++value;
            std::size_t len = std::strlen(value);
            while (len > 0 && (value[len - 1] == '\n' || value[len - 1] == '\r'))
                --len;
            if (len == 0 || len >= 128) continue;
            char sink_name[128];
            std::snprintf(sink_name, sizeof(sink_name), "%.*s", static_cast<int>(len), value);
            ++probed;
            const int peak = monitor_peak(sink_name);
            if (peak < 0 || peak >= kAudioPeakThreshold) {
                playing = true;
                break;
            }
        }
    }
    ::pclose(sinks);
    return playing;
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

/* Wi-Fi power save amplifies the stall: with PSM on, the radio's periodic
 * naps stall the streaming TCP fetch long enough that ffplay's reconnect
 * kicks in (up to 5 s of audible gap through a Bluetooth speaker), and the
 * busy 2.4 GHz coexistence between the Wi-Fi side and the Bluetooth side of
 * the same CYW4343 combo adds transport pressure.  While media actually
 * renders, the fetch traffic keeps the radio awake anyway, so PSM saves
 * nothing but costs the stalls - drop it for the playback period and
 * restore it once idle.  The image ships a narrow sudoers rule allowing
 * exactly these two commands (see etc/sudoers.d/applaunch-wifi-psm); when
 * the rule is missing the call fails silently and PSM simply stays on. */
void wifi_power_save_set(bool enable)
{
    /* iw wants the on/off keywords, not 0/1. */
    std::system(enable
                    ? "sudo -n /usr/sbin/iw dev wlan0 set power_save on >/dev/null 2>&1"
                    : "sudo -n /usr/sbin/iw dev wlan0 set power_save off >/dev/null 2>&1");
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
    bool wifi_psm_off = false;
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

        /* The media probe drives both the staging and the Wi-Fi PSM toggle,
         * so it runs even when the dim staging is disabled (dark_time = 0):
         * streaming radio/music must keep the stall-free PSM-off period
         * regardless of whether the panel is allowed to go dark. */
        {
            const std::uint64_t now_ms = monotonic_ms();
            if (now_ms - last_probe_ms >= kSinkProbePeriodMs) {
                last_probe_ms = now_ms;
                if (any_media_rendering()) {
                    /* Radio/music/TV actually audible: media suppresses the
                     * sleep staging, so the panel stays on for the session. */
                    last_activity_ms = now_ms;
                    restore_stage();
                    if (!wifi_psm_off) {
                        wifi_power_save_set(false);
                        wifi_psm_off = true;
                    }
                } else {
                    if (wifi_psm_off) {
                        wifi_power_save_set(true);
                        wifi_psm_off = false;
                    }
                    if (staging_enabled && !staged &&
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
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    restore_stage();
    /* The app left the media probe behind; never leave PSM off after it. */
    if (wifi_psm_off) {
        wifi_power_save_set(true);
        wifi_psm_off = false;
    }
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
