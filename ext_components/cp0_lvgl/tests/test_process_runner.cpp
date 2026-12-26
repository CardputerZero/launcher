/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/cp0_process_runner.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <pthread.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static pid_t read_pid(const char *path)
{
    FILE *file = fopen(path, "r");
    REQUIRE(file != nullptr);
    int value = -1;
    REQUIRE(fscanf(file, "%d", &value) == 1);
    fclose(file);
    return static_cast<pid_t>(value);
}

static bool process_stopped(pid_t pid)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/stat", static_cast<int>(pid));
    FILE *file = fopen(path, "r");
    if (!file) return true;
    int value = 0;
    char name[256] = {}, state = 0;
    bool parsed = fscanf(file, "%d %255s %c", &value, name, &state) == 3;
    fclose(file);
    return parsed && state == 'Z';
}

static bool wait_process_stopped(pid_t pid)
{
    for (int i = 0; i < 100; ++i) {
        if (process_stopped(pid)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return process_stopped(pid);
}

TEST_CASE("process runner streams and combines command output")
{
    std::atomic<bool> cancel{false};
    std::string streamed;
    auto ok = cp0_runner::run({"/bin/sh", "-c", "printf first; printf second"}, nullptr,
        [&](const char *p, size_t n) { streamed.append(p, n); }, &cancel, 1000, 16);
    CHECK((ok.exit_code == 0 && streamed == "firstsecond" && ok.output == "firstsecond"));
}

TEST_CASE("process runner applies environment overrides")
{
    std::atomic<bool> cancel{false};
    setenv("CP0_RUNNER_KEEP", "preserved", 1);
    auto environment = cp0_runner::run(
        {"/bin/sh", "-c", "printf '%s|%s|%s|%s|%s|%s' \"$HOME\" \"$USER\" \"$LOGNAME\" \"$SHELL\" \"$LC_ALL\" \"$CP0_RUNNER_KEEP\""},
        nullptr, {}, &cancel, 1000, 1024, UINT32_MAX, UINT32_MAX,
        "runner-user", "/runner-home", "/bin/runner-shell");
    CHECK(environment.exit_code == 0);
    CHECK(environment.output == "/runner-home|runner-user|runner-user|/bin/runner-shell|C|preserved");
}

TEST_CASE("process runner uses SDL environment variables")
{
    std::atomic<bool> cancel{false};
    setenv("HOME", "/sdl-home", 1);
    setenv("USER", "sdl-user", 1);
    auto sdl_environment = cp0_runner::run(
        {"/bin/sh", "-c", "printf '%s|%s|%s' \"$HOME\" \"$USER\" \"$LC_ALL\""},
        nullptr, {}, &cancel, 1000);
    CHECK(sdl_environment.output == "/sdl-home|sdl-user|C");
}

TEST_CASE("process runner preserves trailing markers")
{
    std::atomic<bool> cancel{false};
    for (int i = 0; i < 50; ++i) {
        auto marker = cp0_runner::run({"/bin/sh", "-c", "printf body; printf END-MARKER"},
            nullptr, {}, &cancel, 1000);
        CHECK((marker.exit_code == 0 && marker.output == "bodyEND-MARKER"));
    }
}

TEST_CASE("process runner does not wait for descendants holding the output pipe")
{
    std::atomic<bool> cancel{false};
    auto descendant_start = std::chrono::steady_clock::now();
    auto inherited_pipe = cp0_runner::run(
        {"/bin/sh", "-c", "sleep 5 & printf parent-done"}, nullptr, {}, &cancel, 0);
    auto descendant_elapsed = std::chrono::steady_clock::now() - descendant_start;
    CHECK((inherited_pipe.exit_code == 0 && inherited_pipe.output == "parent-done"));
    CHECK(descendant_elapsed < std::chrono::seconds(1));
}

TEST_CASE("process runner captures delayed trailing output")
{
    std::atomic<bool> cancel{false};
    for (int i = 0; i < 100; ++i) {
        auto delayed_marker = cp0_runner::run(
            {"/bin/sh", "-c", "sleep 0.001; printf DELAYED-END"}, nullptr, {}, &cancel, 1000);
        CHECK((delayed_marker.exit_code == 0 && delayed_marker.output == "DELAYED-END"));
    }
}

TEST_CASE("process runner resolves commands from cwd and empty PATH entries")
{
    std::atomic<bool> cancel{false};
    char old_cwd[4096];
    REQUIRE(getcwd(old_cwd, sizeof(old_cwd)) != nullptr);
    char temp_dir[] = "/tmp/cp0-runner-path-XXXXXX";
    REQUIRE((mkdtemp(temp_dir) != nullptr && chdir(temp_dir) == 0));
    int script = open("cwd-command", O_CREAT | O_WRONLY | O_TRUNC, 0700);
    REQUIRE(script >= 0);
    const char script_body[] = "#!/bin/sh\nprintf cwd-path-ok";
    CHECK(write(script, script_body, sizeof(script_body) - 1) == static_cast<ssize_t>(sizeof(script_body) - 1));
    close(script);
    const char *old_path_value = getenv("PATH");
    std::string old_path = old_path_value ? old_path_value : "";
    setenv("PATH", ":/usr/bin:/bin", 1);
    auto leading_empty_path = cp0_runner::run({"cwd-command"}, nullptr, {}, &cancel, 1000);
    CHECK((leading_empty_path.exit_code == 0 && leading_empty_path.output == "cwd-path-ok"));
    setenv("PATH", "/usr/bin::/bin", 1);
    auto middle_empty_path = cp0_runner::run({"cwd-command"}, nullptr, {}, &cancel, 1000);
    CHECK((middle_empty_path.exit_code == 0 && middle_empty_path.output == "cwd-path-ok"));
    setenv("PATH", old_path.c_str(), 1);
    CHECK(chdir(old_cwd) == 0);
    std::string script_path = std::string(temp_dir) + "/cwd-command";
    CHECK((unlink(script_path.c_str()) == 0 && rmdir(temp_dir) == 0));
}

TEST_CASE("process runner truncates large output while streaming everything")
{
    std::atomic<bool> cancel{false};
    std::string streamed;
    streamed.clear();
    auto large = cp0_runner::run({"/bin/sh", "-c", "head -c 100000 /dev/zero | tr '\\0' x"}, nullptr,
        [&](const char *p, size_t n) { streamed.append(p, n); }, &cancel, 2000, 65536);
    CHECK((large.exit_code == 0 && streamed.size() == 100000 && large.output.size() == 65536));
    CHECK(large.output == std::string(65536, 'x'));
}

TEST_CASE("process runner times out silent and noisy commands")
{
    std::atomic<bool> cancel{false};
    auto timeout = cp0_runner::run({"/bin/sh", "-c", "sleep 5"}, nullptr, {}, &cancel, 50);
    CHECK(timeout.exit_code == -ETIMEDOUT);

    auto noisy_timeout = cp0_runner::run({"/bin/sh", "-c", "while :; do printf xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx; done"},
        nullptr, {}, &cancel, 50);
    CHECK(noisy_timeout.exit_code == -ETIMEDOUT);
}

TEST_CASE("process runner cancels a running command on request")
{
    std::atomic<bool> cancel{false};
    cancel = false;
    std::thread trigger([&] { std::this_thread::sleep_for(std::chrono::milliseconds(50)); cancel = true; });
    auto cancelled = cp0_runner::run({"/bin/sh", "-c", "sleep 5"}, nullptr, {}, &cancel, 5000);
    trigger.join();
    CHECK(cancelled.exit_code == -ECANCELED);
}

TEST_CASE("process runner handles graceful cancellation with a trap handler")
{
    std::atomic<bool> cancel{false};
    char cancel_marker[] = "/tmp/cp0-runner-cancel-XXXXXX";
    int cancel_marker_fd = mkstemp(cancel_marker);
    REQUIRE(cancel_marker_fd >= 0);
    close(cancel_marker_fd);
    CHECK(unlink(cancel_marker) == 0);
    cancel = false;
    std::thread graceful_trigger([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        cancel = true;
    });
    std::string graceful_script = "trap 'printf handled > " + std::string(cancel_marker) +
        "; exit 0' TERM; while :; do sleep 1; done";
    auto graceful_cancel = cp0_runner::run(
        {"/bin/sh", "-c", graceful_script}, nullptr, {}, &cancel, 5000);
    graceful_trigger.join();
    CHECK(graceful_cancel.exit_code == -ECANCELED);
    CHECK(access(cancel_marker, F_OK) == 0);
    CHECK(unlink(cancel_marker) == 0);
}

TEST_CASE("process runner kills a TERM-ignoring descendant on timeout")
{
    char stubborn_pid_file[] = "/tmp/cp0-runner-stubborn-XXXXXX";
    int stubborn_fd = mkstemp(stubborn_pid_file);
    REQUIRE(stubborn_fd >= 0);
    close(stubborn_fd);
    std::string stubborn_script =
        "(trap '' TERM; while :; do sleep 1; done) & child=$!; "
        "printf '%d' $child > " + std::string(stubborn_pid_file) + "; "
        "trap 'exit 0' TERM; while :; do sleep 1; done";
    auto stubborn_start = std::chrono::steady_clock::now();
    auto stubborn = cp0_runner::run(
        {"/bin/sh", "-c", stubborn_script}, nullptr, {}, nullptr, 50);
    CHECK(stubborn.exit_code == -ETIMEDOUT);
    CHECK(std::chrono::steady_clock::now() - stubborn_start < std::chrono::seconds(2));
    CHECK(wait_process_stopped(read_pid(stubborn_pid_file)));
    CHECK(unlink(stubborn_pid_file) == 0);
}

TEST_CASE("process runner kills a noisy TERM-ignoring descendant on timeout")
{
    char noisy_stubborn_pid_file[] = "/tmp/cp0-runner-noisy-stubborn-XXXXXX";
    int noisy_stubborn_fd = mkstemp(noisy_stubborn_pid_file);
    REQUIRE(noisy_stubborn_fd >= 0);
    close(noisy_stubborn_fd);
    std::string noisy_stubborn_script =
        "(trap '' TERM; while :; do printf descendant-output; done) & child=$!; "
        "printf '%d' $child > " + std::string(noisy_stubborn_pid_file) + "; "
        "trap 'exit 0' TERM; while :; do sleep 1; done";
    auto noisy_stubborn_start = std::chrono::steady_clock::now();
    auto noisy_stubborn = cp0_runner::run(
        {"/bin/sh", "-c", noisy_stubborn_script}, nullptr, {}, nullptr, 50);
    CHECK(noisy_stubborn.exit_code == -ETIMEDOUT);
    CHECK(std::chrono::steady_clock::now() - noisy_stubborn_start < std::chrono::seconds(2));
    CHECK(wait_process_stopped(read_pid(noisy_stubborn_pid_file)));
    CHECK(unlink(noisy_stubborn_pid_file) == 0);
}

TEST_CASE("process runner waits for a TERM-ignoring command before killing it")
{
    auto term_ignoring_start = std::chrono::steady_clock::now();
    auto term_ignoring = cp0_runner::run(
        {"/bin/sh", "-c", "trap '' TERM; while :; do sleep 1; done"},
        nullptr, {}, nullptr, 50);
    auto term_ignoring_elapsed = std::chrono::steady_clock::now() - term_ignoring_start;
    CHECK(term_ignoring.exit_code == -ETIMEDOUT);
    CHECK(term_ignoring_elapsed >= std::chrono::seconds(5));
    CHECK(term_ignoring_elapsed < std::chrono::seconds(8));
}

TEST_CASE("process runner cancels a noisy command on request")
{
    std::atomic<bool> cancel{false};
    cancel = false;
    std::thread noisy_trigger([&] { std::this_thread::sleep_for(std::chrono::milliseconds(50)); cancel = true; });
    auto noisy_cancel = cp0_runner::run({"/bin/sh", "-c", "while :; do printf yyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyy; done"},
        nullptr, {}, &cancel, 5000);
    noisy_trigger.join();
    CHECK(noisy_cancel.exit_code == -ECANCELED);
}

TEST_CASE("process runner enforces timeout and cancellation while stdin blocks")
{
    std::atomic<bool> cancel{false};
    std::string huge_input(4 * 1024 * 1024, 'z');
    cancel = false;
    auto blocked_input_timeout = cp0_runner::run({"/bin/sh", "-c", "sleep 5"},
        &huge_input, {}, &cancel, 50);
    CHECK(blocked_input_timeout.exit_code == -ETIMEDOUT);
    cancel = false;
    std::thread input_trigger([&] { std::this_thread::sleep_for(std::chrono::milliseconds(50)); cancel = true; });
    auto blocked_input_cancel = cp0_runner::run({"/bin/sh", "-c", "sleep 5"},
        &huge_input, {}, &cancel, 5000);
    input_trigger.join();
    CHECK(blocked_input_cancel.exit_code == -ECANCELED);
}

TEST_CASE("process runner leaves SIGPIPE pending when the child closes stdin")
{
    std::atomic<bool> cancel{false};
    std::string huge_input(4 * 1024 * 1024, 'z');
    cancel = false;
    sigset_t pipe_set{}, old_set{}, pending{};
    sigemptyset(&pipe_set); sigaddset(&pipe_set, SIGPIPE);
    REQUIRE(pthread_sigmask(SIG_BLOCK, &pipe_set, &old_set) == 0);
    REQUIRE(pthread_kill(pthread_self(), SIGPIPE) == 0);
    auto closed_stdin = cp0_runner::run({"/bin/sh", "-c", "exec 0<&-; sleep 0.05"},
        &huge_input, {}, &cancel, 1000);
    CHECK(closed_stdin.exit_code == 0);
    CHECK((sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE)));
#if defined(__APPLE__)
    int consumed_signal = 0;
    CHECK(sigwait(&pipe_set, &consumed_signal) == 0);
    CHECK(consumed_signal == SIGPIPE);
#else
    timespec zero{0, 0};
    CHECK(sigtimedwait(&pipe_set, nullptr, &zero) == SIGPIPE);
#endif
    CHECK(pthread_sigmask(SIG_SETMASK, &old_set, nullptr) == 0);
}

TEST_CASE("process runner wipes consumed secret input after completion")
{
    std::atomic<bool> cancel{false};
    std::string secret_input = "secret\n";
    bool input_consumed = false;
    auto consumed = cp0_runner::run(
        {"/bin/sh", "-c", "IFS= read -r value; [ \"$value\" = secret ]; sleep 0.05"},
        &secret_input, {}, &cancel, 1000, 1024, UINT32_MAX, UINT32_MAX, {}, {}, {},
        [&] {
            std::fill(secret_input.begin(), secret_input.end(), '\0');
            secret_input.clear();
            input_consumed = true;
        });
    CHECK(consumed.exit_code == 0);
    CHECK((input_consumed && secret_input.empty()));
}
