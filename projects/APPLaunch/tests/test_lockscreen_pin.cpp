/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/lockscreen_pin.hpp"

#include <cstdint>
#include <string>

namespace {

std::string hex(const uint8_t *bytes, size_t length)
{
    return lockscreen_pin::to_hex(bytes, length);
}

} // namespace

TEST_CASE("lockscreen_pin")
{
    using namespace lockscreen_pin;

    CHECK(sha256_hex("") ==
          "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256_hex("abc") ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(sha256_hex("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
                     "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu") ==
          "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");

    uint8_t digest[kDigestBytes] = {};
    sha256(reinterpret_cast<const uint8_t *>("abc"), 3, digest);
    CHECK(hex(digest, kDigestBytes) ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(to_hex(nullptr, 4).empty());

    CHECK(valid_pin("123456"));
    CHECK(valid_pin("000000"));
    CHECK(valid_pin("999999"));
    CHECK(!valid_pin(""));
    CHECK(!valid_pin("12345"));
    CHECK(!valid_pin("1234567"));
    CHECK(!valid_pin("12345a"));
    CHECK(!valid_pin("１２３４５６"));

    uint8_t salt[kSaltBytes] = {};
    for (size_t index = 0; index < kSaltBytes; ++index) salt[index] = static_cast<uint8_t>(index);

    const std::string record = make_record("123456", salt);
    CHECK(record.size() == 100);
    CHECK(record == "v1$000102030405060708090a0b0c0d0e0f$"
                    "99c90773ea9ce66a355bd6a2a6e55122c3caf5a164785c90b1d58c2d63bb8680");
    CHECK(record_valid(record));
    CHECK(verify_pin(record, "123456"));
    CHECK(!verify_pin(record, "123457"));
    CHECK(!verify_pin(record, "000000"));
    CHECK(!verify_pin(record, "12345"));
    CHECK(!verify_pin(record, ""));
    CHECK(!verify_pin(record, "1234567"));
    CHECK(make_record("12345", salt).empty());
    CHECK(make_record("12345a", salt).empty());
    CHECK(make_record("123456", nullptr).empty());

    const std::string record_zero = make_record("000000", salt);
    CHECK(record_zero == "v1$000102030405060708090a0b0c0d0e0f$"
                         "d44b2ceeb983a0686c0cb575501a72c8d68f12bc9a92dc1f602fe22ebfa02a90");
    CHECK(verify_pin(record_zero, "000000"));
    CHECK(!verify_pin(record_zero, "123456"));

    CHECK(!record_valid(""));
    CHECK(!record_valid("0"));
    CHECK(!record_valid("v2" + record.substr(2)));
    CHECK(!record_valid(record.substr(0, record.size() - 1)));
    CHECK(!record_valid(record + "0"));
    std::string upper_salt = record;
    upper_salt[3] = 'A';
    CHECK(!record_valid(upper_salt));
    std::string bad_salt_hex = record;
    bad_salt_hex[3] = 'g';
    CHECK(!record_valid(bad_salt_hex));
    std::string bad_hash_hex = record;
    bad_hash_hex[36] = 'g';
    CHECK(!record_valid(bad_hash_hex));
    std::string tampered = record;
    tampered[36] = tampered[36] == '0' ? '1' : '0';
    CHECK(record_valid(tampered));
    CHECK(!verify_pin(tampered, "123456"));
    CHECK(!verify_pin("garbage", "123456"));

    std::string created_a;
    std::string created_b;
    CHECK(create_record("654321", created_a));
    CHECK(create_record("654321", created_b));
    CHECK(record_valid(created_a));
    CHECK(record_valid(created_b));
    CHECK(created_a != created_b);
    CHECK(verify_pin(created_a, "654321"));
    CHECK(verify_pin(created_b, "654321"));
    CHECK(!verify_pin(created_a, "654322"));
    std::string untouched = "unchanged";
    CHECK(!create_record("65432", untouched));
    CHECK(untouched == "unchanged");
}
