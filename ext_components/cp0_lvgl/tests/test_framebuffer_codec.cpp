/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_framebuffer_codec.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace {

using cp0::framebuffer::Layout;

std::vector<uint8_t> pixels(const std::vector<uint8_t> &ppm)
{
    const std::string header = "P6\n2 1\n255\n";
    REQUIRE(ppm.size() >= header.size());
    REQUIRE(std::string(ppm.begin(), ppm.begin() + header.size()) == header);
    return {ppm.begin() + header.size(), ppm.end()};
}

TEST_CASE("rgb565 framebuffer with virtual offset")
{
    const std::vector<uint8_t> framebuffer = {
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0x00, 0xf8, 0xe0, 0x07, 0, 0,
    };
    const Layout layout {2, 1, 1, 1, 16, 8, {}, {}, {}};
    std::vector<uint8_t> ppm;
    std::string error;
    CHECK(cp0::framebuffer::encode_ppm(framebuffer.data(), framebuffer.size(), layout,
                                       ppm, error));
    CHECK((pixels(ppm) == std::vector<uint8_t> {255, 0, 0, 0, 255, 0}));
    CHECK(error.empty());
}

TEST_CASE("32-bit channel layout")
{
    const std::vector<uint8_t> framebuffer = {
        0x00, 0x00, 0xff, 0x00,
        0xff, 0x00, 0x00, 0x00,
    };
    const Layout layout {2, 1, 0, 0, 32, 8, {16, 8}, {8, 8}, {0, 8}};
    std::vector<uint8_t> ppm;
    std::string error;
    CHECK(cp0::framebuffer::encode_ppm(framebuffer.data(), framebuffer.size(), layout,
                                       ppm, error));
    CHECK((pixels(ppm) == std::vector<uint8_t> {255, 0, 0, 0, 0, 255}));
}

TEST_CASE("rejects invalid layout and bounds")
{
    const std::vector<uint8_t> framebuffer(8);
    std::vector<uint8_t> ppm {1, 2, 3};
    std::string error;

    CHECK_FALSE(cp0::framebuffer::encode_ppm(framebuffer.data(), framebuffer.size(),
                                             Layout {0, 1, 0, 0, 16, 8, {}, {}, {}},
                                             ppm, error));
    CHECK(ppm.empty());
    CHECK(error == "unsupported framebuffer format");

    CHECK_FALSE(cp0::framebuffer::encode_ppm(framebuffer.data(), framebuffer.size(),
                                             Layout {2, 1, 1, 0, 16, 4, {}, {}, {}},
                                             ppm, error));
    CHECK(error == "framebuffer bounds mismatch");

    CHECK_FALSE(cp0::framebuffer::encode_ppm(framebuffer.data(), framebuffer.size(),
                                             Layout {2, 1, 0, 2, 16, 4, {}, {}, {}},
                                             ppm, error));
    CHECK(error == "framebuffer bounds mismatch");

    CHECK_FALSE(cp0::framebuffer::encode_ppm(
        framebuffer.data(), framebuffer.size(),
        Layout {1, UINT32_MAX, 0, UINT32_MAX, 16, 2, {}, {}, {}}, ppm, error));
    CHECK(error == "framebuffer bounds mismatch");
}

} // namespace
