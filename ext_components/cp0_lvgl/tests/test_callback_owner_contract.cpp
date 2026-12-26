/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_callback_contract.hpp"

#include <stdexcept>

namespace {

struct Owner
{
    int updates = 0;
};

} // namespace

TEST_CASE("callback owner contract")
{
    Owner owner;
    cp0::callback::invoke_if_present(
        &owner, [](Owner &current) { ++current.updates; });
    CHECK(owner.updates == 1);

    cp0::callback::invoke_if_present(
        static_cast<Owner *>(nullptr),
        [](Owner &) { throw std::runtime_error("must not run"); });
    CHECK(owner.updates == 1);

    cp0::callback::invoke_if_present(
        &owner, [](Owner &) { throw std::runtime_error("status update"); });
    CHECK(owner.updates == 1);
}
