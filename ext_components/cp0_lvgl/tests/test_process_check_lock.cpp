/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../src/cp0/cp0_lock_probe.hpp"
#include "../src/cp0/cp0_process_lifecycle.hpp"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>

#if !defined(_WIN32)
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

std::string join_path(const std::string &directory, const char *name)
{
    return directory + "/" + name;
}

void test_proc_locks_parser()
{
    using cp0_lock_probe::find_flock_holder_pid;
    using cp0_lock_probe::find_proc_lock_holder_pid;
    using cp0_lock_probe::LockFileId;
    using cp0_lock_probe::parse_proc_locks_entry;
    using cp0_lock_probe::ProcLockEntry;

    // Active FLOCK writer. Linux prints major:minor in hexadecimal (`%02x:%02x`),
    // so 103:05 is major 259 (0x103), minor 5, inode 123456.
    ProcLockEntry entry;
    assert(parse_proc_locks_entry("2: FLOCK  ADVISORY  WRITE 1234 103:05:123456 0 EOF\n", entry));
    assert(!entry.waiting);
    assert(entry.type == "FLOCK");
    assert(entry.write);
    assert(entry.pid == 1234);
    assert(entry.file.device_major == 259u);
    assert(entry.file.device_minor == 5u);
    assert(entry.file.inode == 123456ull);

    // Shared FLOCK reader (man 5 proc_locks uses 08:01 style records).
    assert(parse_proc_locks_entry("7: FLOCK ADVISORY READ 4321 08:01:987654 0 EOF", entry));
    assert(!entry.waiting);
    assert(entry.type == "FLOCK");
    assert(!entry.write);
    assert(entry.pid == 4321);
    assert(entry.file.device_major == 8u);
    assert(entry.file.device_minor == 1u);
    assert(entry.file.inode == 987654ull);

    // Blocked records carry the "->" marker.
    assert(parse_proc_locks_entry("3: -> FLOCK  ADVISORY  WRITE 555 08:01:111 0 EOF", entry));
    assert(entry.waiting);
    assert(entry.type == "FLOCK");
    assert(entry.pid == 555);

    // Other lock families parse, including the -1 PID of OFD locks.
    assert(parse_proc_locks_entry(
        "4: POSIX  ADVISORY  WRITE 2397839 103:05:2529702 1073741824 1073742335", entry));
    assert(!entry.waiting);
    assert(entry.type == "POSIX");
    assert(entry.write);
    assert(entry.pid == 2397839);
    assert(entry.file.inode == 2529702ull);
    assert(parse_proc_locks_entry("8: OFDLCK ADVISORY WRITE -1 08:01:8713209 128 191", entry));
    assert(entry.type == "OFDLCK");
    assert(entry.pid == -1);

    // Malformed/truncated records are rejected.
    assert(!parse_proc_locks_entry("", entry));
    assert(!parse_proc_locks_entry("garbage", entry));
    assert(!parse_proc_locks_entry("1: FLOCK ADVISORY WRITE 12 08:01 0 EOF", entry));
    assert(!parse_proc_locks_entry("1: FLOCK ADVISORY WRITE 12 08:01:123 0", entry));
    assert(!parse_proc_locks_entry("1: FLOCK ADVISORY WRITE NOTAPID 08:01:123 0 EOF", entry));
    assert(!parse_proc_locks_entry("1: FLOCK ADVISORY WRITE 12 zz:01:123 0 EOF", entry));
    assert(!parse_proc_locks_entry("1: FLOCK ADVISORY WRITE 12 08:01:notino 0 EOF", entry));
    assert(!parse_proc_locks_entry("1: FLOCK ADVISORY 12 08:01:123 0 EOF", entry));
    assert(!parse_proc_locks_entry("1: FLOCK BOGUS WRITE 12 08:01:123 0 EOF", entry));
    assert(!parse_proc_locks_entry("FLOCK ADVISORY WRITE 12 08:01:123 0 EOF", entry));

    const std::string proc_locks =
        "not a lock line\n"
        "1: POSIX  ADVISORY  READ 111 08:01:999 0 EOF\n"
        "2: FLOCK  ADVISORY  WRITE 222 08:01:555 0 EOF\n"
        "3: -> FLOCK  ADVISORY  WRITE 333 08:01:555 0 EOF\n"
        "4: FLOCK  ADVISORY  WRITE 444 103:05:555 0 EOF\n"
        "5: FLOCK  ADVISORY  WRITE 555 08:01:777 0 EOF\n"
        "6: FLOCK  ADVISORY  READ 666 08:01:555 0 EOF\n"
        "7: POSIX  ADVISORY  WRITE 777 08:01:555 0 EOF\n";

    // The waiting ("->") entry is skipped; the active holder wins.
    assert(find_flock_holder_pid(proc_locks, LockFileId{8, 1, 555}) == 222);
    assert(find_proc_lock_holder_pid(proc_locks, LockFileId{8, 1, 555}) == 222);
    assert(find_proc_lock_holder_pid(proc_locks, LockFileId{8, 1, 555}, "POSIX") == 777);
    assert(find_proc_lock_holder_pid(proc_locks, LockFileId{8, 1, 555}, "OFDLCK") == 0);
    // 103:05 is parsed as hexadecimal (major 259, minor 5).
    assert(find_flock_holder_pid(proc_locks, LockFileId{259, 5, 555}) == 444);
    assert(find_flock_holder_pid(proc_locks, LockFileId{8, 1, 777}) == 555);
    assert(find_flock_holder_pid(proc_locks, LockFileId{8, 1, 999}) == 0);
    assert(find_proc_lock_holder_pid(proc_locks, LockFileId{8, 1, 999}) == 111);

    // A blocked record alone must not be reported as an active holder.
    assert(find_flock_holder_pid("3: -> FLOCK  ADVISORY  WRITE 333 08:01:555 0 EOF\n",
                                 LockFileId{8, 1, 555}) == 0);
    // A blocked record listed before the active holder is still skipped.
    assert(find_flock_holder_pid(
               "1: -> FLOCK  ADVISORY  WRITE 333 08:01:555 0 EOF\n"
               "2: FLOCK  ADVISORY  WRITE 222 08:01:555 0 EOF\n",
               LockFileId{8, 1, 555}) == 222);
    // Tolerate CRLF and a missing final newline.
    assert(find_flock_holder_pid("2: FLOCK ADVISORY WRITE 77 08:01:42 0 EOF\r\n",
                                 LockFileId{8, 1, 42}) == 77);
    assert(find_flock_holder_pid("2: FLOCK ADVISORY WRITE 77 08:01:42 0 EOF",
                                 LockFileId{8, 1, 42}) == 77);
    assert(find_flock_holder_pid("", LockFileId{8, 1, 42}) == 0);
}

#if !defined(_WIN32)

struct ChildLock {
    pid_t pid = -1;
    int ready_fd = -1;
    int release_fd = -1;
};

ChildLock start_child_lock(const std::string &path, bool use_flock)
{
    int ready_pipe[2] = {-1, -1};
    int release_pipe[2] = {-1, -1};
    assert(pipe(ready_pipe) == 0);
    assert(pipe(release_pipe) == 0);
    const pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        close(ready_pipe[0]);
        close(release_pipe[1]);
        const int fd = open(path.c_str(), O_RDWR | O_CREAT, 0644);
        if (fd < 0) _exit(10);
        if (use_flock) {
            if (flock(fd, LOCK_EX | LOCK_NB) != 0) _exit(11);
        } else {
            struct flock lock;
            std::memset(&lock, 0, sizeof(lock));
            lock.l_type = F_WRLCK;
            lock.l_whence = SEEK_SET;
            if (fcntl(fd, F_SETLK, &lock) != 0) _exit(12);
        }
        const char ready = 'R';
        if (write(ready_pipe[1], &ready, 1) != 1) _exit(13);
        char release = 0;
        (void)read(release_pipe[0], &release, 1);
        close(release_pipe[0]);
        close(ready_pipe[1]);
        close(fd);
        _exit(0);
    }
    close(ready_pipe[1]);
    close(release_pipe[0]);
    char ready = 0;
    assert(read(ready_pipe[0], &ready, 1) == 1 && ready == 'R');
    return ChildLock{pid, ready_pipe[0], release_pipe[1]};
}

void stop_child_lock(ChildLock &child)
{
    const char release = 'X';
    assert(write(child.release_fd, &release, 1) == 1);
    close(child.release_fd);
    close(child.ready_fd);
    child.release_fd = -1;
    child.ready_fd = -1;
    int status = 0;
    assert(waitpid(child.pid, &status, 0) == child.pid);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    child.pid = -1;
}

void test_probe_files(const std::string &directory)
{
    const int self_pid = static_cast<int>(getpid());

    // Invalid arguments.
    int holder = 123;
    assert(cp0_lock_probe::probe_lock(nullptr, &holder) == -1);
    assert(holder == 0);
    holder = 123;
    assert(cp0_lock_probe::probe_lock("", &holder) == -1);
    assert(holder == 0);
    const std::string free_path = join_path(directory, "free.lock");
    assert(cp0_lock_probe::probe_lock(free_path.c_str(), nullptr) == -1);
    const std::string missing_parent = join_path(directory, "missing/lock");
    holder = 123;
    assert(cp0_lock_probe::probe_lock(missing_parent.c_str(), &holder) == -1);
    assert(holder == 0);

    // A free/missing file is created and reported unlocked, with no lock left behind.
    holder = 123;
    assert(cp0_lock_probe::probe_lock(free_path.c_str(), &holder) == 0);
    assert(holder == 0);
    struct stat st;
    assert(stat(free_path.c_str(), &st) == 0 && S_ISREG(st.st_mode));
    int fd = open(free_path.c_str(), O_RDWR);
    assert(fd >= 0);
    assert(flock(fd, LOCK_EX | LOCK_NB) == 0);
    assert(flock(fd, LOCK_UN) == 0);
    close(fd);

    // An existing free file is reported unlocked too.
    assert(cp0_lock_probe::probe_lock(free_path.c_str(), &holder) == 0);
    assert(holder == 0);

    // Same-process exclusive flock holder.
    const std::string flock_path = join_path(directory, "flock.lock");
    int lock_fd = open(flock_path.c_str(), O_RDWR | O_CREAT, 0644);
    assert(lock_fd >= 0);
    assert(flock(lock_fd, LOCK_EX | LOCK_NB) == 0);
    holder = 0;
    int ret = cp0_lock_probe::probe_lock(flock_path.c_str(), &holder);
    assert(ret > 0);
#if defined(__linux__)
    assert(ret == self_pid);
    assert(holder == self_pid);
#else
    assert(ret == 1);
    assert(holder == 0);
#endif
    assert(flock(lock_fd, LOCK_UN) == 0);
    holder = -1;
    assert(cp0_lock_probe::probe_lock(flock_path.c_str(), &holder) == 0);
    assert(holder == 0);

    // Same-process shared flock holder (READ in /proc/locks) still reports locked.
    assert(flock(lock_fd, LOCK_SH | LOCK_NB) == 0);
    holder = 0;
    ret = cp0_lock_probe::probe_lock(flock_path.c_str(), &holder);
    assert(ret > 0);
#if defined(__linux__)
    assert(ret == self_pid);
    assert(holder == self_pid);
#endif
    assert(flock(lock_fd, LOCK_UN) == 0);
    close(lock_fd);
    holder = -1;
    assert(cp0_lock_probe::probe_lock(flock_path.c_str(), &holder) == 0);
    assert(holder == 0);

#if defined(__linux__)
    // Same-process POSIX record lock. Linux F_GETLK returns F_UNLCK for the
    // calling process's own lock, so the probe recovers the PID from
    // /proc/locks.
    const std::string posix_path = join_path(directory, "posix-self.lock");
    int posix_fd = open(posix_path.c_str(), O_RDWR | O_CREAT, 0644);
    assert(posix_fd >= 0);
    struct flock lock;
    std::memset(&lock, 0, sizeof(lock));
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    assert(fcntl(posix_fd, F_SETLK, &lock) == 0);
    holder = 0;
    ret = cp0_lock_probe::probe_lock(posix_path.c_str(), &holder);
    assert(ret == self_pid);
    assert(holder == self_pid);
    lock.l_type = F_UNLCK;
    assert(fcntl(posix_fd, F_SETLK, &lock) == 0);
    holder = -1;
    assert(cp0_lock_probe::probe_lock(posix_path.c_str(), &holder) == 0);
    assert(holder == 0);
    close(posix_fd);

    // Read-only file: O_RDWR fails with EACCES for a non-root owner, so the
    // probe must fall back to O_RDONLY and still detect a lock.
    const std::string readonly_path = join_path(directory, "readonly.lock");
    int readonly_setup = open(readonly_path.c_str(), O_RDWR | O_CREAT, 0644);
    assert(readonly_setup >= 0);
    assert(fchmod(readonly_setup, 0444) == 0);
    close(readonly_setup);
    holder = 123;
    assert(cp0_lock_probe::probe_lock(readonly_path.c_str(), &holder) == 0);
    assert(holder == 0);
    int readonly_lock_fd = open(readonly_path.c_str(), O_RDONLY);
    assert(readonly_lock_fd >= 0);
    assert(flock(readonly_lock_fd, LOCK_EX | LOCK_NB) == 0);
    holder = 0;
    ret = cp0_lock_probe::probe_lock(readonly_path.c_str(), &holder);
    assert(ret == self_pid);
    assert(holder == self_pid);
    assert(flock(readonly_lock_fd, LOCK_UN) == 0);
    close(readonly_lock_fd);
#endif

    // Cross-process flock holder (the real CheckLock scenario).
    const std::string flock_child_path = join_path(directory, "flock-child.lock");
    ChildLock flock_child = start_child_lock(flock_child_path, true);
    holder = 0;
    ret = cp0_lock_probe::probe_lock(flock_child_path.c_str(), &holder);
    assert(ret > 0);
#if defined(__linux__)
    assert(ret == static_cast<int>(flock_child.pid));
    assert(holder == static_cast<int>(flock_child.pid));
#else
    assert(ret == 1);
    assert(holder == 0);
#endif
    stop_child_lock(flock_child);
    holder = -1;
    assert(cp0_lock_probe::probe_lock(flock_child_path.c_str(), &holder) == 0);
    assert(holder == 0);

    // Cross-process POSIX record lock: F_GETLK supplies the holder PID directly.
    const std::string posix_child_path = join_path(directory, "posix-child.lock");
    ChildLock posix_child = start_child_lock(posix_child_path, false);
    holder = 0;
    ret = cp0_lock_probe::probe_lock(posix_child_path.c_str(), &holder);
    assert(ret > 0);
#if defined(__linux__)
    assert(ret == static_cast<int>(posix_child.pid));
    assert(holder == static_cast<int>(posix_child.pid));
#else
    assert(holder == 0 || holder == static_cast<int>(posix_child.pid));
#endif
    stop_child_lock(posix_child);
    holder = -1;
    assert(cp0_lock_probe::probe_lock(posix_child_path.c_str(), &holder) == 0);
    assert(holder == 0);

    // Non-regular targets are rejected.
    const std::string dir_path = join_path(directory, "subdir.lock");
    assert(mkdir(dir_path.c_str(), 0700) == 0);
    holder = 123;
    assert(cp0_lock_probe::probe_lock(dir_path.c_str(), &holder) == -1);
    assert(holder == 0);
    assert(rmdir(dir_path.c_str()) == 0);

    const std::string fifo_path = join_path(directory, "fifo.lock");
    assert(mkfifo(fifo_path.c_str(), 0600) == 0);
    // Keep a non-blocking reader open so the FIFO open cannot block on any OS.
    const int fifo_reader = open(fifo_path.c_str(), O_RDONLY | O_NONBLOCK);
    assert(fifo_reader >= 0);
    holder = 123;
    assert(cp0_lock_probe::probe_lock(fifo_path.c_str(), &holder) == -1);
    assert(holder == 0);
    close(fifo_reader);
    assert(unlink(fifo_path.c_str()) == 0);

    // A read-only FIFO must not block the probe (the read-only open fallback
    // must stay non-blocking); it is rejected as non-regular.
    assert(mkfifo(fifo_path.c_str(), 0444) == 0);
    holder = 123;
    assert(cp0_lock_probe::probe_lock(fifo_path.c_str(), &holder) == -1);
    assert(holder == 0);
    assert(unlink(fifo_path.c_str()) == 0);

#ifdef O_NOFOLLOW
    const std::string link_target = join_path(directory, "link-target.lock");
    int target_fd = open(link_target.c_str(), O_RDWR | O_CREAT, 0644);
    assert(target_fd >= 0);
    close(target_fd);
    const std::string link_path = join_path(directory, "symlink.lock");
    assert(symlink(link_target.c_str(), link_path.c_str()) == 0);
    holder = 123;
    assert(cp0_lock_probe::probe_lock(link_path.c_str(), &holder) == -1);
    assert(holder == 0);
    assert(unlink(link_path.c_str()) == 0);
    assert(unlink(link_target.c_str()) == 0);
#endif

    // cp0_process_lifecycle::check_lock() delegates to the probe helper.
    const std::string lifecycle_path = join_path(directory, "lifecycle.lock");
    holder = 123;
    assert(cp0_process_lifecycle::check_lock(lifecycle_path.c_str(), &holder) == 0);
    assert(holder == 0);
    assert(cp0_process_lifecycle::check_lock(nullptr, &holder) == -1);
    assert(holder == 0);
    assert(cp0_process_lifecycle::check_lock(lifecycle_path.c_str(), nullptr) == -1);
    int lifecycle_fd = open(lifecycle_path.c_str(), O_RDWR | O_CREAT, 0644);
    assert(lifecycle_fd >= 0);
    assert(flock(lifecycle_fd, LOCK_EX | LOCK_NB) == 0);
    holder = 0;
    ret = cp0_process_lifecycle::check_lock(lifecycle_path.c_str(), &holder);
    assert(ret > 0);
#if defined(__linux__)
    assert(ret == self_pid);
    assert(holder == self_pid);
#endif
    assert(flock(lifecycle_fd, LOCK_UN) == 0);
    close(lifecycle_fd);
    holder = -1;
    assert(cp0_process_lifecycle::check_lock(lifecycle_path.c_str(), &holder) == 0);
    assert(holder == 0);

    assert(unlink(free_path.c_str()) == 0);
    assert(unlink(flock_path.c_str()) == 0);
    assert(unlink(flock_child_path.c_str()) == 0);
    assert(unlink(posix_child_path.c_str()) == 0);
    assert(unlink(lifecycle_path.c_str()) == 0);
#if defined(__linux__)
    assert(unlink(join_path(directory, "posix-self.lock").c_str()) == 0);
    assert(unlink(join_path(directory, "readonly.lock").c_str()) == 0);
#endif
}

#endif

} // namespace

int main()
{
    test_proc_locks_parser();

#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN);
    char directory_template[] = "/tmp/cp0-lock-probe-XXXXXX";
    char *directory = mkdtemp(directory_template);
    assert(directory != nullptr);
    test_probe_files(directory);
    assert(rmdir(directory) == 0);
#endif

    return 0;
}
