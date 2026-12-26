/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_network_policy.hpp"

#include <string>

using cp0::network::AccessPoint;
using cp0::network::Status;

TEST_CASE("network policy: terse fields decode escaped delimiters")
{
    const auto fields = cp0::network::split_terse_fields(R"(office\:east:WPA2\\WPA3:*)");
    REQUIRE(fields.size() == 3);
    CHECK(fields[0] == "office:east");
    CHECK(fields[1] == "WPA2\\WPA3");
    CHECK(fields[2] == "*");
}

TEST_CASE("network policy: scan deduplicates by decoded ssid")
{
    const auto access_points = cp0::network::parse_scan_output(
        "office\\:east:31:WPA2: *\r\n"
        "office\\:east:72:WPA2:  \n"
        ":99:OPEN:  \n"
        "junk:not-a-number:OPEN:  \n"
        "too-high:101:OPEN:  \n"
        "guest:54:OPEN:  \n");

    REQUIRE(access_points.size() == 2);
    CHECK(access_points[0].ssid == "office:east");
    CHECK(access_points[0].signal == 72);
    CHECK(access_points[0].in_use);
    CHECK(access_points[1].ssid == "guest");
}

TEST_CASE("network policy: device status preserves network semantics")
{
    const Status status = cp0::network::parse_device_status(
        "eth0:ethernet:connected:Wired connection 1\n"
        "wlan0:wifi:connected (externally):--\n");
    CHECK(status.ethernet);
    CHECK(status.connected);
    CHECK(status.wifi_interface == "wlan0");
    CHECK(status.ssid.empty());

    const Status netplan = cp0::network::parse_device_status(
        "wlan0:wifi:connected:netplan-wlan0-home\\:lab\n");
    CHECK(netplan.connected);
    CHECK(netplan.ssid == "home:lab");
}

TEST_CASE("network policy: active wifi fills signal and missing ssid")
{
    Status status;
    cp0::network::apply_active_wifi(" :80:other\n*:67:home\\:lab\n", status);
    CHECK(status.signal == 67);
    CHECK(status.ssid == "home:lab");

    status.ssid = "profile name";
    cp0::network::apply_active_wifi("*:52:ignored\n", status);
    CHECK(status.ssid == "profile name");
    cp0::network::apply_active_wifi("*:5junk:broken\n*:101:also-broken\n", status);
    CHECK(status.signal == 52);
}

TEST_CASE("network policy: named profile does not imply connected")
{
    for (const char *state : {"connecting (prepare)", "connecting (configuring)",
                              "connecting (need authentication)", "connecting (getting IP configuration)",
                              "disconnecting", "disconnected", "failed", "unavailable"}) {
        const Status status = cp0::network::parse_device_status(
            std::string("eth0:ethernet:connected:Wired connection 1\nwlan0:wifi:") +
            state + ":NewNetwork\n");
        CHECK(status.ethernet);
        CHECK(!status.connected);
        CHECK(status.ssid.empty());
        CHECK(status.wifi_interface.empty());
    }
}

TEST_CASE("network policy: simple command output parsers")
{
    CHECK(cp0::network::parse_ipv4_address("3: wlan0 inet 192.168.1.42/24 brd 192.168.1.255\n") ==
          "192.168.1.42");
    CHECK(cp0::network::parse_ipv4_address("no address here").empty());
    CHECK(cp0::network::parse_radio_enabled(" \tenabled\r\n"));
    CHECK(!cp0::network::parse_radio_enabled("disabled\n"));
    CHECK(cp0::network::first_active_connection("lo\ncoffee\\:shop\r\nbackup\n") == "coffee:shop");
}
