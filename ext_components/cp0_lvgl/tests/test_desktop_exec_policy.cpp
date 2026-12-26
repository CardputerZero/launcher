/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/cp0/cp0_desktop_exec_policy.hpp"

#include <cstdlib>
#include <string>

#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

TEST_CASE("desktop exec policy validates allowlisted commands")
{
    using cp0_desktop_exec_policy::evaluate;

    CHECK(!evaluate(nullptr).allowed);
    CHECK(evaluate(nullptr).reason == "empty Exec");
    CHECK(!evaluate("").allowed);
    CHECK(evaluate("python3 app.py").allowed);
    CHECK(evaluate("vim /tmp/file").allowed);
    CHECK(!evaluate("unknown-app --flag").allowed);
    CHECK(evaluate("unknown-app --flag").reason == "executable name is not allowlisted");
    CHECK(!evaluate("python3 app.py; reboot").allowed);
    CHECK(evaluate("python3 app.py; reboot").reason == "Exec contains shell metacharacters");
    CHECK(!evaluate(std::string(513, 'a').c_str()).allowed);
}

#if !defined(_WIN32)
TEST_CASE("desktop exec policy requires an executable file path")
{
    using cp0_desktop_exec_policy::evaluate;

    char path[] = "/tmp/cp0-exec-policy-XXXXXX";
    const int fd = mkstemp(path);
    REQUIRE(fd >= 0);
    close(fd);
    CHECK(!evaluate(path).allowed);
    REQUIRE(chmod(path, 0700) == 0);
    CHECK(evaluate(path).allowed);
    unlink(path);
}
#endif
