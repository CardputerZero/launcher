/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_path_model.h"

TEST_CASE("select_home_directory prefers environment home then account home")
{
    CHECK(zclaw::select_home_directory("/env/home", "/account/home") ==
          "/env/home");
    CHECK(zclaw::select_home_directory("", "/account/home") == "/account/home");
    CHECK(zclaw::select_home_directory("", "") == ".");
}

TEST_CASE("make_zclaw_paths derives zeroclaw paths from home")
{
    zclaw::ZClawPaths paths = zclaw::make_zclaw_paths("/home/test");
    CHECK(paths.home == "/home/test");
    CHECK(paths.zeroclaw_directory == "/home/test/.zeroclaw");
    CHECK(paths.providers_config ==
          "/home/test/.zeroclaw/zclaw_providers.tsv");
    CHECK(paths.ui_config == "/home/test/.zeroclaw/zclaw_ui.tsv");
    CHECK(paths.zeroclaw_config == "/home/test/.zeroclaw/config.toml");
    CHECK(paths.zeroclaw_binary == "/home/test/.zeroclaw/bin/zeroclaw");

    paths = zclaw::make_zclaw_paths("/home/test/");
    CHECK(paths.zeroclaw_directory == "/home/test/.zeroclaw");
    paths = zclaw::make_zclaw_paths("/");
    CHECK(paths.zeroclaw_directory == "/.zeroclaw");
    paths = zclaw::make_zclaw_paths("");
    CHECK(paths.home == ".");
    CHECK(paths.zeroclaw_directory == "./.zeroclaw");
}
