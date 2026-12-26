/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "hal_lvgl_bsp.h"

#include <chrono>
#include <string>
#include <thread>

eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_pty_api;
eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_config_api;

extern "C" void init_pty(void);
extern "C" void deinit_pty(void) noexcept;

namespace {

struct Reply {
    int code = -999;
    std::string data;
    int callbacks = 0;
};

Reply call(std::list<std::string> arguments)
{
    Reply reply;
    cp0_signal_pty_api(std::move(arguments), [&](int code, std::string data) {
        reply.code = code;
        reply.data = std::move(data);
        ++reply.callbacks;
    });
    return reply;
}

} // namespace

TEST_CASE("pty runtime lifecycle")
{
    init_pty();
    init_pty();

    Reply invalid = call({});
    CHECK(invalid.callbacks == 1);
    CHECK(invalid.code == -1);

    Reply opened = call({"Open", "/bin/sh", "80", "24", "/bin/sh", "-c",
                         "printf ready; sleep 0.05; exit 7"});
    REQUIRE(opened.callbacks == 1);
    REQUIRE(opened.code == 0);
    REQUIRE(!opened.data.empty());
    const std::string handle = opened.data;

    Reply resized = call({"Resize", handle, "100", "30"});
    CHECK(resized.code == 0);

    std::string output;
    for (int attempt = 0; attempt < 200 && output.find("ready") == std::string::npos; ++attempt) {
        Reply read = call({"Read", handle, "128"});
        CHECK(read.code >= 0);
        output += read.data;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(output.find("ready") != std::string::npos);

    Reply child;
    for (int attempt = 0; attempt < 200; ++attempt) {
        child = call({"CheckChild", handle});
        if (child.code == 1) break;
        CHECK(child.code == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(child.code == 1);
    CHECK(child.data == "7");
    Reply repeated_check = call({"CheckChild", handle});
    CHECK(repeated_check.code == 1);
    CHECK(repeated_check.data == "7");

    CHECK(call({"Close", handle}).code == 0);
    CHECK(call({"Close", handle}).code == -1);
    CHECK(call({"Read", "999999999", "16"}).code == -1);

    Reply active = call({"Open", "/bin/sh", "80", "24", "/bin/sh", "-c", "sleep 30"});
    REQUIRE(active.code == 0);
    REQUIRE(!active.data.empty());
    const std::string stale_handle = active.data;
    deinit_pty();
    deinit_pty();
    CHECK(call({"Read", stale_handle, "16"}).callbacks == 0);

    init_pty();
    Reply stale = call({"Read", stale_handle, "16"});
    CHECK(stale.callbacks == 1);
    CHECK(stale.code == -1);
    Reply reopened = call({"Open", "/bin/sh", "80", "24", "/bin/sh", "-c", "exit 0"});
    REQUIRE(reopened.callbacks == 1);
    REQUIRE(reopened.code == 0);
    CHECK(call({"Close", reopened.data}).code == 0);
    deinit_pty();
    CHECK(call({}).callbacks == 0);
}
