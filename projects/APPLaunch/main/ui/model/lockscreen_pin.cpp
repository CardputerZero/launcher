/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "lockscreen_pin.hpp"

#include <array>
#include <cstring>
#include <random>
#include <string>
#include <string_view>
#include <utility>

namespace lockscreen_pin {
namespace {

constexpr std::array<uint32_t, 64> kRoundConstants = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

constexpr std::array<uint32_t, 8> kInitialHash = {
    0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
};

constexpr const char *kRecordPrefix = "v1$";
constexpr std::size_t kSaltHexLength = kSaltBytes * 2;
constexpr std::size_t kDigestHexLength = kDigestBytes * 2;
constexpr std::size_t kRecordLength = 3 + kSaltHexLength + 1 + kDigestHexLength;

uint32_t rotate_right(uint32_t value, unsigned bits)
{
    return (value >> bits) | (value << (32u - bits));
}

void transform_block(std::array<uint32_t, 8> &hash, const uint8_t *block)
{
    uint32_t words[64];
    for (int index = 0; index < 16; ++index) {
        const std::size_t offset = static_cast<std::size_t>(index) * 4u;
        words[index] = (static_cast<uint32_t>(block[offset]) << 24) |
                       (static_cast<uint32_t>(block[offset + 1]) << 16) |
                       (static_cast<uint32_t>(block[offset + 2]) << 8) |
                       static_cast<uint32_t>(block[offset + 3]);
    }
    for (int index = 16; index < 64; ++index) {
        const uint32_t w15 = words[index - 15];
        const uint32_t w2 = words[index - 2];
        const uint32_t s0 = rotate_right(w15, 7) ^ rotate_right(w15, 18) ^ (w15 >> 3);
        const uint32_t s1 = rotate_right(w2, 17) ^ rotate_right(w2, 19) ^ (w2 >> 10);
        words[index] = words[index - 16] + s0 + words[index - 7] + s1;
    }

    uint32_t a = hash[0];
    uint32_t b = hash[1];
    uint32_t c = hash[2];
    uint32_t d = hash[3];
    uint32_t e = hash[4];
    uint32_t f = hash[5];
    uint32_t g = hash[6];
    uint32_t h = hash[7];

    for (int index = 0; index < 64; ++index) {
        const uint32_t s1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        const uint32_t ch = (e & f) ^ (~e & g);
        const uint32_t temp1 = h + s1 + ch + kRoundConstants[static_cast<std::size_t>(index)] + words[index];
        const uint32_t s0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t temp2 = s0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    hash[0] += a;
    hash[1] += b;
    hash[2] += c;
    hash[3] += d;
    hash[4] += e;
    hash[5] += f;
    hash[6] += g;
    hash[7] += h;
}

int hex_value(char character)
{
    if (character >= '0' && character <= '9') return character - '0';
    if (character >= 'a' && character <= 'f') return character - 'a' + 10;
    return -1;
}

bool parse_hex(std::string_view text, uint8_t *out, std::size_t length)
{
    if (text.size() != length * 2 || !out) return false;
    for (std::size_t index = 0; index < length; ++index) {
        const int high = hex_value(text[index * 2]);
        const int low = hex_value(text[index * 2 + 1]);
        if (high < 0 || low < 0) return false;
        out[index] = static_cast<uint8_t>((high << 4) | low);
    }
    return true;
}

bool parse_record(const std::string &record, uint8_t *salt, uint8_t *digest)
{
    if (record.size() != kRecordLength) return false;
    if (record.compare(0, 3, kRecordPrefix) != 0) return false;
    if (record[3 + kSaltHexLength] != '$') return false;
    const std::string_view view(record);
    const std::string_view salt_text = view.substr(3, kSaltHexLength);
    const std::string_view digest_text = view.substr(4 + kSaltHexLength, kDigestHexLength);
    std::array<uint8_t, kSaltBytes> parsed_salt{};
    std::array<uint8_t, kDigestBytes> parsed_digest{};
    if (!parse_hex(salt_text, parsed_salt.data(), kSaltBytes)) return false;
    if (!parse_hex(digest_text, parsed_digest.data(), kDigestBytes)) return false;
    if (salt) std::memcpy(salt, parsed_salt.data(), kSaltBytes);
    if (digest) std::memcpy(digest, parsed_digest.data(), kDigestBytes);
    return true;
}

void digest_record(const std::string &pin, const uint8_t *salt, uint8_t out[kDigestBytes])
{
    uint8_t input[kSaltBytes + kPinLength];
    std::memcpy(input, salt, kSaltBytes);
    std::memcpy(input + kSaltBytes, pin.data(), kPinLength);
    sha256(input, sizeof(input), out);
    volatile uint8_t *bytes = input;
    for (std::size_t index = 0; index < sizeof(input); ++index) bytes[index] = 0;
}

} // namespace

void sha256(const uint8_t *data, std::size_t length, uint8_t out[kDigestBytes])
{
    if (!out) return;
    std::array<uint32_t, 8> hash = kInitialHash;
    std::size_t offset = 0;
    while (length - offset >= 64) {
        transform_block(hash, data + offset);
        offset += 64;
    }
    const std::size_t remaining = length - offset;
    uint8_t block[64] = {};
    if (remaining > 0 && data) std::memcpy(block, data + offset, remaining);
    block[remaining] = 0x80;
    if (remaining >= 56) {
        transform_block(hash, block);
        std::memset(block, 0, sizeof(block));
    }
    const uint64_t bit_length = static_cast<uint64_t>(length) * 8u;
    for (int index = 0; index < 8; ++index)
        block[63 - index] = static_cast<uint8_t>(bit_length >> (index * 8));
    transform_block(hash, block);
    for (std::size_t index = 0; index < hash.size(); ++index) {
        out[index * 4] = static_cast<uint8_t>(hash[index] >> 24);
        out[index * 4 + 1] = static_cast<uint8_t>(hash[index] >> 16);
        out[index * 4 + 2] = static_cast<uint8_t>(hash[index] >> 8);
        out[index * 4 + 3] = static_cast<uint8_t>(hash[index]);
    }
}

std::string to_hex(const uint8_t *bytes, std::size_t length)
{
    static constexpr char kHexDigits[] = "0123456789abcdef";
    std::string text;
    if (!bytes) return text;
    text.reserve(length * 2);
    for (std::size_t index = 0; index < length; ++index) {
        text.push_back(kHexDigits[bytes[index] >> 4]);
        text.push_back(kHexDigits[bytes[index] & 0x0f]);
    }
    return text;
}

std::string sha256_hex(std::string_view text)
{
    uint8_t digest[kDigestBytes] = {};
    sha256(reinterpret_cast<const uint8_t *>(text.data()), text.size(), digest);
    return to_hex(digest, sizeof(digest));
}

bool valid_pin(const std::string &pin)
{
    if (pin.size() != kPinLength) return false;
    for (char character : pin) {
        if (character < '0' || character > '9') return false;
    }
    return true;
}

std::string make_record(const std::string &pin, const uint8_t *salt)
{
    if (!valid_pin(pin) || !salt) return {};
    uint8_t digest[kDigestBytes] = {};
    digest_record(pin, salt, digest);
    std::string record = kRecordPrefix;
    record += to_hex(salt, kSaltBytes);
    record.push_back('$');
    record += to_hex(digest, sizeof(digest));
    return record;
}

bool create_record(const std::string &pin, std::string &out_record)
{
    if (!valid_pin(pin)) return false;
    try {
        std::random_device source;
        if (source.entropy() == 0) return false;
        uint8_t salt[kSaltBytes] = {};
        bool any_nonzero = false;
        for (std::size_t offset = 0; offset < sizeof(salt); offset += 4) {
            const uint32_t value = source();
            salt[offset] = static_cast<uint8_t>(value >> 24);
            salt[offset + 1] = static_cast<uint8_t>(value >> 16);
            salt[offset + 2] = static_cast<uint8_t>(value >> 8);
            salt[offset + 3] = static_cast<uint8_t>(value);
            any_nonzero = any_nonzero || salt[offset] || salt[offset + 1] || salt[offset + 2] || salt[offset + 3];
        }
        if (!any_nonzero) return false;
        std::string record = make_record(pin, salt);
        if (record.empty()) return false;
        out_record = std::move(record);
        return true;
    } catch (...) {
        return false;
    }
}

bool record_valid(const std::string &record)
{
    return parse_record(record, nullptr, nullptr);
}

bool verify_pin(const std::string &record, const std::string &pin)
{
    if (!valid_pin(pin)) return false;
    uint8_t salt[kSaltBytes] = {};
    uint8_t expected[kDigestBytes] = {};
    if (!parse_record(record, salt, expected)) return false;
    uint8_t actual[kDigestBytes] = {};
    digest_record(pin, salt, actual);
    volatile uint8_t difference = 0;
    for (std::size_t index = 0; index < sizeof(actual); ++index) difference |= actual[index] ^ expected[index];
    return difference == 0;
}

void wipe(std::string &text)
{
    if (!text.empty()) {
        volatile char *bytes = &text[0];
        for (std::size_t index = 0; index < text.size(); ++index) bytes[index] = 0;
    }
    text.clear();
}

} // namespace lockscreen_pin
