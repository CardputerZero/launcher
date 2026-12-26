/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_osinfo_codec.hpp"

#include <cstring>
#include <string>

TEST_CASE("test_eth_round_trip_and_field_order")
{
    cp0_eth_info_t source{};
    std::strcpy(source.ipv4, "192.0.2.4/24");
    std::strcpy(source.gateway, "192.0.2.1");
    std::strcpy(source.mac, "02:00:00:00:00:04");

    const std::string payload = cp0::osinfo::encode_eth_info(source);
    CHECK(payload == "192.0.2.4/24\n192.0.2.1\n02:00:00:00:00:04");

    cp0_eth_info_t decoded{};
    cp0::osinfo::decode_eth_info(payload, &decoded);
    CHECK(std::strcmp(decoded.ipv4, source.ipv4) == 0);
    CHECK(std::strcmp(decoded.gateway, source.gateway) == 0);
    CHECK(std::strcmp(decoded.mac, source.mac) == 0);
}

TEST_CASE("test_eth_missing_fields_use_legacy_defaults")
{
    cp0_eth_info_t info{};
    cp0::osinfo::decode_eth_info("198.51.100.8", &info);
    CHECK(std::strcmp(info.ipv4, "198.51.100.8") == 0);
    CHECK(std::strcmp(info.gateway, "N/A") == 0);
    CHECK(std::strcmp(info.mac, "N/A") == 0);

    cp0::osinfo::decode_eth_info("\n\n", &info);
    CHECK(info.ipv4[0] == '\0');
    CHECK(info.gateway[0] == '\0');
    CHECK(std::strcmp(info.mac, "N/A") == 0);
    cp0::osinfo::decode_eth_info("ignored", nullptr);
}

TEST_CASE("test_decoders_truncate_and_terminate_fields")
{
    cp0_eth_info_t eth{};
    cp0::osinfo::decode_eth_info(std::string(200, 'i') + "\n" + std::string(200, 'g') + "\n" +
                                     std::string(200, 'm'),
                                 &eth);
    CHECK(std::strlen(eth.ipv4) == sizeof(eth.ipv4) - 1);
    CHECK(std::strlen(eth.gateway) == sizeof(eth.gateway) - 1);
    CHECK(std::strlen(eth.mac) == sizeof(eth.mac) - 1);

    cp0_account_info_t account{};
    cp0::osinfo::decode_account_info(std::string(200, 'u') + "\n" + std::string(300, 'h'), &account);
    CHECK(std::strlen(account.user) == sizeof(account.user) - 1);
    CHECK(std::strlen(account.hostname) == sizeof(account.hostname) - 1);
}

TEST_CASE("test_strict_decoders_reject_malformed_payloads")
{
    cp0_eth_info_t eth{};
    CHECK(cp0::osinfo::decode_eth_info_strict("ip\ngateway\nmac", &eth));
    CHECK(std::strcmp(eth.mac, "mac") == 0);
    CHECK(cp0::osinfo::decode_eth_info_strict("\n\n", &eth));
    CHECK(!cp0::osinfo::decode_eth_info_strict("ip\ngateway", &eth));
    CHECK(!cp0::osinfo::decode_eth_info_strict("ip\ngateway\nmac\njunk", &eth));
    CHECK(!cp0::osinfo::decode_eth_info_strict("ip\ngateway\nmac", nullptr));

    cp0_account_info_t account{};
    CHECK(cp0::osinfo::decode_account_info_strict("user\nhost", &account));
    CHECK(!cp0::osinfo::decode_account_info_strict("user", &account));
    CHECK(!cp0::osinfo::decode_account_info_strict("user\nhost\njunk", &account));
    CHECK(!cp0::osinfo::decode_account_info_strict("user\nhost", nullptr));
}

TEST_CASE("test_account_payload_compatibility")
{
    cp0_account_info_t source{};
    std::strcpy(source.user, "operator");
    std::strcpy(source.hostname, "cardputer-zero");
    CHECK(cp0::osinfo::encode_account_info(source) == "operator\ncardputer-zero");

    cp0_account_info_t decoded{};
    std::memset(&decoded, 0x7f, sizeof(decoded));
    cp0::osinfo::decode_account_info("operator", &decoded);
    CHECK(std::strcmp(decoded.user, "operator") == 0);
    CHECK(decoded.hostname[0] == '\0');
    cp0::osinfo::decode_account_info("ignored", nullptr);
}

TEST_CASE("test_network_list_payload_order")
{
    cp0_netif_info_t entries[2]{};
    std::strcpy(entries[0].iface, "eth0");
    std::strcpy(entries[0].ipv4, "192.0.2.4");
    std::strcpy(entries[0].netmask, "255.255.255.0");
    entries[0].is_up = 1;
    std::strcpy(entries[1].iface, "wlan0");
    entries[1].is_up = 0;

    CHECK(cp0::osinfo::encode_network_list(entries, 2) ==
          "eth0\t192.0.2.4\t255.255.255.0\t1\n"
          "wlan0\t\t\t0\n");
    CHECK(cp0::osinfo::encode_network_list(nullptr, 2).empty());
    CHECK(cp0::osinfo::encode_network_list(entries, 0).empty());
}

TEST_CASE("test_local_time_payload_order")
{
    std::tm value{};
    value.tm_year = 126;
    value.tm_mon = 6;
    value.tm_mday = 22;
    value.tm_hour = 9;
    value.tm_min = 8;
    value.tm_sec = 7;
    CHECK(cp0::osinfo::encode_local_time(value) == "2026,7,22,9,8,7");
}
