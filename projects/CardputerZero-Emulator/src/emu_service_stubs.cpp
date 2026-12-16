/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "hal_lvgl_bsp.h"

#include <functional>
#include <list>
#include <string>

extern "C" {

void emu_init_service_stubs(void)
{
    static const bool registered = [] {
        auto append_unavailable = [](auto &signal, const char *service) {
            (void)signal.append([service](std::list<std::string>,
                                          std::function<void(int, std::string)> callback) {
                if (callback) callback(-2, std::string(service) + " is unavailable in the emulator");
            });
        };
        append_unavailable(cp0_signal_audio_setup, "audio");
        append_unavailable(cp0_signal_audio_api, "audio");
        append_unavailable(cp0_signal_pty_api, "pty");
        append_unavailable(cp0_signal_config_api, "config");
        append_unavailable(cp0_signal_wifi_api, "wifi");
        append_unavailable(cp0_signal_bt_api, "bluetooth");
        append_unavailable(cp0_signal_settings_api, "settings");
        append_unavailable(cp0_signal_process_api, "process");
        append_unavailable(cp0_signal_osinfo_api, "osinfo");
        append_unavailable(cp0_signal_timedate_api, "timedate");
        append_unavailable(cp0_signal_bq27220_api, "battery");
        append_unavailable(cp0_signal_screenshot_api, "screenshot");
        append_unavailable(cp0_signal_camera_api, "camera");
        append_unavailable(cp0_signal_soundcard_api, "soundcard");
        auto append_unavailable_admin = [](auto &signal) {
            (void)signal.append([](std::list<std::string>, int, int,
                                   std::function<void(int, int)> complete,
                                   std::function<void(int, uint64_t)> started) {
                if (started) started(-2, 0);
                if (complete) complete(-2, 0);
            });
        };
        append_unavailable_admin(cp0_signal_sudo_argv_async);
        append_unavailable_admin(cp0_signal_system_admin_async);
        (void)cp0_signal_sudo_cancel.append([](uint64_t, std::function<void(int)> complete) {
            if (complete) complete(-2);
        });
        return true;
    }();
    (void)registered;
}

} // extern "C"
