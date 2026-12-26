/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_cli_output_model.h"

TEST_CASE("cli_service_command_succeeded classifies service output")
{
    using zclaw::CliServiceCommand;
    using zclaw::cli_service_command_succeeded;

    CHECK(cli_service_command_succeeded(true, "", CliServiceCommand::Install));
    CHECK(cli_service_command_succeeded(true, "", CliServiceCommand::Start));
    CHECK(cli_service_command_succeeded(false, "already installed",
                                        CliServiceCommand::Install));
    CHECK(cli_service_command_succeeded(false, "service exists",
                                        CliServiceCommand::Install));
    CHECK(!cli_service_command_succeeded(false, "service active",
                                         CliServiceCommand::Install));
    CHECK(cli_service_command_succeeded(false, "already started",
                                        CliServiceCommand::Start));
    CHECK(cli_service_command_succeeded(false, "service active",
                                        CliServiceCommand::Start));
    CHECK(!cli_service_command_succeeded(false, "service exists",
                                         CliServiceCommand::Start));
    CHECK(!cli_service_command_succeeded(false, "Already installed",
                                         CliServiceCommand::Install));
    CHECK(!cli_service_command_succeeded(false, "failed",
                                         CliServiceCommand::Start));
}

TEST_CASE("cli_agent_list_contains matches whole agent names")
{
    using zclaw::cli_agent_list_contains;

    CHECK(cli_agent_list_contains("primary\nzclaw\nsecondary\n", "zclaw"));
    CHECK(cli_agent_list_contains("primary\n  zclaw \t\r\n", "zclaw"));
    CHECK(!cli_agent_list_contains("primary\nzclaw-dev\n", "zclaw"));
    CHECK(!cli_agent_list_contains("primary\nZClaw\n", "zclaw"));
    CHECK(!cli_agent_list_contains("", "zclaw"));
}
