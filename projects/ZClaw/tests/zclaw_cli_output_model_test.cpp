/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "zclaw_cli_output_model.h"

#include <cassert>

int main()
{
    using zclaw::CliServiceCommand;
    using zclaw::CliVersionStatus;
    using zclaw::cli_agent_list_contains;
    using zclaw::cli_service_command_succeeded;
    using zclaw::cli_version_status;

    assert(cli_service_command_succeeded(true, "", CliServiceCommand::Install));
    assert(cli_service_command_succeeded(true, "", CliServiceCommand::Start));
    assert(cli_service_command_succeeded(false, "already installed",
                                         CliServiceCommand::Install));
    assert(cli_service_command_succeeded(false, "service exists",
                                         CliServiceCommand::Install));
    assert(!cli_service_command_succeeded(false, "service active",
                                          CliServiceCommand::Install));
    assert(cli_service_command_succeeded(false, "already started",
                                         CliServiceCommand::Start));
    assert(cli_service_command_succeeded(false, "service active",
                                         CliServiceCommand::Start));
    assert(!cli_service_command_succeeded(false, "service exists",
                                          CliServiceCommand::Start));
    assert(!cli_service_command_succeeded(false, "Already installed",
                                          CliServiceCommand::Install));
    assert(!cli_service_command_succeeded(false, "failed",
                                          CliServiceCommand::Start));

    assert(cli_agent_list_contains("primary\nzclaw\nsecondary\n", "zclaw"));
    assert(cli_agent_list_contains("primary\n  zclaw \t\r\n", "zclaw"));
    assert(!cli_agent_list_contains("primary\nzclaw-dev\n", "zclaw"));
    assert(!cli_agent_list_contains("primary\nZClaw\n", "zclaw"));
    assert(!cli_agent_list_contains("", "zclaw"));

    assert(cli_version_status("zeroclaw 0.9.1 (3dfe4a2)\n", "0.9.1") ==
           CliVersionStatus::Equal);
    assert(cli_version_status("  \n zeroclaw 0.9.1\nwarning line", "0.9.1") ==
           CliVersionStatus::Equal);
    assert(cli_version_status("zeroclaw v0.9.1", "0.9.1") ==
           CliVersionStatus::Equal);
    assert(cli_version_status("zeroclaw 0.9.1.1", "0.9.1") ==
           CliVersionStatus::Newer);
    assert(cli_version_status("zeroclaw 0.8.2", "0.9.1") ==
           CliVersionStatus::Older);
    assert(cli_version_status("zeroclaw 0.9.0 (abcdef)", "0.9.1") ==
           CliVersionStatus::Older);
    assert(cli_version_status("zeroclaw 0.9.10 (3dfe4a2)", "0.9.1") ==
           CliVersionStatus::Newer);
    assert(cli_version_status("zeroclaw 0.10.0 (x)", "0.9.1") ==
           CliVersionStatus::Newer);
    assert(cli_version_status("zeroclaw 0.10.0-dev", "0.9.1") ==
           CliVersionStatus::Newer);
    assert(cli_version_status("warning: something\nzeroclaw 0.9.10 (abc)\n",
                              "0.9.1") == CliVersionStatus::Newer);
    assert(cli_version_status("noise line\nzeroclaw 0.8.2\n", "0.9.1") ==
           CliVersionStatus::Older);
    assert(cli_version_status("zeroclaw 1.0.0", "0.9.1") ==
           CliVersionStatus::Newer);
    assert(cli_version_status("", "0.9.1") == CliVersionStatus::Unknown);
    assert(cli_version_status("\n\n", "0.9.1") == CliVersionStatus::Unknown);
    assert(cli_version_status("garbage", "0.9.1") == CliVersionStatus::Unknown);
    assert(cli_version_status("other 0.9.1", "0.9.1") == CliVersionStatus::Unknown);
    assert(cli_version_status("zeroclaw", "0.9.1") == CliVersionStatus::Unknown);
    assert(cli_version_status("zeroclaw abc", "0.9.1") == CliVersionStatus::Unknown);
    assert(cli_version_status("zeroclaw 0.9.x", "0.9.1") == CliVersionStatus::Unknown);
    assert(cli_version_status("zeroclaw 0.9..1", "0.9.1") == CliVersionStatus::Unknown);
    assert(cli_version_status("zeroclaw 0.9.", "0.9.1") == CliVersionStatus::Unknown);
    assert(cli_version_status("zeroclaw 0.10000000000", "0.9.1") ==
           CliVersionStatus::Unknown);
    assert(cli_version_status("zeroclaw 0.9.1", "") == CliVersionStatus::Unknown);
    return 0;
}
