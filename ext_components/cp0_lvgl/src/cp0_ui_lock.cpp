/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_ui_lock.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <utility>

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace cp0::ui_lock {

namespace {

thread_local ScreenToken *active_screen_token = nullptr;
thread_local int active_token_suspend_depth = 0;
thread_local bool active_token_refresh_requested = false;

#if !defined(_WIN32)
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
#if !defined(_WIN32)
    if (fd_ >= 0) ::close(fd_);
#endif
}

bool ScreenToken::ensure_open()
{
#if defined(_WIN32)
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
#if defined(_WIN32)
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
        std::fprintf(stderr, "[ui_lock] cannot take %s: %s; drawing without the screen token\n",
                     path_.c_str(), std::strerror(last_error));
    }
    return Acquire::unavailable;
#endif
}

Acquire ScreenToken::acquire_blocking()
{
#if defined(_WIN32)
    return Acquire::unavailable;
#else
    const Acquire first = try_acquire();
    if (first != Acquire::busy) return first;

    std::fprintf(stderr, "[ui_lock] waiting for %s\n", path_.c_str());
    std::fflush(stderr);

    for (int attempt = 0; attempt < 4; ++attempt) {
        int result = 0;
        do {
            result = ::flock(fd_, LOCK_EX);
        } while (result != 0 && errno == EINTR);
        if (result != 0) {
            const int error = errno;
            if (fd_ >= 0) {
                ::close(fd_);
                fd_ = -1;
            }
            if (!warned_unavailable_) {
                warned_unavailable_ = true;
                std::fprintf(stderr, "[ui_lock] cannot take %s: %s; drawing without the screen token\n",
                             path_.c_str(), std::strerror(error));
            }
            return Acquire::unavailable;
        }
        if (file_matches_path(fd_, path_)) {
            owns_ = true;
            return Acquire::acquired;
        }
        (void)::flock(fd_, LOCK_UN);
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
        if (!ensure_open()) {
            const int error = errno;
            if (!warned_unavailable_) {
                warned_unavailable_ = true;
                std::fprintf(stderr, "[ui_lock] cannot take %s: %s; drawing without the screen token\n",
                             path_.c_str(), std::strerror(error));
            }
            return Acquire::unavailable;
        }
    }

    if (!warned_unavailable_) {
        warned_unavailable_ = true;
        std::fprintf(stderr, "[ui_lock] cannot lock current %s; drawing without the screen token\n",
                     path_.c_str());
    }
    return Acquire::unavailable;
#endif
}

void ScreenToken::release()
{
#if !defined(_WIN32)
    if (owns_ && fd_ >= 0) ::flock(fd_, LOCK_UN);
#endif
    owns_ = false;
}

ActiveScreenTokenScope::ActiveScreenTokenScope(ScreenToken &token)
    : previous_(active_screen_token),
      token_(&token),
      previous_suspend_depth_(active_token_suspend_depth)
{
    active_screen_token = token_;
    active_token_suspend_depth = 0;
}

ActiveScreenTokenScope::~ActiveScreenTokenScope()
{
    if (active_screen_token != token_) return;
    active_screen_token = previous_;
    active_token_suspend_depth = previous_suspend_depth_;
}

void suspend_active_token()
{
    if (!active_screen_token) return;
    if (active_token_suspend_depth == 0) {
        if (!active_screen_token->owns()) return;
        active_screen_token->release();
    }
    ++active_token_suspend_depth;
}

void resume_active_token()
{
    if (active_token_suspend_depth == 0) return;
    --active_token_suspend_depth;
    if (active_token_suspend_depth > 0) return;
    if (active_screen_token) active_screen_token->acquire_blocking();
    active_token_refresh_requested = true;
}

bool consume_active_token_refresh()
{
    const bool requested = active_token_refresh_requested;
    active_token_refresh_requested = false;
    return requested;
}

ActiveTokenSuspension::ActiveTokenSuspension()
{
    suspend_active_token();
}

ActiveTokenSuspension::~ActiveTokenSuspension()
{
    resume();
}

void ActiveTokenSuspension::resume()
{
    if (!active_) return;
    active_ = false;
    resume_active_token();
}

} // namespace cp0::ui_lock
