/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_runner_contract.hpp"

#include <stdexcept>

TEST_CASE("invoke_resume_callback runs the callback once and swallows exceptions")
{
    int resumes = 0;
    cp0::invoke_resume_callback([&] { ++resumes; });
    CHECK(resumes == 1);

    cp0::invoke_resume_callback([&] {
        ++resumes;
        throw std::runtime_error("mutex lock");
    });
    CHECK(resumes == 2);
}
