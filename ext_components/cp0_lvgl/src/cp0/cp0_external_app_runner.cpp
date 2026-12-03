/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_external_app_runner.hpp"

#include "cp0_esc_exit_policy.hpp"
#include "cp0_esc_state.h"
#include "../cp0_app_switch_hotkey.hpp"
#include "../cp0_external_process_group.hpp"
#include "cp0_process_commands.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if !defined(_WIN32)
#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

extern "C" void __attribute__((weak)) keyboard_pause(void) {}
extern "C" int __attribute__((weak)) cp0_keyboard_vnimed_device(char *, size_t) { return 0; }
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

#if !defined(_WIN32)

// pgid -> framebuffer contents captured when the group was stopped.
std::mutex g_suspended_mutex;
std::map<pid_t, std::vector<unsigned char>> g_suspended;

const char *framebuffer_device()
{
    for (const char *name : {"APPLAUNCH_LINUX_FBDEV_DEVICE", "LV_LINUX_FBDEV_DEVICE"}) {
        const char *value = std::getenv(name);
        if (value && value[0]) return value;
    }
    return "/dev/fb0";
}

bool framebuffer_window(int fd, off_t &offset, size_t &length)
{
    fb_var_screeninfo var{};
    fb_fix_screeninfo fix{};
    if (ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0)
        return false;
    offset = static_cast<off_t>(var.yoffset) * fix.line_length;
    length = static_cast<size_t>(var.yres) * fix.line_length;
    if (length == 0 || static_cast<size_t>(offset) + length > fix.smem_len) return false;
    return true;
}

std::vector<unsigned char> save_framebuffer()
{
    std::vector<unsigned char> pixels;
    const int fd = open(framebuffer_device(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return pixels;
    off_t offset = 0;
    size_t length = 0;
    if (framebuffer_window(fd, offset, length)) {
        pixels.resize(length);
        if (pread(fd, pixels.data(), length, offset) != static_cast<ssize_t>(length))
            pixels.clear();
    }
    close(fd);
    return pixels;
}

void restore_framebuffer(const std::vector<unsigned char> &pixels)
{
    if (pixels.empty()) return;
    const int fd = open(framebuffer_device(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    off_t offset = 0;
    size_t length = 0;
    if (framebuffer_window(fd, offset, length) && length == pixels.size())
        (void)!pwrite(fd, pixels.data(), length, offset);
    close(fd);
}

pid_t process_group_of(const char *pid_text)
{
    char path[64];
    std::snprintf(path, sizeof(path), "/proc/%s/stat", pid_text);
    FILE *file = std::fopen(path, "re");
    if (!file) return -1;
    char buffer[512] = {};
    const size_t read = std::fread(buffer, 1, sizeof(buffer) - 1, file);
    std::fclose(file);
    buffer[read] = '\0';
    // Fields after "(comm)": state ppid pgrp ...
    const char *end_of_comm = std::strrchr(buffer, ')');
    if (!end_of_comm) return -1;
    char state = 0;
    int ppid = 0;
    int pgrp = -1;
    if (std::sscanf(end_of_comm + 1, " %c %d %d", &state, &ppid, &pgrp) != 3) return -1;
    return static_cast<pid_t>(pgrp);
}

// A stopped app keeps receiving evdev events in its own client buffer (the
// keyboard is shared, not grabbed). Discard them before continuing the app so
// keys typed into the launcher or other apps are not replayed into it.
void discard_group_input(pid_t pgid)
{
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_getfd)
    DIR *proc = opendir("/proc");
    if (!proc) return;
    while (dirent *entry = readdir(proc)) {
        if (entry->d_name[0] < '0' || entry->d_name[0] > '9') continue;
        if (process_group_of(entry->d_name) != pgid) continue;
        const pid_t pid = static_cast<pid_t>(std::atoi(entry->d_name));
        const int pidfd = static_cast<int>(syscall(SYS_pidfd_open, pid, 0));
        if (pidfd < 0) continue;

        char fd_dir_path[64];
        std::snprintf(fd_dir_path, sizeof(fd_dir_path), "/proc/%d/fd", static_cast<int>(pid));
        if (DIR *fd_dir = opendir(fd_dir_path)) {
            while (dirent *fd_entry = readdir(fd_dir)) {
                if (fd_entry->d_name[0] < '0' || fd_entry->d_name[0] > '9') continue;
                char link_path[384];
                char target[128] = {};
                std::snprintf(link_path, sizeof(link_path), "%s/%s", fd_dir_path, fd_entry->d_name);
                const ssize_t n = readlink(link_path, target, sizeof(target) - 1);
                if (n <= 0 || std::strncmp(target, "/dev/input/event", 16) != 0) continue;
                const int local = static_cast<int>(
                    syscall(SYS_pidfd_getfd, pidfd, std::atoi(fd_entry->d_name), 0));
                if (local < 0) {
                    std::fprintf(stderr, "[process] cannot drain input of pid=%d: %s\n",
                                 static_cast<int>(pid), std::strerror(errno));
                    continue;
                }
                input_event events[64];
                for (int guard = 0; guard < 256; ++guard) {
                    pollfd ready{local, POLLIN, 0};
                    if (poll(&ready, 1, 0) <= 0 || !(ready.revents & POLLIN)) break;
                    if (read(local, events, sizeof(events)) <= 0) break;
                }
                close(local);
            }
            closedir(fd_dir);
        }
        close(pidfd);
    }
    closedir(proc);
#else
    (void)pgid;
#endif
}

bool any_key_down(int keyboard_fd)
{
    unsigned char keys[KEY_MAX / 8 + 1] = {};
    if (ioctl(keyboard_fd, EVIOCGKEY(sizeof(keys)), keys) < 0) return false;
    for (unsigned char byte : keys)
        if (byte) return true;
    return false;
}

void wait_for_keys_released(int keyboard_fd)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (any_key_down(keyboard_fd) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

// vnimed's virtual keyboard: while Vietnamese input is on it has grabbed the
// real one, so ESC and Alt+Tab arrive here instead.
int g_vnimed_fd = -1;

int open_keyboard()
{
    const int fd = open(keyboard_device(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) std::perror("[cp0] open evdev");
    char path[32];
    if (g_vnimed_fd >= 0) close(g_vnimed_fd);
    g_vnimed_fd = -1;
    if (fd >= 0 && cp0_keyboard_vnimed_device(path, sizeof(path)))
        g_vnimed_fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    return fd;
}

void finish_supervision(int keyboard_fd)
{
    close(keyboard_fd);
    if (g_vnimed_fd >= 0) close(g_vnimed_fd);
    g_vnimed_fd = -1;
    keyboard_resume();
    cp0_esc_state_reset();
    std::printf("[cp0] Returned to launcher\n");
    std::fflush(stdout);
}

// Supervises a running group until it exits or (when switchable) the user
// presses Alt+Tab. Takes ownership of keyboard_fd and resumes the launcher
// keyboard before returning.
Outcome supervise(pid_t pid, int keyboard_fd, bool switchable)
{
    cp0_esc_exit_policy::StateMachine esc_policy;
    cp0_app_switch_hotkey::Detector hotkey;
    bool leader_reaped = false;
    int status = 0;
    Outcome outcome;

    while (true) {
        cp0_process_group::reap_available(pid, pid, status, leader_reaped);
        if (!cp0_process_group::exists(pid)) break;

        bool switch_requested = false;
        struct input_event event;
        for (int source : {keyboard_fd, g_vnimed_fd})
        while (source >= 0 && read(source, &event, sizeof(event)) == static_cast<ssize_t>(sizeof(event))) {
            if (event.type != EV_KEY) continue;
            if (event.code == KEY_ESC) {
                if (event.value == 1)
                    cp0_esc_state_write(1);
                else if (event.value == 0)
                    cp0_esc_state_write(0);
            }
            if (switchable && hotkey.update(event.code, event.value)) switch_requested = true;
        }

        if (switch_requested && killpg(pid, SIGSTOP) == 0) {
            if (esc_policy.finish().hide_hint) ui_external_esc_hint(0);
            std::vector<unsigned char> pixels = save_framebuffer();
            {
                std::lock_guard<std::mutex> lock(g_suspended_mutex);
                g_suspended[pid] = std::move(pixels);
            }
            std::fprintf(stderr, "[process] Alt+Tab: suspended pgid=%d\n", static_cast<int>(pid));
            finish_supervision(keyboard_fd);
            outcome.suspended = true;
            outcome.pgid = static_cast<int>(pid);
            return outcome;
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
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    if (esc_policy.finish().hide_hint) ui_external_esc_hint(0);
    cp0_process_group::reap_available(pid, pid, status, leader_reaped);
    std::fprintf(stderr,
                 "[process] external app group drained pgid=%d leader_reaped=%d\n",
                 static_cast<int>(pid),
                 leader_reaped ? 1 : 0);
    finish_supervision(keyboard_fd);
    outcome.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return outcome;
}

Outcome start(const char *command, bool keep_root, bool switchable)
{
    keyboard_pause();
    const bool subreaper = cp0_process_group::enable_subreaper();

    const int keyboard_fd = open_keyboard();
    if (keyboard_fd < 0) {
        keyboard_resume();
        return {};
    }
    std::printf("[cp0] Opened evdev %s (no EVIOCGRAB; shared with child)\n", keyboard_device());
    std::fflush(stdout);

    const pid_t pid = fork();
    if (pid < 0) {
        close(keyboard_fd);
        keyboard_resume();
        return {};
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
                 "[process] external app leader=%d pgid=%d subreaper=%d switchable=%d\n",
                 static_cast<int>(pid),
                 static_cast<int>(pid),
                 subreaper ? 1 : 0,
                 switchable ? 1 : 0);
    return supervise(pid, keyboard_fd, switchable);
}

bool take_suspended(pid_t pgid, std::vector<unsigned char> &pixels)
{
    std::lock_guard<std::mutex> lock(g_suspended_mutex);
    auto it = g_suspended.find(pgid);
    if (it == g_suspended.end()) return false;
    pixels = std::move(it->second);
    g_suspended.erase(it);
    return true;
}

#endif

} // namespace

int run(const char *command, bool keep_root)
{
#if defined(_WIN32)
    (void)command;
    (void)keep_root;
    return -1;
#else
    return start(command, keep_root, false).exit_code;
#endif
}

Outcome run_switchable(const char *command, bool keep_root)
{
#if defined(_WIN32)
    (void)command;
    (void)keep_root;
    return {};
#else
    return start(command, keep_root, true);
#endif
}

Outcome resume(int pgid)
{
#if defined(_WIN32)
    (void)pgid;
    return {};
#else
    std::vector<unsigned char> pixels;
    if (pgid <= 0 || !take_suspended(static_cast<pid_t>(pgid), pixels)) return {};

    keyboard_pause();
    const int keyboard_fd = open_keyboard();
    if (keyboard_fd < 0) {
        keyboard_resume();
        std::lock_guard<std::mutex> lock(g_suspended_mutex);
        g_suspended[static_cast<pid_t>(pgid)] = std::move(pixels);
        Outcome still_suspended;
        still_suspended.suspended = true;
        still_suspended.pgid = pgid;
        return still_suspended;
    }

    // The key that selected this app must not leak its release into the app.
    wait_for_keys_released(keyboard_fd);
    struct input_event stale;
    while (read(keyboard_fd, &stale, sizeof(stale)) > 0) {
    }
    restore_framebuffer(pixels);
    discard_group_input(static_cast<pid_t>(pgid));
    std::fprintf(stderr, "[process] resuming pgid=%d\n", pgid);
    killpg(static_cast<pid_t>(pgid), SIGCONT);
    return supervise(static_cast<pid_t>(pgid), keyboard_fd, true);
#endif
}

int terminate(int pgid)
{
#if defined(_WIN32)
    (void)pgid;
    return -1;
#else
    std::vector<unsigned char> pixels;
    if (pgid <= 0 || !take_suspended(static_cast<pid_t>(pgid), pixels)) return -1;
    std::fprintf(stderr, "[process] terminating suspended pgid=%d\n", pgid);
    // SIGTERM stays pending on stopped tasks; SIGCONT lets them handle it.
    killpg(static_cast<pid_t>(pgid), SIGTERM);
    killpg(static_cast<pid_t>(pgid), SIGCONT);
    cp0_process_group::terminate_and_reap(static_cast<pid_t>(pgid), static_cast<pid_t>(pgid));
    return 0;
#endif
}

} // namespace cp0_external_app_runner
