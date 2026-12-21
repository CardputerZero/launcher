/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>

namespace zclaw {

enum class CliServiceCommand {
    Install,
    Start,
};

enum class CliVersionStatus {
    Unknown,
    Older,
    Equal,
    Newer,
};

bool cli_service_command_succeeded(bool command_ok, const std::string &output,
                                   CliServiceCommand command);
bool cli_agent_list_contains(const std::string &output, const std::string &alias);
CliVersionStatus cli_version_status(const std::string &output,
                                    const std::string &expected);

}  // namespace zclaw
