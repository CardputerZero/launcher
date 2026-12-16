/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "launcher_ui_lock.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <utility>

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// APPLaunch-only page UI lock implementation. cp0_lvgl and the other programs
// that depend on it are deliberately kept out of this file: they never acquire
// or release the screen token, and external apps do not use the page UI lock.
namespace launcher_ui_lock {

namespace {

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
// The token must survive a writer that removes and recreates the lock file:
// flock() belongs to the inode, so a stale fd would silently share the screen
// with whoever locks the new file.
bool file_matches_path(int fd, const std::string &path)
{
    struct stat opened {};
    struct stat named {};
    if (::fstat(fd, &opened) != 0) return false;
    if (::stat(path.c_str(), &named) != 0) return false;
    return opened.st_dev == named.st_dev && opened.st_ino == named.st_ino;
}
#endif

} // namespace

ScreenToken::ScreenToken(std::string lock_path) : path_(std::move(lock_path)) {}

ScreenToken::~ScreenToken()
{
    release();
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (fd_ >= 0) ::close(fd_);
#endif
}

bool ScreenToken::ensure_open()
{
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    return false;
#else
    if (fd_ >= 0 && file_matches_path(fd_, path_)) {
        struct stat info {};
        if (::fstat(fd_, &info) == 0 && S_ISREG(info.st_mode)) return true;
    }
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    if (path_.empty()) {
        errno = ENOENT;
        return false;
    }
    // O_NOFOLLOW keeps a planted symlink in /tmp from redirecting the token;
    // O_CREAT lets the first user create the file.
    fd_ = ::open(path_.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd_ < 0 && (errno == EACCES || errno == EROFS)) {
        // A writer running as another user may have created the file with
        // restrictive permissions; flock() works on a read-only fd too.
        fd_ = ::open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    }
    if (fd_ < 0) return false;
    struct stat info {};
    if (::fstat(fd_, &info) != 0 || !S_ISREG(info.st_mode)) {
        ::close(fd_);
        fd_ = -1;
        errno = EINVAL;
        return false;
    }
    return true;
#endif
}

Acquire ScreenToken::try_acquire()
{
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    return Acquire::unavailable;
#else
    if (owns_) return Acquire::acquired;

    int last_error = 0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!ensure_open()) {
            last_error = errno;
            break;
        }
        if (::flock(fd_, LOCK_EX | LOCK_NB) == 0) {
            if (file_matches_path(fd_, path_)) {
                owns_ = true;
                return Acquire::acquired;
            }
            (void)::flock(fd_, LOCK_UN);
            if (fd_ >= 0) {
                ::close(fd_);
                fd_ = -1;
            }
            last_error = EAGAIN;
            continue;
        }
        last_error = errno;
        if (last_error == EWOULDBLOCK || last_error == EAGAIN) return Acquire::busy;
        // The path may have been replaced between open() and flock(); retry
        // once with a freshly opened fd before drawing without a token.
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }
    if (last_error == 0) last_error = ENOENT;
    if (!warned_unavailable_) {
        warned_unavailable_ = true;
        std::fprintf(stderr, "[UI_LOCK] cannot take %s: %s; drawing without the page UI lock\n",
                     path_.c_str(), std::strerror(last_error));
    }
    return Acquire::unavailable;
#endif
}

void ScreenToken::release()
{
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (owns_ && fd_ >= 0) ::flock(fd_, LOCK_UN);
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
#endif
    owns_ = false;
}

PageUiLock::PageUiLock(std::string lock_path, LockCallback callback)
    : token_(std::move(lock_path)), callback_(std::move(callback))
{
}

PageUiLock::~PageUiLock()
{
    shutdown();
}

void PageUiLock::set_callback(LockCallback callback)
{
    callback_ = std::move(callback);
}

void PageUiLock::notify(bool locked)
{
    if (!callback_) return;
    try {
        callback_(locked);
    } catch (...) {
        std::fprintf(stderr, "[UI_LOCK] page UI lock callback threw an exception\n");
    }
}

bool PageUiLock::begin_frame()
{
    if (token_.owns()) {
        yielded_ = false;
        return true;
    }

    const Acquire acquired = token_.try_acquire();
    if (acquired == Acquire::busy) {
        if (!paused_) {
            paused_ = true;
            std::fprintf(stderr, "[UI_LOCK] page UI lock held by another program (%s), UI paused\n",
                         path().c_str());
            notify(true);
        }
        return false;
    }

    // The gate is open again (token acquired, or unavailable): any pending
    // reclaim from an earlier external-app hand-off is superseded.
    yielded_ = false;
    if (paused_) {
        paused_ = false;
        std::fprintf(stderr, "[UI_LOCK] page UI lock released, UI resumed\n");
        notify(false);
    }
    return true;
}

void PageUiLock::end_frame()
{
    token_.release();
}

void PageUiLock::yield_for_external_app()
{
    // External apps do not use APPLaunch's page UI lock. Release it for the
    // whole ExecBlocking window so token-aware programs can take the screen
    // and the launcher never blocks a child app that uses cp0_lvgl (C1).
    // Remember whether there was actually a token (or a paused gate) to hand
    // back; without the runner hooks (e.g. the desktop emulator) the launcher
    // has no token and must not start owning one after the child exits.
    yielded_ = yielded_ || token_.owns() || paused_;
    if (token_.owns()) {
        std::fprintf(stderr, "[UI_LOCK] page UI lock yielded for external app (%s)\n", path().c_str());
    }
    token_.release();
}

bool PageUiLock::reclaim_after_external_app()
{
    if (!yielded_ && !token_.owns()) {
        // Nothing was yielded for this external app: keep drawing without
        // taking ownership of the page UI lock.
        return true;
    }

    if (!token_.owns()) {
        const Acquire acquired = token_.try_acquire();
        if (acquired == Acquire::busy) {
            // Another program still owns the screen: do not paint over it.
            // The runner's update_gate will report the busy transition and
            // pause the loop on the next iteration. Keep the pending state so
            // another reclaim call still checks the token.
            return false;
        }
    }
    yielded_ = false;

    if (paused_) {
        paused_ = false;
        std::fprintf(stderr, "[UI_LOCK] page UI lock released, UI resumed\n");
        notify(false);
    }
    return true;
}

void PageUiLock::shutdown()
{
    token_.release();
    paused_ = false;
    yielded_ = false;
}

PageUiLock &instance()
{
    static PageUiLock lock(kDefaultLockPath);
    return lock;
}

} // namespace launcher_ui_lock
