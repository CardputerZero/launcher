/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_adapter.hpp"

#include <eventpp/callbacklist.h>

#include <functional>
#include <list>
#include <string>
#include <utility>
#include <vector>

eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_filesystem_api;
eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_process_api;

namespace {

std::vector<std::list<std::string>> filesystem_calls;
std::vector<std::list<std::string>> process_calls;
bool fail_remove = false;
bool fakes_installed = false;

void install_fakes()
{
    if (fakes_installed) return;
    fakes_installed = true;
    cp0_signal_filesystem_api.append(
        [](std::list<std::string> arguments, std::function<void(int, std::string)> callback) {
            filesystem_calls.push_back(arguments);
            const std::string command = arguments.empty() ? std::string() : arguments.front();
            if (command == "Path" && arguments.size() == 2) {
                callback(0, "/tmp/" + *std::next(arguments.begin()));
            } else if (command == "Remove" && fail_remove) {
                fail_remove = false;
                callback(-1, "remove failed");
            } else {
                callback(0, "");
            }
        });

    cp0_signal_process_api.append(
        [](std::list<std::string> arguments, std::function<void(int, std::string)> callback) {
            process_calls.push_back(arguments);
            callback(0, "");
        });
}

} // namespace

TEST_CASE("factory reset order")
{
    install_fakes();
    filesystem_calls.clear();
    process_calls.clear();
    fail_remove = false;
    std::vector<settings_t12b::BootResult> results;
    settings_t12b::BootActionController controller(
        [&results](const settings_t12b::BootResult &result) { results.push_back(result); });

    CHECK(controller.start(settings_t12b::boot_actions::Action::FactoryReset));
    CHECK(!controller.pending());
    CHECK(controller.poll() == 1);
    REQUIRE(results.size() == 1);
    CHECK(results[0].succeeded);
    CHECK(results[0].operation == settings_t12b::boot_actions::Operation::Reboot);
    REQUIRE(filesystem_calls.size() == 2);
    CHECK((filesystem_calls[0] == std::list<std::string>{"Path", "launcher_settings"}));
    CHECK((filesystem_calls[1] == std::list<std::string>{"Remove", "/tmp/launcher_settings"}));
    REQUIRE(process_calls.size() == 1);
    CHECK((process_calls[0] == std::list<std::string>{"Reboot"}));
}

TEST_CASE("boot failure stops plan")
{
    install_fakes();
    filesystem_calls.clear();
    process_calls.clear();
    fail_remove = true;
    std::vector<settings_t12b::BootResult> results;
    settings_t12b::BootActionController controller(
        [&results](const settings_t12b::BootResult &result) { results.push_back(result); });

    CHECK(controller.start(settings_t12b::boot_actions::Action::FactoryReset));
    CHECK(controller.poll() == 1);
    REQUIRE(results.size() == 1);
    CHECK(!results[0].succeeded);
    CHECK(results[0].operation == settings_t12b::boot_actions::Operation::RemoveLauncherSettings);
    CHECK(process_calls.empty());
}

TEST_CASE("boot confirmation yes no")
{
    install_fakes();
    process_calls.clear();
    auto no = settings_t12b::make_boot_confirmation_api(
        settings_t12b::boot_actions::Action::Reboot, false);
    no(SettingApiActivate, nullptr);
    CHECK(process_calls.empty());

    auto yes = settings_t12b::make_boot_confirmation_api(
        settings_t12b::boot_actions::Action::Reboot, true);
    yes(SettingApiActivate, nullptr);
    REQUIRE(process_calls.size() == 1);
    CHECK((process_calls[0] == std::list<std::string>{"Reboot"}));
}
