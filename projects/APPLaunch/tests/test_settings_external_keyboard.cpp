/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_external_keyboard.hpp"

#include "hal_lvgl_bsp.h"
#include "settings_tree_types.hpp"

#include <atomic>
#include <functional>
#include <list>
#include <string>
#include <tuple>

eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_config_api;

namespace {

int g_config_value = 0;
bool g_save_succeeds = true;
int g_save_calls = 0;
int g_last_saved = -1;

int config_enabled()
{
    return g_config_value == 1 ? 1 : 0;
}

void fake_config_api(std::list<std::string> arguments,
                     std::function<void(int, std::string)> callback)
{
    auto it = arguments.begin();
    const std::string command = it == arguments.end() ? std::string() : *it++;
    if (command == "SetManyAndSave") {
        const std::string key = it == arguments.end() ? std::string() : *it++;
        const std::string value = it == arguments.end() ? std::string() : *it++;
        ++g_save_calls;
        if (key != "external_keyboard" || (value != "0" && value != "1") ||
            it != arguments.end()) {
            callback(-1, "invalid transaction");
            return;
        }
        if (!g_save_succeeds) {
            callback(-1, "save failed");
            return;
        }
        g_last_saved = value == "1" ? 1 : 0;
        g_config_value = g_last_saved;
        callback(0, "ok");
        return;
    }
    callback(-1, "unexpected config call");
}

void reset_state(int initial, bool save_succeeds = true)
{
    g_config_value = initial;
    g_save_succeeds = save_succeeds;
    g_save_calls = 0;
    g_last_saved = -1;
}

}  // namespace

extern "C" int cp0_external_keyboard_config_enabled(void)
{
    return config_enabled();
}

TEST_CASE("settings external keyboard reads, toggles, and persists state")
{
    cp0_signal_config_api.append(fake_config_api);

    reset_state(0);
    CHECK(cp0_external_keyboard_config_enabled() == 0);
    bool flag = true;
    external_keyboard_api(SettingApiReadFlag, &flag);
    CHECK(!flag);
    std::atomic_bool started{false};
    SettingApiReadFlagTimeStartData timed = std::make_tuple(true, &started);
    external_keyboard_api(SettingApiReadFlagTimeStart, &timed);
    CHECK(!std::get<0>(timed));

    external_keyboard_api(SettingApiActivate, nullptr);
    CHECK(g_save_calls == 1);
    CHECK(g_last_saved == 1);
    CHECK(g_config_value == 1);
    external_keyboard_api(SettingApiReadFlag, &flag);
    CHECK(flag);

    reset_state(1, false);
    external_keyboard_api(SettingApiActivate, nullptr);
    CHECK(g_save_calls == 1);
    CHECK(g_last_saved == -1);
    CHECK(g_config_value == 1);
    external_keyboard_api(SettingApiReadFlag, &flag);
    CHECK(flag);

    g_save_succeeds = true;
    external_keyboard_api(SettingApiActivate, nullptr);
    CHECK(g_save_calls == 2);
    CHECK(g_last_saved == 0);
    CHECK(g_config_value == 0);
    external_keyboard_api(SettingApiReadFlag, &flag);
    CHECK(!flag);

    reset_state(0, false);
    external_keyboard_api(SettingApiActivate, nullptr);
    CHECK(g_config_value == 0);
    external_keyboard_api(SettingApiReadFlag, &flag);
    CHECK(!flag);

    external_keyboard_api(SettingApiReadFlag, nullptr);
    external_keyboard_api(99, nullptr);
}
