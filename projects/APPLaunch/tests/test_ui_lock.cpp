/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

// ScreenToken unit tests moved from ext_components/cp0_lvgl/tests/test_ui_lock.cpp.
// The page UI lock is APPLaunch-owned now (main/ui/launcher_ui_lock.{hpp,cpp});
// cp0_lvgl and the other programs built on it never touch this token.

#include "../main/ui/launcher_ui_lock.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using launcher_ui_lock::Acquire;
using launcher_ui_lock::ScreenToken;

namespace {

std::string make_temp_dir()
{
    char pattern[] = "/tmp/applaunch-ui-lock-test.XXXXXX";
    const char *dir = mkdtemp(pattern);
    assert(dir);
    return dir;
}

std::string lock_path(const std::string &dir)
{
    return dir + "/screen.lock";
}

void remove_temp_dir(const std::string &dir, const std::string &path)
{
    assert(unlink(path.c_str()) == 0);
    assert(rmdir(dir.c_str()) == 0);
}

// Child: take the token and keep it until it is killed. Reports readiness
// through the pipe so the parent never races against the flock().
pid_t start_holder(const std::string &path, int ready_write_fd)
{
    const pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (fd < 0) _exit(2);
        if (flock(fd, LOCK_EX) != 0) _exit(3);
        const char ready = '1';
        if (write(ready_write_fd, &ready, 1) != 1) _exit(4);
        for (;;) pause();
    }
    return pid;
}

void wait_for_ready(int ready_read_fd)
{
    char ready = 0;
    assert(read(ready_read_fd, &ready, 1) == 1);
    assert(ready == '1');
}

void test_acquire_and_release(const std::string &path)
{
    ScreenToken token(path);
    assert(token.try_acquire() == Acquire::acquired);
    assert(token.owns());
    assert(token.path() == path);
    token.release();
    assert(!token.owns());
    assert(token.try_acquire() == Acquire::acquired);
    token.release();
}

void test_two_tokens_in_one_process(const std::string &path)
{
    ScreenToken first(path);
    ScreenToken second(path);
    assert(first.try_acquire() == Acquire::acquired);
    // flock() is per open file description: a second open() conflicts even
    // inside one process.
    assert(second.try_acquire() == Acquire::busy);
    first.release();
    assert(second.try_acquire() == Acquire::acquired);
    second.release();
}

void test_busy_until_holder_dies(const std::string &path)
{
    int ready[2];
    assert(pipe(ready) == 0);
    const pid_t child = start_holder(path, ready[1]);
    assert(close(ready[1]) == 0);
    wait_for_ready(ready[0]);
    assert(close(ready[0]) == 0);

    ScreenToken token(path);
    assert(token.try_acquire() == Acquire::busy);
    assert(!token.owns());

    // The kernel drops the flock when the holder dies: no cleanup protocol.
    assert(kill(child, SIGKILL) == 0);
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFSIGNALED(status));

    assert(token.try_acquire() == Acquire::acquired);
    token.release();
}

void test_recreated_file(const std::string &path)
{
    ScreenToken token(path);
    assert(token.try_acquire() == Acquire::acquired);
    token.release();
    assert(unlink(path.c_str()) == 0);
    // The token must reopen the path instead of keeping the stale inode.
    assert(token.try_acquire() == Acquire::acquired);
    token.release();
}

void test_unavailable_path(const std::string &dir)
{
    ScreenToken token(dir + "/missing/screen.lock");
    assert(token.try_acquire() == Acquire::unavailable);
    assert(!token.owns());
    token.release();
}

#if defined(LOCK_TEST_WRAP_FLOCK)
std::string g_replace_path;
bool g_replace_pending = false;

extern "C" int __real_flock(int fd, int operation);
extern "C" int __wrap_flock(int fd, int operation)
{
    if (g_replace_pending && !g_replace_path.empty()) {
        g_replace_pending = false;
        assert(unlink(g_replace_path.c_str()) == 0);
        const int new_fd = open(g_replace_path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        assert(new_fd >= 0);
        close(new_fd);
    }
    return __real_flock(fd, operation);
}

void test_inode_replaced_before_flock(const std::string &path)
{
    g_replace_path = path;
    g_replace_pending = true;
    ScreenToken token(path);
    assert(token.try_acquire() == Acquire::acquired);
    assert(token.owns());
    g_replace_path.clear();
    g_replace_pending = false;

    ScreenToken other(path);
    assert(other.try_acquire() == Acquire::busy);
    token.release();
    assert(other.try_acquire() == Acquire::acquired);
    other.release();
}
#endif

} // namespace

int main()
{
    const std::string dir = make_temp_dir();
    const std::string path = lock_path(dir);

    test_acquire_and_release(path);
    test_two_tokens_in_one_process(path);
    test_busy_until_holder_dies(path);
    test_recreated_file(path);
    test_unavailable_path(dir);
#if defined(LOCK_TEST_WRAP_FLOCK)
    test_inode_replaced_before_flock(path);
#endif

    remove_temp_dir(dir, path);
    std::puts("test_ui_lock: ok");
    return 0;
}
