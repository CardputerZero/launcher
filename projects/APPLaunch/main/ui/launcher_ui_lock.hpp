/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

// APPLaunch page UI lock ("screen token").
//
// This UI lock belongs to APPLaunch alone. It is deliberately implemented here
// instead of in the shared cp0_lvgl component, so programs built on cp0_lvgl
// (AppStore, ZClaw, HelloWorld, LaunchWizard, ...) never see, acquire or
// release the page UI lock. Those programs must not include this file or touch
// the lock file; cp0_lvgl's runner only offers neutral frame hooks that
// APPLaunch uses to drive the lock below.
//
// Only APPLaunch's own pages participate:
//  - the runner calls PageUiLock::begin_frame() before each LVGL update and
//    PageUiLock::end_frame() before sleeping;
//  - while an external app runs (Launch::launch_Exec -> ExecBlocking), the
//    launcher's page UI lock is not held at all: yield_for_external_app()
//    drops it before the child starts and reclaim_after_external_app() tries
//    to take it back before the launcher repaints. External apps therefore do
//    not use the page UI lock.
//
// Protocol between APPLaunch and an external program that wants the framebuffer:
// whoever writes the framebuffer holds flock(LOCK_EX) on the lock file for as
// long as it owns the screen. The default path is resolved by
// default_lock_path(): $XDG_RUNTIME_DIR/<name> when XDG_RUNTIME_DIR is an
// absolute writable directory, else /run/user/<geteuid()>/<name> when that
// directory is writable, else the legacy /tmp/<name> for unsupported/dev
// environments (with a one-time [UI_LOCK] warning). The runtime path is per
// user: a program running as a different user (root or a system service) must
// pass the launcher user's runtime path explicitly (for example
// --lock /run/user/1000/<name> with scripts/ui_lock.py). The kernel drops the lock
// when the holder dies (normal exit, crash, SIGKILL, OOM), so no pid records,
// /proc liveness checks or cleanup protocol are needed. The file content is
// ignored (an empty file is fine) and the token is bound to the inode: do not
// delete or recreate the lock file while programs use it. On Windows and
// Web/Emscripten builds try_acquire() reports unavailable and APPLaunch draws
// without a token instead of freezing the UI.
//
// Writers should use scripts/ui_lock.py instead of a raw `exec 9>>path;
// flock 9` shell sequence. The wrapper opens the lock file with O_CLOEXEC,
// verifies after acquiring that fstat(fd) and stat(path) still name the same
// inode (reopening/retrying when the path was replaced), and holds the token
// in the parent while the command runs, so background children never inherit
// the lock. Raw shell redirections have no FD_CLOEXEC: close the fd (`9>&-`)
// before spawning background children, and after a blocking flock() compare
// fstat(fd) with stat(path) and reopen/retry when they differ.
// ScreenToken/PageUiLock are APPLaunch-internal C++ classes, not a public ABI;
// external programs should follow the lock-file protocol or use
// scripts/ui_lock.py rather than linking this header.
//
// Diagnostics (C9): when begin_frame() first observes a busy token it logs the
// holder pid when discoverable from Linux /proc/locks (best effort, no polling
// or liveness dependence), and when the token is released or reclaimed it logs
// the pause duration. If another holder takes over without an idle gap (C2
// chained holders), the recorded pid stays the initial holder's pid until the
// token is released; it is diagnostic, never an ownership/liveness decision.
// A token that previously degraded to unavailable logs a one-time availability
// recovery message when it can be acquired again.
//
// C2 observed-busy auto-resume:
// A flock(LOCK_EX) release produces no event, so a runner sleeping in its
// paused wait would stay paused until the next key press or cp0_lvgl_wake().
// To resume without polling, PageUiLock can start a waiter when begin_frame()
// observes Acquire::busy. The waiter opens the lock file on its own open file
// description (OFD) and blocks in flock(LOCK_EX). When the holder releases the
// token, the waiter acquires it, unlocks and closes its fd (a brief hold), and
// only then invokes the injected wake callback, which main.cpp wires to
// cp0_lvgl_wake(). The runner then re-checks begin_frame() normally.
//
// Properties and limits of the C2 waiter:
//  - Observed-busy only. No waiter exists until begin_frame() returns false;
//    this layer never polls. A holder that takes the screen while the runner is
//    idle or drawing outside the gate is noticed on the next busy probe.
//  - If no wake callback is configured, no waiter thread is started, preserving
//    the old thread-free behavior for tests and emulators (the demo links only
//    ScreenToken and never runs PageUiLock).
//  - The wake callback runs on the waiter thread, never on the main/LVGL
//    thread. It must be thread-safe and non-reentrant (do not call back into
//    this object) and must not touch LVGL directly; cp0_lvgl_wake() only posts
//    the runner's semaphore.
//  - The waiter uses a separate fd and never polls. A blocked flock() cannot be
//    cancelled: shutdown() disarms, clears the wake callback under the waiter
//    mutex (so no callback can run after shutdown returns), releases the token
//    and returns without waiting for blocked threads. Detached waiters wake
//    when the holder releases, see the disarmed/shutdown state and exit
//    silently. Threads capture shared state, so destroying PageUiLock cannot
//    leave a dangling callback.
//  - The lock file is bound to its inode. If the path is unlinked and recreated
//    while the worker is blocked on the old inode, bounded one-shot helper
//    watchers cover the new inode observed by the next busy probe, so a release
//    on the new file still wakes the runner. A replaced path that no busy probe
//    ever observed (for example, holder A still owns the old inode and holder B
//    owns the new file while the runner is never woken) is a protocol
//    limitation, not something this layer polls for.
//  - Windows and Web/Emscripten builds keep the unavailable behavior and do not
//    start waiter threads.
namespace launcher_ui_lock {

// File name of the page UI lock inside the resolved runtime directory. The
// legacy path is /tmp/<name>; see default_lock_path().
inline constexpr const char *kDefaultLockFileName = "M5CardputerZero-APPLaunch_fcntl.lock";

// Resolves the default page UI lock path:
//   1. $XDG_RUNTIME_DIR/<name> when XDG_RUNTIME_DIR is absolute, exists and is
//      a writable directory (the device systemd user session has
//      /run/user/1000);
//   2. /run/user/<geteuid()>/<name> when that directory exists and is writable;
//   3. legacy /tmp/<name> only when neither runtime directory is usable
//      (unsupported/dev environments), logging a one-time [UI_LOCK] warning.
// Windows and Web/Emscripten builds return the harmless /tmp/<name> fallback
// string because the page UI lock is unavailable there anyway.
//
// The environment is read on every call and the result is not cached, so
// tests and diagnostics observe the current runtime directory; the process-wide
// launcher_ui_lock::instance() resolves it once at first use.
std::string default_lock_path();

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

    // Drops the screen and closes the token fd, so `lsof`/`/proc/locks` never
    // list APPLaunch as a holder while it is not drawing. Safe to call when the
    // token is not held.
    void release();

    bool owns() const { return owns_; }
    const std::string &path() const { return path_; }
    // True after try_acquire() degraded to unavailable, until a later acquire
    // succeeds and logs the recovery.
    bool unavailable() const { return warned_unavailable_; }

private:
    friend class PageUiLock;

    bool ensure_open();

    // Inode referenced by the open token fd, or by the lock path when the token
    // is not open. Internal helper for PageUiLock's wake waiter. Returns false
    // when no regular lock file inode can be determined.
    bool current_inode(std::uint64_t &dev, std::uint64_t &ino) const;

    std::string path_;
    int fd_ = -1;
    bool owns_ = false;
    bool warned_unavailable_ = false;
};

namespace detail {
struct WaiterControl;
}

// Page UI lock state machine owned by APPLaunch. Other cp0_lvgl programs do
// not use this class; APPLaunch drives it from its runner hooks and from
// Launch::launch_Exec().
class PageUiLock
{
public:
    using LockCallback = std::function<void(bool locked)>;
    using WakeCallback = std::function<void()>;

    // Diagnostic snapshot of the gate state (no POSIX types). Intended for
    // tests and diagnostics; call it from the thread that drives the lock.
    struct Status
    {
        bool owns = false;
        bool paused = false;
        bool unavailable = false;
        std::int64_t holder_pid = -1; // -1 when unknown/not paused; initial busy holder
        std::int64_t paused_ms = 0;   // 0 when not paused
    };

    // `wake` is optional. When it is set, an observed busy transition starts
    // the C2 blocking-flock waiter, and the waiter calls it after the holder
    // releases the lock. When it is empty, no waiter thread is ever started
    // (old behavior: the runner only resumes on a manual/keyboard wake).
    explicit PageUiLock(std::string lock_path, LockCallback callback = {}, WakeCallback wake = {});
    ~PageUiLock();

    PageUiLock(const PageUiLock &) = delete;
    PageUiLock &operator=(const PageUiLock &) = delete;

    void set_callback(LockCallback callback);

    // Configures the C2 wake callback. Set it before the runner starts; a
    // callback set while the gate is already paused only takes effect on the
    // next observed busy transition. Passing an empty callback disables future
    // waiter starts. Ignored after shutdown().
    void set_wake_callback(WakeCallback wake);

    // Runner `update_gate`: called before each LVGL update. Returns true when
    // APPLaunch's page may draw. When another program owns the token, returns
    // false and reports the busy transition through the callback once until
    // the token comes back. Every busy observation rearms the C2 waiter so
    // chained holders (H1 -> H2 -> H3) keep a watcher; a re-check while paused
    // atomically disarms old waiters before probing again.
    bool begin_frame();

    // Runner `before_sleep`: drops the token before the loop sleeps so an
    // external program can take the screen between updates. On the paused path
    // it only releases the token and must NOT disarm the C2 waiter.
    void end_frame();

    // C1 hand-off for an external app (Launch::launch_Exec): external apps do
    // not use the page UI lock, so drop it for the whole ExecBlocking window.
    // Remembers whether a token was actually held (or the gate was paused
    // because another program held it) so reclaim only takes back what the
    // launcher yielded. The C2 waiter is disarmed for the window because the
    // runner is blocked in ExecBlocking and cannot consume a wake; waiters
    // already blocked in flock() release silently when the holder exits.
    void yield_for_external_app();

    // Tries to take the token back before repainting the restored page UI
    // after an external app exits. Returns false when another program still
    // owns the screen: the caller must not paint over it and should let the
    // runner's update_gate pause the loop on the next iteration (where it
    // re-arms the C2 waiter). Returns true when drawing is allowed (token
    // acquired, or token unusable on this platform). When yield_for_external_app()
    // had nothing to yield (no token held, e.g. a build without the runner
    // hooks), reclaim does not start owning the token. A successful reclaim
    // clears pending paused state, disarms waiters and reports the release
    // transition through the callback.
    bool reclaim_after_external_app();

    // Releases the token, disarms waiters, clears the wake callback and resets
    // pending state. Idempotent and safe to call during teardown; no wake
    // callback runs after shutdown() returns, and blocked waiters exit
    // silently when their holder releases. After shutdown(), begin_frame()
    // returns true. The destructor calls shutdown().
    void shutdown();

    bool owns() const { return token_.owns(); }
    const std::string &path() const { return token_.path(); }
    Status status() const;
    // True after creating a waiter thread failed while the gate is paused; the
    // runner should use a bounded wait and re-check the gate so a release is
    // still observed once thread creation becomes possible again.
    bool waiter_retry_required() const;

private:
    void notify(bool locked);
    void arm_waiter_if_needed();
    void disarm_waiters(bool clear_retry = true);
    void shutdown_waiters();

    ScreenToken token_;
    LockCallback callback_;
    std::shared_ptr<detail::WaiterControl> waiters_;
    bool paused_ = false;
    std::chrono::steady_clock::time_point paused_since_{};
    bool paused_since_valid_ = false;
    std::int64_t holder_pid_ = -1;
    bool yielded_ = false;
    bool shutdown_ = false;
};

// Process-wide instance used by APPLaunch's runner hooks and Launch::launch_Exec.
PageUiLock &instance();

} // namespace launcher_ui_lock
