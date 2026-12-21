/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "launcher_ui_lock.hpp"
#include "sample_log.h"

#include <chrono>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/sysmacros.h>
#endif
#endif

// APPLaunch-only page UI lock implementation. cp0_lvgl and the other programs
// that depend on it are deliberately kept out of this file: they never acquire
// or release the screen token, and external apps do not use the page UI lock.
//
// C2 wake waiter (POSIX only): releasing the token produces no event, so the
// runner's paused wait cannot know that the screen came back. PageUiLock
// therefore watches an observed busy lock with a blocking flock(LOCK_EX) on a
// separate open file description, unlocks and closes it as soon as the holder
// releases, and only then calls the injected wake callback (cp0_lvgl_wake() in
// main.cpp). There is no polling and no signal-based thread cancellation; a
// blocked flock() simply exits when the holder releases, and the shared state
// captured by the detached threads keeps them memory-safe across PageUiLock
// destruction.
namespace launcher_ui_lock {

namespace {

std::string join_lock_path(const std::string &dir)
{
    if (dir.empty()) return kDefaultLockFileName;
    std::size_t end = dir.size();
    while (end > 1 && dir[end - 1] == '/') --end;
    const std::string base = dir.substr(0, end);
    if (base == "/") return base + kDefaultLockFileName;
    return base + "/" + kDefaultLockFileName;
}

std::int64_t elapsed_ms_since(std::chrono::steady_clock::time_point start)
{
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    return elapsed > 0 ? static_cast<std::int64_t>(elapsed) : 0;
}

void log_pause_resumed(std::int64_t elapsed_ms)
{
    SLOGI("[UI_LOCK] page UI lock released, UI resumed after %lld ms",
          static_cast<long long>(elapsed_ms));
    std::fflush(stdout);
}

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
bool runtime_dir_usable(const std::string &dir)
{
    if (dir.empty() || dir[0] != '/') return false;
    struct stat info {};
    if (::stat(dir.c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) return false;
    return ::access(dir.c_str(), W_OK | X_OK) == 0;
}
#endif

// Best-effort diagnostic only: find the FLOCK ADVISORY WRITE holder pid for
// (dev, ino) in Linux /proc/locks. The launcher never depends on /proc for
// liveness or locking decisions; a missing/unreadable /proc simply reports
// "unknown". On non-Linux platforms there is no /proc/locks.
std::int64_t read_flock_holder_pid(std::uint64_t dev, std::uint64_t ino)
{
#if defined(__linux__) && !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    std::FILE *file = std::fopen("/proc/locks", "r");
    if (file == nullptr) return -1;

    const unsigned int want_major = static_cast<unsigned int>(major(static_cast<dev_t>(dev)));
    const unsigned int want_minor = static_cast<unsigned int>(minor(static_cast<dev_t>(dev)));
    std::int64_t holder_pid = -1;
    char line[512];
    while (std::fgets(line, sizeof(line), file) != nullptr) {
        // Example: "1: FLOCK  ADVISORY  WRITE 2169887 103:05:6332402 0 EOF".
        // major/minor are printed in hex and the inode in decimal; blocked
        // waiters ("2: -> FLOCK ...") fail the scan and are skipped.
        char type[16] = {};
        char mode[16] = {};
        char access[16] = {};
        int pid = 0;
        unsigned int entry_major = 0;
        unsigned int entry_minor = 0;
        unsigned long long entry_ino = 0;
        if (std::sscanf(line, "%*d: %15s %15s %15s %d %x:%x:%llu", type, mode, access, &pid, &entry_major,
                        &entry_minor, &entry_ino) != 7) {
            continue;
        }
        if (std::strcmp(type, "FLOCK") != 0 || std::strcmp(mode, "ADVISORY") != 0 ||
            std::strcmp(access, "WRITE") != 0) {
            continue;
        }
        if (entry_major == want_major && entry_minor == want_minor &&
            entry_ino == static_cast<unsigned long long>(ino)) {
            holder_pid = static_cast<std::int64_t>(pid);
            break;
        }
    }
    std::fclose(file);
    return holder_pid;
#else
    (void)dev;
    (void)ino;
    return -1;
#endif
}

} // namespace

std::string default_lock_path()
{
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    // The page UI lock is unavailable on Windows and Web/Emscripten builds;
    // keep a harmless fallback string for APIs that still need a path.
    return join_lock_path("/tmp");
#else
    const char *xdg = std::getenv("XDG_RUNTIME_DIR");
    if (xdg != nullptr && xdg[0] == '/') {
        const std::string xdg_dir(xdg);
        if (runtime_dir_usable(xdg_dir)) return join_lock_path(xdg_dir);
    }

    const std::string run_user_dir =
        "/run/user/" + std::to_string(static_cast<unsigned long long>(::geteuid()));
    if (runtime_dir_usable(run_user_dir)) return join_lock_path(run_user_dir);

    const std::string legacy = join_lock_path("/tmp");
    static std::atomic<bool> warned_fallback{false};
    if (!warned_fallback.exchange(true)) {
        SLOGW("[UI_LOCK] page UI lock runtime dir unavailable (XDG_RUNTIME_DIR=%s, %s not usable); "
              "falling back to legacy lock path %s",
              (xdg != nullptr && xdg[0] != '\0') ? xdg : "<unset>", run_user_dir.c_str(), legacy.c_str());
        std::fflush(stdout);
    }
    return legacy;
#endif
}

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)

namespace {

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

// Opens the lock file with the same inode/symlink/regular-file guarantees for
// both ScreenToken and the C2 wake waiter. Every call creates an independent
// open file description (OFD).
int open_lock_file(const std::string &path)
{
    if (path.empty()) {
        errno = ENOENT;
        return -1;
    }
    // O_NOFOLLOW keeps a planted symlink in /tmp from redirecting the token;
    // O_CREAT lets the first user create the file.
    int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0644);
    if (fd < 0 && (errno == EACCES || errno == EROFS)) {
        // A writer running as another user may have created the file with
        // restrictive permissions; flock() works on a read-only fd too.
        fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    }
    if (fd < 0) return -1;
    struct stat info {};
    if (::fstat(fd, &info) != 0) {
        const int saved = errno;
        ::close(fd);
        errno = saved != 0 ? saved : EINVAL;
        return -1;
    }
    if (!S_ISREG(info.st_mode)) {
        ::close(fd);
        errno = EINVAL;
        return -1;
    }
    return fd;
}

} // namespace

namespace detail {

// Identity of one observation of the lock inode. Unknown targets (stat/fstat
// failed) match each other so dedupe never spawns unbounded watchers.
struct Target {
    std::uint64_t dev = 0;
    std::uint64_t ino = 0;
    bool known = false;
};

bool same_target(const Target &a, const Target &b)
{
    if (a.known && b.known) return a.dev == b.dev && a.ino == b.ino;
    return a.known == b.known;
}

struct WaiterControl {
    std::mutex mu;
    std::condition_variable cv;
    std::string path;
    std::function<void()> wake;

    // True while the runner is paused on an external holder and a waiter may
    // wake it. Cleared by disarm_waiters() (resume/re-check, C1 yield, shutdown).
    bool waiter_paused = false;
    bool shutdown = false;
    bool worker_started = false;
    bool retry_required = false;
    bool open_retry_required = false;
    std::chrono::steady_clock::time_point next_open_attempt{};

    // Persistent worker: watches one target at a time; queued targets are only
    // added while the worker is idle.
    bool in_flight = false;
    Target in_flight_target;
    std::deque<Target> pending;

    // One-shot helpers watch an inode observed while the worker is still
    // blocked on an older inode (the lock file was replaced). Bounded so a
    // stream of replaced files cannot grow threads without limit.
    std::vector<Target> helpers;
    bool helper_cap_logged = false;
};

namespace {

constexpr std::size_t kMaxHelperWaiters = 4;
constexpr auto kOpenRetryInterval = std::chrono::milliseconds(1000);

// Must be called with ctl.mu held.
void erase_helper(WaiterControl &ctl, const Target &target)
{
    auto &helpers = ctl.helpers;
    helpers.erase(std::remove_if(helpers.begin(), helpers.end(),
                                 [&target](const Target &candidate) {
                                     return same_target(candidate, target);
                                 }),
                  helpers.end());
}

// Must be called with ctl.mu held. The wake callback runs under the mutex so
// shutdown() cannot return while a callback is still in flight, and the
// callback never runs after wake was cleared (no UAF of captured state).
void invoke_wake_locked(WaiterControl &ctl)
{
    if (ctl.shutdown || !ctl.wake) return;
    try {
        ctl.wake();
    } catch (...) {
        SLOGW("[UI_LOCK] page UI lock wake callback threw an exception");
        std::fflush(stdout);
    }
}

// Must be called with ctl.mu held. Persistent open failures are retried at
// kOpenRetryInterval by the runner's bounded wait; only the first failure
// wakes the runner and logs, so a missing or unreadable path cannot spin.
void log_waiter_error_and_wake_locked(WaiterControl &ctl, int error)
{
    if (ctl.shutdown || !ctl.waiter_paused) return;
    ctl.next_open_attempt = std::chrono::steady_clock::now() + kOpenRetryInterval;
    if (ctl.open_retry_required) return;
    ctl.open_retry_required = true;
    SLOGW("[UI_LOCK] wake waiter cannot watch the page UI lock file (errno=%d); waking UI to re-check",
          error);
    std::fflush(stdout);
    invoke_wake_locked(ctl);
}

void note_waiter_open_success_locked(WaiterControl &ctl)
{
    ctl.open_retry_required = false;
    ctl.next_open_attempt = {};
}

// Blocks on a separate OFD until the lock is free, then unlocks it again.
// Returns 1 if acquired and unlocked, 0 on shutdown cancellation (EINTR),
// -1 on error. Unlocking here (and closing in the caller) happens before any
// wake callback so the runner never races against the waiter for the token.
int waiter_acquire_and_unlock(WaiterControl &ctl, int fd, int &out_error)
{
    out_error = 0;
    for (;;) {
        if (::flock(fd, LOCK_EX) == 0) {
            ::flock(fd, LOCK_UN);
            return 1;
        }
        const int error = errno;
        if (error == EINTR) {
            std::lock_guard<std::mutex> lk(ctl.mu);
            if (ctl.shutdown) return 0;
            continue;
        }
        out_error = error;
        return -1;
    }
}

void worker_main(std::shared_ptr<WaiterControl> ctl)
{
    for (;;) {
        Target target;
        {
            std::unique_lock<std::mutex> lk(ctl->mu);
            ctl->cv.wait(lk, [&ctl] {
                return ctl->shutdown || (!ctl->pending.empty() && ctl->waiter_paused);
            });
            if (ctl->shutdown) return;
            target = ctl->pending.front();
            ctl->pending.pop_front();
            ctl->in_flight = true;
            ctl->in_flight_target = target;
        }

        const int fd = open_lock_file(ctl->path);
        if (fd < 0) {
            const int error = errno;
            std::lock_guard<std::mutex> lk(ctl->mu);
            ctl->in_flight = false;
            log_waiter_error_and_wake_locked(*ctl, error);
            continue;
        }
        struct stat info {};
        if (::fstat(fd, &info) == 0) {
            // Record the inode actually opened so later busy probes can dedupe
            // against this target even if the path was replaced before open().
            std::lock_guard<std::mutex> lk(ctl->mu);
            note_waiter_open_success_locked(*ctl);
            ctl->in_flight_target.dev = static_cast<std::uint64_t>(info.st_dev);
            ctl->in_flight_target.ino = static_cast<std::uint64_t>(info.st_ino);
            ctl->in_flight_target.known = true;
        } else {
            std::lock_guard<std::mutex> lk(ctl->mu);
            note_waiter_open_success_locked(*ctl);
        }
        int error = 0;
        const int result = waiter_acquire_and_unlock(*ctl, fd, error);
        ::close(fd);

        std::lock_guard<std::mutex> lk(ctl->mu);
        ctl->in_flight = false;
        if (ctl->shutdown) return;
        if (result != 1) {
            if (result < 0) log_waiter_error_and_wake_locked(*ctl, error);
            continue;
        }
        // A waiter that ran while the runner was active or re-checking is
        // stale: it already unlocked/closed the token, so do not post a wake.
        if (!ctl->waiter_paused) continue;
        // The wake is only a hint: the runner always re-probes the current
        // path, so waking after acquiring an older inode (lock file replaced)
        // is safe and can even be needed when the new path is already free.
        invoke_wake_locked(*ctl);
    }
}

void helper_main(std::shared_ptr<WaiterControl> ctl, Target target)
{
    // Arm gate: only enter blocking flock while the runner is still paused.
    {
        std::lock_guard<std::mutex> lk(ctl->mu);
        if (ctl->shutdown || !ctl->waiter_paused) {
            erase_helper(*ctl, target);
            return;
        }
    }

    const int fd = open_lock_file(ctl->path);
    if (fd < 0) {
        const int error = errno;
        std::lock_guard<std::mutex> lk(ctl->mu);
        erase_helper(*ctl, target);
        log_waiter_error_and_wake_locked(*ctl, error);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(ctl->mu);
        note_waiter_open_success_locked(*ctl);
    }
    int error = 0;
    const int result = waiter_acquire_and_unlock(*ctl, fd, error);
    ::close(fd);

    std::lock_guard<std::mutex> lk(ctl->mu);
    erase_helper(*ctl, target);
    if (ctl->shutdown) return;
    if (result != 1) {
        if (result < 0) log_waiter_error_and_wake_locked(*ctl, error);
        return;
    }
    if (!ctl->waiter_paused) return;
    // Same hint semantics as the worker: the runner re-probes the path.
    invoke_wake_locked(*ctl);
}

} // namespace

#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak))
#endif
bool start_detached_thread(std::function<void()> entry)
{
    try {
        std::thread(std::move(entry)).detach();
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace detail

#endif // !_WIN32 && !__EMSCRIPTEN__

ScreenToken::ScreenToken(std::string lock_path) : path_(std::move(lock_path)) {}

ScreenToken::~ScreenToken()
{
    release();
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (fd_ >= 0) ::close(fd_);
#endif
}

bool ScreenToken::ensure_open()
{
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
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
    fd_ = open_lock_file(path_);
    return fd_ >= 0;
#endif
}

Acquire ScreenToken::try_acquire()
{
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    warned_unavailable_ = true;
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
            if (file_matches_path(fd_, path_)) {
                owns_ = true;
                if (warned_unavailable_) {
                    warned_unavailable_ = false;
                    SLOGI("[UI_LOCK] page UI lock available again (%s)", path_.c_str());
                    std::fflush(stdout);
                }
                return Acquire::acquired;
            }
            (void)::flock(fd_, LOCK_UN);
            if (fd_ >= 0) {
                ::close(fd_);
                fd_ = -1;
            }
            last_error = EAGAIN;
            continue;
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
        SLOGW("[UI_LOCK] cannot take %s: %s; drawing without the page UI lock",
              path_.c_str(), std::strerror(last_error));
        std::fflush(stdout);
    }
    return Acquire::unavailable;
#endif
}

void ScreenToken::release()
{
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (owns_ && fd_ >= 0) ::flock(fd_, LOCK_UN);
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
#endif
    owns_ = false;
}

bool ScreenToken::current_inode(std::uint64_t &dev, std::uint64_t &ino) const
{
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    struct stat info {};
    if (fd_ >= 0 && ::fstat(fd_, &info) == 0 && S_ISREG(info.st_mode)) {
        dev = static_cast<std::uint64_t>(info.st_dev);
        ino = static_cast<std::uint64_t>(info.st_ino);
        return true;
    }
    if (!path_.empty() && ::stat(path_.c_str(), &info) == 0 && S_ISREG(info.st_mode)) {
        dev = static_cast<std::uint64_t>(info.st_dev);
        ino = static_cast<std::uint64_t>(info.st_ino);
        return true;
    }
#else
    (void)dev;
    (void)ino;
#endif
    return false;
}

PageUiLock::PageUiLock(std::string lock_path, LockCallback callback, WakeCallback wake)
    : token_(std::move(lock_path)), callback_(std::move(callback))
{
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    auto control = std::make_shared<detail::WaiterControl>();
    control->path = token_.path();
    control->wake = std::move(wake);
    waiters_ = std::move(control);
#else
    (void)wake;
#endif
}

PageUiLock::~PageUiLock()
{
    shutdown();
}

void PageUiLock::set_callback(LockCallback callback)
{
    callback_ = std::move(callback);
}

void PageUiLock::set_wake_callback(WakeCallback wake)
{
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (!waiters_) return;
    std::lock_guard<std::mutex> lk(waiters_->mu);
    if (waiters_->shutdown) return;
    waiters_->wake = std::move(wake);
#else
    // Waiter threads exist only on POSIX builds; keep the API available.
    (void)wake;
#endif
}

void PageUiLock::notify(bool locked)
{
    if (!callback_) return;
    try {
        callback_(locked);
    } catch (...) {
        SLOGW("[UI_LOCK] page UI lock callback threw an exception");
        std::fflush(stdout);
    }
}

void PageUiLock::arm_waiter_if_needed()
{
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (!waiters_) return;
    std::uint64_t dev = 0;
    std::uint64_t ino = 0;
    const bool known = token_.current_inode(dev, ino);
    const detail::Target target{dev, ino, known};
    auto control = waiters_;

    std::lock_guard<std::mutex> lk(control->mu);
    if (control->shutdown) return;
    if (!control->wake) {
        // Without a wake callback no thread may consume a wake: keep the old
        // thread-free behavior (tests, demo, emulator).
        control->waiter_paused = false;
        control->retry_required = false;
        control->open_retry_required = false;
        control->next_open_attempt = {};
        return;
    }
    control->waiter_paused = true;
    if (control->open_retry_required &&
        std::chrono::steady_clock::now() < control->next_open_attempt)
        return;

    // Already covered by the worker (in flight or queued) or a helper?
    if (control->in_flight && detail::same_target(control->in_flight_target, target)) {
        control->retry_required = false;
        return;
    }
    for (const auto &pending : control->pending) {
        if (detail::same_target(pending, target)) {
            control->retry_required = false;
            return;
        }
    }
    for (const auto &helper : control->helpers) {
        if (detail::same_target(helper, target)) {
            control->retry_required = false;
            return;
        }
    }

    // The worker is idle: hand it the current inode observation.
    if (!control->in_flight && control->pending.empty()) {
        control->pending.push_back(target);
        if (!control->worker_started) {
            control->worker_started = true;
            bool started = false;
            try {
                started = detail::start_detached_thread([control] { detail::worker_main(control); });
            } catch (...) {
                started = false;
            }
            if (!started) {
                control->worker_started = false;
                control->pending.pop_back();
                if (!control->retry_required) {
                    SLOGW("[UI_LOCK] cannot start the page UI lock wake waiter thread");
                    std::fflush(stdout);
                }
                control->retry_required = true;
                return;
            }
        }
        control->retry_required = false;
        control->cv.notify_all();
        return;
    }

    // The worker is blocked on another (older) inode, e.g. the lock file was
    // replaced while the old holder still owns it: watch the new inode with a
    // one-shot helper so releasing the new holder still wakes the runner.
    if (control->helpers.size() >= detail::kMaxHelperWaiters) {
        if (!control->helper_cap_logged) {
            control->helper_cap_logged = true;
            SLOGW("[UI_LOCK] page UI lock wake helper limit reached; keeping existing watchers");
            std::fflush(stdout);
        }
        control->retry_required = false;
        return;
    }
    control->helpers.push_back(target);
    bool started = false;
    try {
        started = detail::start_detached_thread(
            [control, target] { detail::helper_main(control, target); });
    } catch (...) {
        started = false;
    }
    if (started) {
        control->retry_required = false;
    } else {
        control->helpers.pop_back();
        if (!control->retry_required) {
            SLOGW("[UI_LOCK] cannot start the page UI lock wake helper thread");
            std::fflush(stdout);
        }
        control->retry_required = true;
    }
#else
#endif
}

bool PageUiLock::waiter_retry_required() const
{
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (!waiters_) return false;
    std::lock_guard<std::mutex> lk(waiters_->mu);
    return (waiters_->retry_required || waiters_->open_retry_required) && !waiters_->shutdown;
#else
    return false;
#endif
}

void PageUiLock::disarm_waiters(bool clear_retry)
{
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (!waiters_) return;
    std::lock_guard<std::mutex> lk(waiters_->mu);
    waiters_->waiter_paused = false;
    if (clear_retry) {
        waiters_->retry_required = false;
        waiters_->open_retry_required = false;
        waiters_->next_open_attempt = {};
    }
    // Unstarted requests are cancelled: they were armed for a pause that is
    // already over. Waiters already blocked in flock() cannot be interrupted;
    // they see waiter_paused == false after acquiring and release silently.
    waiters_->pending.clear();
    waiters_->cv.notify_all();
#else
    (void)clear_retry;
#endif
}

void PageUiLock::shutdown_waiters()
{
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (!waiters_) return;
    std::lock_guard<std::mutex> lk(waiters_->mu);
    waiters_->waiter_paused = false;
    waiters_->retry_required = false;
    waiters_->open_retry_required = false;
    waiters_->next_open_attempt = {};
    waiters_->shutdown = true;
    waiters_->pending.clear();
    // Clearing the callback under the mutex guarantees it cannot run after
    // shutdown() returns (invoke_wake_locked runs under the same mutex).
    waiters_->wake = nullptr;
    waiters_->cv.notify_all();
#endif
}

bool PageUiLock::begin_frame()
{
    if (shutdown_) return true;
    if (token_.owns()) {
        yielded_ = false;
        return true;
    }

    // If the runner saw busy earlier and is now re-checking the gate (keyboard
    // wake, spurious semaphore, ...), tentatively disarm waiters first. A
    // waiter that acquires concurrently must not wake a runner that is already
    // resuming; one that blocks on a still-held lock sees waiter_paused after
    // acquiring. If the token is still busy below, arm_waiter_if_needed()
    // re-arms it on every busy observation (holder chains).
    if (paused_) disarm_waiters(false);

    const Acquire acquired = token_.try_acquire();
    if (acquired == Acquire::busy) {
        const bool first_pause = !paused_;
        if (first_pause) {
            paused_ = true;
            paused_since_ = std::chrono::steady_clock::now();
            paused_since_valid_ = true;
            holder_pid_ = -1;
            std::uint64_t dev = 0;
            std::uint64_t ino = 0;
            if (token_.current_inode(dev, ino)) holder_pid_ = read_flock_holder_pid(dev, ino);
        }
        arm_waiter_if_needed();
        if (first_pause) {
            if (holder_pid_ >= 0) {
                SLOGI("[UI_LOCK] page UI lock held by another program (%s, holder pid=%lld), UI paused",
                      path().c_str(), static_cast<long long>(holder_pid_));
                std::fflush(stdout);
            } else {
                SLOGI("[UI_LOCK] page UI lock held by another program (%s, holder pid=unknown), UI paused",
                      path().c_str());
                std::fflush(stdout);
            }
            notify(true);
        }
        return false;
    }

    // The gate is open again (token acquired, or unavailable): any pending
    // reclaim from an earlier external-app hand-off is superseded.
    yielded_ = false;
    if (paused_) {
        const std::int64_t elapsed_ms = paused_since_valid_ ? elapsed_ms_since(paused_since_) : 0;
        paused_ = false;
        paused_since_valid_ = false;
        holder_pid_ = -1;
        disarm_waiters();
        log_pause_resumed(elapsed_ms);
        notify(false);
    }
    return true;
}

void PageUiLock::end_frame()
{
    // On the paused path end_frame() runs right before the runner sleeps in
    // its paused wait: keep the C2 waiters armed. On the active path it drops
    // the token before sleeping so an external program can take the screen.
    token_.release();
}

void PageUiLock::yield_for_external_app()
{
    // External apps do not use APPLaunch's page UI lock. Release it for the
    // whole ExecBlocking window so token-aware programs can take the screen
    // and the launcher never blocks a child app that uses cp0_lvgl (C1).
    // Remember whether there was actually a token (or a paused gate) to hand
    // back; without the runner hooks (e.g. the desktop emulator) the launcher
    // has no token and must not start owning one after the child exits.
    yielded_ = yielded_ || token_.owns() || paused_;
    if (token_.owns()) {
        SLOGI("[UI_LOCK] page UI lock yielded for external app (%s)", path().c_str());
        std::fflush(stdout);
    }
    // The ExecBlocking window belongs to the external app: re-anchor the pause
    // timer so a later resume reports time since the hand-off rather than
    // including a pause observed before it. A normal C1 yield happens while
    // active (not paused), so this is a no-op there.
    if (paused_since_valid_) paused_since_ = std::chrono::steady_clock::now();
    // The runner is blocked in ExecBlocking and cannot consume a wake; disarm
    // so a release during the hand-off neither posts a wake nor fights for the
    // token. Waiters already blocked in flock() exit silently on release.
    disarm_waiters();
    token_.release();
}

bool PageUiLock::reclaim_after_external_app()
{
    if (!yielded_ && !token_.owns()) {
        // Nothing was yielded for this external app: keep drawing without
        // taking ownership of the page UI lock.
        return true;
    }

    if (!token_.owns()) {
        const Acquire acquired = token_.try_acquire();
        if (acquired == Acquire::busy) {
            // Another program still owns the screen: do not paint over it.
            // Keep the pending state so the runner's update_gate re-arms the
            // C2 waiter on the next iteration.
            return false;
        }
    }
    yielded_ = false;
    disarm_waiters();

    if (paused_) {
        const std::int64_t elapsed_ms = paused_since_valid_ ? elapsed_ms_since(paused_since_) : 0;
        paused_ = false;
        paused_since_valid_ = false;
        holder_pid_ = -1;
        log_pause_resumed(elapsed_ms);
        notify(false);
    }
    return true;
}

void PageUiLock::shutdown()
{
    shutdown_ = true;
    shutdown_waiters();
    token_.release();
    paused_ = false;
    paused_since_valid_ = false;
    holder_pid_ = -1;
    yielded_ = false;
}

PageUiLock::Status PageUiLock::status() const
{
    Status status;
    status.owns = token_.owns();
    status.paused = paused_;
    status.unavailable = token_.unavailable();
    if (paused_) {
        status.holder_pid = holder_pid_;
        if (paused_since_valid_) status.paused_ms = elapsed_ms_since(paused_since_);
    }
    return status;
}

PageUiLock &instance()
{
    static PageUiLock lock(default_lock_path());
    return lock;
}

} // namespace launcher_ui_lock
