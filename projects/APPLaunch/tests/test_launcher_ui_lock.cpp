/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

// PageUiLock unit tests: the APPLaunch page UI lock gate and the C1 hand-off
// around external apps (Launch::launch_Exec). Child processes hold the lock
// file with flock(LOCK_EX), exactly like an external program owning the
// framebuffer.

#include "../main/ui/launcher_ui_lock.hpp"

#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using launcher_ui_lock::PageUiLock;

namespace {

std::string make_temp_dir()
{
    char pattern[] = "/tmp/applaunch-page-ui-lock-test.XXXXXX";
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

// Child: take the lock file with flock(LOCK_EX), report readiness through the
// pipe, then hold it until killed. The parent never races against the flock().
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

void release_holder(pid_t child)
{
    assert(kill(child, SIGKILL) == 0);
    int status = 0;
    pid_t waited = -1;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    assert(waited == child);
    assert(WIFSIGNALED(status));
}

void test_begin_frame_and_end_frame(const std::string &path)
{
    std::vector<bool> events;
    PageUiLock lock(path, [&events](bool locked) { events.push_back(locked); });

    assert(lock.path() == path);
    assert(!lock.owns());

    assert(lock.begin_frame());
    assert(lock.owns());
    // begin_frame is idempotent while the frame already owns the token.
    assert(lock.begin_frame());
    assert(lock.owns());
    assert(events.empty());

    // end_frame (runner before_sleep) releases the token before sleeping.
    lock.end_frame();
    assert(!lock.owns());
    assert(events.empty());

    // The next frame can take the token again.
    assert(lock.begin_frame());
    assert(lock.owns());
    lock.end_frame();
    assert(!lock.owns());

    // shutdown releases a held token during teardown.
    assert(lock.begin_frame());
    assert(lock.owns());
    lock.shutdown();
    assert(!lock.owns());
    assert(events.empty());
}

void test_busy_callback_once_and_resume(const std::string &path)
{
    std::vector<bool> events;
    PageUiLock lock(path);
    lock.set_callback([&events](bool locked) { events.push_back(locked); });

    int ready[2];
    assert(pipe(ready) == 0);
    const pid_t child = start_holder(path, ready[1]);
    assert(close(ready[1]) == 0);
    wait_for_ready(ready[0]);
    assert(close(ready[0]) == 0);

    // Another program owns the screen: the gate closes and reports the busy
    // transition exactly once, no matter how often the runner asks.
    assert(!lock.begin_frame());
    assert(!lock.owns());
    assert(events == (std::vector<bool>{true}));
    assert(!lock.begin_frame());
    assert(!lock.begin_frame());
    assert(events == (std::vector<bool>{true}));
    // before_sleep runs on paused iterations too; it must not reset the paused
    // state or report busy again.
    lock.end_frame();
    assert(!lock.begin_frame());
    assert(events == (std::vector<bool>{true}));

    release_holder(child);

    // Once the holder is gone the next frame acquires and reports the release
    // transition once.
    assert(lock.begin_frame());
    assert(lock.owns());
    assert(events == (std::vector<bool>{true, false}));
    assert(lock.begin_frame());
    assert(events == (std::vector<bool>{true, false}));

    lock.end_frame();
    assert(!lock.owns());
    assert(events == (std::vector<bool>{true, false}));
}

void test_external_app_handoff(const std::string &path)
{
    std::vector<bool> events;
    PageUiLock lock(path, [&events](bool locked) { events.push_back(locked); });

    assert(lock.begin_frame());
    assert(lock.owns());

    // C1: Launch::launch_Exec yields the page UI lock before ExecBlocking so
    // an external app can take the screen; external apps never use the lock.
    lock.yield_for_external_app();
    assert(!lock.owns());
    assert(events.empty());

    int ready[2];
    assert(pipe(ready) == 0);
    const pid_t child = start_holder(path, ready[1]);
    assert(close(ready[1]) == 0);
    wait_for_ready(ready[0]);
    assert(close(ready[0]) == 0);

    // The external app holds the screen: reclaim must fail so the launcher
    // does not paint over it.
    assert(!lock.reclaim_after_external_app());
    assert(!lock.owns());
    assert(events.empty());

    release_holder(child);

    // The child exited: the launcher takes its page UI lock back before it
    // repaints the restored page UI.
    assert(lock.reclaim_after_external_app());
    assert(lock.owns());
    assert(events.empty());

    lock.end_frame();
    assert(!lock.owns());
    assert(events.empty());
}

void test_unavailable_lock_path(const std::string &dir)
{
    std::vector<bool> events;
    PageUiLock lock(dir + "/missing/screen.lock",
                    [&events](bool locked) { events.push_back(locked); });

    // No usable lock file: the gate stays open (draw without a token) and the
    // lock must not be reported as busy to the UI.
    assert(lock.begin_frame());
    assert(!lock.owns());
    assert(events.empty());
    assert(lock.begin_frame());
    assert(!lock.owns());
    assert(events.empty());
    lock.end_frame();
    assert(!lock.owns());
    assert(events.empty());
}

void test_external_app_without_runner_hooks(const std::string &path)
{
    std::vector<bool> events;
    PageUiLock lock(path, [&events](bool locked) { events.push_back(locked); });

    // Builds that do not wire the runner hooks (for example the desktop
    // emulator) never call begin_frame(), so launching an external app has no
    // page UI lock to yield. reclaim_after_external_app() must then report
    // that drawing is allowed without taking ownership of the lock file.
    lock.yield_for_external_app();
    assert(!lock.owns());
    assert(lock.reclaim_after_external_app());
    assert(!lock.owns());
    assert(events.empty());

    // Proof that reclaim did not acquire the token: another opener can take it
    // while the PageUiLock object is still alive.
    launcher_ui_lock::ScreenToken other(path);
    assert(other.try_acquire() == launcher_ui_lock::Acquire::acquired);
    other.release();
}

void test_busy_reclaim_then_auto_resume_clears_pending(const std::string &path)
{
    std::vector<bool> events;
    PageUiLock lock(path, [&events](bool locked) { events.push_back(locked); });
    assert(lock.begin_frame());
    assert(lock.owns());

    // launch_Exec yields the token; a token-aware external program takes it.
    lock.yield_for_external_app();
    int ready[2];
    assert(pipe(ready) == 0);
    const pid_t child = start_holder(path, ready[1]);
    assert(close(ready[1]) == 0);
    wait_for_ready(ready[0]);
    assert(close(ready[0]) == 0);

    // The child still owns the screen when launch_Exec tries to reclaim.
    assert(!lock.reclaim_after_external_app());
    assert(!lock.owns());

    // The runner gate reports busy, then auto-resumes once the child exits.
    assert(!lock.begin_frame());
    release_holder(child);
    assert(lock.begin_frame());
    assert(lock.owns());
    assert(events == (std::vector<bool>{true, false}));
    lock.end_frame();
    assert(!lock.owns());

    // The failed reclaim's pending state must be gone: a later yield with no
    // token held must not make reclaim acquire one.
    lock.yield_for_external_app();
    assert(lock.reclaim_after_external_app());
    assert(!lock.owns());
    launcher_ui_lock::ScreenToken other(path);
    assert(other.try_acquire() == launcher_ui_lock::Acquire::acquired);
    other.release();
}

} // namespace

int main()
{
    const std::string dir = make_temp_dir();
    const std::string path = lock_path(dir);

    test_begin_frame_and_end_frame(path);
    test_busy_callback_once_and_resume(path);
    test_external_app_handoff(path);
    test_unavailable_lock_path(dir);
    test_external_app_without_runner_hooks(path);
    test_busy_reclaim_then_auto_resume_clears_pending(path);

    remove_temp_dir(dir, path);
    std::puts("test_launcher_ui_lock: ok");
    return 0;
}
