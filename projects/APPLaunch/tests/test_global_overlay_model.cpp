/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/global_overlay_model.hpp"

TEST_CASE("GlobalOverlayModel show/hide and object lifecycle")
{
    GlobalOverlayModel model;
    CHECK(model.request_show());
    model.mark_created();
    CHECK((model.created() && model.visible()));
    CHECK(!model.request_show());

    model.hide();
    model.hide();
    CHECK((model.created() && !model.visible()));

    model.object_deleted();
    CHECK((!model.created() && !model.visible()));
    CHECK(model.request_show());
    model.mark_created();
    CHECK((model.created() && model.visible()));
}
