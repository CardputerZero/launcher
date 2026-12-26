/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_bluetooth_error_policy.hpp"

TEST_CASE("bluetooth pair error policy")
{
    using namespace cp0::bluetooth::policy;

    CHECK(is_pair_already_exists("org.bluez.Error.AlreadyExists"));
    CHECK(is_pair_already_exists("org.bluez.Error.AlreadyPaired"));
    CHECK(is_idempotent_success("pair", "org.bluez.Error.AlreadyExists"));
    CHECK(is_idempotent_success("pair", "org.bluez.Error.AlreadyPaired"));
    CHECK(!pair_requires_force_cleanup("org.bluez.Error.AlreadyExists"));
    CHECK(!pair_requires_force_cleanup("org.bluez.Error.AlreadyPaired"));
    CHECK(!pair_requires_force_cleanup("org.bluez.Error.InProgress"));
    CHECK(pair_requires_force_cleanup("org.bluez.Error.AuthenticationCanceled"));
    CHECK(!is_idempotent_success("pair", "org.bluez.Error.InProgress"));
}

TEST_CASE("bluetooth idempotent success policy")
{
    using namespace cp0::bluetooth::policy;

    CHECK(is_idempotent_success("connect", "org.bluez.Error.AlreadyConnected"));
    CHECK(is_idempotent_success("connect", "org.bluez.Error.InProgress"));
    CHECK(!is_idempotent_success("connect", "org.bluez.Error.NotConnected"));
    CHECK(is_idempotent_success("disconnect", "org.bluez.Error.NotConnected"));
    CHECK(is_idempotent_success("start", "org.bluez.Error.InProgress"));
    CHECK(is_idempotent_success("stop", "org.bluez.Error.NotReady"));
    CHECK(is_idempotent_success("stop", "org.bluez.Error.NotAuthorized"));
    CHECK(is_idempotent_success("stop", "org.bluez.Error.Failed",
                                "No discovery started"));
    CHECK(!is_idempotent_success("stop", "org.bluez.Error.Failed"));
    CHECK(!is_idempotent_success("stop", "org.bluez.Error.Failed",
                                 "Failed to stop discovery"));
    CHECK(!is_idempotent_success("start", "org.bluez.Error.Failed",
                                 "No discovery started"));
    CHECK(!is_idempotent_success("stop", "org.freedesktop.DBus.Error.NoReply",
                                 "No discovery started"));
    CHECK(!is_idempotent_success("stop", "org.bluez.Error.InProgress"));
    CHECK(!is_idempotent_success("remove", "org.bluez.Error.AlreadyExists"));
}

TEST_CASE("bluetooth connected snapshot matching")
{
    using namespace cp0::bluetooth::policy;

    CHECK(connected_snapshot_matches("AA:bb:01:23:45:67",
                                     "aa:BB:01:23:45:67", true));
    CHECK(!connected_snapshot_matches("AA:bb:01:23:45:67",
                                      "aa:BB:01:23:45:67", false));
    CHECK(!connected_snapshot_matches("AA:bb:01:23:45:67",
                                      "aa:BB:01:23:45:68", true));
}

TEST_CASE("bluetooth agent method classification")
{
    using namespace cp0::bluetooth::policy;

    CHECK(is_agent_request_method("RequestPinCode"));
    CHECK(is_agent_request_method("RequestPasskey"));
    CHECK(is_agent_request_method("RequestConfirmation"));
    CHECK(is_agent_request_method("RequestAuthorization"));
    CHECK(is_agent_request_method("AuthorizeService"));
    CHECK(!is_agent_request_method("Cancel"));
    CHECK(is_agent_display_method("DisplayPinCode"));
    CHECK(is_agent_display_method("DisplayPasskey"));
    CHECK(!is_agent_display_method("RequestPasskey"));
}

TEST_CASE("bluetooth agent reply validation and cleanup policy")
{
    using namespace cp0::bluetooth::policy;

    CHECK(agent_reply_valid("RequestPinCode", true, "1234"));
    CHECK(agent_reply_valid("RequestPinCode", true, "a b"));
    CHECK(!agent_reply_valid("RequestPinCode", true, ""));
    CHECK(!agent_reply_valid("RequestPinCode", true, "123\n4"));
    CHECK(!agent_reply_valid("RequestPinCode", true, std::string(17, '1')));
    CHECK(agent_reply_valid("RequestPasskey", true, "012345"));
    CHECK(!agent_reply_valid("RequestPasskey", true, "12345"));
    CHECK(!agent_reply_valid("RequestPasskey", true, "12345x"));
    CHECK(agent_reply_valid("RequestConfirmation", true, "92655"));
    CHECK(agent_reply_valid("RequestAuthorization", true, ""));
    CHECK(agent_reply_valid("AuthorizeService", true, ""));
    CHECK(agent_reply_valid("RequestPasskey", false, ""));
    CHECK(agent_reply_requires_cleanup("RequestPasskey", false, ""));
    CHECK(agent_reply_requires_cleanup("RequestPasskey", true, "12345"));
    CHECK(!agent_reply_requires_cleanup("RequestPasskey", true, "012345"));
}
