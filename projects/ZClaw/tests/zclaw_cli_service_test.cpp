/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_cli_service.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace {

class FakeCommands {
public:
    std::vector<zclaw::CommandResult> results;
    std::vector<zclaw::CliService::Command> commands;
    std::size_t next_result = 0;

    zclaw::CommandResult run(const zclaw::CliService::Command &command)
    {
        commands.push_back(command);
        REQUIRE(next_result < results.size());
        return results[next_result++];
    }
};

zclaw::CliService make_service(FakeCommands *commands,
                               std::vector<unsigned int> *sleeps)
{
    return zclaw::CliService(
        [commands](const zclaw::CliService::Command &command) {
            return commands->run(command);
        },
        [sleeps](unsigned int seconds) { sleeps->push_back(seconds); });
}

bool ends_with(const zclaw::CliService::Command &command,
               const std::vector<std::string> &suffix)
{
    return command.size() >= suffix.size() &&
           std::equal(suffix.begin(), suffix.end(),
                      command.end() - static_cast<std::ptrdiff_t>(suffix.size()));
}

}  // namespace

TEST_CASE("CliService start_service installs and starts the service")
{
    FakeCommands start_commands;
    start_commands.results = {{1, "already installed"}, {0, "started"}};
    std::vector<unsigned int> sleeps;
    std::string error;
    CHECK(make_service(&start_commands, &sleeps).start_service(&error));
    CHECK(start_commands.commands.size() == 2);
    CHECK(ends_with(start_commands.commands[0], {"service", "install"}));
    CHECK(ends_with(start_commands.commands[1], {"service", "start"}));
    CHECK(sleeps.empty());
}

TEST_CASE("CliService restart_service reports failures")
{
    std::vector<unsigned int> sleeps;
    std::string error;

    FakeCommands restart_commands;
    restart_commands.results = {{0, "restarted"}};
    CHECK(make_service(&restart_commands, &sleeps).restart_service(&error));
    CHECK(restart_commands.commands.size() == 1);
    CHECK(ends_with(restart_commands.commands[0], {"service", "restart"}));

    FakeCommands restart_failure;
    restart_failure.results = {{1, "service unavailable"}};
    CHECK(!make_service(&restart_failure, &sleeps).restart_service(&error));
    CHECK(error == "service restart failed:\nservice unavailable");
}

TEST_CASE("CliService start_service reports install and start failures")
{
    std::vector<unsigned int> sleeps;
    std::string error;

    FakeCommands install_failure;
    install_failure.results = {{1, "permission denied"}};
    CHECK(!make_service(&install_failure, &sleeps).start_service(&error));
    CHECK(install_failure.commands.size() == 1);
    CHECK(error == "service install failed:\npermission denied");

    FakeCommands start_failure;
    start_failure.results = {{0, "installed"}, {1, "service unavailable"}};
    CHECK(!make_service(&start_failure, &sleeps).start_service(&error));
    CHECK(start_failure.commands.size() == 2);
    CHECK(error == "service start failed:\nservice unavailable");
}

TEST_CASE("CliService generate_pairing_code retries and parses the code")
{
    FakeCommands pairing;
    pairing.results = {{1, "not ready"},
                       {0, "still no code"},
                       {0, "Pairing code: 123456"}};
    std::vector<unsigned int> sleeps;
    CHECK(make_service(&pairing, &sleeps).generate_pairing_code() == "123456");
    CHECK(pairing.commands.size() == 3);
    CHECK((sleeps == std::vector<unsigned int>{1, 1}));
    for (const zclaw::CliService::Command &command : pairing.commands)
        CHECK(ends_with(command, {"gateway", "get-paircode", "--new"}));
}

TEST_CASE("CliService generate_pairing_code gives up after the retry budget")
{
    FakeCommands exhausted;
    exhausted.results.resize(12, {1, "not ready"});
    std::vector<unsigned int> sleeps;
    CHECK(make_service(&exhausted, &sleeps).generate_pairing_code().empty());
    CHECK(exhausted.commands.size() == 12);
    CHECK(sleeps.size() == 11);
    for (unsigned int seconds : sleeps)
        CHECK(seconds == 1);
}

TEST_CASE("CliService apply_config rejects a missing UI configuration")
{
    FakeCommands unused;
    std::vector<unsigned int> sleeps;
    std::string error;
    CHECK(!make_service(&unused, &sleeps)
               .apply_config(nullptr, zclaw::ProviderConfig{}, &error));
    CHECK(unused.commands.empty());
    CHECK(error == "Missing UI configuration.");
}
