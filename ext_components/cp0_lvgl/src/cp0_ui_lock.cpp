/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_ui_lock.hpp"

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace cp0::ui_lock {
namespace {

bool parse_unsigned(const std::string &text, size_t *pos, unsigned long long *value)
{
    const size_t begin = *pos;
    unsigned long long result = 0;
    while (*pos < text.size() && std::isdigit(static_cast<unsigned char>(text[*pos]))) {
        const unsigned digit = static_cast<unsigned>(text[*pos] - '0');
        if (result > (~0ULL - digit) / 10) return false;
        result = result * 10 + digit;
        ++*pos;
    }
    if (*pos == begin) return false;
    *value = result;
    return true;
}

void skip_blanks(const std::string &text, size_t *pos)
{
    while (*pos < text.size() && (text[*pos] == ' ' || text[*pos] == '\t' || text[*pos] == '\r')) ++*pos;
}

} // namespace

bool parse_line(const std::string &line, Entry *entry)
{
    size_t pos = 0;
    unsigned long long pid = 0;
    unsigned long long start_time = 0;
    skip_blanks(line, &pos);
    if (!parse_unsigned(line, &pos, &pid)) return false;
    const size_t after_pid = pos;
    skip_blanks(line, &pos);
    if (pos == after_pid) return false;
    if (!parse_unsigned(line, &pos, &start_time)) return false;
    skip_blanks(line, &pos);
    if (pos != line.size()) return false;
    if (pid == 0 || pid > 0x7fffffffULL) return false;
    entry->pid = static_cast<long>(pid);
    entry->start_time = start_time;
    return true;
}

bool read_start_time(const std::string &proc_root, long pid, unsigned long long *start_time)
{
    if (pid <= 0) return false;
    std::ifstream stream(proc_root + "/" + std::to_string(pid) + "/stat");
    if (!stream) return false;
    std::string stat((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    // comm (field 2) may contain spaces and parentheses; fields resume after the last ')'.
    const size_t close = stat.rfind(')');
    if (close == std::string::npos) return false;
    std::istringstream fields(stat.substr(close + 1));
    std::string field;
    // Field 3 is the state; field 22 is the start time.
    for (int index = 3; index <= 22; ++index) {
        if (!(fields >> field)) return false;
        if (index == 3 && (field == "Z" || field == "X" || field == "x")) return false;
    }
    size_t pos = 0;
    unsigned long long value = 0;
    if (!parse_unsigned(field, &pos, &value) || pos != field.size()) return false;
    *start_time = value;
    return true;
}

std::string filter(const std::string &content, const std::string &proc_root, long self_pid, bool *locked)
{
    *locked = false;
    std::string kept;
    std::istringstream lines(content);
    std::string line;
    while (std::getline(lines, line)) {
        Entry entry;
        if (!parse_line(line, &entry)) {
            bool blank = true;
            for (char ch : line) blank = blank && std::isspace(static_cast<unsigned char>(ch));
            if (!blank) std::fprintf(stderr, "[ui_lock] drop malformed line: %s\n", line.c_str());
            continue;
        }
        unsigned long long actual = 0;
        if (!read_start_time(proc_root, entry.pid, &actual) || actual != entry.start_time) {
            std::fprintf(stderr, "[ui_lock] drop exited process %ld %llu\n", entry.pid, entry.start_time);
            continue;
        }
        kept += std::to_string(entry.pid) + " " + std::to_string(entry.start_time) + "\n";
        if (entry.pid != self_pid) *locked = true;
    }
    return kept;
}

#if defined(_WIN32)

PollResult poll(const std::string &, const std::string &, long)
{
    return {};
}

PollResult poll(const std::string &)
{
    return {};
}

#else

PollResult poll(const std::string &lock_path, const std::string &proc_root, long self_pid)
{
    PollResult result;
    if (lock_path.empty()) return result;
    bool writable = true;
    int fd = ::open(lock_path.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0 && (errno == EACCES || errno == EROFS)) {
        // Still honour a lock file this process cannot clean up.
        writable = false;
        fd = ::open(lock_path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    }
    if (fd < 0) {
        // A missing file means nobody holds the screen; anything else keeps the last state.
        result.skipped = errno != ENOENT;
        return result;
    }
    struct stat info;
    if (::fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size > static_cast<off_t>(kMaxFileBytes)) {
        static bool reported = false;
        if (!reported)
            std::fprintf(stderr, "[ui_lock] ignore %s: not a regular file of at most %zu bytes\n",
                         lock_path.c_str(), kMaxFileBytes);
        reported = true;
        ::close(fd);
        result.skipped = true;
        return result;
    }
    // Never block the UI thread: a writer holds the lock only for one append.
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        result.skipped = true;
        return result;
    }

    std::string content;
    char buffer[4096];
    while (content.size() <= kMaxFileBytes) {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        content.append(buffer, static_cast<size_t>(count));
    }

    const std::string kept = filter(content, proc_root, self_pid, &result.locked);
    if (kept != content && writable) {
        if (::ftruncate(fd, 0) == 0 && ::lseek(fd, 0, SEEK_SET) == 0) {
            size_t written = 0;
            while (written < kept.size()) {
                const ssize_t count = ::write(fd, kept.data() + written, kept.size() - written);
                if (count < 0 && errno == EINTR) continue;
                if (count <= 0) break;
                written += static_cast<size_t>(count);
            }
            result.rewritten = written == kept.size();
        }
        if (!result.rewritten) std::fprintf(stderr, "[ui_lock] failed to rewrite %s\n", lock_path.c_str());
    }
    ::flock(fd, LOCK_UN);
    ::close(fd);
    return result;
}

PollResult poll(const std::string &lock_path)
{
    return poll(lock_path, "/proc", static_cast<long>(::getpid()));
}

#endif

} // namespace cp0::ui_lock
