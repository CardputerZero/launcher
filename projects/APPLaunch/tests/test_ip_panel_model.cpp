/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/ip_panel_model.hpp"

namespace {

IpInterfaceInfo interface(const char *name)
{
    return {name, "192.0.2.1", "255.255.255.0", true};
}

} // namespace

TEST_CASE("ip_panel_model callbacks and selection")
{
    static_assert(noexcept(ip_panel_refresh_callback_allowed(true, true)));
    static_assert(ip_panel_refresh_callback_allowed(true, true));
    static_assert(!ip_panel_refresh_callback_allowed(false, true));
    static_assert(!ip_panel_refresh_callback_allowed(true, false));

    int root = 0;
    int stale_root = 0;
    static_assert(noexcept(ip_panel_root_callback_allowed(&root, &root)));
    CHECK(ip_panel_root_callback_allowed(&root, &root));
    CHECK(!ip_panel_root_callback_allowed(&stale_root, &root));
    CHECK(!ip_panel_root_callback_allowed(static_cast<int *>(nullptr), &root));

    int background = 1;
    int list = 2;
    static_assert(noexcept(ip_panel_view_ready(&background, &list)));
    CHECK(ip_panel_view_ready(&background, &list));
    CHECK(!ip_panel_view_ready(static_cast<int *>(nullptr), &list));
    CHECK(!ip_panel_view_ready(&background, static_cast<int *>(nullptr)));

    static_assert(noexcept(ip_panel_owned_delete_callback_allowed(
        &background, &background)));
    CHECK(ip_panel_owned_delete_callback_allowed(&background, &background));
    CHECK(!ip_panel_owned_delete_callback_allowed(&background, &list));
    CHECK(!ip_panel_owned_delete_callback_allowed(
        static_cast<int *>(nullptr), &background));

    IpPanelModel model;
    model.replace({interface("wlan0"), interface("eth0"), interface("lo"),
                   interface("usb0"), interface("docker0"), interface("br0")});
    REQUIRE(model.interfaces().size() == 6);
    CHECK(model.interfaces()[0].name == "br0");
    CHECK(model.interfaces()[5].name == "wlan0");
    CHECK(model.selected_index() == 0);
    CHECK(!model.select_previous());

    CHECK(model.select_next());
    CHECK(model.select_next());
    CHECK(model.select_next());
    CHECK(model.interfaces()[model.selected_index()].name == "lo");
    CHECK(model.visible_offset(4) == 1);

    model.replace({interface("new0"), interface("lo"), interface("eth0"),
                   interface("wlan0"), interface("br0")});
    CHECK(model.interfaces()[model.selected_index()].name == "lo");
    CHECK(model.visible_offset(4) == 0);

    model.replace({interface("eth0")});
    CHECK(model.selected_index() == 0);
    CHECK(!model.select_next());

    model.replace({});
    CHECK(model.selected_index() == 0);
    CHECK(model.visible_offset(4) == 0);

    model.replace({interface("eth0"), interface("wlan0")});
    CHECK(model.select_next());
    CHECK(!model.apply_refresh(false, {interface("failed0")}));
    REQUIRE(model.interfaces().size() == 2);
    CHECK(model.interfaces()[model.selected_index()].name == "wlan0");
    CHECK(model.apply_refresh(true, {interface("usb0"), interface("wlan0")}));
    CHECK(model.interfaces()[model.selected_index()].name == "wlan0");
}
