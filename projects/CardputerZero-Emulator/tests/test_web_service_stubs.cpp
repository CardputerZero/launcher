/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "hal_lvgl_bsp.h"

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <list>
#include <string>

#define def_hal_fun(arg, name) eventpp::CallbackList<arg> name;
#include "signal_register_plan.h"
#undef def_hal_fun

extern "C" void emu_init_service_stubs(void);

namespace {

void check(bool condition, const char *message)
{
    if (condition) return;
    std::fprintf(stderr, "service stubs test failed: %s\n", message);
    std::exit(1);
}

template <typename Signal>
void expect_unavailable(Signal &signal)
{
    int calls = 0;
    int code = 0;
    std::string message;
    signal(std::list<std::string>{"probe"}, [&](int result, std::string data) {
        ++calls;
        code = result;
        message = std::move(data);
    });
    check(calls == 1, "service callback should run once");
    check(code == -2, "unavailable service returns -2");
    check(message.find("unavailable in the emulator") != std::string::npos,
          "unavailable service explains the failure");
}

template <typename Signal>
void expect_unavailable_admin(Signal &signal)
{
    int started_calls = 0;
    int complete_calls = 0;
    int started_code = 0;
    int complete_code = 0;
    signal(std::list<std::string>{"probe"}, 0, 0,
           [&](int code, int) {
               ++complete_calls;
               complete_code = code;
           },
           [&](int code, uint64_t) {
               ++started_calls;
               started_code = code;
           });
    check(started_calls == 1 && started_code == -2, "admin start reports unavailable");
    check(complete_calls == 1 && complete_code == -2, "admin completion reports unavailable");

    started_calls = complete_calls = 0;
    started_code = complete_code = 0;
    signal(std::list<std::string>{"probe"}, 0, 0,
           [&](int code, int) {
               ++complete_calls;
               complete_code = code;
           },
           {});
    check(complete_calls == 1 && complete_code == -2, "admin without start callback still completes");
}

} // namespace

int main()
{
    emu_init_service_stubs();
    emu_init_service_stubs();

    expect_unavailable(cp0_signal_audio_setup);
    expect_unavailable(cp0_signal_audio_api);
    expect_unavailable(cp0_signal_pty_api);
    expect_unavailable(cp0_signal_config_api);
    expect_unavailable(cp0_signal_wifi_api);
    expect_unavailable(cp0_signal_bt_api);
    expect_unavailable(cp0_signal_settings_api);
    expect_unavailable(cp0_signal_process_api);
    expect_unavailable(cp0_signal_osinfo_api);
    expect_unavailable(cp0_signal_timedate_api);
    expect_unavailable(cp0_signal_bq27220_api);
    expect_unavailable(cp0_signal_screenshot_api);
    expect_unavailable(cp0_signal_camera_api);
    expect_unavailable(cp0_signal_soundcard_api);
    expect_unavailable_admin(cp0_signal_sudo_argv_async);
    expect_unavailable_admin(cp0_signal_system_admin_async);

    int cancel_calls = 0;
    int cancel_code = 0;
    cp0_signal_sudo_cancel(42, [&](int code) {
        ++cancel_calls;
        cancel_code = code;
    });
    check(cancel_calls == 1 && cancel_code == -2, "sudo cancel reports unavailable");

    std::puts("emulator service stubs: unavailable responses passed");
}
