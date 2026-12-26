/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_battery_info_model.hpp"

#include <array>
#include <string>

TEST_CASE("SettingsBatteryInfoModel defaults, updates and invalidation")
{
    SettingsBatteryInfoModel model;
    CHECK(!model.valid());
    CHECK(model.labels()[0] == "Battery: --%");
    CHECK(model.values()[0] == "--%");
    CHECK(model.values()[4] == "1750 mAh");
    CHECK(model.values()[5] == "1750 mAh");

    const std::string valid_payload = "3800,-250,250,78,1200,2000,1,-100,1";
    CHECK(model.update(0, valid_payload));
    const auto previous_snapshot = model.snapshot();
    const auto previous_labels = model.labels();
    const auto previous_values = model.values();
    CHECK(previous_values[0] == "78%");
    CHECK(previous_values[1] == "25.0 C");
    CHECK(previous_values[2] == "-250 mA");
    CHECK(previous_values[3] == "3.80 V");
    CHECK(previous_values[4] == "1750 mAh");
    CHECK(previous_values[5] == "1750 mAh");

    CHECK(!model.update(-1, "battery api failed"));
    CHECK(model.valid());
    CHECK(model.snapshot().voltage_mv == previous_snapshot.voltage_mv);
    CHECK(model.labels() == previous_labels);
    CHECK(model.values() == previous_values);
    CHECK(model.status_text() == "Battery read failed");

    CHECK(!model.update(0, "invalid payload"));
    CHECK(model.valid());
    CHECK(model.labels() == previous_labels);
    CHECK(model.values() == previous_values);
    CHECK(model.status_text() == "Invalid battery data");

    model.set_status("Reading battery...");
    CHECK(model.valid());
    CHECK(model.labels() == previous_labels);
    CHECK(model.values() == previous_values);

    model.invalidate();
    CHECK(!model.valid());
    CHECK(model.labels()[0] == "Battery: --%");
    CHECK(model.values()[0] == "--%");
    CHECK(model.values()[4] == "1750 mAh");
    CHECK(model.values()[5] == "1750 mAh");
}
