/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_secret_input_model.h"

TEST_CASE("zclaw secret input model")
{
    CHECK(zclaw::secret_input_initial_text().empty());
    CHECK(zclaw::apply_secret_input("existing", "") == "existing");
    CHECK(zclaw::apply_secret_input("", "").empty());
    CHECK(zclaw::apply_secret_input("existing", "replacement") == "replacement");
}
