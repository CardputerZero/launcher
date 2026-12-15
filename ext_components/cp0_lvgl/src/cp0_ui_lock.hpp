/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>

// External screen ownership token.
//
// The runner and any external program share one lock file
// (cp0_file_path("lock_file")). Whoever writes the framebuffer holds an
// exclusive flock(LOCK_EX) on that file for as long as it owns the screen.
// The kernel drops the lock when the holder dies - including SIGKILL, crashes
// and OOM kills - so no liveness bookkeeping, /proc scan or polling is needed
// on the runner side.
//
// The runner takes the token right before an LVGL update and releases it again
// before it sleeps, so an external program can take the screen at any time.
// While another process holds the token the runner stops LVGL timers, stops
// dispatching input and sleeps until the next wake, then tries again.
namespace cp0::ui_lock {

enum class Acquire
{
    acquired,    // the token is held; drawing is safe
    busy,        // another process owns the screen
    unavailable, // the lock file cannot be used; keep drawing without a token
};

class ScreenToken
{
public:
    explicit ScreenToken(std::string lock_path);
    ~ScreenToken();

    ScreenToken(const ScreenToken &) = delete;
    ScreenToken &operator=(const ScreenToken &) = delete;

    // Tries to take the screen without blocking. acquired => owns() is true.
    Acquire try_acquire();

    // Waits until the screen is available and takes it. Used when a blocking
    // external app returns and the runner must draw again before continuing.
    Acquire acquire_blocking();

    // Drops the screen. Safe to call when the token is not held.
    void release();

    bool owns() const { return owns_; }
    const std::string &path() const { return path_; }

private:
    bool ensure_open();

    std::string path_;
    int fd_ = -1;
    bool owns_ = false;
    bool warned_unavailable_ = false;
};

// Registers the runner's live token so a blocking external app launch can
// release the screen before waiting for the child and reacquire it afterwards.
class ActiveScreenTokenScope
{
public:
    explicit ActiveScreenTokenScope(ScreenToken &token);
    ~ActiveScreenTokenScope();

    ActiveScreenTokenScope(const ActiveScreenTokenScope &) = delete;
    ActiveScreenTokenScope &operator=(const ActiveScreenTokenScope &) = delete;

private:
    ScreenToken *previous_ = nullptr;
    ScreenToken *token_ = nullptr;
    int previous_suspend_depth_ = 0;
};

void suspend_active_token();
void resume_active_token();
bool consume_active_token_refresh();

// Active token registration and suspension are thread-local; the runner
// registers its token on the LVGL thread and external app launches suspend it
// from that same thread.

class ActiveTokenSuspension
{
public:
    ActiveTokenSuspension();
    ~ActiveTokenSuspension();

    ActiveTokenSuspension(const ActiveTokenSuspension &) = delete;
    ActiveTokenSuspension &operator=(const ActiveTokenSuspension &) = delete;

    void resume();

private:
    bool active_ = true;
};

} // namespace cp0::ui_lock
