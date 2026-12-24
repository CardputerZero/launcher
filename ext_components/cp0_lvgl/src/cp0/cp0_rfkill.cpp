/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_rfkill.hpp"
#include "cp0_lvgl_log.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <string>
#include <utility>

#if !defined(_WIN32)
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace cp0::rfkill {
namespace {

#if !defined(_WIN32)

constexpr std::size_t kMaxStatusFileBytes = 64;
constexpr std::size_t kMaxStderrBytes = 4096;

bool is_ascii_space(unsigned char character)
{
    return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

bool read_text_file(const std::string &path, std::string &output, std::size_t max_bytes)
{
    output.clear();
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    char buffer[128];
    bool failed = false;
    for (;;) {
        const ssize_t count = read(fd, buffer, sizeof(buffer));
        if (count > 0) {
            const std::size_t bytes = static_cast<std::size_t>(count);
            if (output.size() + bytes > max_bytes) {
                failed = true;
                break;
            }
            output.append(buffer, bytes);
            continue;
        }
        if (count == 0)
            break;
        if (errno == EINTR)
            continue;
        failed = true;
        break;
    }
    close(fd);
    if (failed) {
        output.clear();
        return false;
    }
    std::size_t begin = 0;
    std::size_t end = output.size();
    while (begin < end && is_ascii_space(static_cast<unsigned char>(output[begin])))
        ++begin;
    while (end > begin && is_ascii_space(static_cast<unsigned char>(output[end - 1])))
        --end;
    output = output.substr(begin, end - begin);
    return true;
}

std::string lower_ascii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(character >= 'A' && character <= 'Z' ? character + ('a' - 'A') : character);
    });
    return value;
}

bool has_permission_denied_text(const std::string &stderr_text)
{
    const std::string lower = lower_ascii(stderr_text);
    return lower.find("permission denied") != std::string::npos ||
           lower.find("operation not permitted") != std::string::npos ||
           lower.find("eacces") != std::string::npos ||
           lower.find("eperm") != std::string::npos;
}

void drain_fd(int fd, std::string &output, std::size_t limit)
{
    char buffer[256];
    for (;;) {
        const ssize_t count = read(fd, buffer, sizeof(buffer));
        if (count > 0) {
            if (output.size() < limit) {
                const std::size_t room = limit - output.size();
                output.append(buffer, std::min(static_cast<std::size_t>(count), room));
            }
            continue;
        }
        if (count < 0 && errno == EINTR)
            continue;
        break;
    }
}

void kill_child_group(pid_t pid, int &status, bool &reaped)
{
    kill(-pid, SIGTERM);
    const auto grace_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    while (std::chrono::steady_clock::now() < grace_deadline) {
        const pid_t waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid) {
            reaped = true;
            break;
        }
        if (waited < 0 && errno != EINTR)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!reaped) {
        kill(-pid, SIGKILL);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        reaped = true;
    }
}

#endif

} // namespace

const char *state_name(State state)
{
    switch (state) {
    case State::Unblocked:
        return kStateUnblocked;
    case State::Soft:
        return kStateSoft;
    case State::Hard:
        return kStateHard;
    case State::Mixed:
        return kStateMixed;
    }
    return kStateUnblocked;
}

StatusResult read_status(const std::string &sysfs_root)
{
#if defined(_WIN32)
    (void)sysfs_root;
    return {false, State::Unblocked, kErrorReadFailed};
#else
    DIR *directory = opendir(sysfs_root.c_str());
    if (!directory)
        return {false, State::Unblocked, kErrorReadFailed};

    bool found_bluetooth = false;
    bool mixed = false;
    bool read_error = false;
    State common = State::Unblocked;

    for (;;) {
        errno = 0;
        dirent *entry = readdir(directory);
        if (!entry) {
            if (errno != 0)
                read_error = true;
            break;
        }
        const std::string name(entry->d_name);
        if (name.rfind("rfkill", 0) != 0)
            continue;
        const std::string base = sysfs_root + "/" + name;
        std::string type;
        if (!read_text_file(base + "/type", type, kMaxStatusFileBytes)) {
            read_error = true;
            break;
        }
        if (type != "bluetooth")
            continue;
        std::string soft;
        std::string hard;
        if (!read_text_file(base + "/soft", soft, 8) ||
            !read_text_file(base + "/hard", hard, 8) ||
            (soft != "0" && soft != "1") ||
            (hard != "0" && hard != "1")) {
            read_error = true;
            break;
        }
        const State state = hard == "1" ? State::Hard : (soft == "1" ? State::Soft : State::Unblocked);
        if (!found_bluetooth) {
            common = state;
            found_bluetooth = true;
        } else if (common != state) {
            mixed = true;
        }
    }
    closedir(directory);

    if (read_error)
        return {false, State::Unblocked, kErrorReadFailed};
    if (!found_bluetooth)
        return {false, State::Unblocked, kErrorNoDevice};
    if (mixed)
        return {true, State::Mixed, {}};
    return {true, common, {}};
#endif
}

UnblockResult unblock(const Config &config, const std::atomic<bool> &cancel)
{
#if defined(_WIN32)
    (void)config;
    (void)cancel;
    return {false, kErrorCommandMissing};
#else
    if (cancel.load(std::memory_order_acquire))
        return {false, kErrorCancelled};

    const StatusResult initial = read_status(config.sysfs_root);
    if (!initial.ok) {
        cp0_zmq_logf("bt", "rfkill unblock pre-read failed reason=%s", initial.error.c_str());
        return {false, initial.error};
    }
    if (initial.state == State::Hard) {
        cp0_zmq_log("bt", "rfkill unblock refused: hard-blocked");
        return {false, kErrorHardBlocked};
    }
    if (initial.state == State::Mixed) {
        cp0_zmq_log("bt", "rfkill unblock refused: mixed controllers");
        return {false, kErrorMixed};
    }
    if (initial.state == State::Unblocked) {
        cp0_zmq_log("bt", "rfkill unblock skipped: already unblocked");
        return {true, {}};
    }

    if (cancel.load(std::memory_order_acquire))
        return {false, kErrorCancelled};

    // rfkill needs write access to the shared /dev/rfkill control node.  Check
    // it up front so an unprivileged process gets a deterministic reason
    // without spawning a doomed command.
    if (access(config.device_node.c_str(), W_OK) != 0 &&
        (errno == EACCES || errno == EPERM)) {
        cp0_zmq_logf("bt", "rfkill unblock permission denied node=%s", config.device_node.c_str());
        return {false, kErrorPermissionDenied};
    }

    struct stat command_info {};
    if (config.command.empty() || stat(config.command.c_str(), &command_info) != 0 ||
        !S_ISREG(command_info.st_mode) || access(config.command.c_str(), X_OK) != 0) {
        cp0_zmq_logf("bt", "rfkill unblock command missing path=%s", config.command.c_str());
        return {false, kErrorCommandMissing};
    }

    int stderr_pipe[2] = {-1, -1};
    int exec_pipe[2] = {-1, -1};
    if (pipe(stderr_pipe) != 0)
        return {false, kErrorUnblockFailed};
    if (pipe(exec_pipe) != 0) {
        close(stderr_pipe[0]);
        close(stderr_pipe[1]);
        return {false, kErrorUnblockFailed};
    }
    fcntl(exec_pipe[1], F_SETFD, FD_CLOEXEC);

    const int timeout_ms = config.timeout_ms > 0 ? config.timeout_ms : kDefaultTimeoutMs;
    cp0_zmq_logf("bt", "rfkill unblock starting command=%s", config.command.c_str());
    pid_t pid = fork();
    if (pid < 0) {
        close(stderr_pipe[0]);
        close(stderr_pipe[1]);
        close(exec_pipe[0]);
        close(exec_pipe[1]);
        return {false, kErrorUnblockFailed};
    }
    if (pid == 0) {
        setpgid(0, 0);
        close(stderr_pipe[0]);
        close(exec_pipe[0]);
        const int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            if (devnull > STDERR_FILENO)
                close(devnull);
        }
        dup2(stderr_pipe[1], STDERR_FILENO);
        if (stderr_pipe[1] > STDERR_FILENO)
            close(stderr_pipe[1]);
        // Fixed argv; never build a shell command.  config.command is only
        // overridden by deterministic tests.
        execl(config.command.c_str(), config.command.c_str(), "unblock", "bluetooth",
              static_cast<char *>(nullptr));
        const int exec_error = errno;
        (void)!write(exec_pipe[1], &exec_error, sizeof(exec_error));
        _exit(127);
    }

    close(stderr_pipe[1]);
    close(exec_pipe[1]);
    setpgid(pid, pid);
    fcntl(stderr_pipe[0], F_SETFL, O_NONBLOCK);

    int status = 0;
    bool child_exited = false;
    bool timed_out = false;
    bool cancelled = false;
    bool wait_failed = false;
    std::string stderr_text;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);

    for (;;) {
        if (cancel.load(std::memory_order_acquire)) {
            cancelled = true;
            break;
        }
        const pid_t waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid) {
            child_exited = true;
            break;
        }
        if (waited < 0 && errno != EINTR) {
            wait_failed = true;
            break;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            timed_out = true;
            break;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        const int wait_ms = static_cast<int>(std::min<long long>(remaining > 0 ? remaining : 1, 50));
        pollfd descriptor {stderr_pipe[0], POLLIN | POLLHUP, 0};
        const int ready = poll(&descriptor, 1, wait_ms);
        if (ready > 0 && (descriptor.revents & (POLLIN | POLLHUP)))
            drain_fd(stderr_pipe[0], stderr_text, kMaxStderrBytes);
    }

    drain_fd(stderr_pipe[0], stderr_text, kMaxStderrBytes);
    close(stderr_pipe[0]);

    if (cancelled || timed_out) {
        bool reaped = child_exited;
        if (!reaped)
            kill_child_group(pid, status, reaped);
        int exec_error = 0;
        const ssize_t exec_count = read(exec_pipe[0], &exec_error, sizeof(exec_error));
        close(exec_pipe[0]);
        (void)exec_count;
        cp0_zmq_logf("bt", "rfkill unblock %s", cancelled ? "cancelled" : "timeout");
        return {false, cancelled ? kErrorCancelled : kErrorTimeout};
    }

    int exec_error = 0;
    const ssize_t exec_count = read(exec_pipe[0], &exec_error, sizeof(exec_error));
    close(exec_pipe[0]);

    if (wait_failed) {
        bool reaped = false;
        kill_child_group(pid, status, reaped);
        return {false, kErrorUnblockFailed};
    }
    if (exec_count == static_cast<ssize_t>(sizeof(exec_error))) {
        cp0_zmq_logf("bt", "rfkill exec failed errno=%d", exec_error);
        return {false, kErrorCommandMissing};
    }

    const bool exit_ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (has_permission_denied_text(stderr_text)) {
        cp0_zmq_log("bt", "rfkill unblock permission denied by command stderr");
        return {false, kErrorPermissionDenied};
    }

    const StatusResult post = read_status(config.sysfs_root);
    if (post.ok && post.state == State::Unblocked) {
        if (!exit_ok) {
            cp0_zmq_logf("bt", "rfkill unblock failed exit=%d but state unblocked",
                         WIFEXITED(status) ? WEXITSTATUS(status) : -1);
            return {false, kErrorUnblockFailed};
        }
        cp0_zmq_log("bt", "rfkill unblock confirmed unblocked");
        return {true, {}};
    }
    if (!post.ok) {
        cp0_zmq_logf("bt", "rfkill unblock post-read failed reason=%s", post.error.c_str());
        return {false, post.error};
    }
    if (post.state == State::Hard)
        return {false, kErrorHardBlocked};
    if (post.state == State::Mixed)
        return {false, kErrorMixed};
    cp0_zmq_logf("bt", "rfkill unblock command exited %d but state=%s",
                 WIFEXITED(status) ? WEXITSTATUS(status) : -1, state_name(post.state));
    return {false, kErrorUnblockFailed};
#endif
}

namespace {

void invoke_completions(const std::vector<Executor::Completion> &completions,
                        int code, const std::string &data)
{
    for (const auto &completion : completions) {
        if (!completion)
            continue;
        try {
            completion(code, data);
        } catch (...) {
        }
    }
}

} // namespace

Executor::Executor()
{
    try {
        thread_ = std::thread([this] { run(); });
    } catch (...) {
        thread_failed_ = true;
    }
}

Executor::~Executor()
{
    stop();
}

void Executor::configure(const Config &config)
{
    std::lock_guard<std::mutex> lock(mutex_);
    config_ = config;
}

Config Executor::config() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return config_;
}

bool Executor::status(Completion completion)
{
    return submit(JobKind::Status, std::move(completion));
}

bool Executor::unblock(Completion completion)
{
    return submit(JobKind::Unblock, std::move(completion));
}

bool Executor::submit(JobKind kind, Completion completion)
{
    std::vector<Completion> immediate;
    std::string immediate_data;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            if (completion)
                immediate.push_back(std::move(completion));
            immediate_data = kErrorCancelled;
        } else if (reset_depth_ > 0) {
            if (completion)
                immediate.push_back(std::move(completion));
            immediate_data = kErrorCancelled;
        } else if (thread_failed_) {
            if (completion)
                immediate.push_back(std::move(completion));
            immediate_data = kind == JobKind::Status ? kErrorReadFailed : kErrorUnblockFailed;
        } else {
            if (kind == JobKind::Unblock) {
                if (active_ && active_->kind == JobKind::Unblock &&
                    active_->generation == generation_ && !active_->cancel->load()) {
                    if (completion)
                        active_->completions.push_back(std::move(completion));
                    return true;
                }
                for (auto &queued : pending_) {
                    if (queued->kind == JobKind::Unblock && queued->generation == generation_ &&
                        !queued->cancel->load()) {
                        if (completion)
                            queued->completions.push_back(std::move(completion));
                        return true;
                    }
                }
            }
            auto job = std::make_shared<Job>();
            job->kind = kind;
            job->config = config_;
            job->generation = generation_;
            job->cancel = std::make_shared<std::atomic<bool>>(false);
            if (completion)
                job->completions.push_back(std::move(completion));
            pending_.push_back(std::move(job));
            cv_.notify_one();
            return true;
        }
    }
    invoke_completions(immediate, -1, immediate_data);
    return true;
}

void Executor::begin_reset()
{
    std::vector<Completion> cancelled;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ || thread_failed_)
            return;
        ++generation_;
        ++reset_depth_;
        for (auto &job : pending_) {
            if (job->cancel)
                job->cancel->store(true);
            for (auto &completion : job->completions)
                cancelled.push_back(std::move(completion));
        }
        pending_.clear();
        if (active_ && active_->cancel)
            active_->cancel->store(true);
    }
    invoke_completions(cancelled, -1, kErrorCancelled);
}

void Executor::end_reset()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (reset_depth_ > 0)
            --reset_depth_;
    }
    cv_.notify_all();
}

void Executor::stop()
{
    std::lock_guard<std::mutex> stop_lock(stop_mutex_);
    std::vector<Completion> cancelled;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_)
            return;
        stopping_ = true;
        for (auto &job : pending_) {
            if (job->cancel)
                job->cancel->store(true);
            for (auto &completion : job->completions)
                cancelled.push_back(std::move(completion));
        }
        pending_.clear();
        if (active_ && active_->cancel)
            active_->cancel->store(true);
    }
    cv_.notify_all();
    if (thread_.joinable())
        thread_.join();
    invoke_completions(cancelled, -1, kErrorCancelled);
}

bool Executor::stopping() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return stopping_;
}

void Executor::run()
{
    for (;;) {
        std::shared_ptr<Job> job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || !pending_.empty(); });
            if (stopping_)
                break;
            job = std::move(pending_.front());
            pending_.pop_front();
            active_ = job;
        }

        int code = -1;
        std::string data;
        if (job->kind == JobKind::Status) {
            const StatusResult result = read_status(job->config.sysfs_root);
            code = result.ok ? 0 : -1;
            data = result.ok ? state_name(result.state) : result.error;
        } else {
            const UnblockResult result = cp0::rfkill::unblock(job->config, *job->cancel);
            code = result.ok ? 0 : -1;
            data = result.ok ? std::string() : result.error;
        }

        std::vector<Completion> completions;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (job->cancel->load(std::memory_order_acquire)) {
                code = -1;
                data = kErrorCancelled;
            }
            completions = std::move(job->completions);
            if (active_ == job)
                active_.reset();
        }
        cp0_zmq_logf("bt", "rfkill job kind=%s code=%d data=%s",
                     job->kind == JobKind::Status ? "status" : "unblock",
                     code, data.empty() ? "ok" : data.c_str());
        invoke_completions(completions, code, data);
        if (stopping())
            break;
    }
}

Executor &shared_executor()
{
    static Executor instance;
    return instance;
}

} // namespace cp0::rfkill
