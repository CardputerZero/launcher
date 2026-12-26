/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_display_screenshot_contract.hpp"

#include <limits>
#include <string>

TEST_CASE("display dimensions")
{
    CHECK(cp0_display_dimension_or_default(nullptr, 320) == 320);
    CHECK(cp0_display_dimension_or_default("", 320) == 320);
    CHECK(cp0_display_dimension_or_default("1", 320) == 1);
    CHECK(cp0_display_dimension_or_default("16384", 320) == 16384);
    CHECK(cp0_display_dimension_or_default("0", 320) == 320);
    CHECK(cp0_display_dimension_or_default("-1", 320) == 320);
    CHECK(cp0_display_dimension_or_default("16385", 320) == 320);
    CHECK(cp0_display_dimension_or_default("320junk", 170) == 170);
    CHECK(cp0_display_dimension_or_default("999999999999999999", 170) == 170);
}

TEST_CASE("display screenshot request and output path")
{
    cp0::screenshot::Request request;
    CHECK(!cp0::screenshot::parse_request({}, request));
    CHECK(!cp0::screenshot::parse_request({"Save"}, request));
    CHECK(!cp0::screenshot::parse_request({"Save", ""}, request));
    CHECK(!cp0::screenshot::parse_request({"Save", "/tmp", "junk"}, request));
    CHECK(!cp0::screenshot::parse_request({"Other", "/tmp"}, request));
    CHECK(cp0::screenshot::parse_request({"Save", "/tmp/screens"}, request));
    CHECK(request.directory == "/tmp/screens");
    CHECK(!cp0::screenshot::parse_request({"Save", std::string(512, 'x')}, request));

    const cp0::screenshot::Timestamp timestamp{2026, 7, 22, 9, 8, 7};
    std::string path;
    CHECK(cp0::screenshot::make_output_path("/tmp/screens", timestamp, false, path));
    CHECK(path == "/tmp/screens/scr_20260722_090807.bmp");
    CHECK(cp0::screenshot::make_output_path("/tmp/screens", timestamp, true, path));
    CHECK(path == "/tmp/screens/scr_20260722_090807_sdl.bmp");
    CHECK(!cp0::screenshot::make_output_path("", timestamp, false, path));
    CHECK(!cp0::screenshot::make_output_path("/tmp", {2026, 13, 1, 0, 0, 0}, false, path));
    CHECK(!cp0::screenshot::make_output_path(std::string(500, 'x'), timestamp, false, path));
}

TEST_CASE("display screenshot framebuffer layout")
{
    cp0::screenshot::FramebufferLayout layout;
    CHECK(cp0::screenshot::framebuffer_layout(320, 170, 16, 640, layout));
    CHECK(layout.mapped_size == 108800);
    CHECK(layout.bmp_row_size == 960);
    CHECK(layout.bmp_image_size == 163200);
    CHECK(layout.bmp_file_size == 163254);

    CHECK(cp0::screenshot::framebuffer_layout(1, 1, 32, 4, layout));
    CHECK((layout.mapped_size == 4 && layout.bmp_row_size == 4));
    CHECK(!cp0::screenshot::framebuffer_layout(0, 170, 16, 640, layout));
    CHECK(!cp0::screenshot::framebuffer_layout(320, -1, 16, 640, layout));
    CHECK(!cp0::screenshot::framebuffer_layout(320, 170, 24, 960, layout));
    CHECK(!cp0::screenshot::framebuffer_layout(320, 170, 16, 639, layout));
    CHECK(!cp0::screenshot::framebuffer_layout(16385, 1, 32, 65540, layout));
    CHECK(!cp0::screenshot::valid_dimensions(1, 0));
    CHECK(cp0::screenshot::valid_dimensions(16384, 16384));
}
