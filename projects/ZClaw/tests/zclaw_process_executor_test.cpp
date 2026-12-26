/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_process_executor.h"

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

TEST_CASE("zclaw process executor")
{
    zclaw::ProcessExecutor executor;
    const zclaw::CommandResult output =
        executor.run({"printf", "  process output  \\n"});
    CHECK(output.ok());
    CHECK(output.output == "process output");

    const std::string literal = "space ; $(printf injected) ' quote";
    const zclaw::CommandResult literal_output = executor.run({"printf", literal});
    CHECK(literal_output.ok());
    CHECK(literal_output.output == literal);

    const std::string secret = "zclaw-secret-sentinel-7c52f9";
    const zclaw::CommandResult secret_output = executor.run_with_secret_input(
        {"/bin/bash", "-c",
         "tr '\\0' ' ' </proc/self/cmdline; printf '\\n'; "
         "if IFS= read -r -t 0.1 early; then printf premature; exit 9; fi; "
         "stty -echo; "
         "printf 'Enter value for test.api_key: '; "
         "IFS= read -r value; test -n \"$value\"; printf accepted"},
        secret);
    CHECK(secret_output.ok());
    CHECK(secret_output.output.find("accepted") != std::string::npos);
    CHECK(secret_output.output.find("premature") == std::string::npos);
    CHECK(secret_output.output.find(secret) == std::string::npos);

    zclaw::ProcessExecutor deadline_executor;
    const auto deadline_started = std::chrono::steady_clock::now();
    const zclaw::CommandResult timed_out = deadline_executor.run_with_secret_input(
        {"/bin/sh", "-c", "printf waiting; sleep 30"}, secret, 100);
    CHECK(!timed_out.ok());
    CHECK(timed_out.output == "secure input prompt timed out");
    CHECK(std::chrono::steady_clock::now() - deadline_started <
           std::chrono::seconds(2));

    const zclaw::CommandResult bounded_output =
        deadline_executor.run_with_secret_input(
            {"/bin/sh", "-c",
             "stty -echo; printf 'Enter value for test.api_key: '; "
             "IFS= read -r value; "
             "head -c 70000 /dev/zero | tr '\\0' x"},
            secret, 2000);
    CHECK(bounded_output.ok());
    CHECK(bounded_output.output.size() == 64 * 1024);

    const std::size_t descriptors_before = open_fd_count();
    for (int attempt = 0; attempt < 50; ++attempt)
        CHECK(executor.run({"/definitely/missing/zclaw-command"}).status != 0);
    CHECK(open_fd_count() == descriptors_before);

    std::future<zclaw::CommandResult> blocked =
        std::async(std::launch::async, [&executor] {
            return executor.run({"/bin/sh", "-c", "sleep 30; printf late"});
        });
    CHECK(blocked.wait_for(std::chrono::milliseconds(20)) ==
           std::future_status::timeout);
    executor.shutdown();
    REQUIRE(blocked.wait_for(std::chrono::seconds(1)) ==
            std::future_status::ready);
    CHECK(!blocked.get().ok());
    CHECK(executor.shutdown_requested());
    executor.shutdown();

    const zclaw::CommandResult rejected = executor.run({"printf", "unexpected"});
    CHECK(!rejected.ok());
    CHECK(rejected.output == "command cancelled");
    CHECK(!executor.run({}).ok());

    const auto wait_started = std::chrono::steady_clock::now();
    executor.wait(30);
    CHECK(std::chrono::steady_clock::now() - wait_started <
           std::chrono::seconds(1));
}
