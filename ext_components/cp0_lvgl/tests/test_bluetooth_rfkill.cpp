/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../src/cp0/cp0_rfkill.hpp"
#include "bluetooth_rfkill_test_fixture.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <future>
#include <string>
#include <thread>
#include <utility>

using namespace std::chrono_literals;
using bluetooth_rfkill_test::Controller;
using bluetooth_rfkill_test::Fixture;
using cp0::rfkill::Config;
using cp0::rfkill::State;

namespace {

Config make_config(const Fixture &fixture, int timeout_ms = 1000)
{
    Config config;
    config.sysfs_root = fixture.sysfs;
    config.command = fixture.command;
    config.device_node = fixture.device;
    config.timeout_ms = timeout_ms;
    return config;
}

Fixture bluetooth_fixture(const std::string &tag, const std::string &soft = "1", const std::string &hard = "0")
{
    Fixture fixture = bluetooth_rfkill_test::make_fixture(tag);
    assert(!fixture.root.empty());
    assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {Controller{"rfkill0", "bluetooth", soft, hard}}));
    return fixture;
}

void expect_status(const std::string &sysfs, bool ok, State state, const std::string &error)
{
    const auto result = cp0::rfkill::read_status(sysfs);
    assert(result.ok == ok);
    assert(result.error == error);
    if (ok)
        assert(result.state == state);
}

void test_read_status()
{
    {
        Fixture fixture = bluetooth_rfkill_test::make_fixture("status");
        assert(!fixture.root.empty());
        // Missing directory is a read failure, not "unblocked".
        expect_status(fixture.sysfs, false, State::Unblocked, cp0::rfkill::kErrorReadFailed);
        assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {}));
        // Readable but no controllers: no-device.
        expect_status(fixture.sysfs, false, State::Unblocked, cp0::rfkill::kErrorNoDevice);
    }
    {
        Fixture fixture = bluetooth_rfkill_test::make_fixture("wlan");
        assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {Controller{"rfkill0", "wlan", "1", "1"}}));
        expect_status(fixture.sysfs, false, State::Unblocked, cp0::rfkill::kErrorNoDevice);
    }
    {
        Fixture fixture = bluetooth_rfkill_test::make_fixture("unblocked");
        assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {Controller{"rfkill7", "bluetooth", "0", "0"}}));
        expect_status(fixture.sysfs, true, State::Unblocked, "");
    }
    {
        Fixture fixture = bluetooth_rfkill_test::make_fixture("soft");
        assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {Controller{"rfkill3", "bluetooth", "1", "0"}}));
        expect_status(fixture.sysfs, true, State::Soft, "");
    }
    {
        Fixture fixture = bluetooth_rfkill_test::make_fixture("hard");
        assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {Controller{"rfkill0", "bluetooth", "0", "1"}}));
        expect_status(fixture.sysfs, true, State::Hard, "");
        // Hard wins when one controller reports both blocks.
        assert(bluetooth_rfkill_test::rewrite_status(fixture, "rfkill0", "1", "1"));
        expect_status(fixture.sysfs, true, State::Hard, "");
    }
    {
        Fixture fixture = bluetooth_rfkill_test::make_fixture("mixed");
        assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {
            Controller{"rfkill0", "bluetooth", "1", "0"},
            Controller{"rfkill9", "bluetooth", "0", "0"},
            Controller{"rfkill2", "wlan", "0", "1"},
        }));
        expect_status(fixture.sysfs, true, State::Mixed, "");
        // Multiple controllers agreeing still classify by their common state.
        assert(bluetooth_rfkill_test::rewrite_status(fixture, "rfkill0", "1", "0"));
        assert(bluetooth_rfkill_test::rewrite_status(fixture, "rfkill9", "1", "0"));
        expect_status(fixture.sysfs, true, State::Soft, "");
        // A hard block on one controller with an unblocked peer is mixed.
        assert(bluetooth_rfkill_test::rewrite_status(fixture, "rfkill0", "0", "1"));
        expect_status(fixture.sysfs, true, State::Mixed, "");
    }
    {
        Fixture fixture = bluetooth_rfkill_test::make_fixture("readfail");
        assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {
            Controller{"rfkill0", "bluetooth", "0", "0", true, false, true},
        }));
        expect_status(fixture.sysfs, false, State::Unblocked, cp0::rfkill::kErrorReadFailed);
        assert(bluetooth_rfkill_test::write_text(fixture.sysfs + "/rfkill0/soft", "2\n"));
        expect_status(fixture.sysfs, false, State::Unblocked, cp0::rfkill::kErrorReadFailed);
        assert(bluetooth_rfkill_test::write_text(fixture.sysfs + "/rfkill0/soft", "0\n"));
        assert(bluetooth_rfkill_test::write_text(fixture.sysfs + "/rfkill0/hard", "junk\n"));
        expect_status(fixture.sysfs, false, State::Unblocked, cp0::rfkill::kErrorReadFailed);
    }
    {
        Fixture fixture = bluetooth_rfkill_test::make_fixture("notype");
        assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {
            Controller{"rfkill0", "bluetooth", "0", "0", false, true, true},
        }));
        expect_status(fixture.sysfs, false, State::Unblocked, cp0::rfkill::kErrorReadFailed);
    }
    assert(std::string(cp0::rfkill::state_name(State::Unblocked)) == "unblocked");
    assert(std::string(cp0::rfkill::state_name(State::Soft)) == "soft");
    assert(std::string(cp0::rfkill::state_name(State::Hard)) == "hard");
    assert(std::string(cp0::rfkill::state_name(State::Mixed)) == "mixed");
}

void test_unblock_commands()
{
    // Already unblocked: success without spawning.
    {
        Fixture fixture = bluetooth_fixture("already", "0", "0");
        const std::string marker = fixture.root + "/spawned";
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "printf '%s\\n' \"$@\" > \"" + marker + "\"\n"));
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(result.ok && result.error.empty());
        assert(access(marker.c_str(), F_OK) != 0);
    }
    // Soft-blocked: execute the fixed argv, confirm the state and succeed.
    {
        Fixture fixture = bluetooth_fixture("success", "1", "0");
        const std::string marker = fixture.root + "/argv.txt";
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "printf '%s\\n' \"$@\" > \"" + marker + "\"\n"
            "printf '0\\n' > \"" + fixture.sysfs + "/rfkill0/soft\"\n"));
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(result.ok && result.error.empty());
        assert(bluetooth_rfkill_test::read_state_file(fixture.sysfs + "/rfkill0/soft") == "0");
        const std::string recorded = bluetooth_rfkill_test::read_state_file(marker);
        assert(recorded == "unblock");
        // The script writes each argument on its own line.  Verify both fixed
        // arguments and reject any extra arguments or shell interpolation.
        std::ifstream input(marker);
        std::string first;
        std::string second;
        std::string extra;
        assert(std::getline(input, first));
        assert(std::getline(input, second));
        assert(!std::getline(input, extra));
        assert(first == "unblock");
        assert(second == "bluetooth");
    }
    // Hard and mixed blocks must never spawn the command.
    {
        Fixture fixture = bluetooth_fixture("hard", "1", "1");
        const std::string marker = fixture.root + "/spawned";
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "printf x > \"" + marker + "\"\n"));
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorHardBlocked);
        assert(access(marker.c_str(), F_OK) != 0);
    }
    {
        Fixture fixture = bluetooth_fixture("mixed", "1", "0");
        assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {
            Controller{"rfkill0", "bluetooth", "1", "0"},
            Controller{"rfkill1", "bluetooth", "0", "0"},
        }));
        const std::string marker = fixture.root + "/spawned";
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "printf x > \"" + marker + "\"\n"));
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorMixed);
        assert(access(marker.c_str(), F_OK) != 0);
    }
    // No controller and unreadable state never return success.
    {
        Fixture fixture = bluetooth_rfkill_test::make_fixture("nodevice");
        assert(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {}));
        std::atomic<bool> cancel{false};
        auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorNoDevice);
        fixture.sysfs += "/missing";
        result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorReadFailed);
    }
    // Command missing or not executable.
    {
        Fixture fixture = bluetooth_fixture("cmdmissing", "1", "0");
        fixture.command = fixture.root + "/does-not-exist";
        std::atomic<bool> cancel{false};
        auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorCommandMissing);
        assert(bluetooth_rfkill_test::write_text(fixture.command, "#!/bin/sh\n", 0644));
        result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorCommandMissing);
    }
    // Command exits 0 but leaves the block in place: not success.
    {
        Fixture fixture = bluetooth_fixture("stillsoft", "1", "0");
        assert(bluetooth_rfkill_test::write_script(fixture.command, "exit 0\n"));
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorUnblockFailed);
    }
    // Command exits 0 but the post-check sees a hard block.
    {
        Fixture fixture = bluetooth_fixture("posthard", "1", "0");
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "printf '1\\n' > \"" + fixture.sysfs + "/rfkill0/hard\"\nexit 0\n"));
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorHardBlocked);
    }
    // A command that exits 0 after the controller disappears is not success.
    {
        Fixture fixture = bluetooth_fixture("postnodevice", "1", "0");
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "rm -rf \"" + fixture.sysfs + "/rfkill0\"\nexit 0\n"));
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorNoDevice);
    }
    // Command succeeds but reports a non-zero exit code: strict failure.
    {
        Fixture fixture = bluetooth_fixture("nonzero", "1", "0");
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "printf '0\\n' > \"" + fixture.sysfs + "/rfkill0/soft\"\nexit 1\n"));
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorUnblockFailed);
    }
    // Permission evidence from the command stderr.
    {
        Fixture fixture = bluetooth_fixture("permstderr", "1", "0");
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "printf 'rfkill: cannot open /dev/rfkill: Permission denied\\n' >&2\nexit 1\n"));
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorPermissionDenied);
    }
    // Non-writable /dev/rfkill: pre-check fails before spawning (root bypasses
    // access checks, so only assert when running unprivileged).
    if (geteuid() != 0) {
        Fixture fixture = bluetooth_fixture("permnode", "1", "0");
        const std::string marker = fixture.root + "/spawned";
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "printf x > \"" + marker + "\"\nprintf '0\\n' > \"" + fixture.sysfs + "/rfkill0/soft\"\n"));
        assert(chmod(fixture.device.c_str(), 0444) == 0);
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorPermissionDenied);
        assert(access(marker.c_str(), F_OK) != 0);
    }
    // Generic non-zero exit without useful stderr.
    {
        Fixture fixture = bluetooth_fixture("fail", "1", "0");
        assert(bluetooth_rfkill_test::write_script(fixture.command, "exit 1\n"));
        std::atomic<bool> cancel{false};
        const auto result = cp0::rfkill::unblock(make_config(fixture), cancel);
        assert(!result.ok && result.error == cp0::rfkill::kErrorUnblockFailed);
    }
}

void test_unblock_timeout_and_cancel()
{
    {
        Fixture fixture = bluetooth_fixture("timeout", "1", "0");
        const std::string pid_file = fixture.root + "/pid";
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "echo $$ > \"" + pid_file + "\"\nexec sleep 5\n"));
        std::atomic<bool> cancel{false};
        const auto started = std::chrono::steady_clock::now();
        const auto result = cp0::rfkill::unblock(make_config(fixture, 150), cancel);
        const auto elapsed = std::chrono::steady_clock::now() - started;
        assert(!result.ok && result.error == cp0::rfkill::kErrorTimeout);
        assert(elapsed < 2s);
        assert(bluetooth_rfkill_test::wait_for_file(pid_file, 1000ms));
        const pid_t pid = bluetooth_rfkill_test::read_pid_file(pid_file);
        assert(pid > 0);
        assert(bluetooth_rfkill_test::wait_for_process_exit(pid, 1500ms));
    }
    {
        Fixture fixture = bluetooth_fixture("cancel", "1", "0");
        const std::string pid_file = fixture.root + "/pid";
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "echo $$ > \"" + pid_file + "\"\nexec sleep 5\n"));
        std::atomic<bool> cancel{false};
        cp0::rfkill::UnblockResult result;
        std::thread request([&] { result = cp0::rfkill::unblock(make_config(fixture, 3000), cancel); });
        assert(bluetooth_rfkill_test::wait_for_file(pid_file, 1500ms));
        const auto started = std::chrono::steady_clock::now();
        cancel.store(true, std::memory_order_release);
        request.join();
        const auto elapsed = std::chrono::steady_clock::now() - started;
        assert(!result.ok && result.error == cp0::rfkill::kErrorCancelled);
        assert(elapsed < 2s);
        const pid_t pid = bluetooth_rfkill_test::read_pid_file(pid_file);
        assert(pid > 0);
        assert(bluetooth_rfkill_test::wait_for_process_exit(pid, 1500ms));
    }
}

using Result = std::pair<int, std::string>;

Result wait_result(std::future<Result> &future)
{
    assert(future.wait_for(5s) == std::future_status::ready);
    return future.get();
}

void test_executor_dedupe_reset_stop()
{
    // Duplicate unblock requests coalesce into one command and one spawn.
    {
        Fixture fixture = bluetooth_fixture("dedupe", "1", "0");
        const std::string count_file = fixture.root + "/count";
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "printf 'x\\n' >> \"" + count_file + "\"\nsleep 1\n"
            "printf '0\\n' > \"" + fixture.sysfs + "/rfkill0/soft\"\n"));
        cp0::rfkill::Executor executor;
        executor.configure(make_config(fixture, 2000));
        std::promise<Result> first_promise;
        std::promise<Result> second_promise;
        auto first = first_promise.get_future();
        auto second = second_promise.get_future();
        executor.unblock([&](int code, const std::string &data) { first_promise.set_value({code, data}); });
        executor.unblock([&](int code, const std::string &data) { second_promise.set_value({code, data}); });
        assert(wait_result(first).first == 0);
        assert(wait_result(second).first == 0);
        std::ifstream input(count_file);
        std::string line;
        int lines = 0;
        while (std::getline(input, line))
            ++lines;
        assert(lines == 1);
    }
    // Reset cancels an in-flight unblock, rejects requests during the reset,
    // and allows a new request after end_reset().
    {
        Fixture fixture = bluetooth_fixture("reset", "1", "0");
        const std::string pid_file = fixture.root + "/pid";
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "echo $$ > \"" + pid_file + "\"\nexec sleep 5\n"));
        cp0::rfkill::Executor executor;
        executor.configure(make_config(fixture, 3000));
        std::promise<Result> unblock_promise;
        auto unblock_future = unblock_promise.get_future();
        executor.unblock([&](int code, const std::string &data) {
            unblock_promise.set_value({code, data});
        });
        assert(bluetooth_rfkill_test::wait_for_file(pid_file, 2000ms));
        executor.begin_reset();
        const Result cancelled = wait_result(unblock_future);
        assert(cancelled.first != 0 && cancelled.second == cp0::rfkill::kErrorCancelled);
        const pid_t pid = bluetooth_rfkill_test::read_pid_file(pid_file);
        assert(pid > 0);
        assert(bluetooth_rfkill_test::wait_for_process_exit(pid, 1500ms));

        std::promise<Result> blocked_promise;
        auto blocked_future = blocked_promise.get_future();
        executor.unblock([&](int code, const std::string &data) {
            blocked_promise.set_value({code, data});
        });
        const Result blocked = wait_result(blocked_future);
        assert(blocked.first != 0 && blocked.second == cp0::rfkill::kErrorCancelled);

        executor.end_reset();
        std::promise<Result> status_promise;
        auto status_future = status_promise.get_future();
        executor.status([&](int code, const std::string &data) {
            status_promise.set_value({code, data});
        });
        const Result status = wait_result(status_future);
        assert(status.first == 0 && status.second == cp0::rfkill::kStateSoft);

        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "printf '0\\n' > \"" + fixture.sysfs + "/rfkill0/soft\"\n"));
        std::promise<Result> retry_promise;
        auto retry_future = retry_promise.get_future();
        executor.unblock([&](int code, const std::string &data) {
            retry_promise.set_value({code, data});
        });
        const Result retry = wait_result(retry_future);
        assert(retry.first == 0 && retry.second.empty());
    }
    // stop() cancels the active request, reaps the process and rejects new work.
    {
        Fixture fixture = bluetooth_fixture("stop", "1", "0");
        const std::string pid_file = fixture.root + "/pid";
        assert(bluetooth_rfkill_test::write_script(fixture.command,
            "echo $$ > \"" + pid_file + "\"\nexec sleep 5\n"));
        cp0::rfkill::Executor executor;
        executor.configure(make_config(fixture, 3000));
        std::promise<Result> promise;
        auto future = promise.get_future();
        executor.unblock([&](int code, const std::string &data) { promise.set_value({code, data}); });
        assert(bluetooth_rfkill_test::wait_for_file(pid_file, 2000ms));
        executor.stop();
        const Result stopped = wait_result(future);
        assert(stopped.first != 0 && stopped.second == cp0::rfkill::kErrorCancelled);
        const pid_t pid = bluetooth_rfkill_test::read_pid_file(pid_file);
        assert(pid > 0);
        assert(bluetooth_rfkill_test::wait_for_process_exit(pid, 1500ms));
        std::promise<Result> late_promise;
        auto late_future = late_promise.get_future();
        executor.unblock([&](int code, const std::string &data) {
            late_promise.set_value({code, data});
        });
        const Result late = wait_result(late_future);
        assert(late.first != 0 && late.second == cp0::rfkill::kErrorCancelled);
        assert(executor.stopping());
    }
    // Queued status requests are cancelled by reset too.
    {
        Fixture fixture = bluetooth_fixture("resetqueued", "1", "0");
        cp0::rfkill::Executor executor;
        executor.configure(make_config(fixture, 1000));
        executor.begin_reset();
        std::promise<Result> promise;
        auto future = promise.get_future();
        executor.status([&](int code, const std::string &data) { promise.set_value({code, data}); });
        const Result result = wait_result(future);
        assert(result.first != 0 && result.second == cp0::rfkill::kErrorCancelled);
        executor.end_reset();
        std::promise<Result> status_promise;
        auto status_future = status_promise.get_future();
        executor.status([&](int code, const std::string &data) {
            status_promise.set_value({code, data});
        });
        const Result status = wait_result(status_future);
        assert(status.first == 0 && status.second == cp0::rfkill::kStateSoft);
    }
}

} // namespace

int main()
{
    test_read_status();
    test_unblock_commands();
    test_unblock_timeout_and_cancel();
    test_executor_dedupe_reset_stop();
    std::printf("bluetooth rfkill tests passed\n");
    return 0;
}
