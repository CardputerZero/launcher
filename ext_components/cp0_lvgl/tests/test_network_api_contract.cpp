/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_network_api_contract.hpp"

#include <cstring>
#include <list>
#include <string>

TEST_CASE("network api request contract")
{
    using cp0::network::ApiCommand;
    using cp0::network::ApiRequest;
    ApiRequest request;
    CHECK(!cp0::network::parse_api_request({}, request));
    CHECK(!cp0::network::parse_api_request({"Unknown"}, request));
    CHECK(!cp0::network::parse_api_request({"Status", "junk"}, request));
    CHECK(cp0::network::parse_api_request({"Status"}, request));
    CHECK(request.command == ApiCommand::Status);

    CHECK(cp0::network::parse_api_request({"Scan"}, request));
    CHECK(request.scan_limit == CP0_WIFI_AP_MAX);
    CHECK(cp0::network::parse_api_request({"Scan", "0"}, request));
    CHECK(request.scan_limit == 0);
    CHECK(cp0::network::parse_api_request({"Scan", "32"}, request));
    CHECK(request.scan_limit == CP0_WIFI_AP_MAX);
    CHECK(!cp0::network::parse_api_request({"Scan", ""}, request));
    CHECK(!cp0::network::parse_api_request({"Scan", "12junk"}, request));
    CHECK(!cp0::network::parse_api_request({"Scan", "-1"}, request));
    CHECK(!cp0::network::parse_api_request({"Scan", "33"}, request));
    CHECK(!cp0::network::parse_api_request({"Scan", "999999999999999999999"}, request));
    CHECK(!cp0::network::parse_api_request({"Scan", "1", "junk"}, request));

    CHECK(!cp0::network::parse_api_request({"Connect"}, request));
    CHECK(!cp0::network::parse_api_request({"Connect", ""}, request));
    CHECK(cp0::network::parse_api_request({"Connect", "office"}, request));
    CHECK((request.command == ApiCommand::Connect && request.ssid == "office" && request.password.empty()));
    CHECK(cp0::network::parse_api_request({"Connect", "office", "secret"}, request));
    CHECK(request.password == "secret");
    CHECK(!cp0::network::parse_api_request({"Connect", "office", "secret", "junk"}, request));
    CHECK(cp0::network::parse_api_request({"ConnectHidden", "hidden", "secret"}, request));
    CHECK((request.command == ApiCommand::ConnectHidden && request.ssid == "hidden" &&
           request.password == "secret"));
    CHECK(!cp0::network::parse_api_request({"ConnectHidden", ""}, request));

    CHECK(!cp0::network::parse_api_request({"ProfileForget", ""}, request));
    CHECK(!cp0::network::parse_api_request({"ProfileExists"}, request));
    CHECK(cp0::network::parse_api_request({"ProfileForget", "office"}, request));
    CHECK((request.command == ApiCommand::ProfileForget && request.ssid == "office"));
    CHECK(cp0::network::parse_api_request({"ProfileExists", "office"}, request));
    CHECK(request.command == ApiCommand::ProfileExists);

    CHECK(cp0::network::parse_api_request({"RadioSetEnabled", "true"}, request));
    CHECK(request.radio_enabled);
    CHECK(cp0::network::parse_api_request({"RadioSetEnabled", "off"}, request));
    CHECK(!request.radio_enabled);
    CHECK(!cp0::network::parse_api_request({"RadioSetEnabled", "yes"}, request));
    CHECK(!cp0::network::parse_api_request({"RadioEnabled", "junk"}, request));
    CHECK(std::string(cp0::network::invalid_api_request_message()) == "invalid wifi api request");
}

TEST_CASE("network connection profile parser")
{
    const auto profiles = cp0::network::parse_connection_profiles(
        "wifi-uuid:802-11-wireless:office\n"
        "eth-uuid:802-3-ethernet:office\n"
        "wifi-uuid-2:802-11-wireless:guest:lab\r\n");
    REQUIRE(profiles.size() == 3);
    CHECK(profiles[0].uuid == "wifi-uuid");
    CHECK(profiles[0].type == "802-11-wireless");
    CHECK(profiles[0].name == "office");
    CHECK((profiles[1].type == "802-3-ethernet" && profiles[1].name == "office"));
    CHECK((profiles[2].type == "802-11-wireless" && profiles[2].name == "guest:lab"));
}

TEST_CASE("network status payload round trip and validation")
{
    cp0_wifi_status_t source{};
    source.connected = 1;
    std::strcpy(source.ssid, "office:east\\floor\n2");
    std::strcpy(source.ip, "192.168.1.8");
    source.signal = 87;
    source.ethernet = 1;

    const std::string payload = cp0::network::encode_status_payload(source);
    cp0_wifi_status_t decoded{};
    CHECK(cp0::network::decode_status_payload(payload, decoded));
    CHECK((decoded.connected == 1 && decoded.signal == 87 && decoded.ethernet == 1));
    CHECK(std::string(decoded.ssid) == source.ssid);
    CHECK(std::string(decoded.ip) == source.ip);

    CHECK(!cp0::network::decode_status_payload("1:ssid:ip:50", decoded));
    CHECK(!cp0::network::decode_status_payload("1:ssid:ip:50:0:junk", decoded));
    CHECK(!cp0::network::decode_status_payload("2:ssid:ip:50:0", decoded));
    CHECK(!cp0::network::decode_status_payload("1:ssid:ip:101:0", decoded));
    CHECK(!cp0::network::decode_status_payload("1:ssid:ip:5x:0", decoded));
    CHECK(!cp0::network::decode_status_payload("1:bad\\q:ip:50:0", decoded));
}

TEST_CASE("network scan payload round trip and validation")
{
    cp0_wifi_ap_t source[2]{};
    std::strcpy(source[0].ssid, "office:east");
    source[0].signal = 76;
    std::strcpy(source[0].security, "WPA2\\WPA3");
    source[0].in_use = 1;
    source[0].saved = 1;
    std::strcpy(source[1].ssid, "guest\nlevel2");
    source[1].signal = 40;
    std::strcpy(source[1].security, "OPEN");

    const std::string payload = cp0::network::encode_scan_payload(source, 2);
    cp0_wifi_ap_t decoded[4]{};
    CHECK(cp0::network::decode_scan_payload(payload, decoded, 4) == 2);
    CHECK(std::string(decoded[0].ssid) == source[0].ssid);
    CHECK(std::string(decoded[0].security) == source[0].security);
    CHECK((decoded[0].signal == 76 && decoded[0].in_use == 1 && decoded[0].saved == 1));
    CHECK(std::string(decoded[1].ssid) == source[1].ssid);

    const std::string malformed =
        "valid:50:OPEN:0\n"
        "junk:5x:OPEN:0\n"
        "high:101:OPEN:0\n"
        ":20:OPEN:0\n"
        "extra:20:OPEN:0:junk\n"
        "also-valid:0:OPEN:1\n";
    CHECK(cp0::network::decode_scan_payload(malformed, decoded, 4) == 2);
    CHECK(std::string(decoded[0].ssid) == "valid");
    CHECK(std::string(decoded[1].ssid) == "also-valid");
    CHECK(cp0::network::decode_scan_payload(payload, nullptr, 4) == 0);
    CHECK(cp0::network::decode_scan_payload(payload, decoded, 0) == 0);
    CHECK(cp0::network::encode_scan_payload(nullptr, 2).empty());
}
