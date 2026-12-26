/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

// The ExtPort Ext 5V / Grove 5V toggles only drive the hardware: they are not
// persisted, and every boot starts with both outputs off. This test drives
// ext_port_com() against fake settings/config signals and fails if the toggle
// ever touches the configuration store.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_extport.hpp"

#include "hal_lvgl_bsp.h"
#include "settings_tree_types.hpp"

#include <atomic>
#include <cstdlib>
#include <functional>
#include <list>
#include <map>
#include <string>
#include <tuple>
#include <utility>

eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_settings_api;
eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_config_api;

namespace {

struct FakeBackend
{
    std::map<std::string, bool> gpio;
    std::map<std::string, int> config;
    bool gpio_read_fails    = false;
    bool gpio_write_fails   = false;
    int gpio_write_count    = 0;
    std::string last_gpio_write;
};

FakeBackend *g_backend = nullptr;
int g_total_config_calls = 0;

std::string argument_at(const std::list<std::string> &arguments, std::size_t index)
{
    auto it = arguments.begin();
    for (std::size_t position = 0; position < index && it != arguments.end(); ++position) ++it;
    return it == arguments.end() ? std::string() : *it;
}

void fake_settings_api(std::list<std::string> arguments,
                       std::function<void(int, std::string)> callback)
{
    FakeBackend &backend = *g_backend;
    const std::string command = argument_at(arguments, 0);
    const std::string name    = argument_at(arguments, 1);
    if (command == "GpioGet") {
        if (backend.gpio_read_fails) {
            callback(-1, "gpio get failed");
            return;
        }
        const auto found = backend.gpio.find(name);
        if (found == backend.gpio.end()) {
            callback(-1, "unknown gpio");
            return;
        }
        callback(0, found->second ? "1" : "0");
        return;
    }
    if (command == "GpioSet") {
        if (backend.gpio_write_fails) {
            callback(-1, "gpio set failed");
            return;
        }
        ++backend.gpio_write_count;
        const std::string value = argument_at(arguments, 2);
        backend.last_gpio_write = name + "=" + value;
        backend.gpio[name]      = value == "1";
        callback(0, "ok");
        return;
    }
    callback(-1, "unknown settings command");
}

void fake_config_api(std::list<std::string> arguments,
                     std::function<void(int, std::string)> callback)
{
    // Any config traffic from the ExtPort toggle is a persistence regression.
    (void)arguments;
    ++g_total_config_calls;
    callback(-1, "the ExtPort toggle must not use the config store");
}

void begin(FakeBackend &backend)
{
    g_backend = &backend;
    backend.gpio.clear();
    backend.config.clear();
    backend.gpio_read_fails  = false;
    backend.gpio_write_fails = false;
    backend.gpio_write_count = 0;
    backend.last_gpio_write.clear();
}

} // namespace

TEST_CASE("ExtPort entries match the board")
{
    using launcher_board_info::BoardType;

    const std::vector<ExtPortEntry> &legacy = ext_port_entries(BoardType::Unknown);
    CHECK(legacy.size() == 2);
    CHECK(std::string(legacy[0].label) == "Ext 5V");
    CHECK(std::string(legacy[0].port) == "EXT5V");
    CHECK(std::string(legacy[1].label) == "Grove 5V");
    CHECK(std::string(legacy[1].port) == "GROVE5V");

    const std::vector<ExtPortEntry> &zero = ext_port_entries(BoardType::CardputerZero);
    CHECK(zero.size() == 2);
    CHECK(std::string(zero[0].port) == "EXT5V");
    CHECK(std::string(zero[1].port) == "GROVE5V");

    const std::vector<ExtPortEntry> &cardputer_q = ext_port_entries(BoardType::CardputerQ);
    CHECK(cardputer_q.size() == 4);
    CHECK(std::string(cardputer_q[0].label) == "Ext 5V");
    CHECK(std::string(cardputer_q[0].port) == "ext_5v_out");
    CHECK(std::string(cardputer_q[1].label) == "Grove 5V UART");
    CHECK(std::string(cardputer_q[1].port) == "grove_5v_out_uart");
    CHECK(std::string(cardputer_q[2].label) == "Grove 5V IIC");
    CHECK(std::string(cardputer_q[2].port) == "grove_5v_out_iic");
    CHECK(std::string(cardputer_q[3].label) == "Qwiic Out");
    CHECK(std::string(cardputer_q[3].port) == "qwiic_out");
}

TEST_CASE("ExtPort toggles drive GPIO only and never touch the config store")
{
    FakeBackend backend;
    cp0_signal_settings_api.append(fake_settings_api);
    cp0_signal_config_api.append(fake_config_api);

    // Each toggle only flips the GPIO; the config store is never touched.
    begin(backend);
    backend.gpio["EXT5V"] = false;
    ext_port_com("EXT5V", SettingApiActivate, nullptr);
    CHECK(backend.gpio["EXT5V"]);
    CHECK(backend.last_gpio_write == "EXT5V=1");
    ext_port_com("EXT5V", SettingApiActivate, nullptr);
    CHECK(!backend.gpio["EXT5V"]);
    CHECK(backend.last_gpio_write == "EXT5V=0");

    begin(backend);
    backend.gpio["GROVE5V"] = false;
    ext_port_com("GROVE5V", SettingApiActivate, nullptr);
    CHECK(backend.gpio["GROVE5V"]);
    CHECK(backend.last_gpio_write == "GROVE5V=1");

    // CardputerQ's four DT rail names toggle their own GPIO entries.
    for (const char *port : {"ext_5v_out", "grove_5v_out_uart", "grove_5v_out_iic",
                             "qwiic_out"}) {
        begin(backend);
        backend.gpio[port] = false;
        ext_port_com(port, SettingApiActivate, nullptr);
        CHECK(backend.gpio[port]);
        CHECK(backend.last_gpio_write == std::string(port) + "=1");
    }

    // The roller reads the hardware state and reports a completed check.
    begin(backend);
    backend.gpio["EXT5V"] = true;
    bool flag = false;
    ext_port_com("EXT5V", SettingApiReadFlag, &flag);
    CHECK(flag);
    std::atomic_bool started{true};
    SettingApiReadFlagTimeStartData timed = std::make_tuple(false, &started);
    ext_port_com("EXT5V", SettingApiReadFlagTimeStart, &timed);
    CHECK(std::get<0>(timed));
    CHECK(!started.load());

    // An unreadable GPIO cannot be toggled safely.
    begin(backend);
    backend.gpio_read_fails = true;
    ext_port_com("EXT5V", SettingApiActivate, nullptr);
    CHECK(backend.gpio_write_count == 0);

    // A failed GPIO write leaves the output alone and is not retried.
    begin(backend);
    backend.gpio["EXT5V"]    = false;
    backend.gpio_write_fails = true;
    ext_port_com("EXT5V", SettingApiActivate, nullptr);
    CHECK(!backend.gpio["EXT5V"]);
    CHECK(backend.gpio_write_count == 0);

    // No toggle or read above may have written to the configuration store.
    CHECK(g_total_config_calls == 0);
}
