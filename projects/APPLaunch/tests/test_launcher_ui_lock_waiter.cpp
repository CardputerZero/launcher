/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

// C2 page UI lock wake-waiter tests (APPLaunch-owned launcher_ui_lock).
//
// A waiter watches an observed-busy lock with a blocking flock(LOCK_EX) on a
// separate open file description, unlocks and closes it as soon as the holder
// releases, and then invokes the injected wake callback (cp0_lvgl_wake() in
// main.cpp). Holders are same-process threads with their own open()+flock()
// fds so the test never forks while waiter threads are running; the one
// no-waiter check runs in a fresh exec'd child so /proc/self/task can prove no
// waiter thread was started without a wake callback.

#define DOCTEST_CONFIG_NO_POSIX_SIGNALS
#define DOCTEST_CONFIG_IMPLEMENT
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/launcher_ui_lock.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <dirent.h>
#endif

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using launcher_ui_lock::Acquire;
using launcher_ui_lock::PageUiLock;
using launcher_ui_lock::ScreenToken;

static std::atomic<bool> fail_next_waiter_thread{false};

#if defined(__linux__)
static std::atomic<bool> fail_waiter_open{false};
static std::atomic<int> waiter_open_attempts{0};
static thread_local bool t_waiter_thread = false;

static bool lock_path_for_test(const char *path)
{
    return path != nullptr && std::strstr(path, "screen.lock") != nullptr;
}

extern "C" int __real_open(const char *path, int flags, ...);
extern "C" int __wrap_open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    bool has_mode = (flags & O_CREAT) != 0;
    if (has_mode) {
        va_list args;
        va_start(args, flags);
        mode = static_cast<mode_t>(va_arg(args, int));
        va_end(args);
    }
    if (t_waiter_thread && fail_waiter_open.load(std::memory_order_acquire) &&
        lock_path_for_test(path)) {
        waiter_open_attempts.fetch_add(1, std::memory_order_relaxed);
        errno = EACCES;
        return -1;
    }
    if (has_mode) return __real_open(path, flags, mode);
    return __real_open(path, flags);
}
#endif

namespace launcher_ui_lock {
namespace detail {
bool start_detached_thread(std::function<void()> entry)
{
    if (fail_next_waiter_thread.exchange(false, std::memory_order_acq_rel)) return false;
    try {
        std::thread([entry = std::move(entry)]() {
#if defined(__linux__)
            t_waiter_thread = true;
#endif
            entry();
        }).detach();
        return true;
    } catch (...) {
        return false;
    }
}
} // namespace detail
} // namespace launcher_ui_lock

namespace {

using Clock = std::chrono::steady_clock;

class CapturedStdout
{
public:
    CapturedStdout()
    {
        std::fflush(stdout);
        char pattern[] = "/tmp/applaunch-ui-lock-waiter-stdout.XXXXXX";
        const int file_fd = mkstemp(pattern);
        REQUIRE(file_fd >= 0);
        path_ = pattern;
        saved_fd_ = dup(STDOUT_FILENO);
        REQUIRE(saved_fd_ >= 0);
        REQUIRE(dup2(file_fd, STDOUT_FILENO) == STDOUT_FILENO);
        CHECK(close(file_fd) == 0);
    }

    ~CapturedStdout() { restore(); }

    CapturedStdout(const CapturedStdout &) = delete;
    CapturedStdout &operator=(const CapturedStdout &) = delete;

    std::string finish()
    {
        restore();
        std::string text;
        std::FILE *input = std::fopen(path_.c_str(), "rb");
        if (input != nullptr) {
            char buffer[256];
            while (const std::size_t count = std::fread(buffer, 1, sizeof(buffer), input))
                text.append(buffer, count);
            std::fclose(input);
        }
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

struct LatencyLog {
    std::vector<double> ms;

    void add(double value) { ms.push_back(value); }

    double min() const { return ms.empty() ? 0.0 : *std::min_element(ms.begin(), ms.end()); }

    double max() const { return ms.empty() ? 0.0 : *std::max_element(ms.begin(), ms.end()); }

    double median() const
    {
        if (ms.empty()) return 0.0;
        std::vector<double> sorted = ms;
        std::sort(sorted.begin(), sorted.end());
        return sorted[sorted.size() / 2];
    }

    void print(const char *label) const
    {
        std::printf("  %-30s n=%zu min=%.3fms median=%.3fms max=%.3fms\n", label, ms.size(), min(), median(), max());
    }
};

LatencyLog g_latencies;
const char *g_program_path = nullptr;

struct TempDir {
    std::string dir;
    std::string path;

    TempDir()
    {
        char pattern[] = "/tmp/applaunch-ui-lock-waiter.XXXXXX";
        char *created = mkdtemp(pattern);
        REQUIRE(created != nullptr);
        dir = created;
        path = dir + "/screen.lock";
    }

    ~TempDir()
    {
        if (!path.empty()) ::unlink(path.c_str());
        if (!dir.empty()) ::rmdir(dir.c_str());
    }

    TempDir(const TempDir &) = delete;
    TempDir &operator=(const TempDir &) = delete;
};

template <typename Pred>
bool wait_until(Pred pred, int timeout_ms)
{
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
    while (Clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return pred();
}

double ms_between(Clock::time_point start, Clock::time_point end)
{
    return std::chrono::duration<double, std::milli>(end - start).count();
}

// Same-process holder: its own open() creates an independent OFD, so flock()
// conflicts with the PageUiLock token exactly like an external program.
class Holder {
public:
    explicit Holder(std::string path) : path_(std::move(path)) {}
    ~Holder() { release(); }

    Holder(const Holder &) = delete;
    Holder &operator=(const Holder &) = delete;

    bool acquire_blocking()
    {
        if (fd_ >= 0) return true;
        const int fd = open_lock();
        if (fd < 0) return false;
        int result;
        do {
            result = ::flock(fd, LOCK_EX);
        } while (result != 0 && errno == EINTR);
        if (result != 0) {
            ::close(fd);
            return false;
        }
        fd_ = fd;
        return true;
    }

    bool acquire_nowait()
    {
        if (fd_ >= 0) return true;
        const int fd = open_lock();
        if (fd < 0) return false;
        if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
            ::close(fd);
            return false;
        }
        fd_ = fd;
        return true;
    }

    // Explicit unlock followed by close (what a well-behaved external program
    // does on exit). The returned time is just before the unlock syscall.
    Clock::time_point release()
    {
        Clock::time_point released = Clock::now();
        if (fd_ >= 0) {
            released = Clock::now();
            ::flock(fd_, LOCK_UN);
            ::close(fd_);
            fd_ = -1;
        }
        return released;
    }

    // The way a crashed/exiting holder actually releases a flock without
    // running any unlock code: close the last fd (the kernel drops the lock).
    Clock::time_point close_without_unlock()
    {
        Clock::time_point released = Clock::now();
        if (fd_ >= 0) {
            released = Clock::now();
            ::close(fd_);
            fd_ = -1;
        }
        return released;
    }

private:
    int open_lock() const
    {
        return ::open(path_.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    }

    std::string path_;
    int fd_ = -1;
};

// One-shot holder started from another thread that spins on LOCK_NB until the
// current holder releases the file, giving a deterministic H1 -> H2 hand-off.
class AsyncHolder {
public:
    explicit AsyncHolder(std::string path) : holder_(std::move(path)) {}
    ~AsyncHolder()
    {
        if (thread_.joinable()) thread_.join();
        holder_.release();
    }

    AsyncHolder(const AsyncHolder &) = delete;
    AsyncHolder &operator=(const AsyncHolder &) = delete;

    void start_waiting_for_lock()
    {
        thread_ = std::thread([this] {
            while (!holder_.acquire_nowait()) std::this_thread::yield();
            ready_.store(true, std::memory_order_release);
        });
    }

    bool wait_ready(int timeout_ms = 2000)
    {
        if (!wait_until([this] { return ready_.load(std::memory_order_acquire); }, timeout_ms)) return false;
        if (thread_.joinable()) thread_.join();
        return true;
    }

    Clock::time_point release_timed() { return holder_.release(); }
    void release() { holder_.release(); }

private:
    Holder holder_;
    std::thread thread_;
    std::atomic<bool> ready_{false};
};

class WakeSink {
public:
    std::function<void()> callback()
    {
        return [this] { on_wake(); };
    }

    int count() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return count_;
    }

    bool wait_for_count(int target, int timeout_ms)
    {
        std::unique_lock<std::mutex> lk(mu_);
        return cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms), [&] { return count_ >= target; });
    }

    Clock::time_point last_time() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return last_time_;
    }

    std::vector<std::thread::id> thread_ids() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return thread_ids_;
    }

private:
    void on_wake()
    {
        const Clock::time_point at = Clock::now();
        const std::thread::id tid = std::this_thread::get_id();
        std::lock_guard<std::mutex> lk(mu_);
        ++count_;
        last_time_ = at;
        thread_ids_.push_back(tid);
        cv_.notify_all();
    }

    mutable std::mutex mu_;
    std::condition_variable cv_;
    int count_ = 0;
    Clock::time_point last_time_{};
    std::vector<std::thread::id> thread_ids_;
};

// Minimal device-backend runner simulation: while paused it waits unboundedly
// for a wake event (waiter wake or keyboard wake), otherwise runs a frame,
// releases the token in end_frame() and waits up to active_wait_ms.
class RunnerSim {
public:
    RunnerSim(PageUiLock &lock, int active_wait_ms, int frame_hold_us)
        : lock_(lock), active_wait_ms_(active_wait_ms), frame_hold_us_(frame_hold_us)
    {
        lock_.set_callback([this](bool locked) { on_lock_event(locked); });
    }

    ~RunnerSim() { stop(); }

    RunnerSim(const RunnerSim &) = delete;
    RunnerSim &operator=(const RunnerSim &) = delete;

    void set_wake_callback()
    {
        lock_.set_wake_callback([this] { on_wake_from_lock(); });
    }

    void start()
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (started_) return;
        started_ = true;
        stop_ = false;
        pending_wakes_ = 0;
        paused_ = false;
        thread_ = std::thread([this] { loop(); });
    }

    void stop()
    {
        std::thread joining;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!started_) return;
            started_ = false;
            stop_ = true;
            ++pending_wakes_;
            cv_.notify_all();
            joining = std::move(thread_);
        }
        if (joining.joinable()) joining.join();
        std::lock_guard<std::mutex> lk(mu_);
        paused_ = false;
    }

    // Equivalent to a keyboard wake / cp0_lvgl_wake() from another source.
    void wake_event()
    {
        {
            std::lock_guard<std::mutex> lk(mu_);
            ++pending_wakes_;
        }
        cv_.notify_all();
    }

    bool paused() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return paused_;
    }

    int busy_checks() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return busy_checks_;
    }

    int pause_count() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return pause_count_;
    }

    int resume_count() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return resume_count_;
    }

    int frame_count() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return frames_;
    }

    int wake_count() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return wakes_;
    }

    std::vector<std::thread::id> wake_threads() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return wake_threads_;
    }

    std::thread::id thread_id() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return runner_tid_;
    }

    bool wait_until_paused(int previous_pause_count, int timeout_ms = 2000)
    {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms),
                     [&] { return stop_ || pause_count_ > previous_pause_count; });
        return pause_count_ > previous_pause_count;
    }

    bool wait_until_resumed(int previous_resume_count, int timeout_ms = 2000)
    {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms),
                     [&] { return stop_ || resume_count_ > previous_resume_count; });
        return resume_count_ > previous_resume_count;
    }

    bool wait_until_frame(int previous_frames, int timeout_ms = 2000)
    {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms), [&] { return stop_ || frames_ > previous_frames; });
        return frames_ > previous_frames;
    }

    bool wait_until_active(int previous_frames = -1, int timeout_ms = 2000)
    {
        return wait_until_frame(previous_frames, timeout_ms);
    }

    bool wait_until_not_paused(int timeout_ms = 1000)
    {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms), [&] { return stop_ || !paused_; });
        return !paused_;
    }

    // Waits until the runner observed a fresh busy check and is really blocked
    // in its paused wait with no queued wake left. This makes "only the waiter
    // can resume the runner now" deterministic after a key wake.
    bool wait_until_paused_wait(int previous_busy_checks, int timeout_ms = 2000)
    {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms), [&] {
            return stop_ || (in_paused_wait_ && pending_wakes_ == 0 && busy_checks_ > previous_busy_checks);
        });
        return in_paused_wait_ && pending_wakes_ == 0 && busy_checks_ > previous_busy_checks;
    }

    double resume_latency_after(Clock::time_point released) const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return ms_between(released, last_resume_);
    }

private:
    void loop()
    {
        {
            std::lock_guard<std::mutex> lk(mu_);
            runner_tid_ = std::this_thread::get_id();
            cv_.notify_all();
        }
        while (!stopped()) {
            if (!lock_.begin_frame()) {
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    ++busy_checks_;
                    cv_.notify_all();
                }
                lock_.end_frame();
                wait_for_wake(-1);
                continue;
            }
            if (frame_hold_us_ > 0) std::this_thread::sleep_for(std::chrono::microseconds(frame_hold_us_));
            {
                std::lock_guard<std::mutex> lk(mu_);
                ++frames_;
                cv_.notify_all();
            }
            lock_.end_frame();
            wait_for_wake(active_wait_ms_);
        }
    }

    bool stopped() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return stop_;
    }

    void wait_for_wake(int timeout_ms)
    {
        std::unique_lock<std::mutex> lk(mu_);
        auto ready = [this] { return stop_ || pending_wakes_ > 0; };
        if (timeout_ms < 0) {
            in_paused_wait_ = true;
            cv_.notify_all();
            cv_.wait(lk, ready);
            in_paused_wait_ = false;
            cv_.notify_all();
        } else {
            cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms), ready);
        }
        if (pending_wakes_ > 0) --pending_wakes_;
        cv_.notify_all();
    }

    // Wired as PageUiLock's wake callback; runs on the waiter worker/helper
    // thread while PageUiLock holds its waiter mutex. Never holds mu_ across a
    // PageUiLock call so the two callback paths cannot deadlock.
    void on_wake_from_lock()
    {
        const std::thread::id tid = std::this_thread::get_id();
        std::lock_guard<std::mutex> lk(mu_);
        ++wakes_;
        ++pending_wakes_;
        wake_threads_.push_back(tid);
        cv_.notify_all();
    }

    void on_lock_event(bool locked)
    {
        const Clock::time_point at = Clock::now();
        std::lock_guard<std::mutex> lk(mu_);
        paused_ = locked;
        if (locked) {
            ++pause_count_;
        } else {
            ++resume_count_;
            last_resume_ = at;
        }
        cv_.notify_all();
    }

    PageUiLock &lock_;
    int active_wait_ms_;
    int frame_hold_us_;

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::thread thread_;
    bool started_ = false;
    bool stop_ = false;
    bool paused_ = false;
    bool in_paused_wait_ = false;
    int pending_wakes_ = 0;
    int busy_checks_ = 0;
    int frames_ = 0;
    int wakes_ = 0;
    int pause_count_ = 0;
    int resume_count_ = 0;
    Clock::time_point last_resume_{};
    std::thread::id runner_tid_{};
    std::vector<std::thread::id> wake_threads_;
};

#if defined(__linux__)
int count_self_threads()
{
    DIR *dir = ::opendir("/proc/self/task");
    if (!dir) return -1;
    int count = 0;
    while (struct dirent *entry = ::readdir(dir)) {
        if (std::strcmp(entry->d_name, ".") == 0 || std::strcmp(entry->d_name, "..") == 0) continue;
        ++count;
    }
    ::closedir(dir);
    return count;
}
#else
int count_self_threads()
{
    return -1;
}
#endif

// Child mode for test [a]: fresh process, no wake callback. Checks that the
// old behavior is unchanged and that no waiter thread is created.
int run_no_wake_child(const char *path)
{
    const int threads_before = count_self_threads();
    std::vector<bool> events;
    {
        PageUiLock lock(path, [&events](bool locked) { events.push_back(locked); });
        assert(lock.begin_frame());
        assert(lock.owns());
        lock.end_frame();
        assert(!lock.owns());

        Holder holder(path);
        assert(holder.acquire_blocking());
        assert(!lock.begin_frame());
        assert(!lock.owns());
        assert(events == (std::vector<bool>{true}));

        // No wake callback: releasing the holder starts no waiter, posts no
        // wake and does not resume or take the token by itself.
        holder.release();
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        assert(!lock.owns());
        assert(events == (std::vector<bool>{true}));
        const int threads_after = count_self_threads();
        assert(threads_before < 0 || threads_after == threads_before);

        // The old manual probe path still resumes the gate and reports once.
        assert(lock.begin_frame());
        assert(lock.owns());
        assert(events == (std::vector<bool>{true, false}));
        lock.end_frame();
        lock.shutdown();
    }
    return 0;
}

// ---------------------------------------------------------------------------

void test_no_wake_callback(const char *self)
{
    std::printf("[a] no wake callback: old behavior, no waiter thread\n");
    TempDir td;
    const pid_t pid = ::fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        ::execl(self, self, "--no-wake-child", td.path.c_str(), static_cast<char *>(nullptr));
        ::_exit(127);
    }
    int status = 0;
    pid_t waited;
    do {
        waited = ::waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    REQUIRE(waited == pid);
    REQUIRE(WIFEXITED(status));
    CHECK(WEXITSTATUS(status) == 0);
    std::printf("  fresh child: thread count unchanged, manual probe resumed\n");
}

void test_observed_busy_release_wakes(LatencyLog &latencies)
{
    std::printf("[b] observed busy -> release -> wake (<250ms) -> acquire\n");
    TempDir td;
    WakeSink sink;
    const std::thread::id main_tid = std::this_thread::get_id();
    PageUiLock lock(td.path, {}, sink.callback());

    Holder holder(td.path);
    CHECK(holder.acquire_blocking());
    CHECK(!lock.begin_frame());
    CHECK(!lock.owns());
    CHECK(sink.count() == 0);

    const Clock::time_point released = holder.release();
    CHECK(sink.wait_for_count(1, 250));
    const double latency = ms_between(released, sink.last_time());
    latencies.add(latency);
    CHECK((latency >= 0.0 && latency < 250.0));
    CHECK(sink.count() == 1);
    const std::vector<std::thread::id> tids = sink.thread_ids();
    REQUIRE(!tids.empty());
    CHECK(tids[0] != main_tid);

    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    CHECK(sink.count() == 1);
    lock.end_frame();
    CHECK(!lock.owns());
    ScreenToken probe(td.path);
    CHECK(probe.try_acquire() == Acquire::acquired);
    probe.release();
    lock.shutdown();
    std::printf("  release->wake=%.3fms callbacks=%d (off main thread)\n", latency, sink.count());
}

void test_set_wake_callback_enables_waiter()
{
    std::printf("[b2] set_wake_callback enables the waiter\n");
    TempDir td;
    WakeSink sink;
    PageUiLock lock(td.path);
    lock.set_wake_callback(sink.callback());

    Holder holder(td.path);
    CHECK(holder.acquire_blocking());
    CHECK(!lock.begin_frame());
    const Clock::time_point released = holder.release();
    CHECK(sink.wait_for_count(1, 250));
    const double latency = ms_between(released, sink.last_time());
    CHECK((latency >= 0.0 && latency < 250.0));
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.end_frame();
    lock.shutdown();
    std::printf("  release->wake=%.3fms\n", latency);
}

void test_holder_closes_fd_without_key(LatencyLog &latencies)
{
    std::printf("[d] holder closes fd without explicit unlock -> wake -> acquire\n");
    TempDir td;
    WakeSink sink;
    PageUiLock lock(td.path, {}, sink.callback());

    Holder holder(td.path);
    CHECK(holder.acquire_blocking());
    CHECK(!lock.begin_frame());
    const Clock::time_point released = holder.close_without_unlock();
    CHECK(sink.wait_for_count(1, 250));
    const double latency = ms_between(released, sink.last_time());
    latencies.add(latency);
    CHECK((latency >= 0.0 && latency < 250.0));
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.end_frame();
    lock.shutdown();
    std::printf("  close-only release->wake=%.3fms\n", latency);
}

void test_recheck_while_holder_still_holds(LatencyLog &latencies)
{
    std::printf("[c1] begin_frame re-check while holder still holds -> busy -> re-arm\n");
    TempDir td;
    WakeSink sink;
    PageUiLock lock(td.path, {}, sink.callback());

    Holder holder(td.path);
    CHECK(holder.acquire_blocking());
    for (int i = 0; i < 20; ++i) {
        CHECK(!lock.begin_frame());
        CHECK(!lock.owns());
        CHECK(sink.count() == 0);
    }
    // Every re-check disarmed the pending waiter and re-armed it on the same
    // holder. The holder now releases without any keyboard wake; the re-armed
    // waiter alone must resume the gate.
    const Clock::time_point released = holder.release();
    CHECK(sink.wait_for_count(1, 250));
    const double latency = ms_between(released, sink.last_time());
    latencies.add(latency);
    CHECK((latency >= 0.0 && latency < 250.0));
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.end_frame();
    lock.shutdown();
    std::printf("  20 busy re-checks -> release->wake=%.3fms\n", latency);
}

void test_holder_chain(LatencyLog &latencies)
{
    std::printf("[c2] holder chain H1 -> H2 -> H3 with key re-checks\n");
    TempDir td;
    PageUiLock lock(td.path);
    RunnerSim runner(lock, 5, 200);
    runner.set_wake_callback();
    runner.start();
    CHECK(runner.wait_until_active(-1, 2000));

    for (int trial = 0; trial < 3; ++trial) {
        CHECK(wait_until([&] { return !runner.paused(); }, 1000));
        Holder h1(td.path);
        CHECK(h1.acquire_blocking());

        const int busy0 = runner.busy_checks();
        runner.wake_event();
        CHECK(runner.wait_until_paused_wait(busy0, 2000));

        // H2 takes the lock immediately after H1 releases.
        AsyncHolder h2(td.path);
        h2.start_waiting_for_lock();
        h1.release();
        CHECK(h2.wait_ready(2000));

        // Re-check while H2 holds: begin_frame returns false and re-arms.
        const int busy_h2 = runner.busy_checks();
        runner.wake_event();
        CHECK(runner.wait_until_paused_wait(busy_h2, 2000));

        // H3 takes over immediately when H2 releases.
        AsyncHolder h3(td.path);
        h3.start_waiting_for_lock();
        h2.release_timed();
        CHECK(h3.wait_ready(2000));

        // Re-check while H3 holds, then release H3 without any further wake:
        // only the re-armed waiter can resume the runner.
        const int busy_h3 = runner.busy_checks();
        runner.wake_event();
        CHECK(runner.wait_until_paused_wait(busy_h3, 2000));
        std::this_thread::sleep_for(std::chrono::milliseconds(30));

        const int wakes_before = runner.wake_count();
        const int resume_before = runner.resume_count();
        const Clock::time_point released = h3.release_timed();
        CHECK(runner.wait_until_resumed(resume_before, 250));
        const double latency = runner.resume_latency_after(released);
        latencies.add(latency);
        CHECK((latency >= 0.0 && latency < 250.0));
        CHECK(runner.wake_count() > wakes_before);
        const int frames_before = runner.frame_count();
        CHECK(runner.wait_until_frame(frames_before, 2000));
        CHECK(wait_until([&] { return !runner.paused(); }, 1000));
        std::printf("  trial=%d H3 release->resume=%.3fms pauses=%d resumes=%d wakes=%d\n", trial, latency,
                    runner.pause_count(), runner.resume_count(), runner.wake_count());
    }

    runner.stop();
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.end_frame();
    lock.shutdown();
}

void test_transient_collisions()
{
    std::printf("[c3] transient probes collide with the runner\n");
    TempDir td;
    PageUiLock lock(td.path);
    RunnerSim runner(lock, 2, 500);
    runner.set_wake_callback();
    runner.start();
    CHECK(runner.wait_until_active(-1, 2000));

    std::atomic<bool> stop_probes{false};
    std::atomic<int> probes_acquired{0};
    std::thread probes([&] {
        while (!stop_probes.load(std::memory_order_relaxed)) {
            Holder probe(td.path);
            if (probe.acquire_nowait()) {
                probes_acquired.fetch_add(1, std::memory_order_relaxed);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
                probe.release();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });

    const int pause_before = runner.pause_count();
    const bool collided = runner.wait_until_paused(pause_before, 1000);
    CHECK(collided);
    // Keep the transient holders colliding for a while so the waiter has to
    // rearm repeatedly, then stop and verify the runner drains back to active.
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    stop_probes.store(true, std::memory_order_relaxed);
    probes.join();
    CHECK(probes_acquired.load() >= 2);
    const int frames_before = runner.frame_count();
    CHECK(runner.wait_until_frame(frames_before, 2000));
    CHECK(runner.wait_until_not_paused(2000));
    std::printf("  collisions observed; probes_acquired=%d pauses=%d wakes=%d\n", probes_acquired.load(),
                runner.pause_count(), runner.wake_count());

    runner.stop();
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.end_frame();
    lock.shutdown();
}

void test_key_recheck_race(LatencyLog &latencies)
{
    std::printf("[e] key/extra wake re-check while holder still holds\n");
    TempDir td;
    PageUiLock lock(td.path);
    RunnerSim runner(lock, 5, 200);
    runner.set_wake_callback();
    runner.start();
    CHECK(runner.wait_until_active(-1, 2000));

    for (int trial = 0; trial < 20; ++trial) {
        CHECK(wait_until([&] { return !runner.paused(); }, 1000));
        const int busy_before = runner.busy_checks();
        Holder holder(td.path);
        CHECK(holder.acquire_blocking());
        runner.wake_event();
        CHECK(runner.wait_until_paused_wait(busy_before, 2000));

        // Extra wakes arrive while the holder still owns the lock: the runner
        // re-checks, begin_frame returns false again, and the waiter is
        // re-armed on each busy observation.
        const int extra = 1 + (trial % 3);
        for (int k = 0; k < extra; ++k) {
            const int busy = runner.busy_checks();
            runner.wake_event();
            CHECK(runner.wait_until_paused_wait(busy, 2000));
        }

        const int wakes_before = runner.wake_count();
        const int resume_before = runner.resume_count();
        const Clock::time_point released = holder.release();
        CHECK(runner.wait_until_resumed(resume_before, 250));
        const double latency = runner.resume_latency_after(released);
        latencies.add(latency);
        CHECK((latency >= 0.0 && latency < 250.0));
        CHECK(runner.wake_count() > wakes_before);
        CHECK(wait_until([&] { return !runner.paused(); }, 1000));
        const int pause_after_resume = runner.pause_count();
        const int frames_before = runner.frame_count();
        CHECK(runner.wait_until_frame(frames_before, 1000));
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(runner.pause_count() == pause_after_resume);
    }

    const std::vector<std::thread::id> wake_tids = runner.wake_threads();
    CHECK(!wake_tids.empty());
    bool saw_off_runner = false;
    for (const std::thread::id &tid : wake_tids)
        if (tid != runner.thread_id()) saw_off_runner = true;
    CHECK(saw_off_runner);

    runner.stop();
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.end_frame();
    lock.shutdown();
    std::printf("  20 trials with 1-3 extra key re-checks: no lost wake, callbacks off runner thread\n");
}

void test_c1_yield_reclaim(LatencyLog &latencies)
{
    std::printf("[f] C1 yield/reclaim interaction with the C2 waiter\n");
    TempDir td;
    WakeSink sink;
    std::vector<bool> events;
    PageUiLock lock(td.path, [&events](bool locked) { events.push_back(locked); }, sink.callback());

    // Normal C1 hand-off without another holder stays unchanged.
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.yield_for_external_app();
    CHECK(!lock.owns());
    CHECK(sink.count() == 0);
    CHECK(lock.reclaim_after_external_app());
    CHECK(lock.owns());
    CHECK(events.empty());
    lock.end_frame();
    CHECK(!lock.owns());

    // Yield while paused disarms the armed waiter: a release during the
    // ExecBlocking window must not wake the runner or take the token.
    Holder h1(td.path);
    CHECK(h1.acquire_blocking());
    CHECK(!lock.begin_frame());
    CHECK(events == (std::vector<bool>{true}));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    lock.yield_for_external_app();
    CHECK(!lock.owns());
    h1.release();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(sink.count() == 0);
    CHECK(!lock.owns());
    CHECK(events == (std::vector<bool>{true}));
    // The child is gone: reclaim takes the token back, clears paused and
    // reports the resume transition.
    CHECK(lock.reclaim_after_external_app());
    CHECK(lock.owns());
    CHECK(events == (std::vector<bool>{true, false}));
    lock.end_frame();

    // Yield -> external program holds -> reclaim busy -> next begin_frame
    // re-arms -> release wakes -> acquire.
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.yield_for_external_app();
    CHECK(!lock.owns());
    Holder ext(td.path);
    CHECK(ext.acquire_blocking());
    CHECK(!lock.reclaim_after_external_app());
    CHECK(!lock.owns());
    CHECK(events == (std::vector<bool>{true, false}));
    const int wakes_before = sink.count();
    CHECK(!lock.begin_frame());
    CHECK(events == (std::vector<bool>{true, false, true}));
    const Clock::time_point released = ext.release();
    CHECK(sink.wait_for_count(wakes_before + 1, 250));
    const double latency = ms_between(released, sink.last_time());
    latencies.add(latency);
    CHECK((latency >= 0.0 && latency < 250.0));
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    CHECK(events == (std::vector<bool>{true, false, true, false}));
    lock.end_frame();

    // Yield while paused and still busy after the child exits: reclaim returns
    // false, next begin_frame re-arms, release wakes.
    Holder h2(td.path);
    CHECK(h2.acquire_blocking());
    CHECK(!lock.begin_frame());
    CHECK(events == (std::vector<bool>{true, false, true, false, true}));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    lock.yield_for_external_app();
    CHECK(!lock.reclaim_after_external_app());
    CHECK(!lock.owns());
    CHECK(events == (std::vector<bool>{true, false, true, false, true}));
    const int wakes_before2 = sink.count();
    CHECK(!lock.begin_frame());
    CHECK(events == (std::vector<bool>{true, false, true, false, true}));
    const Clock::time_point released2 = h2.release();
    CHECK(sink.wait_for_count(wakes_before2 + 1, 250));
    const double latency2 = ms_between(released2, sink.last_time());
    latencies.add(latency2);
    CHECK((latency2 >= 0.0 && latency2 < 250.0));
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    CHECK(events == (std::vector<bool>{true, false, true, false, true, false}));
    lock.end_frame();
    lock.shutdown();
    std::printf("  yield/reclaim busy -> release->wake=%.3fms; yield-while-paused -> release->wake=%.3fms\n",
                latency, latency2);
}

void test_shutdown_while_holder_holds()
{
    std::printf("[g] shutdown/destructor while holder still holds: prompt, no late wake/UAF\n");
    TempDir td;

    // A: explicit shutdown while the waiter is blocked; holder releases later.
    {
        std::atomic<int> calls{0};
        PageUiLock lock(td.path, {}, [&calls] { calls.fetch_add(1); });
        CHECK(lock.begin_frame());
        lock.end_frame();
        Holder holder(td.path);
        CHECK(holder.acquire_blocking());
        CHECK(!lock.begin_frame());
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const Clock::time_point t0 = Clock::now();
        lock.shutdown();
        const double shutdown_ms = ms_between(t0, Clock::now());
        CHECK(shutdown_ms < 200.0);
        lock.shutdown(); // idempotent
        CHECK(lock.begin_frame()); // gate stays open after shutdown
        CHECK(!lock.owns());
        lock.end_frame();
        CHECK(calls.load() == 0);
        holder.release();
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        CHECK(calls.load() == 0);
        std::printf("  explicit shutdown=%.3fms late_callbacks=%d\n", shutdown_ms, calls.load());
    }

    // B: destructor while the waiter is blocked; immediately free the callback
    // capture target. Any late callback would be a use-after-free (ASan).
    {
        auto *calls = new std::atomic<int>(0);
        auto *lock = new PageUiLock(td.path, {}, [calls] { calls->fetch_add(1); });
        CHECK(lock->begin_frame());
        lock->end_frame();
        Holder holder(td.path);
        CHECK(holder.acquire_blocking());
        CHECK(!lock->begin_frame());
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const Clock::time_point t0 = Clock::now();
        delete lock;
        const double delete_ms = ms_between(t0, Clock::now());
        CHECK(delete_ms < 200.0);
        CHECK(calls->load() == 0);
        delete calls; // no late callback may touch this again
        holder.release();
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        std::printf("  delete while held=%.3fms (target freed; no late callback)\n", delete_ms);
    }
}

void test_inode_replacement_ream(LatencyLog &latencies)
{
    std::printf("[h1] inode replacement: old holder release re-arms on new holder\n");
    TempDir td;
    PageUiLock lock(td.path);
    RunnerSim runner(lock, 5, 200);
    runner.set_wake_callback();
    runner.start();
    CHECK(runner.wait_until_active(-1, 2000));

    Holder a(td.path);
    CHECK(a.acquire_blocking());
    struct stat old_st {};
    CHECK(::stat(td.path.c_str(), &old_st) == 0);
    const int busy_initial = runner.busy_checks();
    runner.wake_event();
    CHECK(runner.wait_until_paused_wait(busy_initial, 2000));
    // Let the worker block in flock() on the old inode before replacing it.
    std::this_thread::sleep_for(std::chrono::milliseconds(40));

    CHECK(::unlink(td.path.c_str()) == 0);
    Holder b(td.path);
    CHECK(b.acquire_blocking());
    struct stat new_st {};
    CHECK(::stat(td.path.c_str(), &new_st) == 0);
    CHECK(new_st.st_ino != old_st.st_ino);

    const int busy_after_a = runner.busy_checks();
    a.release(); // old inode free: old waiter wakes the runner
    // The runner re-probes the current path, finds B on the new inode, returns
    // false and re-arms the waiter on the new inode.
    CHECK(runner.wait_until_paused_wait(busy_after_a, 2000));

    const int wakes_before = runner.wake_count();
    const int resume_before = runner.resume_count();
    const Clock::time_point released = b.release();
    CHECK(runner.wait_until_resumed(resume_before, 250));
    const double latency = runner.resume_latency_after(released);
    latencies.add(latency);
    CHECK((latency >= 0.0 && latency < 250.0));
    CHECK(runner.wake_count() > wakes_before);
    CHECK(wait_until([&] { return !runner.paused(); }, 1000));

    runner.stop();
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.end_frame();
    lock.shutdown();
    std::printf("  old release -> re-arm on new inode -> new release wake=%.3fms\n", latency);
}

void test_inode_replacement_helper(LatencyLog &latencies)
{
    std::printf("[h2] inode replacement: helper watcher wakes on new-inode release\n");
    TempDir td;
    PageUiLock lock(td.path);
    RunnerSim runner(lock, 5, 200);
    runner.set_wake_callback();
    runner.start();
    CHECK(runner.wait_until_active(-1, 2000));

    Holder a(td.path);
    CHECK(a.acquire_blocking());
    struct stat old_st {};
    CHECK(::stat(td.path.c_str(), &old_st) == 0);
    const int busy_initial = runner.busy_checks();
    runner.wake_event();
    CHECK(runner.wait_until_paused_wait(busy_initial, 2000));
    std::this_thread::sleep_for(std::chrono::milliseconds(40)); // worker blocks on old inode

    CHECK(::unlink(td.path.c_str()) == 0);
    Holder b(td.path);
    CHECK(b.acquire_blocking());
    struct stat new_st {};
    CHECK(::stat(td.path.c_str(), &new_st) == 0);
    CHECK(new_st.st_ino != old_st.st_ino);

    // Key wake while A and B both hold: the runner re-probes the new path,
    // sees B busy, and the worker is still stuck on the old inode, so a helper
    // must watch the new inode.
    const int busy_on_new = runner.busy_checks();
    runner.wake_event();
    CHECK(runner.wait_until_paused_wait(busy_on_new, 2000));
    std::this_thread::sleep_for(std::chrono::milliseconds(30)); // helper blocks on B

    const int wakes_before = runner.wake_count();
    const int resume_before = runner.resume_count();
    const Clock::time_point released = b.release();
    // A still holds the old inode: only the helper on the new inode can wake
    // the runner here.
    CHECK(runner.wait_until_resumed(resume_before, 250));
    const double latency = runner.resume_latency_after(released);
    latencies.add(latency);
    CHECK((latency >= 0.0 && latency < 250.0));
    CHECK(runner.wake_count() > wakes_before);
    CHECK(wait_until([&] { return !runner.paused(); }, 1000));

    // Let the active runner settle, then release the old holder. The stale
    // waiter on the old inode must exit silently: no wake, no pause flap.
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    const int wakes_settled = runner.wake_count();
    const int pauses_settled = runner.pause_count();
    const int frames_settled = runner.frame_count();
    a.release();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(runner.wake_count() == wakes_settled);
    CHECK(runner.pause_count() == pauses_settled);
    CHECK(!runner.paused());
    CHECK(runner.frame_count() > frames_settled);
    std::printf("  new-inode release while old held -> wake=%.3fms; old release: no flap\n", latency);

    runner.stop();
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.end_frame();
    lock.shutdown();
}

void test_inode_replacement_free_new(LatencyLog &latencies)
{
    std::printf("[h3] inode replacement: old holder release -> runner reopens free new inode\n");
    TempDir td;
    PageUiLock lock(td.path);
    RunnerSim runner(lock, 5, 200);
    runner.set_wake_callback();
    runner.start();
    CHECK(runner.wait_until_active(-1, 2000));

    Holder a(td.path);
    CHECK(a.acquire_blocking());
    struct stat old_st {};
    CHECK(::stat(td.path.c_str(), &old_st) == 0);
    const int busy_initial = runner.busy_checks();
    runner.wake_event();
    CHECK(runner.wait_until_paused_wait(busy_initial, 2000));
    std::this_thread::sleep_for(std::chrono::milliseconds(40));

    CHECK(::unlink(td.path.c_str()) == 0);
    const int new_fd = ::open(td.path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    CHECK(new_fd >= 0);
    ::close(new_fd);
    struct stat new_st {};
    CHECK(::stat(td.path.c_str(), &new_st) == 0);
    CHECK(new_st.st_ino != old_st.st_ino);

    const int wakes_before = runner.wake_count();
    const int resume_before = runner.resume_count();
    const Clock::time_point released = a.release();
    CHECK(runner.wait_until_resumed(resume_before, 250));
    const double latency = runner.resume_latency_after(released);
    latencies.add(latency);
    CHECK((latency >= 0.0 && latency < 250.0));
    CHECK(runner.wake_count() > wakes_before);
    CHECK(runner.wait_until_not_paused(1000));

    runner.stop();
    // The runner reopened the current path and used the new inode; after it
    // stops the new inode is free for the next owner (no stale old-inode fd).
    ScreenToken probe(td.path);
    CHECK(probe.try_acquire() == Acquire::acquired);
    probe.release();
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    lock.end_frame();
    lock.shutdown();
    std::printf("  old release -> reopen free new inode -> resume=%.3fms\n", latency);
}

void test_waiter_start_failure_recovers()
{
    TempDir td;
    Holder holder(td.path);
    CHECK(holder.acquire_nowait());
    std::atomic<int> wakes{0};
    PageUiLock lock(
        td.path, [](bool) {}, [&] { wakes.fetch_add(1, std::memory_order_relaxed); });
    fail_next_waiter_thread.store(true, std::memory_order_release);
    CHECK(!lock.begin_frame());
    CHECK(lock.waiter_retry_required());
    holder.release();
    CHECK(lock.begin_frame());
    CHECK(lock.owns());
    CHECK(!lock.waiter_retry_required());
    CHECK(wakes.load(std::memory_order_relaxed) == 0);
    lock.end_frame();
    lock.shutdown();
    std::printf("  waiter thread start failure -> bounded retry flag cleared on release\n");
}

void test_waiter_open_failure_backoff()
{
#if !defined(__linux__)
    return;
#else
    TempDir td;
    Holder holder(td.path);
    CHECK(holder.acquire_nowait());
    std::atomic<int> wakes{0};
    PageUiLock lock(td.path, [](bool) {}, [&] {
        wakes.fetch_add(1, std::memory_order_relaxed);
    });
    fail_waiter_open.store(true, std::memory_order_release);
    waiter_open_attempts.store(0, std::memory_order_release);

    std::string text;
    {
        CapturedStdout capture;
        CHECK(!lock.begin_frame());
        CHECK(wait_until([&] { return lock.waiter_retry_required(); }, 1000));
        CHECK(wait_until([&] { return wakes.load(std::memory_order_relaxed) == 1; }, 1000));
        CHECK(wait_until([&] { return waiter_open_attempts.load(std::memory_order_relaxed) >= 1; }, 500));
        const int attempts_after_first = waiter_open_attempts.load(std::memory_order_relaxed);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        CHECK(waiter_open_attempts.load(std::memory_order_relaxed) == attempts_after_first);
        CHECK(!lock.begin_frame());
        CHECK(waiter_open_attempts.load(std::memory_order_relaxed) == attempts_after_first);
        CHECK(wakes.load(std::memory_order_relaxed) == 1);

        std::this_thread::sleep_for(std::chrono::milliseconds(1050));
        CHECK(!lock.begin_frame());
        CHECK(wait_until(
            [&] { return waiter_open_attempts.load(std::memory_order_relaxed) > attempts_after_first; },
            500));
        const int attempts_after_second = waiter_open_attempts.load(std::memory_order_relaxed);
        CHECK(wakes.load(std::memory_order_relaxed) == 1);
        CHECK(waiter_open_attempts.load(std::memory_order_relaxed) == attempts_after_second);

        fail_waiter_open.store(false, std::memory_order_release);
        holder.release();
        std::this_thread::sleep_for(std::chrono::milliseconds(1050));
        CHECK(lock.begin_frame());
        CHECK(lock.owns());
        CHECK(!lock.waiter_retry_required());
        lock.end_frame();
        lock.shutdown();
        text = capture.finish();
    }
    std::size_t occurrences = 0;
    std::size_t pos = 0;
    const std::string needle = "[UI_LOCK] wake waiter cannot watch";
    while ((pos = text.find(needle, pos)) != std::string::npos) {
        ++occurrences;
        pos += needle.size();
    }
    CHECK(occurrences == 1);
    std::printf("  waiter open failure -> one wake/log, retry interval honored\n");
#endif
}

void test_waiter_helper_cap()
{
    TempDir td;
    Holder a(td.path);
    CHECK(a.acquire_blocking());
    PageUiLock lock(td.path, [](bool) {}, [] {});
    CHECK(!lock.begin_frame());
    std::this_thread::sleep_for(std::chrono::milliseconds(40));

    std::vector<std::unique_ptr<Holder>> holders;
    const std::string needle = "[UI_LOCK] page UI lock wake helper limit reached";
    auto count_needle = [&](const std::string &text) {
        std::size_t occurrences = 0;
        std::size_t pos = 0;
        while ((pos = text.find(needle, pos)) != std::string::npos) {
            ++occurrences;
            pos += needle.size();
        }
        return occurrences;
    };
    auto replace_path = [&]() {
        CHECK(::unlink(td.path.c_str()) == 0);
        auto holder = std::make_unique<Holder>(td.path);
        CHECK(holder->acquire_blocking());
        holders.push_back(std::move(holder));
        CHECK(!lock.begin_frame());
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    };
    {
        CapturedStdout capture;
        for (int i = 0; i < 4; ++i) replace_path();
        CHECK(count_needle(capture.finish()) == 0);
    }
    {
        CapturedStdout capture;
        replace_path();
        CHECK(count_needle(capture.finish()) == 1);
    }

    for (auto it = holders.rbegin(); it != holders.rend(); ++it) (*it)->release();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    lock.shutdown();
    a.release();
}

TEST_CASE("waiter thread start failure recovers")
{
    test_waiter_start_failure_recovers();
}

TEST_CASE("waiter open failure backoff")
{
    test_waiter_open_failure_backoff();
}

TEST_CASE("waiter helper watcher limit")
{
    test_waiter_helper_cap();
}

TEST_CASE("no wake callback keeps old behavior without a waiter thread")
{
    test_no_wake_callback(g_program_path);
}

TEST_CASE("observed busy release wakes the waiter")
{
    test_observed_busy_release_wakes(g_latencies);
}

TEST_CASE("set_wake_callback enables the waiter")
{
    test_set_wake_callback_enables_waiter();
}

TEST_CASE("holder closes fd without explicit unlock")
{
    test_holder_closes_fd_without_key(g_latencies);
}

TEST_CASE("begin_frame re-check while holder still holds")
{
    test_recheck_while_holder_still_holds(g_latencies);
}

TEST_CASE("holder chain H1 to H2 to H3")
{
    test_holder_chain(g_latencies);
}

TEST_CASE("transient probes collide with the runner")
{
    test_transient_collisions();
}

TEST_CASE("key extra wake re-check race")
{
    test_key_recheck_race(g_latencies);
}

TEST_CASE("C1 yield reclaim interaction with the C2 waiter")
{
    test_c1_yield_reclaim(g_latencies);
}

TEST_CASE("shutdown while a holder still holds")
{
    test_shutdown_while_holder_holds();
}

TEST_CASE("inode replacement re-arms on the new holder")
{
    test_inode_replacement_ream(g_latencies);
}

TEST_CASE("inode replacement helper watcher")
{
    test_inode_replacement_helper(g_latencies);
}

TEST_CASE("inode replacement reopens a free new inode")
{
    test_inode_replacement_free_new(g_latencies);
}

} // namespace

int main(int argc, char **argv)
{
    if (argc == 3 && std::strcmp(argv[1], "--no-wake-child") == 0) return run_no_wake_child(argv[2]);

    g_program_path = argv[0];
    doctest::Context context;
    context.applyCommandLine(argc, argv);
    const int res = context.run();
    g_latencies.print("holder release -> wake/resume");
    if (res == 0) std::puts("test_launcher_ui_lock_waiter: ok");
    return res;
}
