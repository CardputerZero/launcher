/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_lock_probe.hpp"

#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/sysmacros.h>
#endif
#endif

namespace cp0_lock_probe {
namespace {

std::string_view next_token(std::string_view &text)
{
    while (!text.empty() &&
           (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' || text.front() == '\n'))
        text.remove_prefix(1);
    const std::size_t end = text.find_first_of(" \t\r\n");
    const std::string_view token = text.substr(0, end);
    if (end == std::string_view::npos)
        text = {};
    else
        text.remove_prefix(end);
    return token;
}

bool parse_unsigned_hex(std::string_view text, unsigned &value)
{
    if (text.empty()) return false;
    unsigned parsed = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed, 16);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) return false;
    value = parsed;
    return true;
}

bool parse_unsigned_dec(std::string_view text, unsigned long long &value)
{
    if (text.empty()) return false;
    unsigned long long parsed = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed, 10);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) return false;
    value = parsed;
    return true;
}

bool parse_signed_dec(std::string_view text, int &value)
{
    if (text.empty()) return false;
    int parsed = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed, 10);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) return false;
    value = parsed;
    return true;
}

bool is_ordinal(std::string_view token)
{
    if (token.size() < 2 || token.back() != ':') return false;
    token.remove_suffix(1);
    for (const char character : token) {
        if (character < '0' || character > '9') return false;
    }
    return true;
}

bool parse_device_inode(std::string_view text, LockFileId &file)
{
    const std::size_t first = text.find(':');
    if (first == std::string_view::npos) return false;
    const std::size_t second = text.find(':', first + 1);
    if (second == std::string_view::npos) return false;
    if (text.find(':', second + 1) != std::string_view::npos) return false;

    unsigned device_major = 0;
    unsigned device_minor = 0;
    unsigned long long inode = 0;
    if (!parse_unsigned_hex(text.substr(0, first), device_major)) return false;
    if (!parse_unsigned_hex(text.substr(first + 1, second - first - 1), device_minor)) return false;
    if (!parse_unsigned_dec(text.substr(second + 1), inode)) return false;

    file.device_major = device_major;
    file.device_minor = device_minor;
    file.inode = inode;
    return true;
}

#if !defined(_WIN32)
int open_lock_target(const char *path)
{
    // O_NONBLOCK keeps a special-file target (for example a read-only FIFO
    // reached through the read-only fallback) from blocking the probe; it has
    // no effect on regular files.
    int flags = O_RDWR | O_CREAT | O_NONBLOCK;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    int fd = ::open(path, flags, 0644);
    if (fd >= 0) return fd;
    if (errno != EACCES && errno != EROFS) return -1;

    flags = O_RDONLY | O_NONBLOCK;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    return ::open(path, flags);
}

#if defined(__linux__)
bool read_file_content(const char *path, std::string &content)
{
    int flags = O_RDONLY;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    const int fd = ::open(path, flags);
    if (fd < 0) return false;

    char buffer[4096];
    bool ok = false;
    while (true) {
        const ssize_t bytes = ::read(fd, buffer, sizeof(buffer));
        if (bytes > 0) {
            content.append(buffer, static_cast<std::size_t>(bytes));
            continue;
        }
        if (bytes < 0 && errno == EINTR) continue;
        ok = bytes == 0;
        break;
    }
    ::close(fd);
    return ok;
}

int lookup_proc_locks_pid(const struct stat &st, std::string_view type)
{
    std::string content;
    if (!read_file_content("/proc/locks", content)) return 0;
    const LockFileId file{static_cast<unsigned>(major(st.st_dev)),
                          static_cast<unsigned>(minor(st.st_dev)),
                          static_cast<unsigned long long>(st.st_ino)};
    if (!type.empty()) return find_proc_lock_holder_pid(content, file, type);

    // F_GETLK reports POSIX record locks (and can report OFD locks with l_pid
    // == -1); when the PID is not carried by F_GETLK, recover it from /proc/locks.
    const int posix_pid = find_proc_lock_holder_pid(content, file, "POSIX");
    if (posix_pid > 0) return posix_pid;
    return find_proc_lock_holder_pid(content, file, "OFDLCK");
}
#else
int lookup_proc_locks_pid(const struct stat &, std::string_view)
{
    return 0;
}
#endif
#endif

} // namespace

bool parse_proc_locks_entry(std::string_view line, ProcLockEntry &entry)
{
    entry = ProcLockEntry{};

    std::string_view rest = line;
    if (!is_ordinal(next_token(rest))) return false;

    std::string_view type = next_token(rest);
    if (type == "->") {
        entry.waiting = true;
        type = next_token(rest);
    }
    if (type.empty()) return false;

    const std::string_view scope = next_token(rest);
    if (scope != "ADVISORY" && scope != "MANDATORY") return false;

    const std::string_view mode = next_token(rest);
    if (mode != "READ" && mode != "WRITE") return false;

    int pid = 0;
    if (!parse_signed_dec(next_token(rest), pid)) return false;

    LockFileId file;
    if (!parse_device_inode(next_token(rest), file)) return false;

    // Kernel always prints the byte-range start and end ("0 EOF" for FLOCK);
    // require both so truncated records are rejected as malformed.
    const std::string_view start = next_token(rest);
    const std::string_view end = next_token(rest);
    if (start.empty() || end.empty()) return false;

    entry.type = type;
    entry.write = mode == "WRITE";
    entry.pid = pid;
    entry.file = file;
    return true;
}

int find_proc_lock_holder_pid(std::string_view proc_locks, const LockFileId &file,
                              std::string_view type)
{
    while (!proc_locks.empty()) {
        const std::size_t newline = proc_locks.find('\n');
        const std::string_view line =
            newline == std::string_view::npos ? proc_locks : proc_locks.substr(0, newline);
        if (newline == std::string_view::npos)
            proc_locks = {};
        else
            proc_locks.remove_prefix(newline + 1);

        ProcLockEntry entry;
        if (!parse_proc_locks_entry(line, entry)) continue;
        if (entry.waiting || entry.pid <= 0) continue;
        if (!type.empty() && entry.type != type) continue;
        if (entry.file.device_major != file.device_major ||
            entry.file.device_minor != file.device_minor || entry.file.inode != file.inode)
            continue;
        return entry.pid;
    }
    return 0;
}

int probe_lock(const char *path, int *holder_pid)
{
    if (holder_pid) *holder_pid = 0;
    if (!path || path[0] == '\0' || !holder_pid) return -1;

#if defined(_WIN32)
    return -1;
#else
    const int fd = open_lock_target(path);
    if (fd < 0) return -1;

    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        ::close(fd);
        return -1;
    }

    // 1. POSIX record locks: F_GETLK is backward compatible and reports the
    //    holder PID for conflicting locks owned by another process. If the PID
    //    is not carried by F_GETLK (for example l_pid == 0 or -1), recover it
    //    from /proc/locks while the fd is still open.
    struct flock posix_lock;
    std::memset(&posix_lock, 0, sizeof(posix_lock));
    posix_lock.l_type = F_WRLCK;
    posix_lock.l_whence = SEEK_SET;
    int fcntl_result = 0;
    do {
        fcntl_result = ::fcntl(fd, F_GETLK, &posix_lock);
    } while (fcntl_result < 0 && errno == EINTR);
    if (fcntl_result < 0) {
        ::close(fd);
        return -1;
    }
    if (posix_lock.l_type != F_UNLCK) {
        int holder = posix_lock.l_pid > 0 ? static_cast<int>(posix_lock.l_pid) : 0;
        if (holder <= 0) holder = lookup_proc_locks_pid(st, {});
        ::close(fd);
        if (holder > 0) {
            *holder_pid = holder;
            return holder;
        }
        return 1;
    }

    // 2. BSD flock locks are invisible to F_GETLK. Probe by trying to take the
    //    exclusive lock without blocking; an unlocked file is briefly held and
    //    released, a locked file returns EWOULDBLOCK/EAGAIN.
    int flock_result = 0;
    do {
        flock_result = ::flock(fd, LOCK_EX | LOCK_NB);
    } while (flock_result < 0 && errno == EINTR);
    if (flock_result == 0) {
        (void)::flock(fd, LOCK_UN);
#if defined(__linux__)
        // Linux F_GETLK also reports F_UNLCK for POSIX record locks owned by
        // the calling process, so F_GETLK alone misses a same-process holder.
        // Look it up in /proc/locks while our fd is still open. Note that
        // closing this fd would release the caller's own POSIX locks on the
        // file (POSIX open-file-description close semantics).
        const int same_process_holder = lookup_proc_locks_pid(st, {});
        ::close(fd);
        if (same_process_holder > 0) {
            *holder_pid = same_process_holder;
            return same_process_holder;
        }
#else
        ::close(fd);
#endif
        return 0;
    }
    const int flock_error = errno;
    ::close(fd);
    if (flock_error != EWOULDBLOCK && flock_error != EAGAIN) return -1;

    const int holder = lookup_proc_locks_pid(st, "FLOCK");
    if (holder > 0) {
        *holder_pid = holder;
        return holder;
    }
    return 1;
#endif
}

} // namespace cp0_lock_probe
