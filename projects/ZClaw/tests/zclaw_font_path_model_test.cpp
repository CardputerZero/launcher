/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "zclaw_font_path_model.h"

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include <string>
#include <vector>

TEST_CASE("zclaw font path model selects the first existing candidate")
{
    const std::vector<std::string> existing = {"override.ttf", "second.ttf"};
    const auto path_exists = [&existing](const std::string &path) {
        for (const std::string &item : existing) {
            if (item == path)
                return true;
        }
        return false;
    };

    const std::vector<std::string> candidates = {
        "missing.ttf", "second.ttf", "later.ttf"
    };
    CHECK(zclaw::select_font_path("override.ttf", candidates, path_exists) ==
          "override.ttf");
    CHECK(zclaw::select_font_path("missing-override.ttf", candidates,
                                  path_exists) == "second.ttf");
    CHECK(zclaw::select_font_path("", candidates, path_exists) ==
          "second.ttf");
    CHECK(zclaw::select_font_path("", {"", "missing.ttf"}, path_exists)
              .empty());
    CHECK(zclaw::select_font_path("override.ttf", candidates, {}).empty());
}
