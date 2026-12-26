/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/cp0_sudo_request_factory.hpp"

#include <cerrno>
#include <cstdint>
#include <string>

using cp0_sudo::RequestFactory;

namespace {

void output_callback(const char *, size_t, void *) {}
void complete_callback(cp0_sudo_result_t, int, void *) {}

} // namespace

TEST_CASE("sudo RequestFactory create_argv/create_shell validation and id sequencing")
{
    RequestFactory factory(41);
    const char *argv[] = {"program", "", "argument", nullptr};
    int user = 7;
    auto built = factory.create_argv(argv, CP0_SUDO_CALLBACK_WORKER,
        output_callback, complete_callback, &user, 1200, 3400);
    CHECK(built.error == 0);
    REQUIRE(built.request);
    CHECK(built.request->id == 41);
    CHECK(built.request->argv.size() == 3);
    CHECK(built.request->argv[1].empty());
    CHECK(built.request->callback_thread == CP0_SUDO_CALLBACK_WORKER);
    CHECK(built.request->output_cb == output_callback);
    CHECK(built.request->complete_cb == complete_callback);
    CHECK(built.request->user == &user);
    CHECK(built.request->auth_timeout_ms == 1200);
    CHECK(built.request->exec_timeout_ms == 3400);
    CHECK(built.request->queue_timeout_ms == cp0_sudo::kDefaultQueueTimeoutMs);
    CHECK(!built.request->use_login_shell);

    auto shell = factory.create_shell("printf ok", CP0_SUDO_CALLBACK_LVGL,
        nullptr, nullptr, nullptr);
    CHECK(shell.error == 0);
    REQUIRE(shell.request);
    CHECK(shell.request->id == 42);
    CHECK(shell.request->argv == std::vector<std::string>{"printf ok"});
    CHECK(shell.request->use_login_shell);
    CHECK(shell.request->auth_timeout_ms == cp0_sudo::kDefaultAuthTimeoutMs);
    CHECK(shell.request->exec_timeout_ms == cp0_sudo::kDefaultExecTimeoutMs);
    CHECK(shell.request->queue_timeout_ms == cp0_sudo::kDefaultQueueTimeoutMs);

    auto defaults = factory.create_argv(argv, CP0_SUDO_CALLBACK_LVGL,
        nullptr, nullptr, nullptr, 0, 0);
    REQUIRE(defaults.request);
    CHECK(defaults.request->auth_timeout_ms == cp0_sudo::kDefaultAuthTimeoutMs);
    CHECK(defaults.request->exec_timeout_ms == cp0_sudo::kDefaultExecTimeoutMs);

    const char *empty_argv[] = {"", nullptr};
    CHECK(factory.create_argv(nullptr, CP0_SUDO_CALLBACK_LVGL, nullptr,
        nullptr, nullptr, 0, 0).error == -EINVAL);
    CHECK(factory.create_argv(empty_argv, CP0_SUDO_CALLBACK_LVGL, nullptr,
        nullptr, nullptr, 0, 0).error == -EINVAL);
    CHECK(factory.create_argv(argv, static_cast<cp0_sudo_callback_thread_t>(99),
        nullptr, nullptr, nullptr, 0, 0).error == -EINVAL);
    CHECK(factory.create_shell(nullptr, CP0_SUDO_CALLBACK_LVGL, nullptr,
        nullptr, nullptr).error == -EINVAL);
    CHECK(factory.create_shell("", CP0_SUDO_CALLBACK_LVGL, nullptr,
        nullptr, nullptr).error == -EINVAL);
    CHECK(factory.create_shell("true", static_cast<cp0_sudo_callback_thread_t>(99),
        nullptr, nullptr, nullptr).error == -EINVAL);

    auto next = factory.create_shell("true", CP0_SUDO_CALLBACK_LVGL,
        nullptr, nullptr, nullptr);
    REQUIRE(next.request);
    CHECK(next.request->id == 44);
}
