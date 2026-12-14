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
            owns_ = true;
            return Acquire::acquired;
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

void ScreenToken::release()
{
#if !defined(_WIN32)
    if (owns_ && fd_ >= 0) ::flock(fd_, LOCK_UN);
#endif
    owns_ = false;
}

} // namespace cp0::ui_lock
