/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <functional>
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
// whoever writes the framebuffer holds flock(LOCK_EX) on kDefaultLockPath for
// as long as it owns the screen. The kernel drops the lock when the holder dies
// (normal exit, crash, SIGKILL, OOM), so no pid records, /proc checks or
// cleanup protocol are needed. The file content is ignored (an empty file is
// fine) and the token is bound to the inode: do not delete or recreate the
// lock file while programs use it. On Windows and Web/Emscripten builds
// try_acquire() reports unavailable and APPLaunch draws without a token
// instead of freezing the UI.
namespace launcher_ui_lock {

inline constexpr const char *kDefaultLockPath = "/tmp/M5CardputerZero-APPLaunch_fcntl.lock";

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

private:
    bool ensure_open();

    std::string path_;
    int fd_ = -1;
    bool owns_ = false;
    bool warned_unavailable_ = false;
};

// Page UI lock state machine owned by APPLaunch. Other cp0_lvgl programs do
// not use this class; APPLaunch drives it from its runner hooks and from
// Launch::launch_Exec().
class PageUiLock
{
public:
    using LockCallback = std::function<void(bool locked)>;

    explicit PageUiLock(std::string lock_path, LockCallback callback = {});
    ~PageUiLock();

    PageUiLock(const PageUiLock &) = delete;
    PageUiLock &operator=(const PageUiLock &) = delete;

    void set_callback(LockCallback callback);

    // Runner `update_gate`: called before each LVGL update. Returns true when
    // APPLaunch's page may draw. When another program owns the token, returns
    // false and reports the busy transition through the callback once until
    // the token comes back.
    bool begin_frame();

    // Runner `before_sleep`: drops the token before the loop sleeps so an
    // external program can take the screen between updates.
    void end_frame();

    // C1 hand-off for an external app (Launch::launch_Exec): external apps do
    // not use the page UI lock, so drop it for the whole ExecBlocking window.
    // Remembers whether a token was actually held (or the gate was paused
    // because another program held it) so reclaim only takes back what the
    // launcher yielded.
    void yield_for_external_app();

    // Tries to take the token back before repainting the restored page UI
    // after an external app exits. Returns false when another program still
    // owns the screen: the caller must not paint over it and should let the
    // runner's update_gate pause the loop on the next iteration. Returns true
    // when drawing is allowed (token acquired, or token unusable on this
    // platform). When yield_for_external_app() had nothing to yield (no token
    // held, e.g. a build without the runner hooks), reclaim does not start
    // owning the token.
    bool reclaim_after_external_app();

    // Releases the token and clears pending state. Safe to call during
    // teardown.
    void shutdown();

    bool owns() const { return token_.owns(); }
    const std::string &path() const { return token_.path(); }

private:
    void notify(bool locked);

    ScreenToken token_;
    LockCallback callback_;
    bool paused_ = false;
    bool yielded_ = false;
};

// Process-wide instance used by APPLaunch's runner hooks and Launch::launch_Exec.
PageUiLock &instance();

} // namespace launcher_ui_lock
