/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

// PageUiLock unit tests: the APPLaunch page UI lock gate and the C1 hand-off
// around external apps (Launch::launch_Exec). Child processes hold the lock
// file with flock(LOCK_EX), exactly like an external program owning the
// framebuffer. C9 diagnostics (holder pid, pause duration and status) are
// asserted as well.

#include "../main/ui/launcher_ui_lock.hpp"

#include <cassert>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using launcher_ui_lock::PageUiLock;
using launcher_ui_lock::ScreenToken;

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

// Redirects the process stderr fd to a temporary file and returns its text.
class CapturedStderr
{
public:
    CapturedStderr()
    {
        std::fflush(stderr);
        char pattern[] = "/tmp/applaunch-page-ui-lock-stderr.XXXXXX";
        const int file_fd = mkstemp(pattern);
        assert(file_fd >= 0);
        path_ = pattern;
        saved_fd_ = dup(STDERR_FILENO);
        assert(saved_fd_ >= 0);
        assert(dup2(file_fd, STDERR_FILENO) == STDERR_FILENO);
        assert(close(file_fd) == 0);
    }

    ~CapturedStderr()
    {
        restore();
        if (!path_.empty()) unlink(path_.c_str());
    }

    CapturedStderr(const CapturedStderr &) = delete;
    CapturedStderr &operator=(const CapturedStderr &) = delete;

    std::string finish()
    {
        restore();
        std::ifstream input(path_, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        input.close();
        assert(unlink(path_.c_str()) == 0);
        path_.clear();
        return text;
    }

private:
    void restore()
    {
        if (saved_fd_ < 0) return;
        std::fflush(stderr);
        assert(dup2(saved_fd_, STDERR_FILENO) == STDERR_FILENO);
        assert(close(saved_fd_) == 0);
        saved_fd_ = -1;
    }

    std::string path_;
    int saved_fd_ = -1;
};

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
    const PageUiLock::Status unavailable_status = lock.status();
    assert(!unavailable_status.owns);
    assert(!unavailable_status.paused);
    assert(unavailable_status.unavailable);
    assert(unavailable_status.holder_pid == -1);
    assert(unavailable_status.paused_ms == 0);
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

void test_busy_status_and_pause_duration_logs(const std::string &path)
{
    // Hold the token from the same process with an independent open file
    // description: flock() conflicts even inside one process, and Linux
    // /proc/locks reports this process as the holder.
    ScreenToken holder(path);
    assert(holder.try_acquire() == launcher_ui_lock::Acquire::acquired);

    PageUiLock lock(path);
    assert(!lock.status().owns);
    assert(!lock.status().paused);

    std::string text;
    {
        CapturedStderr capture;
        assert(!lock.begin_frame());
        const PageUiLock::Status busy_status = lock.status();
        assert(!busy_status.owns);
        assert(busy_status.paused);
        assert(!busy_status.unavailable);
#if defined(__linux__)
        assert(busy_status.holder_pid == static_cast<std::int64_t>(getpid()));
#else
        assert(busy_status.holder_pid == -1);
#endif
        assert(busy_status.paused_ms >= 0);

        // Pause duration is measured with steady_clock from the first busy
        // observation until the release/reclaim.
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        const PageUiLock::Status later_status = lock.status();
        assert(later_status.paused);
        assert(later_status.paused_ms >= busy_status.paused_ms);
        assert(later_status.paused_ms >= 10);

        holder.release();
        assert(lock.begin_frame());
        assert(lock.owns());
        const PageUiLock::Status resumed_status = lock.status();
        assert(resumed_status.owns);
        assert(!resumed_status.paused);
        assert(resumed_status.holder_pid == -1);
        assert(resumed_status.paused_ms == 0);
        lock.end_frame();
        text = capture.finish();
    }

    assert(text.find("[UI_LOCK] page UI lock held by another program (") != std::string::npos);
    assert(text.find("page UI lock held by another program") != std::string::npos);
    assert(text.find("UI paused") != std::string::npos);
    assert(text.find(path + ", holder pid=") != std::string::npos);
#if defined(__linux__)
    const std::string expected_pid = "holder pid=" + std::to_string(static_cast<long long>(getpid())) + ")";
    assert(text.find(expected_pid) != std::string::npos);
#else
    assert(text.find("holder pid=unknown") != std::string::npos);
#endif
    assert(text.find("[UI_LOCK] page UI lock released, UI resumed after ") != std::string::npos);
    long long logged_ms = -1;
    const std::size_t marker = text.find("page UI lock released, UI resumed after ");
    assert(marker != std::string::npos);
    assert(std::sscanf(text.c_str() + marker, "page UI lock released, UI resumed after %lld ms", &logged_ms) == 1);
    assert(logged_ms >= 10);
}

void test_shutdown_resets_pause_state(const std::string &path)
{
    ScreenToken holder(path);
    assert(holder.try_acquire() == launcher_ui_lock::Acquire::acquired);

    PageUiLock lock(path);
    assert(!lock.begin_frame());
    assert(lock.status().paused);
#if defined(__linux__)
    assert(lock.status().holder_pid == static_cast<std::int64_t>(getpid()));
#endif
    lock.shutdown();
    const PageUiLock::Status status = lock.status();
    assert(!status.paused);
    assert(status.holder_pid == -1);
    assert(status.paused_ms == 0);
    holder.release();
}

void test_reclaim_logs_pause_duration_after_yield(const std::string &path)
{
    // A yield while paused re-anchors the pause timer; reclaiming the token
    // after the hand-off still reports the resume with a pause duration.
    ScreenToken holder(path);
    assert(holder.try_acquire() == launcher_ui_lock::Acquire::acquired);

    std::vector<bool> events;
    PageUiLock lock(path, [&events](bool locked) { events.push_back(locked); });
    assert(!lock.begin_frame());
    assert(events == (std::vector<bool>{true}));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));

    lock.yield_for_external_app();
    assert(!lock.owns());
    assert(lock.status().paused);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    holder.release();

    std::string text;
    {
        CapturedStderr capture;
        assert(lock.reclaim_after_external_app());
        text = capture.finish();
    }
    assert(lock.owns());
    assert(events == (std::vector<bool>{true, false}));
    assert(text.find("[UI_LOCK] page UI lock released, UI resumed after ") != std::string::npos);
    long long logged_ms = -1;
    const std::size_t marker = text.find("page UI lock released, UI resumed after ");
    assert(marker != std::string::npos);
    assert(std::sscanf(text.c_str() + marker, "page UI lock released, UI resumed after %lld ms", &logged_ms) == 1);
    assert(logged_ms >= 5);
    lock.end_frame();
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
    test_busy_status_and_pause_duration_logs(path);
    test_shutdown_resets_pause_state(path);
    test_reclaim_logs_pause_duration_after_yield(path);

    remove_temp_dir(dir, path);
    std::puts("test_launcher_ui_lock: ok");
    return 0;
}
