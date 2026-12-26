/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/cp0_launcher_updater.hpp"

#include <string>
#include <vector>

namespace {

struct Fixture {
    std::string hash = std::string(64, 'a');
    std::string actual = std::string(64, 'a') + "  package\n";
    std::string package = "applaunch\n";
    std::string architecture = "arm64\n";
    std::string candidate = "1.2.0\n";
    std::string installed = "1.1.0\n";
    std::string state = "succeeded:1.2.0\n";
    std::string fail_operation;

    int run(const std::vector<std::string> &arguments)
    {
        const std::string operation = arguments[0] == "dpkg" && arguments.size() > 1
            ? arguments[0] + ":" + arguments[1] : arguments[0];
        if (!fail_operation.empty() && operation == fail_operation) return 9;
        return 0;
    }

    int capture(const std::vector<std::string> &arguments, std::string &output)
    {
        if (arguments[0] == "cat") output = state;
        else if (arguments[0] == "sha256sum") output = actual;
        else if (arguments[0] == "dpkg-query") output = installed;
        else if (arguments.size() >= 4 && arguments[3] == "Package") output = package;
        else if (arguments.size() >= 4 && arguments[3] == "Architecture") output = architecture;
        else if (arguments.size() >= 4 && arguments[3] == "Version") output = candidate;
        else return -1;
        return 0;
    }
};

cp0::update::Result execute(Fixture &fixture)
{
    return cp0::update::launcher(
        [&](const auto &arguments) { return fixture.run(arguments); },
        [&](const auto &arguments, auto &output) { return fixture.capture(arguments, output); });
}

} // namespace

TEST_CASE("checksum_value parses and validates sha256 output")
{
    std::string hash;
    REQUIRE(cp0::update::checksum_value(std::string(64, 'a') + "  file\n", hash));
    CHECK(hash == std::string(64, 'a'));
    CHECK(!cp0::update::checksum_value("not-a-checksum", hash));
}

TEST_CASE("launcher_update_info parses valid metadata and rejects invalid input")
{
    cp0::update::LauncherUpdateInfo info;
    REQUIRE(cp0::update::launcher_update_info(
        "format=1\nversion=1.2.0\npackage_version=1.2.0-m5stack1\ncommit=abcdef123456\n", info));
    CHECK(info.version == "1.2.0");
    CHECK(info.package_version == "1.2.0-m5stack1");
    CHECK(info.commit == "abcdef123456");
    CHECK(!cp0::update::launcher_update_info(
        "format=2\nversion=1.2.0\ncommit=abcdef1\n", info));
    CHECK(!cp0::update::launcher_update_info(
        "format=1\nversion=1.2.0|bad\ncommit=abcdef1\n", info));
}

TEST_CASE("check_launcher reports update availability and up-to-date")
{
    int check_progress = 0;
    auto check = cp0::update::check_launcher(
        [](const std::vector<std::string> &arguments, std::string &output) {
            if (arguments[0] == "wget")
                output = "format=1\nversion=2.0.0\ncommit=abcdef123456\n";
            else if (arguments[0] == "dpkg-query") output = "1.0.0\n";
            else if (arguments[0] == "dpkg") return 0;
            else return -1;
            return 0;
        }, "https://example.invalid/release", [&](int value) { check_progress = value; });
    CHECK(check.code == 0);
    CHECK(check.stage == "update-available|version=2.0.0|commit=abcdef123456");
    CHECK(check_progress == 100);

    check = cp0::update::check_launcher(
        [](const std::vector<std::string> &arguments, std::string &output) {
            if (arguments[0] == "wget")
                output = "format=1\nversion=1.0.0\ncommit=abcdef123456\n";
            else if (arguments[0] == "dpkg-query") output = "1.0.0\n";
            else if (arguments[0] == "dpkg") return 1;
            else return -1;
            return 0;
        }, "https://example.invalid/release");
    CHECK(check.code == 0);
    CHECK(check.stage == "up-to-date|version=1.0.0|commit=abcdef123456");
}

TEST_CASE("launcher update executes stages and maps failures")
{
    Fixture fixture;
    auto result = execute(fixture);
    CHECK(result.code == 0);
    CHECK(result.stage == "1.2.0");

    fixture.fail_operation = "systemctl";
    fixture.state = "failed:incompatible\n";
    result = execute(fixture);
    CHECK(result.code == 9);
    CHECK(result.stage == "incompatible");

    fixture.state = "unreadable\n";
    result = execute(fixture);
    CHECK(result.code == 9);
    CHECK(result.stage == "service");
}
