/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_runtime_model.h"

TEST_CASE("first_run_needed is false only when every readiness flag is set")
{
    zclaw::RuntimeReadiness readiness;
    CHECK(zclaw::first_run_needed(readiness));

    readiness.zeroclaw_directory_exists = true;
    CHECK(zclaw::first_run_needed(readiness));
    readiness.config_file_exists = true;
    CHECK(zclaw::first_run_needed(readiness));
    readiness.setup_complete = true;
    CHECK(zclaw::first_run_needed(readiness));
    readiness.bearer_token_present = true;
    CHECK(!zclaw::first_run_needed(readiness));
}

TEST_CASE("first_run_needed is true when any readiness flag is missing")
{
    const zclaw::RuntimeReadiness missing_directory = {
        false, true, true, true
    };
    const zclaw::RuntimeReadiness missing_config = {
        true, false, true, true
    };
    const zclaw::RuntimeReadiness incomplete_setup = {
        true, true, false, true
    };
    const zclaw::RuntimeReadiness missing_token = {
        true, true, true, false
    };
    CHECK(zclaw::first_run_needed(missing_directory));
    CHECK(zclaw::first_run_needed(missing_config));
    CHECK(zclaw::first_run_needed(incomplete_setup));
    CHECK(zclaw::first_run_needed(missing_token));
}
