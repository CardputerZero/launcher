/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "zclaw_process_executor.h"

#include <cassert>
#include <chrono>
#include <future>
#include <filesystem>
#include <string>

namespace {

std::size_t open_fd_count()
{
    std::size_t count = 0;
    for (const auto &entry : std::filesystem::directory_iterator("/proc/self/fd")) {
        static_cast<void>(entry);
        ++count;
    }
    return count;
}

}  // namespace

int main()
{
    zclaw::ProcessExecutor executor;
    const zclaw::CommandResult output =
        executor.run({"printf", "  process output  \\n"});
    assert(output.ok());
    assert(output.output == "process output");

    const std::string literal = "space ; $(printf injected) ' quote";
    const zclaw::CommandResult literal_output = executor.run({"printf", literal});
    assert(literal_output.ok());
    assert(literal_output.output == literal);

    const std::string secret = "zclaw-secret-sentinel-7c52f9";
    const zclaw::CommandResult secret_output = executor.run_with_secret_input(
        {"/bin/bash", "-c",
         "tr '\\0' ' ' </proc/self/cmdline; printf '\\n'; "
         "if IFS= read -r -t 0.1 early; then printf premature; exit 9; fi; "
         "stty -echo; "
         "printf 'Enter value for test.api_key: '; "
         "IFS= read -r value; test -n \"$value\"; printf accepted"},
        secret);
    assert(secret_output.ok());
    assert(secret_output.output.find("accepted") != std::string::npos);
    assert(secret_output.output.find("premature") == std::string::npos);
    assert(secret_output.output.find(secret) == std::string::npos);

    const std::string raw_script =
        "stty raw -echo; "
        "printf 'Enter value for test.api_key\\n'; "
        "value=; "
        "while :; do "
        "ch=$(dd bs=1 count=1 2>/dev/null); "
        "if [ \"$ch\" = $'\\r' ]; then break; fi; "
        "value+=\"$ch\"; "
        "done; "
        "test -n \"$value\" && printf accepted";
    const zclaw::CommandResult raw_secret_output =
        executor.run_with_secret_input({"/bin/bash", "-c", raw_script},
                                       secret, 1000);
    assert(raw_secret_output.ok());
    assert(raw_secret_output.output.find("accepted") != std::string::npos);
    assert(raw_secret_output.output.find(secret) == std::string::npos);

    const std::string localized_raw_script =
        "stty raw -echo; "
        "printf '请输入 test.api_key 的值\\n'; "
        "value=; "
        "while :; do "
        "ch=$(dd bs=1 count=1 2>/dev/null); "
        "if [ \"$ch\" = $'\\r' ]; then break; fi; "
        "value+=\"$ch\"; "
        "done; "
        "test -n \"$value\" && printf accepted";
    const zclaw::CommandResult localized_secret_output =
        executor.run_with_secret_input({"/bin/bash", "-c", localized_raw_script},
                                       secret, 1000);
    assert(localized_secret_output.ok());
    assert(localized_secret_output.output.find("accepted") != std::string::npos);

    const std::string delayed_echo_script =
        "printf 'Enter value for test.api_key\\n'; "
        "sleep 0.25; "
        "stty -echo; "
        "IFS= read -r value; "
        "test -n \"$value\" && printf accepted";
    const zclaw::CommandResult delayed_secret_output =
        executor.run_with_secret_input({"/bin/bash", "-c", delayed_echo_script},
                                       secret, 3000);
    assert(delayed_secret_output.ok());
    assert(delayed_secret_output.output.find("accepted") != std::string::npos);
    assert(delayed_secret_output.output.find(secret) == std::string::npos);

    const zclaw::CommandResult marker_error_output =
        executor.run_with_secret_input(
            {"/bin/sh", "-c", "printf 'Failed for test.api_key\\n'; exit 1"},
            secret, 1000);
    assert(!marker_error_output.ok());
    assert(marker_error_output.output == "secure input prompt not received");

    zclaw::ProcessExecutor deadline_executor;
    const auto deadline_started = std::chrono::steady_clock::now();
    const zclaw::CommandResult timed_out = deadline_executor.run_with_secret_input(
        {"/bin/sh", "-c", "printf waiting; sleep 30"}, secret, 100);
    assert(!timed_out.ok());
    assert(timed_out.output == "secure input prompt timed out");
    assert(std::chrono::steady_clock::now() - deadline_started <
           std::chrono::seconds(2));

    const zclaw::CommandResult bounded_output =
        deadline_executor.run_with_secret_input(
            {"/bin/sh", "-c",
             "stty -echo; printf 'Enter value for test.api_key: '; "
             "IFS= read -r value; "
             "head -c 70000 /dev/zero | tr '\\0' x"},
            secret, 2000);
    assert(bounded_output.ok());
    assert(bounded_output.output.size() == 64 * 1024);

    const std::size_t descriptors_before = open_fd_count();
    for (int attempt = 0; attempt < 50; ++attempt)
        assert(executor.run({"/definitely/missing/zclaw-command"}).status != 0);
    assert(open_fd_count() == descriptors_before);

    std::future<zclaw::CommandResult> blocked =
        std::async(std::launch::async, [&executor] {
            return executor.run({"/bin/sh", "-c", "sleep 30; printf late"});
        });
    assert(blocked.wait_for(std::chrono::milliseconds(20)) ==
           std::future_status::timeout);
    executor.shutdown();
    assert(blocked.wait_for(std::chrono::seconds(1)) ==
           std::future_status::ready);
    assert(!blocked.get().ok());
    assert(executor.shutdown_requested());
    executor.shutdown();

    const zclaw::CommandResult rejected = executor.run({"printf", "unexpected"});
    assert(!rejected.ok());
    assert(rejected.output == "command cancelled");
    assert(!executor.run({}).ok());

    const auto wait_started = std::chrono::steady_clock::now();
    executor.wait(30);
    assert(std::chrono::steady_clock::now() - wait_started <
           std::chrono::seconds(1));

    return 0;
}
