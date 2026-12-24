/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace cp0::rfkill {

inline constexpr const char *kStateUnblocked = "unblocked";
inline constexpr const char *kStateSoft = "soft";
inline constexpr const char *kStateHard = "hard";
inline constexpr const char *kStateMixed = "mixed";

inline constexpr const char *kErrorNoDevice = "no-device";
inline constexpr const char *kErrorReadFailed = "read-failed";
inline constexpr const char *kErrorHardBlocked = "hard-blocked";
inline constexpr const char *kErrorPermissionDenied = "permission-denied";
inline constexpr const char *kErrorCommandMissing = "command-missing";
inline constexpr const char *kErrorTimeout = "timeout";
inline constexpr const char *kErrorCancelled = "cancelled";
inline constexpr const char *kErrorMixed = "mixed";
inline constexpr const char *kErrorUnblockFailed = "unblock-failed";

inline constexpr const char *kDefaultSysfsRoot = "/sys/class/rfkill";
inline constexpr const char *kDefaultCommand = "/usr/sbin/rfkill";
inline constexpr const char *kDefaultDeviceNode = "/dev/rfkill";
inline constexpr int kDefaultTimeoutMs = 3000;

enum class State { Unblocked, Soft, Hard, Mixed };

struct Config {
    std::string sysfs_root = kDefaultSysfsRoot;
    std::string command = kDefaultCommand;
    std::string device_node = kDefaultDeviceNode;
    int timeout_ms = kDefaultTimeoutMs;
};

struct StatusResult {
    bool ok = false;
    State state = State::Unblocked;
    std::string error;
};

const char *state_name(State state);

// Read-only classification of the Bluetooth rfkill controllers.  It scans
// /sys/class/rfkill/rfkill*/type, soft and hard: it neither depends on a fixed
// rfkill index nor parses localized `rfkill list` output.  A controller with
// both soft and hard set counts as Hard; controllers that disagree yield
// State::Mixed.  A directory that cannot be read yields `read-failed` and a
// readable directory without a Bluetooth controller yields `no-device`.
StatusResult read_status(const std::string &sysfs_root);

struct UnblockResult {
    bool ok = false;
    std::string error;
};

// Runs the fixed argv `/usr/sbin/rfkill unblock bluetooth` (no shell).  The
// status is re-read after the command exits 0; a missing controller is never
// reported as success.  This function blocks the calling thread for at most
// config.timeout_ms and must run on the executor thread, never on the GLib or
// LVGL main loop.
UnblockResult unblock(const Config &config, const std::atomic<bool> &cancel);

// Serializes status reads and unblock commands on a dedicated worker thread.
// Unblock requests coalesce while one with the same generation is active or
// queued; a BlueZ reset cancels in-flight and queued requests and rejects new
// ones until the reset ends.
class Executor {
public:
    using Completion = std::function<void(int code, const std::string &data)>;

    Executor();
    ~Executor();

    Executor(const Executor &) = delete;
    Executor &operator=(const Executor &) = delete;

    void configure(const Config &config);
    Config config() const;

    // Completions run on the executor thread, or on the thread calling
    // begin_reset()/stop() for cancelled requests.  Every accepted completion
    // is invoked exactly once.
    bool status(Completion completion);
    bool unblock(Completion completion);

    // A BlueZ reset cancels in-flight and queued rfkill requests and rejects
    // new requests until end_reset().  Nested resets are supported.
    void begin_reset();
    void end_reset();

    void stop();
    bool stopping() const;

private:
    enum class JobKind { Status, Unblock };

    struct Job {
        JobKind kind = JobKind::Status;
        Config config;
        uint64_t generation = 0;
        std::shared_ptr<std::atomic<bool>> cancel;
        std::vector<Completion> completions;
    };

    bool submit(JobKind kind, Completion completion);
    void run();

    mutable std::mutex mutex_;
    std::mutex stop_mutex_;
    std::condition_variable cv_;
    Config config_;
    uint64_t generation_ = 1;
    int reset_depth_ = 0;
    bool stopping_ = false;
    bool thread_failed_ = false;
    std::deque<std::shared_ptr<Job>> pending_;
    std::shared_ptr<Job> active_;
    std::thread thread_;
};

Executor &shared_executor();

} // namespace cp0::rfkill
