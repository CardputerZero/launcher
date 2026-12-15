/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_ui_lock.hpp"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using cp0::ui_lock::Acquire;
using cp0::ui_lock::ScreenToken;

namespace {

std::string make_temp_dir()
{
    char pattern[] = "/tmp/cp0-ui-lock-test.XXXXXX";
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
    unlink(path.c_str());
    rmdir(dir.c_str());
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
    wait_for_ready(ready[0]);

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
    close(ready[0]);
    close(ready[1]);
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

void test_blocking_acquire_waits_for_holder(const std::string &path)
{
    int ready[2];
    assert(pipe(ready) == 0);
    const pid_t child = start_holder(path, ready[1]);
    wait_for_ready(ready[0]);

    ScreenToken token(path);
    assert(token.try_acquire() == Acquire::busy);
    int started[2];
    assert(pipe(started) == 0);
    std::atomic<bool> acquired{false};
    std::thread waiter([&] {
        const char ready_byte = '1';
        assert(write(started[1], &ready_byte, 1) == 1);
        acquired.store(token.acquire_blocking() == Acquire::acquired, std::memory_order_release);
    });
    char started_byte = 0;
    assert(read(started[0], &started_byte, 1) == 1);
    usleep(50000);
    assert(!acquired.load(std::memory_order_acquire));
    assert(kill(child, SIGKILL) == 0);
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    waiter.join();
    assert(acquired.load(std::memory_order_acquire));
    assert(token.owns());
    token.release();
    close(started[0]);
    close(started[1]);
    close(ready[0]);
    close(ready[1]);
}

void test_blocking_acquire_reopens_recreated_file(const std::string &path)
{
    int ready[2];
    assert(pipe(ready) == 0);
    const pid_t child = start_holder(path, ready[1]);
    wait_for_ready(ready[0]);

    ScreenToken token(path);
    assert(token.try_acquire() == Acquire::busy);
    int started[2];
    assert(pipe(started) == 0);
    std::atomic<bool> acquired{false};
    std::thread waiter([&] {
        const char ready_byte = '1';
        assert(write(started[1], &ready_byte, 1) == 1);
        acquired.store(token.acquire_blocking() == Acquire::acquired, std::memory_order_release);
    });
    char started_byte = 0;
    assert(read(started[0], &started_byte, 1) == 1);
    usleep(50000);

    assert(unlink(path.c_str()) == 0);
    const int new_fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    assert(new_fd >= 0);
    close(new_fd);

    assert(kill(child, SIGKILL) == 0);
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    waiter.join();
    assert(acquired.load(std::memory_order_acquire));
    assert(token.owns());

    ScreenToken other(path);
    assert(other.try_acquire() == Acquire::busy);
    token.release();
    assert(other.try_acquire() == Acquire::acquired);
    other.release();

    close(started[0]);
    close(started[1]);
    close(ready[0]);
    close(ready[1]);
    assert(unlink(path.c_str()) == 0);
}

void test_active_token_suspend_resume(const std::string &path)
{
    ScreenToken token(path);
    {
        cp0::ui_lock::ActiveScreenTokenScope scope(token);
        assert(token.try_acquire() == Acquire::acquired);
        {
            cp0::ui_lock::ActiveTokenSuspension outer;
            assert(!token.owns());
            cp0::ui_lock::ActiveTokenSuspension inner;
            assert(!token.owns());

            ScreenToken other(path);
            assert(other.try_acquire() == Acquire::acquired);
            other.release();

            (void)cp0::ui_lock::consume_active_token_refresh();
            inner.resume();
            assert(!token.owns());
            assert(other.try_acquire() == Acquire::acquired);
            other.release();

            outer.resume();
            assert(token.owns());
            assert(cp0::ui_lock::consume_active_token_refresh());
            assert(!cp0::ui_lock::consume_active_token_refresh());
            outer.resume();
            assert(token.owns());
        }
        assert(token.owns());
    }
    cp0::ui_lock::ActiveTokenSuspension outside_scope;
    assert(token.owns());
    assert(!cp0::ui_lock::consume_active_token_refresh());
    token.release();
}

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
    test_blocking_acquire_waits_for_holder(path);
    test_blocking_acquire_reopens_recreated_file(path);
    test_active_token_suspend_resume(path);

    remove_temp_dir(dir, path);
    std::puts("test_ui_lock: ok");
    return 0;
}
