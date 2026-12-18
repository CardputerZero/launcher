/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace lockscreen_pin {

inline constexpr const char *kConfigKey = "lockscreen_pin";
inline constexpr std::size_t kPinLength = 6;
inline constexpr std::size_t kSaltBytes = 16;
inline constexpr std::size_t kDigestBytes = 32;

void sha256(const uint8_t *data, std::size_t length, uint8_t out[kDigestBytes]);
std::string sha256_hex(std::string_view text);
std::string to_hex(const uint8_t *bytes, std::size_t length);
bool valid_pin(const std::string &pin);
std::string make_record(const std::string &pin, const uint8_t *salt);
bool create_record(const std::string &pin, std::string &out_record);
bool record_valid(const std::string &record);
bool verify_pin(const std::string &record, const std::string &pin);
void wipe(std::string &text);

} // namespace lockscreen_pin
