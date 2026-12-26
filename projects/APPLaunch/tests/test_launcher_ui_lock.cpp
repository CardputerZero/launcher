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

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
// Forked holder children must keep the default signal dispositions: the parent
// kills them with SIGKILL and inspects the wait status, so doctest's POSIX
// signal handlers are disabled (same approach as cp0_lvgl's
// test_external_process_group.cpp).
#define DOCTEST_CONFIG_NO_POSIX_SIGNALS
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/launcher_ui_lock.hpp"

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
    REQUIRE(dir != nullptr);
    return dir;
}

std::string lock_path(const std::string &dir)
{
    return dir + "/screen.lock";
}

void remove_temp_dir(const std::string &dir, const std::string &path)
{
    CHECK(unlink(path.c_str()) == 0);
    CHECK(rmdir(dir.c_str()) == 0);
}

// Child: take the lock file with flock(LOCK_EX), report readiness through the
// pipe, then hold it until killed. The parent never races against the flock().
pid_t start_holder(const std::string &path, int ready_write_fd)
{
    const pid_t pid = fork();
    if (pid == 0) {
        const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (fd < 0) _exit(2);
        if (flock(fd, LOCK_EX) != 0) _exit(3);
        const char ready = '1';
        if (write(ready_write_fd, &ready, 1) != 1) _exit(4);
        for (;;) pause();
    }
    // Only the parent gets here (the child either loops in pause() above or
    // exited through _exit()), so the doctest assertion never runs in a child.
    REQUIRE(pid > 0);
    return pid;
}

void wait_for_ready(int ready_read_fd)
{
    char ready = 0;
    REQUIRE(read(ready_read_fd, &ready, 1) == 1);
    CHECK(ready == '1');
}

void release_holder(pid_t child)
{
    REQUIRE(kill(child, SIGKILL) == 0);
    int status = 0;
    pid_t waited = -1;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    CHECK(waited == child);
    CHECK(WIFSIGNALED(status));
}

// Redirects the process stdout fd to a temporary file and returns its text.
class CapturedLog
{
public:
    CapturedLog()
    {
        std::fflush(stdout);
        char pattern[] = "/tmp/applaunch-page-ui-lock-stdout.XXXXXX";
        const int file_fd = mkstemp(pattern);
        REQUIRE(file_fd >= 0);
        path_ = pattern;
        saved_fd_ = dup(STDOUT_FILENO);
        REQUIRE(saved_fd_ >= 0);
        const bool redirected = dup2(file_fd, STDOUT_FILENO) == STDOUT_FILENO;
        const bool closed = close(file_fd) == 0;
        // Restore the real stdout before reporting so the failure stays visible.
        if (!redirected || !closed) restore();
        REQUIRE(redirected);
        REQUIRE(closed);
    }

    ~CapturedLog()
    {
        restore();
        if (!path_.empty()) unlink(path_.c_str());
    }

    CapturedLog(const CapturedLog &) = delete;
    CapturedLog &operator=(const CapturedLog &) = delete;

    std::string finish()
    {
        restore();
        std::ifstream input(path_, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        input.close();
        CHECK(unlink(path_.c_str()) == 0);
        path_.clear();
        return text;
    }

private:
    void restore()
    {
        if (saved_fd_ < 0) return;
        std::fflush(stdout);
        CHECK(dup2(saved_fd_, STDOUT_FILENO) == STDOUT_FILENO);
        CHECK(close(saved_fd_) == 0);
        saved_fd_ = -1;
    }

    std::string path_;
    int saved_fd_ = -1;
};

void test_begin_frame_and_end_frame(const std::string &path)
{
    std::vector<bool> events;
    PageUiLock lock(path, [&events](bool locked) { events.push_back(locked); });

    CHECK(lock.path() == path);
    CHECK(!lock.owns());

    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    // begin_frame is idempotent while the frame already owns the token.
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    CHECK(events.empty());

    // end_frame (runner before_sleep) releases the token before sleeping.
    lock.end_frame();
    CHECK(!lock.owns());
    CHECK(events.empty());

    // The next frame can take the token again.
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.end_frame();
    CHECK(!lock.owns());

    // shutdown releases a held token during teardown.
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.shutdown();
    CHECK(!lock.owns());
    CHECK(events.empty());
}

void test_busy_callback_once_and_resume(const std::string &path)
{
    std::vector<bool> events;
    PageUiLock lock(path);
    lock.set_callback([&events](bool locked) { events.push_back(locked); });

    int ready[2];
    REQUIRE(pipe(ready) == 0);
    const pid_t child = start_holder(path, ready[1]);
    CHECK(close(ready[1]) == 0);
    wait_for_ready(ready[0]);
    CHECK(close(ready[0]) == 0);

    // Another program owns the screen: the gate closes and reports the busy
    // transition exactly once, no matter how often the runner asks.
    CHECK(!lock.begin_frame());
    CHECK(!lock.owns());
    CHECK(events == (std::vector<bool>{true}));
    CHECK(!lock.begin_frame());
    CHECK(!lock.begin_frame());
    CHECK(events == (std::vector<bool>{true}));
    // before_sleep runs on paused iterations too; it must not reset the paused
    // state or report busy again.
    lock.end_frame();
    CHECK(!lock.begin_frame());
    CHECK(events == (std::vector<bool>{true}));

    release_holder(child);

    // Once the holder is gone the next frame acquires and reports the release
    // transition once.
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    CHECK(events == (std::vector<bool>{true, false}));
    CHECK(lock.begin_frame());
    CHECK(events == (std::vector<bool>{true, false}));

    lock.end_frame();
    CHECK(!lock.owns());
    CHECK(events == (std::vector<bool>{true, false}));
}

void test_external_app_handoff(const std::string &path)
{
    std::vector<bool> events;
    PageUiLock lock(path, [&events](bool locked) { events.push_back(locked); });

    CHECK(lock.begin_frame());
    CHECK(lock.owns());

    // C1: Launch::launch_Exec yields the page UI lock before ExecBlocking so
    // an external app can take the screen; external apps never use the lock.
    lock.yield_for_external_app();
    CHECK(!lock.owns());
    CHECK(events.empty());

    int ready[2];
    REQUIRE(pipe(ready) == 0);
    const pid_t child = start_holder(path, ready[1]);
    CHECK(close(ready[1]) == 0);
    wait_for_ready(ready[0]);
    CHECK(close(ready[0]) == 0);

    // The external app holds the screen: reclaim must fail so the launcher
    // does not paint over it.
    CHECK(!lock.reclaim_after_external_app());
    CHECK(!lock.owns());
    CHECK(events.empty());

    release_holder(child);

    // The child exited: the launcher takes its page UI lock back before it
    // repaints the restored page UI.
    CHECK(lock.reclaim_after_external_app());
    CHECK(lock.owns());
    CHECK(events.empty());

    lock.end_frame();
    CHECK(!lock.owns());
    CHECK(events.empty());
}

void test_unavailable_lock_path(const std::string &dir)
{
    std::vector<bool> events;
    PageUiLock lock(dir + "/missing/screen.lock",
                    [&events](bool locked) { events.push_back(locked); });

    // No usable lock file: the gate stays open (draw without a token) and the
    // lock must not be reported as busy to the UI.
    CHECK(lock.begin_frame());
    CHECK(!lock.owns());
    CHECK(events.empty());
    const PageUiLock::Status unavailable_status = lock.status();
    CHECK(!unavailable_status.owns);
    CHECK(!unavailable_status.paused);
    CHECK(unavailable_status.unavailable);
    CHECK(unavailable_status.holder_pid == -1);
    CHECK(unavailable_status.paused_ms == 0);
    CHECK(lock.begin_frame());
    CHECK(!lock.owns());
    CHECK(events.empty());
    lock.end_frame();
    CHECK(!lock.owns());
    CHECK(events.empty());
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
    CHECK(!lock.owns());
    CHECK(lock.reclaim_after_external_app());
    CHECK(!lock.owns());
    CHECK(events.empty());

    // Proof that reclaim did not acquire the token: another opener can take it
    // while the PageUiLock object is still alive.
    launcher_ui_lock::ScreenToken other(path);
    CHECK(other.try_acquire() == launcher_ui_lock::Acquire::acquired);
    other.release();
}

void test_busy_status_and_pause_duration_logs(const std::string &path)
{
    // Hold the token from the same process with an independent open file
    // description: flock() conflicts even inside one process, and Linux
    // /proc/locks reports this process as the holder.
    ScreenToken holder(path);
    CHECK(holder.try_acquire() == launcher_ui_lock::Acquire::acquired);

    PageUiLock lock(path);
    CHECK(!lock.status().owns);
    CHECK(!lock.status().paused);

    // Capture the C9 logs across the busy/release transitions. The snapshots
    // are asserted after capture.finish() restores stdout, otherwise doctest's
    // failure output would land in the captured file and be discarded.
    std::string text;
    bool begin_busy = true;
    bool begin_resumed = false;
    bool owns_after_resume = false;
    PageUiLock::Status busy_status;
    PageUiLock::Status later_status;
    PageUiLock::Status resumed_status;
    {
        CapturedLog capture;
        begin_busy = lock.begin_frame();
        busy_status = lock.status();
        // Pause duration is measured with steady_clock from the first busy
        // observation until the release/reclaim.
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        later_status = lock.status();
        holder.release();
        begin_resumed = lock.begin_frame();
        owns_after_resume = lock.owns();
        resumed_status = lock.status();
        lock.end_frame();
        text = capture.finish();
    }

    CHECK(!begin_busy);
    CHECK(!busy_status.owns);
    CHECK(busy_status.paused);
    CHECK(!busy_status.unavailable);
#if defined(__linux__)
    CHECK(busy_status.holder_pid == static_cast<std::int64_t>(getpid()));
#else
    CHECK(busy_status.holder_pid == -1);
#endif
    CHECK(busy_status.paused_ms >= 0);
    CHECK(later_status.paused);
    CHECK(later_status.paused_ms >= busy_status.paused_ms);
    CHECK(later_status.paused_ms >= 10);
    CHECK(begin_resumed);
    CHECK(owns_after_resume);
    CHECK(resumed_status.owns);
    CHECK(!resumed_status.paused);
    CHECK(resumed_status.holder_pid == -1);
    CHECK(resumed_status.paused_ms == 0);

    CHECK(text.find("[UI_LOCK] page UI lock held by another program (") != std::string::npos);
    CHECK(text.find("page UI lock held by another program") != std::string::npos);
    CHECK(text.find("UI paused") != std::string::npos);
    CHECK(text.find(path + ", holder pid=") != std::string::npos);
#if defined(__linux__)
    const std::string expected_pid = "holder pid=" + std::to_string(static_cast<long long>(getpid())) + ")";
    CHECK(text.find(expected_pid) != std::string::npos);
#else
    CHECK(text.find("holder pid=unknown") != std::string::npos);
#endif
    CHECK(text.find("[UI_LOCK] page UI lock released, UI resumed after ") != std::string::npos);
    long long logged_ms = -1;
    const std::size_t marker = text.find("page UI lock released, UI resumed after ");
    REQUIRE(marker != std::string::npos);
    CHECK(std::sscanf(text.c_str() + marker, "page UI lock released, UI resumed after %lld ms", &logged_ms) == 1);
    CHECK(logged_ms >= 10);
}

void test_shutdown_resets_pause_state(const std::string &path)
{
    ScreenToken holder(path);
    CHECK(holder.try_acquire() == launcher_ui_lock::Acquire::acquired);

    PageUiLock lock(path);
    CHECK(!lock.begin_frame());
    CHECK(lock.status().paused);
#if defined(__linux__)
    CHECK(lock.status().holder_pid == static_cast<std::int64_t>(getpid()));
#endif
    lock.shutdown();
    const PageUiLock::Status status = lock.status();
    CHECK(!status.paused);
    CHECK(status.holder_pid == -1);
    CHECK(status.paused_ms == 0);
    holder.release();
}

void test_reclaim_logs_pause_duration_after_yield(const std::string &path)
{
    // A yield while paused re-anchors the pause timer; reclaiming the token
    // after the hand-off still reports the resume with a pause duration.
    ScreenToken holder(path);
    CHECK(holder.try_acquire() == launcher_ui_lock::Acquire::acquired);

    std::vector<bool> events;
    PageUiLock lock(path, [&events](bool locked) { events.push_back(locked); });
    CHECK(!lock.begin_frame());
    CHECK(events == (std::vector<bool>{true}));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));

    lock.yield_for_external_app();
    CHECK(!lock.owns());
    CHECK(lock.status().paused);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    holder.release();

    std::string text;
    bool reclaimed = false;
    {
        CapturedLog capture;
        reclaimed = lock.reclaim_after_external_app();
        text = capture.finish();
    }
    CHECK(reclaimed);
    CHECK(lock.owns());
    CHECK(events == (std::vector<bool>{true, false}));
    CHECK(text.find("[UI_LOCK] page UI lock released, UI resumed after ") != std::string::npos);
    long long logged_ms = -1;
    const std::size_t marker = text.find("page UI lock released, UI resumed after ");
    REQUIRE(marker != std::string::npos);
    CHECK(std::sscanf(text.c_str() + marker, "page UI lock released, UI resumed after %lld ms", &logged_ms) == 1);
    CHECK(logged_ms >= 5);
    lock.end_frame();
}

void test_busy_reclaim_then_auto_resume_clears_pending(const std::string &path)
{
    std::vector<bool> events;
    PageUiLock lock(path, [&events](bool locked) { events.push_back(locked); });
    CHECK(lock.begin_frame());
    CHECK(lock.owns());

    // launch_Exec yields the token; a token-aware external program takes it.
    lock.yield_for_external_app();
    int ready[2];
    REQUIRE(pipe(ready) == 0);
    const pid_t child = start_holder(path, ready[1]);
    CHECK(close(ready[1]) == 0);
    wait_for_ready(ready[0]);
    CHECK(close(ready[0]) == 0);

    // The child still owns the screen when launch_Exec tries to reclaim.
    CHECK(!lock.reclaim_after_external_app());
    CHECK(!lock.owns());

    // The runner gate reports busy, then auto-resumes once the child exits.
    CHECK(!lock.begin_frame());
    release_holder(child);
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    CHECK(events == (std::vector<bool>{true, false}));
    lock.end_frame();
    CHECK(!lock.owns());

    // The failed reclaim's pending state must be gone: a later yield with no
    // token held must not make reclaim acquire one.
    lock.yield_for_external_app();
    CHECK(lock.reclaim_after_external_app());
    CHECK(!lock.owns());
    launcher_ui_lock::ScreenToken other(path);
    CHECK(other.try_acquire() == launcher_ui_lock::Acquire::acquired);
    other.release();
}

} // namespace

TEST_CASE("PageUiLock gate, external-app hand-off and C9 diagnostics")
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
}
