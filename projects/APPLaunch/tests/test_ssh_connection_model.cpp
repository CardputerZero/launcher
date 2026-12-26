/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/ssh_connection_model.hpp"

#include <iterator>

namespace {

void clear_active(SshConnectionModel &model)
{
    while (model.erase_last()) {
    }
}

} // namespace

TEST_CASE("SshConnectionModel defaults, port validation, and argument generation")
{
    SshConnectionModel model;
    CHECK(model.label(0) == std::string("Host"));
    CHECK(model.value(0) == "192.168.1.1");
    CHECK(model.valid());
    CHECK(model.validate().error == SshConnectionModel::Error::NONE);

    auto arguments = model.arguments();
    REQUIRE(arguments.size() == 5);
    auto argument = arguments.begin();
    CHECK(*argument++ == "-o");
    CHECK(*argument++ == "StrictHostKeyChecking=no");
    CHECK(*argument++ == "-o");
    CHECK(*argument++ == "ConnectTimeout=20");
    CHECK(*argument == "pi@192.168.1.1");

    CHECK(!model.select_previous());
    CHECK(model.select_next());
    clear_active(model);
    CHECK(model.append("2222"));
    arguments = model.arguments();
    argument = arguments.begin();
    std::advance(argument, 4);
    CHECK(*argument++ == "-p");
    CHECK(*argument++ == "2222");
    CHECK(*argument == "pi@192.168.1.1");

    clear_active(model);
    CHECK(model.append("70000"));
    CHECK((!model.valid() && model.arguments().empty()));
    CHECK(model.validate().field == SshConnectionModel::Field::PORT);
    clear_active(model);
    CHECK(model.append("65535"));
    CHECK(model.valid());
    clear_active(model);
    CHECK(model.append("0"));
    CHECK((!model.valid() && model.arguments().empty()));
    clear_active(model);
    CHECK(model.append("+22"));
    CHECK(!model.valid());
    clear_active(model);
    CHECK(model.append("22 "));
    CHECK(!model.valid());
    clear_active(model);
    CHECK(model.append("999999999999999999999999999999"));
    CHECK(!model.valid());
    clear_active(model);
    CHECK(model.append("22"));

    CHECK(model.select_previous());
    clear_active(model);
    CHECK(model.append("host"));
    CHECK(model.append("\xE7\x95\x8C"));
    CHECK(model.erase_last());
    CHECK(model.value(0) == "host");
    CHECK(!model.append("\n"));

    clear_active(model);
    CHECK(model.append("-oProxyCommand=bad"));
    CHECK(!model.valid());

    SshConnectionModel loaded;
    CHECK(loaded.set_values("example.com", "2222", "alice"));
    CHECK(loaded.value(0) == "example.com");
    CHECK(!loaded.set_values("", "22", "alice"));
    CHECK(loaded.value(0) == "example.com");
}
