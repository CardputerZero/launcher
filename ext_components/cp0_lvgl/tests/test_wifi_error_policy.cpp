/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/cp0/cp0_wifi_error_policy.hpp"

TEST_CASE("wifi error policy classifies missing key management")
{
    CHECK(cp0::wifi::is_missing_key_management(
        "Error: Failed to modify connection: 802-11-wireless-security.key-mgmt: property is missing"));
    CHECK(cp0::wifi::is_missing_key_management("802-11-wireless-security.key-mgmt: Property is missing"));
    CHECK(!cp0::wifi::is_missing_key_management("802-11-wireless-security.key-mgmt: unsupported value"));
    CHECK(!cp0::wifi::is_missing_key_management("802-11-wireless-security.psk: property is missing"));
    CHECK(!cp0::wifi::is_missing_key_management("Authentication failed"));
    CHECK(!cp0::wifi::is_missing_key_management("Timeout expired"));
}

TEST_CASE("wifi error policy classifies command failures")
{
    CHECK(cp0::wifi::classify_command_failure("Secrets were required") ==
          CP0_WIFI_ERROR_AUTH);
    CHECK(cp0::wifi::classify_command_failure("No network with SSID found") ==
          CP0_WIFI_ERROR_NOT_FOUND);
    CHECK(cp0::wifi::classify_command_failure("IP configuration timed out (DHCP)") ==
          CP0_WIFI_ERROR_IP_CONFIG);
    CHECK(cp0::wifi::classify_command_failure("Wi-Fi radio is disabled") ==
          CP0_WIFI_ERROR_RADIO_OFF);
    CHECK(cp0::wifi::classify_command_failure("NetworkManager is not running") ==
          CP0_WIFI_ERROR_SERVICE);
}
