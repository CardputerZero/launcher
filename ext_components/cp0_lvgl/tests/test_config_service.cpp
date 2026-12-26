/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_config_json.h"
#include "cp0_config_service.hpp"

#include <climits>
#include <stdexcept>
#include <string>

namespace {

std::pair<int, std::string> call(cp0cfg::ConfigService &service,
                                 cp0cfg::ConfigService::Arguments arguments)
{
    std::pair<int, std::string> result{-99, "missing callback"};
    service.api_call(std::move(arguments), [&](int code, std::string data) {
        result = {code, std::move(data)};
    });
    return result;
}

} // namespace

TEST_CASE("config service")
{
    CHECK(cp0cfg::parse_legacy_integer("", 7) == 7);
    CHECK(cp0cfg::parse_legacy_integer("garbage", 7) == 0);
    CHECK(cp0cfg::parse_legacy_integer("12tail", 7) == 12);
    CHECK(cp0cfg::parse_legacy_integer(" \t+12tail", 7) == 12);
    CHECK(cp0cfg::parse_legacy_integer("999999999999999999999", 0) == INT_MAX);
    CHECK(cp0cfg::parse_legacy_integer("-999999999999999999999", 0) == INT_MIN);

    cp0cfg::Entries persisted{{"count", "4"}, {"empty", ""}};
    cp0cfg::Entries saved;
    int save_result = 0;
    cp0cfg::ConfigService service(
        [&](cp0cfg::Entries &entries) {
            entries = persisted;
            return true;
        },
        [&](const cp0cfg::Entries &entries) {
            saved = entries;
            return save_result;
        });

    CHECK(call(service, {"GetInt", "count", "9"}) == std::make_pair(0, std::string("4")));
    CHECK(call(service, {"GetInt", "missing", "9"}) == std::make_pair(0, std::string("9")));
    CHECK(call(service, {"GetInt", "empty", "9"}) == std::make_pair(0, std::string("0")));
    CHECK(call(service, {"SetInt", "count", "17junk"}).first == 0);
    CHECK(call(service, {"SetStr", "label", "hello"}).first == 0);
    CHECK(call(service, {"GetStr", "label", "fallback"}).second == "hello");
    bool reentered = false;
    service.api_call({"GetStr", "label", "fallback"}, [&](int code, std::string) {
        CHECK(code == 0);
        reentered = call(service, {"GetInt", "count", "0"}).second == "17";
    });
    CHECK(reentered);
    CHECK(call(service, {"Save"}) == std::make_pair(0, std::string("ok")));
    CHECK(saved.size() == 3);
    CHECK(saved[0] == std::make_pair(std::string("count"), std::string("17")));
    CHECK(call(service, {"SetInt", "extport_usb", "1"}).first == 0);
    CHECK(call(service, {"SetInt", "extport_5vout", "0"}).first == 0);
    CHECK(call(service, {"Save"}) == std::make_pair(0, std::string("ok")));
    CHECK(saved.size() == 5);
    CHECK(saved[0] == std::make_pair(std::string("count"), std::string("17")));
    CHECK(saved[2] == std::make_pair(std::string("label"), std::string("hello")));
    CHECK(saved[3] == std::make_pair(std::string("extport_usb"), std::string("1")));
    CHECK(saved[4] == std::make_pair(std::string("extport_5vout"), std::string("0")));

    save_result = -1;
    CHECK(call(service, {"Save"}) == std::make_pair(-1, std::string("save failed")));
    CHECK(call(service, {"SetManyAndSave", "ssh_host", "new", "ssh_port", "2222"}) ==
           std::make_pair(-1, std::string("save failed")));
    CHECK(call(service, {"GetStr", "ssh_host", "old"}).second == "old");
    save_result = 0;
    CHECK(call(service, {"SetManyAndSave", "ssh_host", "new", "ssh_port", "2222"}) ==
           std::make_pair(0, std::string("ok")));
    CHECK(call(service, {"GetStr", "ssh_host", "old"}).second == "new");
    CHECK(call(service, {"GetStr", "ssh_port", "22"}).second == "2222");
    CHECK(call(service, {"SetManyAndSave", "missing-value"}).first == -1);
    CHECK(call(service, {"SetManyAndSave", "", "bad"}).first == -1);
    CHECK(call(service, {}).first == -1);
    CHECK(call(service, {"Unknown"}).first == -1);

    persisted = {{"reloaded", "yes"}};
    CHECK(call(service, {"Init"}).first == 0);
    CHECK(call(service, {"Init"}).first == 0);
    CHECK(call(service, {"GetStr", "reloaded", "no"}).second == "yes");
    CHECK(call(service, {"GetStr", "label", "gone"}).second == "gone");

    bool load_ok = false;
    persisted = {{"must", "survive"}};
    CHECK(call(service, {"Init"}).first == 0);
    cp0cfg::ConfigService *transactional_ptr = nullptr;
    cp0cfg::ConfigService transactional(
        [&](cp0cfg::Entries &entries) {
            if (!load_ok) return false;
            if (transactional_ptr == nullptr) {
                CHECK(transactional_ptr != nullptr);
                return false;
            }
            CHECK(call(*transactional_ptr, {"GetStr", "retained", "no"}).second == "yes");
            entries = {{"replacement", "yes"}};
            return true;
        },
        [&](const cp0cfg::Entries &) {
            if (transactional_ptr == nullptr) {
                CHECK(transactional_ptr != nullptr);
                return -1;
            }
            CHECK(call(*transactional_ptr, {"GetStr", "replacement", "missing"}).second == "yes");
            return 0;
        });
    transactional_ptr = &transactional;
    CHECK(call(transactional, {"SetStr", "retained", "yes"}).first == 0);
    CHECK(call(transactional, {"Init"}) ==
           std::make_pair(-1, std::string("load failed")));
    CHECK(call(transactional, {"GetStr", "retained", "no"}).second == "yes");
    load_ok = true;
    CHECK(call(transactional, {"Init"}).first == 0);
    CHECK(call(transactional, {"GetStr", "replacement", "no"}).second == "yes");
    CHECK(call(transactional, {"Save"}).first == 0);

    cp0cfg::ConfigService throwing(
        [](cp0cfg::Entries &) -> bool { throw std::runtime_error("load"); },
        [](const cp0cfg::Entries &) -> int { throw std::runtime_error("save"); });
    CHECK(call(throwing, {"Init"}).first == -1);
    CHECK(call(throwing, {"Save"}).first == -1);
    throwing.api_call({"GetStr", "missing", "ok"},
                      [](int, std::string) { throw std::runtime_error("callback"); });
    save_result = 0;
    CHECK(call(service, {"Save"}).first == 0);
    CHECK(saved == persisted);

    const std::string oversized_value(300, 'v');
    CHECK(call(service, {"SetStr", "bounded", oversized_value}).first == 0);
    CHECK(call(service, {"GetStr", "bounded", ""}).second == std::string(255, 'v'));

    cp0cfg::Entries parsed{{"unchanged", "value"}};
    CHECK(!cp0cfg::from_json("{\"valid\": 1} trailing", parsed));
    CHECK(parsed == cp0cfg::Entries({{"unchanged", "value"}}));
    CHECK(!cp0cfg::from_json("{\"valid\": 1, \"broken\":", parsed));
    CHECK(parsed == cp0cfg::Entries({{"unchanged", "value"}}));
    CHECK(cp0cfg::from_json("{\"nested\": {\"value\": \"ok\"}}\n", parsed));
    CHECK(parsed == cp0cfg::Entries({{"nested.value", "ok"}}));

    const cp0cfg::Entries unchanged{{"unchanged", "value"}};
    const char *invalid_json[] = {
        "{\"n\": 01}",
        "{\"n\": 12tail}",
        "{\"n\": 9223372036854775808}",
        "{\"n\": -9223372036854775809}",
        "{\"n\": 1.}",
        "{\"n\": 1e}",
        "{\"s\": \"bad\\q\"}",
        "{\"s\": \"bad\\u12x4\"}",
        "{\"s\": \"bad\\ud800\"}",
        "{\"a\": [true false]}",
        "{\"a\": [1,]}",
    };
    for (const char *json : invalid_json) {
        parsed = unchanged;
        CHECK(!cp0cfg::from_json(json, parsed));
        CHECK(parsed == unchanged);
    }

    CHECK(!cp0cfg::looks_numeric("9223372036854775808"));
    CHECK(!cp0cfg::looks_numeric("12tail"));
    CHECK(cp0cfg::looks_numeric("-9223372036854775808"));
    CHECK(!cp0cfg::looks_numeric("007"));

    const cp0cfg::Entries round_trip{
        {"identity.leading_zero", "007"},
        {"identity.text", std::string("line one\nline two") + '\x01'},
        {"limits.maximum", "9223372036854775807"},
        {"limits.minimum", "-9223372036854775808"},
    };
    const std::string encoded = cp0cfg::to_json(round_trip);
    cp0cfg::Entries decoded;
    CHECK(cp0cfg::from_json(encoded, decoded));
    CHECK(decoded == round_trip);
    CHECK(cp0cfg::to_json(decoded) == encoded);
    CHECK(encoded.find("\\u0001") != std::string::npos);

    CHECK(cp0cfg::from_json("{\"unicode\": \"\\u4f60\\u597d \\ud83d\\ude00\"}", decoded));
    CHECK(decoded == cp0cfg::Entries({{"unicode", "\xe4\xbd\xa0\xe5\xa5\xbd \xf0\x9f\x98\x80"}}));

    persisted = {{"external_keyboard", "1"}};
    CHECK(call(service, {"Init"}).first == 0);
    CHECK(call(service, {"GetStr", "external_keyboard", "0"}).second == "1");
    save_result = -1;
    CHECK(call(service, {"SetManyAndSave", "external_keyboard", "0"}).first == -1);
    CHECK(call(service, {"GetStr", "external_keyboard", "0"}).second == "1");
    save_result = 0;
    CHECK(call(service, {"SetManyAndSave", "external_keyboard", "0"}).first == 0);
    CHECK(call(service, {"GetStr", "external_keyboard", "0"}).second == "0");
    persisted = {{"external_keyboard", "1abc"}};
    CHECK(call(service, {"Init"}).first == 0);
    CHECK(call(service, {"GetStr", "external_keyboard", "0"}).second == "1abc");
}
