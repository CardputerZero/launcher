/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <list>
#include <string>

struct TerminalShellLaunch {
    std::string executable;
    std::list<std::string> arguments;
};

TerminalShellLaunch terminal_shell_launch(const std::string &passwd_path = "/etc/passwd");
