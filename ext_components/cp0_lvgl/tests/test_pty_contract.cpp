/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_pty_contract.hpp"

#include <cstdint>
#include <limits>

TEST_CASE("cp0 pty contract")
{
    using cp0::pty::Command;
    using cp0::pty::parse_request;

    auto open = parse_request({"Open", "bash", "120", "40", "bash", "-i"});
    CHECK((open.ok && open.request.command == Command::open));
    CHECK((open.request.executable == "bash" && open.request.columns == 120 && open.request.rows == 40));
    CHECK((open.request.argv.size() == 2 && open.request.argv[0] == "bash" && open.request.argv[1] == "-i"));

    auto defaults = parse_request({"Open", "sh"});
    CHECK((defaults.ok && defaults.request.columns == 80 && defaults.request.rows == 24));
    auto maximum_dimensions = parse_request({"Open", "sh", "65535", "65535"});
    CHECK((maximum_dimensions.ok && maximum_dimensions.request.columns == 65535 &&
           maximum_dimensions.request.rows == 65535));
    CHECK(!parse_request({"Open", "sh", "0", "24"}).ok);
    CHECK(!parse_request({"Open", "sh", "70000", "24"}).ok);
    CHECK(!parse_request({"Open", "sh", "+80", "24"}).ok);
    CHECK(!parse_request({"Open", ""}).ok);

    auto read = parse_request({"Read", "42"});
    CHECK((read.ok && read.request.command == Command::read && read.request.handle == 42));
    CHECK(read.request.max_read == 4096);
    CHECK(parse_request({"Read", "42", "1048576"}).ok);
    CHECK(!parse_request({"Read", "42", "0"}).ok);
    CHECK(!parse_request({"Read", "42", "1048577"}).ok);
    CHECK(!parse_request({"Read", "42", "1048576junk"}).ok);
    CHECK(!parse_request({"Read", "-1"}).ok);
    CHECK(!parse_request({"Read", "0x2a"}).ok);

    auto write = parse_request({"Write", "42", std::string("a\0b", 3)});
    CHECK((write.ok && write.request.command == Command::write && write.request.data.size() == 3));
    CHECK(!parse_request({"Write", "42"}).ok);

    auto resize = parse_request({"Resize", "42", "100", "30"});
    CHECK((resize.ok && resize.request.command == Command::resize));
    CHECK((resize.request.columns == 100 && resize.request.rows == 30));
    CHECK(!parse_request({"Resize", "42", "100", "bad"}).ok);

    CHECK(parse_request({"CheckChild", "42"}).request.command == Command::check_child);
    CHECK(parse_request({"Close", "42"}).request.command == Command::close);
    CHECK((!parse_request({}).ok && !parse_request({"Bogus"}).ok));

    const std::uint64_t largest = std::numeric_limits<std::uint64_t>::max();
    const std::string encoded = cp0::pty::encode_handle(largest);
    std::uint64_t decoded = 0;
    CHECK((cp0::pty::decode_handle(encoded, decoded) && decoded == largest));
    CHECK(cp0::pty::encode_handle(0).empty());
    CHECK(!cp0::pty::decode_handle("18446744073709551616", decoded));
    CHECK(decoded == 0);
    CHECK(!cp0::pty::decode_handle("42 ", decoded));
}
