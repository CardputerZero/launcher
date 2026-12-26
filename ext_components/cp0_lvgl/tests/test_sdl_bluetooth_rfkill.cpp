/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "sdl_bluetooth_settings.hpp"

#include "cp0_bluetooth_api_contract.hpp"
#include "cp0_lvgl_app.h"
#include "hal/hal_settings.h"
#include "hal_lvgl_bsp.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <functional>
#include <list>
#include <string>

decltype(cp0_signal_bt_api) cp0_signal_bt_api;

namespace {

std::atomic<int> power_writes{0};
std::atomic<int> scan_calls{0};
int captured_power = 0;

struct Reply {
    int code = 0;
    std::string data;
    int callbacks = 0;
};

Reply send(std::list<std::string> args)
{
    Reply reply;
    cp0_signal_bt_api(std::move(args), [&](int code, std::string data) {
        ++reply.callbacks;
        reply.code = code;
        reply.data = std::move(data);
    });
    return reply;
}

} // namespace

extern "C" hal_bt_status_t hal_bt_get_status(void)
{
    hal_bt_status_t status{};
    status.powered = 0;
    std::strncpy(status.address, "11:22:33:44:55:66", sizeof(status.address) - 1);
    std::strncpy(status.alias, "SDL", sizeof(status.alias) - 1);
    return status;
}

extern "C" int hal_bt_set_power(int on)
{
    ++power_writes;
    captured_power = on;
    return 0;
}

extern "C" int hal_bt_scan(hal_bt_device_t *, int)
{
    ++scan_calls;
    return 0;
}

TEST_CASE("SDL bluetooth rfkill settings")
{
    sdl_bluetooth_settings::reset_simulated_rfkill();
    sdl_bluetooth_settings::register_api();

    // Default SDL behavior has no system side effects: status is unblocked and
    // unblocking succeeds without touching the simulated radio or scan state.
    {
        const Reply status = send({"BtRfkillStatus"});
        CHECK(status.callbacks == 1);
        CHECK(status.code == 0);
        CHECK(status.data == "unblocked");
        const Reply unblock = send({"BtRfkillUnblock"});
        CHECK(unblock.callbacks == 1);
        CHECK(unblock.code == 0);
        CHECK(unblock.data.empty());
        CHECK(power_writes.load() == 0);
        CHECK(scan_calls.load() == 0);
        CHECK(captured_power == 0);
    }

    // Injected results are returned verbatim and never change other state.
    {
        sdl_bluetooth_settings::SimulatedRfkill simulated;
        simulated.status_code = 0;
        simulated.status_data = "soft";
        simulated.unblock_code = -1;
        simulated.unblock_data = "permission-denied";
        sdl_bluetooth_settings::set_simulated_rfkill(simulated);

        const Reply status = send({"BtRfkillStatus"});
        CHECK(status.code == 0);
        CHECK(status.data == "soft");
        const Reply unblock = send({"BtRfkillUnblock"});
        CHECK(unblock.code == -1);
        CHECK(unblock.data == "permission-denied");
        CHECK(power_writes.load() == 0);
        CHECK(scan_calls.load() == 0);

        simulated.status_code = -1;
        simulated.status_data = "no-device";
        simulated.unblock_code = -1;
        simulated.unblock_data = "hard-blocked";
        sdl_bluetooth_settings::set_simulated_rfkill(simulated);
        CHECK(send({"BtRfkillStatus"}).data == "no-device");
        const Reply hard = send({"BtRfkillUnblock"});
        CHECK(hard.code == -1);
        CHECK(hard.data == "hard-blocked");
        CHECK(power_writes.load() == 0);
    }

    // Arguments are rejected by the shared contract for both new commands.
    {
        const Reply status = send({"BtRfkillStatus", "0"});
        CHECK((status.callbacks == 1 && status.code != 0));
        const Reply unblock = send({"BtRfkillUnblock", "bluetooth"});
        CHECK((unblock.callbacks == 1 && unblock.code != 0));
        CHECK(send({"BtRfkillUnblock", "wlan"}).code != 0);
        CHECK(power_writes.load() == 0);
    }

    sdl_bluetooth_settings::reset_simulated_rfkill();
    CHECK(send({"BtRfkillStatus"}).code == 0);
    CHECK(send({"BtRfkillStatus"}).data == "unblocked");
    CHECK(send({"BtRfkillUnblock"}).code == 0);

    // BlueZ power commands still drive the simulated HAL; rfkill commands do not.
    CHECK(send({"BtPower", "1"}).code == 0);
    CHECK(power_writes.load() == 1);
    CHECK(send({"BtRfkillStatus"}).data == "unblocked");
    CHECK(power_writes.load() == 1);

    std::printf("SDL bluetooth rfkill tests passed\n");
}
