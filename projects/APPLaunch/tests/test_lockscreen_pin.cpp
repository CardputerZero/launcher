/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/model/lockscreen_pin.hpp"

#include <cassert>
#include <cstdint>
#include <string>

namespace {

std::string hex(const uint8_t *bytes, size_t length)
{
    return lockscreen_pin::to_hex(bytes, length);
}

} // namespace

int main()
{
    using namespace lockscreen_pin;

    assert(sha256_hex("") ==
           "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    assert(sha256_hex("abc") ==
           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    assert(sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
           "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    assert(sha256_hex("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
                      "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu") ==
           "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");

    uint8_t digest[kDigestBytes] = {};
    sha256(reinterpret_cast<const uint8_t *>("abc"), 3, digest);
    assert(hex(digest, kDigestBytes) ==
           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    assert(to_hex(nullptr, 4).empty());

    assert(valid_pin("123456"));
    assert(valid_pin("000000"));
    assert(valid_pin("999999"));
    assert(!valid_pin(""));
    assert(!valid_pin("12345"));
    assert(!valid_pin("1234567"));
    assert(!valid_pin("12345a"));
    assert(!valid_pin("１２３４５６"));

    uint8_t salt[kSaltBytes] = {};
    for (size_t index = 0; index < kSaltBytes; ++index) salt[index] = static_cast<uint8_t>(index);

    const std::string record = make_record("123456", salt);
    assert(record.size() == 100);
    assert(record == "v1$000102030405060708090a0b0c0d0e0f$"
                    "99c90773ea9ce66a355bd6a2a6e55122c3caf5a164785c90b1d58c2d63bb8680");
    assert(record_valid(record));
    assert(verify_pin(record, "123456"));
    assert(!verify_pin(record, "123457"));
    assert(!verify_pin(record, "000000"));
    assert(!verify_pin(record, "12345"));
    assert(!verify_pin(record, ""));
    assert(!verify_pin(record, "1234567"));
    assert(make_record("12345", salt).empty());
    assert(make_record("12345a", salt).empty());
    assert(make_record("123456", nullptr).empty());

    const std::string record_zero = make_record("000000", salt);
    assert(record_zero == "v1$000102030405060708090a0b0c0d0e0f$"
                          "d44b2ceeb983a0686c0cb575501a72c8d68f12bc9a92dc1f602fe22ebfa02a90");
    assert(verify_pin(record_zero, "000000"));
    assert(!verify_pin(record_zero, "123456"));

    assert(!record_valid(""));
    assert(!record_valid("0"));
    assert(!record_valid("v2" + record.substr(2)));
    assert(!record_valid(record.substr(0, record.size() - 1)));
    assert(!record_valid(record + "0"));
    std::string upper_salt = record;
    upper_salt[3] = 'A';
    assert(!record_valid(upper_salt));
    std::string bad_salt_hex = record;
    bad_salt_hex[3] = 'g';
    assert(!record_valid(bad_salt_hex));
    std::string bad_hash_hex = record;
    bad_hash_hex[36] = 'g';
    assert(!record_valid(bad_hash_hex));
    std::string tampered = record;
    tampered[36] = tampered[36] == '0' ? '1' : '0';
    assert(record_valid(tampered));
    assert(!verify_pin(tampered, "123456"));
    assert(!verify_pin("garbage", "123456"));

    std::string created_a;
    std::string created_b;
    assert(create_record("654321", created_a));
    assert(create_record("654321", created_b));
    assert(record_valid(created_a));
    assert(record_valid(created_b));
    assert(created_a != created_b);
    assert(verify_pin(created_a, "654321"));
    assert(verify_pin(created_b, "654321"));
    assert(!verify_pin(created_a, "654322"));
    std::string untouched = "unchanged";
    assert(!create_record("65432", untouched));
    assert(untouched == "unchanged");
    return 0;
}
