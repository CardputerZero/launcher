/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "hal_lvgl_bsp.h"
#include "cp0_lvgl_app.h"

#include <stdexcept>

eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_bq27220_api;

extern "C" void init_bq27220(void);

TEST_CASE("sdl bq27220 api")
{
    init_bq27220();
    init_bq27220();

    int callbacks = 0;
    int code = 0;
    cp0_signal_bq27220_api({}, [&](int result, std::string) {
        ++callbacks;
        code = result;
    });
    CHECK(callbacks == 1);
    CHECK(code == -1);

    const cp0_battery_info_t info = cp0_battery_read();
    CHECK(info.valid == 1);
    CHECK(info.soc >= 55);
    CHECK(info.soc <= 96);
    CHECK(cp0_bq27220_calibrate(0) == 0);
    CHECK(cp0_bq27220_calibrate(3) == 0);
    CHECK(cp0_bq27220_calibrate(-1) == -1);
    CHECK(cp0_bq27220_calibrate(4) == -1);

    cp0_signal_bq27220_api.append(
        [](std::list<std::string>, std::function<void(int, std::string)>) {
            throw std::runtime_error("signal");
        });
    CHECK(cp0_battery_read().valid == 0);
    CHECK(cp0_bq27220_calibrate(0) == -1);
}
