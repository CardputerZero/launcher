/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_sudo_command.hpp"

#include <algorithm>
#include <string>
#include <vector>

TEST_CASE("sudo invalidation and validation commands")
{
    const auto invalidation = cp0_sudo::invalidation_command();
    CHECK((invalidation == std::vector<std::string>{
        "/usr/bin/sudo", "-k",
    }));

    const auto validation = cp0_sudo::validation_command();
    CHECK((validation == std::vector<std::string>{
        "/usr/bin/sudo", "-S", "-v",
    }));
}

TEST_CASE("sudo execution command with and without a shell")
{
    const std::vector<std::string> arguments = {"/usr/bin/fixed-helper", "install"};
    const auto execution = cp0_sudo::execution_command(arguments, false, "/bin/sh");
    CHECK((execution == std::vector<std::string>{
        "/usr/bin/sudo", "-S", "--",
        "/usr/bin/fixed-helper", "install",
    }));
    CHECK(std::find(execution.begin(), execution.end(), "-n") == execution.end());

    const auto shell = cp0_sudo::execution_command({"fixed command"}, true, "/bin/bash");
    CHECK((shell == std::vector<std::string>{
        "/usr/bin/sudo", "-S", "--",
        "/bin/bash", "-c", "fixed command",
    }));
}
