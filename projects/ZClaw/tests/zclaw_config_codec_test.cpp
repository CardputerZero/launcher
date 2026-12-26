/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_config_codec.h"

#include <string>
#include <vector>

TEST_CASE("config field codec round-trips and validates encodings")
{
    const std::vector<std::string> values = {
        "",
        "plain",
        "field\\value\tline\nnext",
        "trailing\\",
    };
    for (const std::string &value : values)
        CHECK(zclaw::decode_config_field(zclaw::encode_config_field(value)) == value);

    CHECK(zclaw::decode_config_field("unknown\\qescape\\") == "unknownqescape\\");
    CHECK(zclaw::is_valid_config_field_encoding("slash\\\\tab\\tline\\n"));
    CHECK(!zclaw::is_valid_config_field_encoding("trailing\\"));
    CHECK(!zclaw::is_valid_config_field_encoding("unknown\\qescape"));
}

TEST_CASE("config line splitting preserves empty fields")
{
    const std::vector<std::string> empty = zclaw::split_config_line("");
    REQUIRE(empty.size() == 1);
    CHECK(empty[0].empty());

    const std::vector<std::string> fields = zclaw::split_config_line("a\t\tc\t");
    REQUIRE(fields.size() == 4);
    CHECK(fields[0] == "a");
    CHECK(fields[1].empty());
    CHECK(fields[2] == "c");
    CHECK(fields[3].empty());
}
