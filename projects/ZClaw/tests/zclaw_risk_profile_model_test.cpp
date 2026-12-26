/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_risk_profile_model.h"

TEST_CASE("zclaw risk profile model")
{
    zclaw::RiskProfileUpdate update =
        zclaw::add_default_risk_profile("[gateway]\nport = 42617");
    CHECK(update.changed);
    CHECK(update.contents ==
          "[gateway]\nport = 42617\n\n[risk_profiles.default]\n");

    const zclaw::RiskProfileUpdate unchanged =
        zclaw::add_default_risk_profile(update.contents);
    CHECK(!unchanged.changed);
    CHECK(unchanged.contents == update.contents);

    CHECK(!zclaw::add_default_risk_profile(
                "  [risk_profiles.default]  \nlevel = \"safe\"\n")
                .changed);
    CHECK(zclaw::add_default_risk_profile("[risk_profiles.default-extra]\n")
               .changed);
    CHECK(zclaw::add_default_risk_profile("").contents ==
          "\n[risk_profiles.default]\n");
    CHECK(zclaw::add_default_risk_profile("[gateway]\n").contents ==
          "[gateway]\n\n[risk_profiles.default]\n");
}
