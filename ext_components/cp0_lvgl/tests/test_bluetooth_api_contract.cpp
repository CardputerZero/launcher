/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_bluetooth_api_contract.hpp"

#include <stdexcept>

TEST_CASE("bluetooth request parsing: reset, rfkill, status, power and discoverable")
{
    cp0::bluetooth::Request request;
    CHECK(cp0::bluetooth::parse_request({"BtReset"}, request));
    CHECK(request.command == cp0::bluetooth::Command::Reset);
    CHECK(!cp0::bluetooth::parse_request({"BtReset", "1"}, request));
    CHECK(cp0::bluetooth::parse_request({"BtRfkillStatus"}, request));
    CHECK(request.command == cp0::bluetooth::Command::RfkillStatus);
    CHECK(!cp0::bluetooth::parse_request({"BtRfkillStatus", "1"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtRfkillStatus", "bluetooth"}, request));
    CHECK(cp0::bluetooth::parse_request({"BtRfkillUnblock"}, request));
    CHECK(request.command == cp0::bluetooth::Command::RfkillUnblock);
    CHECK(!cp0::bluetooth::parse_request({"BtRfkillUnblock", "bluetooth"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtRfkillUnblock", "1"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtRfkillUnblock", ""}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtRfkillUnblock", "wlan"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtRfkillUnblock", "bluetooth", "extra"}, request));
    CHECK(cp0::bluetooth::parse_request({"BtStatus"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtStatus", "junk"}, request));
    CHECK(cp0::bluetooth::parse_request({"BtPower", "0"}, request));
    CHECK(request.value == 0);
    CHECK(cp0::bluetooth::parse_request({"BtDiscoverable", "1"}, request));
    CHECK(request.value == 1);
    CHECK(!cp0::bluetooth::parse_request({"BtPower"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtPower", "junk"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtPower", "-1"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtPower", "2"}, request));
}

TEST_CASE("bluetooth request parsing: list count bounds")
{
    cp0::bluetooth::Request request;
    CHECK(cp0::bluetooth::parse_request({"BtScan"}, request));
    CHECK(request.max_count == 16);
    CHECK(cp0::bluetooth::parse_request({"BtList", "1"}, request));
    CHECK(request.max_count == 1);
    CHECK(cp0::bluetooth::parse_request({"BtConnectedList", "16"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtScan", "0"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtScan", "-1"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtScan", "17"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtScan", "999999999999"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtScan", "2junk"}, request));
}

TEST_CASE("bluetooth request parsing: alias validation")
{
    cp0::bluetooth::Request request;
    CHECK(cp0::bluetooth::parse_request({"BtAlias", "Cardputer"}, request));
    CHECK(request.text == "Cardputer");
    CHECK(!cp0::bluetooth::parse_request({"BtAlias"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtAlias", ""}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtAlias", "bad\talias"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtAlias", std::string("bad\0alias", 9)}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtAlias", std::string(64, 'a')}, request));
    CHECK(cp0::bluetooth::parse_request({"BtAlias", std::string(63, 'a')}, request));
}

TEST_CASE("bluetooth request parsing: address commands")
{
    cp0::bluetooth::Request request;
    const char *address = "AA:bb:01:23:45:67";
    CHECK(cp0::bluetooth::parse_request({"BtPair", address}, request));
    CHECK(cp0::bluetooth::parse_request({"BtCancelPairing", address}, request));
    CHECK(cp0::bluetooth::parse_request({"BtConnect", address}, request));
    CHECK(cp0::bluetooth::parse_request({"BtDisconnect", address}, request));
    CHECK(cp0::bluetooth::parse_request({"BtRemove", address}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtPair"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtPair", "not-an-address"}, request));
    CHECK(!cp0::bluetooth::parse_request({"BtPair", address, "junk"}, request));
}

TEST_CASE("bluetooth wire field sanitization")
{
    CHECK(cp0::bluetooth::sanitize_wire_field("normal") == "normal");
    CHECK(cp0::bluetooth::sanitize_wire_field(
              std::string("name\twith\rcontrols\n\0", 20)) ==
          std::string("name with controls  ", 20));
}

TEST_CASE("bluetooth callback and backend invocation")
{
    int calls = 0;
    cp0::bluetooth::invoke_callback([&](int code, std::string data) {
        ++calls;
        CHECK((code == 3 && data == "ok"));
        throw std::runtime_error("callback");
    }, 3, "ok");
    CHECK(calls == 1);

    calls = 0;
    cp0::bluetooth::invoke_backend([&](int code, std::string data) {
        ++calls;
        CHECK((code == -1 && data == "bluetooth backend failure"));
    }, []() -> cp0::bluetooth::Reply { throw std::runtime_error("backend"); });
    CHECK(calls == 1);

    calls = 0;
    cp0::bluetooth::invoke_backend([&](int code, std::string data) {
        ++calls;
        CHECK((code == 7 && data == "done"));
    }, [] { return cp0::bluetooth::Reply{7, "done"}; });
    CHECK(calls == 1);
}
