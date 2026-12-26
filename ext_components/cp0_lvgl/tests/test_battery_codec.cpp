/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/cp0_battery_codec.hpp"

TEST_CASE("battery codec encodes, decodes and validates power supply data")
{
    cp0_battery_info_t source{4100, -125, 273, 81, 2430, 3000, 4, -120, 1};
    const std::string encoded = cp0::battery::encode_info(source);
    CHECK(encoded == "4100,-125,273,81,2430,3000,4,-120,1");

    cp0_battery_info_t decoded{};
    CHECK(cp0::battery::decode_info(encoded, &decoded));
    CHECK(decoded.voltage_mv == source.voltage_mv);
    CHECK(decoded.current_ma == source.current_ma);
    CHECK(decoded.temperature_c10 == source.temperature_c10);
    CHECK(decoded.soc == source.soc);
    CHECK(decoded.remain_mah == source.remain_mah);
    CHECK(decoded.full_mah == source.full_mah);
    CHECK(decoded.flags == source.flags);
    CHECK(decoded.avg_current_ma == source.avg_current_ma);
    CHECK(decoded.valid == source.valid);
    CHECK(!cp0::battery::decode_info("4100,-125,273", &decoded));
    CHECK(!cp0::battery::decode_info("4100;-125,273,81,2430,3000,4,-120,1", &decoded));
    CHECK(!cp0::battery::decode_info(encoded + ",extra", &decoded));
    CHECK(cp0::battery::decode_info(encoded + "  \n", &decoded));
    CHECK(!cp0::battery::decode_info(encoded, nullptr));
    CHECK(!cp0::battery::decode_info("4100,-125,273,101,2430,3000,4,-120,1", &decoded));
    CHECK(!cp0::battery::decode_info("4100,-125,273,81,3001,3000,4,-120,1", &decoded));
    CHECK(!cp0::battery::decode_info("4100,-125,273,81,2430,3000,4,-120,2", &decoded));
    CHECK(!cp0::battery::decode_info("-1,-125,273,81,2430,3000,4,-120,1", &decoded));

    const cp0_battery_info_t unavailable{};
    CHECK(cp0::battery::info_is_valid(unavailable));

    const cp0_battery_info_t charging = cp0::battery::from_power_supply(
        1, 81, 4100123, 125500, 273, "Charging");
    CHECK(charging.valid == 1);
    CHECK(charging.voltage_mv == 4100);
    CHECK(charging.current_ma == 126);
    CHECK(charging.avg_current_ma == 126);
    CHECK(charging.temperature_c10 == 273);
    CHECK(charging.soc == 81);
    CHECK(charging.flags == 1);

    const cp0_battery_info_t discharging = cp0::battery::from_power_supply(
        1, 20, 3600000, -125500, 250, "Discharging");
    CHECK(discharging.valid == 1);
    CHECK(discharging.current_ma == -126);
    CHECK(discharging.flags == 0);

    CHECK(!cp0::battery::from_power_supply(
                0, 81, 4100000, 0, 273, "Charging").valid);
    CHECK(!cp0::battery::from_power_supply(
                1, 101, 4100000, 0, 273, "Charging").valid);
    CHECK(!cp0::battery::from_power_supply(
                1, 81, 4100000, 5000500, 273, "Charging").valid);
    CHECK(!cp0::battery::from_power_supply(
                1, 81, -1, 0, 273, "Charging").valid);
    CHECK(!cp0::battery::from_power_supply(
                1, 81, 20000001, 0, 273, "Charging").valid);
    CHECK(!cp0::battery::from_power_supply(
                1, 81, 4100000, -5000500, 273, "Charging").valid);
    CHECK(!cp0::battery::from_power_supply(
                1, 81, 4100000, 0, 273, "Unknown").valid);
}
