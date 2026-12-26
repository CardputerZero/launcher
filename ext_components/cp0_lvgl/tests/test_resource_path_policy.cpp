/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_resource_path_policy.hpp"

TEST_CASE("resource path policy classifies and normalizes resource paths")
{
    using cp0::filesystem::ResourceKind;
    using cp0::filesystem::classify_resource;

    CHECK(classify_resource("icon.PNG") == ResourceKind::image);
    CHECK(classify_resource("photo.JpEg") == ResourceKind::image);
    CHECK(classify_resource("share/audio/chime.OGG") == ResourceKind::audio);
    CHECK(classify_resource("font.otf") == ResourceKind::font);
    CHECK(classify_resource("dir.with.dot/file") == ResourceKind::none);
    CHECK(classify_resource("file.") == ResourceKind::none);

    CHECK(cp0::filesystem::has_lvgl_drive("A:/share/images/icon.png"));
    CHECK(cp0::filesystem::has_lvgl_drive("z:value"));
    CHECK(!cp0::filesystem::has_lvgl_drive("/tmp/a.png"));

    CHECK(cp0::filesystem::strip_app_root_prefix(
              "/usr/share/APPLaunch/share/images/icon.png") == "share/images/icon.png");
    CHECK(cp0::filesystem::strip_app_root_prefix("APPLaunch/share/font/a.ttf") ==
          "share/font/a.ttf");
    CHECK(cp0::filesystem::strip_app_root_prefix("other/a.ttf") == "other/a.ttf");

    CHECK(cp0::filesystem::has_parent_component("../icon.png"));
    CHECK(cp0::filesystem::has_parent_component("share/images/../icon.png"));
    CHECK(cp0::filesystem::has_parent_component("share\\..\\icon.png"));
    CHECK(!cp0::filesystem::has_parent_component("share/images/.../icon.png"));
}
