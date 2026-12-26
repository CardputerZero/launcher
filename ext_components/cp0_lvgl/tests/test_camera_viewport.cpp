/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_camera_viewport.hpp"

#include <climits>

using cp0_camera::CropRectangle;
using cp0_camera::Viewport;

TEST_CASE("camera viewport zoom pan and crop")
{
    Viewport viewport;
    CHECK(viewport.zoom_percent() == 100);
    CHECK(viewport.view_x_percent() == 50);
    CHECK(viewport.view_y_percent() == 50);
    CHECK(viewport.status_text() == "ZOOM 100 50 50\n");

    const CropRectangle bounds{10, 20, 1000, 800};
    CropRectangle crop = viewport.crop(bounds);
    CHECK((crop.x == 10 && crop.y == 20 && crop.width == 1000 && crop.height == 800));

    viewport.pan(2, -2);
    CHECK(viewport.view_x_percent() == 50);
    CHECK(viewport.view_y_percent() == 50);

    viewport.zoom_in();
    CHECK(viewport.zoom_percent() == 250);
    crop = viewport.crop(bounds);
    CHECK((crop.x == 310 && crop.y == 260 && crop.width == 400 && crop.height == 320));

    viewport.pan(INT_MAX, INT_MIN);
    CHECK(viewport.view_x_percent() == 100);
    CHECK(viewport.view_y_percent() == 0);
    crop = viewport.crop(bounds);
    CHECK((crop.x == 610 && crop.y == 20));

    viewport.zoom_in();
    CHECK(viewport.zoom_percent() == 500);
    crop = viewport.crop(bounds);
    CHECK((crop.x == 810 && crop.y == 20 && crop.width == 200 && crop.height == 160));

    viewport.zoom_out();
    CHECK(viewport.zoom_percent() == 250);
    CHECK(viewport.view_x_percent() == 100);
    CHECK(viewport.view_y_percent() == 0);
    viewport.zoom_out();
    CHECK(viewport.zoom_percent() == 100);
    CHECK(viewport.view_x_percent() == 50);
    CHECK(viewport.view_y_percent() == 50);

    const CropRectangle invalid{3, 4, 0, -1};
    crop = viewport.crop(invalid);
    CHECK((crop.x == 3 && crop.y == 4 && crop.width == 0 && crop.height == -1));

    viewport.zoom_in();
    crop = viewport.crop({0, 0, INT_MAX, INT_MAX});
    CHECK(crop.width == INT_MAX * 2LL / 5);
    CHECK(crop.x == (INT_MAX - crop.width) / 2);
}
