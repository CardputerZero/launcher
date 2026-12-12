/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <string>

// External UI lock.
//
// Another program takes over the framebuffer by appending one line
// "<pid> <starttime>" to the lock file, where <starttime> is field 22 of
// /proc/<pid>/stat. While any listed process is alive, the runner stops the
// LVGL loop. Lines whose process has exited (or whose pid was reused, detected
// by a different start time) and malformed lines are removed from the file.
// Writers must hold flock(LOCK_EX) on the file while appending.
namespace cp0::ui_lock {

inline constexpr std::chrono::milliseconds kPollPeriod{200};
inline constexpr std::size_t kMaxFileBytes = 64 * 1024;

struct Entry
{
    long pid = 0;
    unsigned long long start_time = 0;
};

// Parses "<pid> <starttime>" with optional surrounding blanks.
bool parse_line(const std::string &line, Entry *entry);

// Reads the start time of a live, non-zombie process from <proc_root>/<pid>/stat.
bool read_start_time(const std::string &proc_root, long pid, unsigned long long *start_time);

// Keeps the valid lines whose process still runs, normalised to "<pid> <starttime>\n".
// *locked becomes true when a kept line names a process other than self_pid.
std::string filter(const std::string &content, const std::string &proc_root, long self_pid, bool *locked);

struct PollResult
{
    bool locked = false;
    // The file could not be inspected now (busy or unreadable); keep the previous state.
    bool skipped = false;
    bool rewritten = false;
};

PollResult poll(const std::string &lock_path, const std::string &proc_root, long self_pid);
PollResult poll(const std::string &lock_path);

class PollGate
{
public:
    using clock = std::chrono::steady_clock;

    explicit PollGate(std::chrono::milliseconds period = kPollPeriod) : period_(period) {}

    bool due(clock::time_point now)
    {
        if (started_ && now < next_) return false;
        started_ = true;
        next_ = now + period_;
        return true;
    }

    uint32_t wait_ms(clock::time_point now) const
    {
        if (!started_ || now >= next_) return 0;
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(next_ - now).count();
        return static_cast<uint32_t>(remaining);
    }

private:
    std::chrono::milliseconds period_;
    clock::time_point next_{};
    bool started_ = false;
};

} // namespace cp0::ui_lock
