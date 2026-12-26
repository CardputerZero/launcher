/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../src/cp0/cp0_bluez_dbus_client.hpp"
#include "bluetooth_rfkill_test_fixture.hpp"

#include <gio/gio.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <future>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using bluetooth_rfkill_test::Controller;
using bluetooth_rfkill_test::Fixture;
using Result = std::pair<int, std::string>;

namespace {

cp0_bluez_dbus::RfkillTestConfig rfkill_config(const Fixture &fixture, int timeout_ms = 2000)
{
    cp0_bluez_dbus::RfkillTestConfig config;
    config.sysfs_root = fixture.sysfs;
    config.command = fixture.command;
    config.device_node = fixture.device;
    config.timeout_ms = timeout_ms;
    return config;
}

Fixture make_soft_fixture(const std::string &tag)
{
    Fixture fixture = bluetooth_rfkill_test::make_fixture(tag);
    REQUIRE(!fixture.root.empty());
    REQUIRE(bluetooth_rfkill_test::make_sysfs(fixture.sysfs, {Controller{"rfkill0", "bluetooth", "1", "0"}}));
    return fixture;
}

bool wait_until(const std::function<bool()> &ready, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!ready()) {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        while (g_main_context_iteration(nullptr, false)) {
        }
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

Result wait_result(std::future<Result> &future, std::chrono::milliseconds timeout = 6000ms)
{
    REQUIRE(wait_until([&] { return future.wait_for(0ms) == std::future_status::ready; }, timeout));
    return future.get();
}

std::future<Result> start_rfkill_status()
{
    auto promise = std::make_shared<std::promise<Result>>();
    auto future = promise->get_future();
    cp0_bluez_dbus::rfkill_status_async(
        [promise](int code, const std::string &data) { promise->set_value({code, data}); });
    return future;
}

std::future<Result> start_rfkill_unblock()
{
    auto promise = std::make_shared<std::promise<Result>>();
    auto future = promise->get_future();
    cp0_bluez_dbus::rfkill_unblock_async(
        [promise](int code, const std::string &data) { promise->set_value({code, data}); });
    return future;
}

std::future<Result> start_power_on()
{
    auto promise = std::make_shared<std::promise<Result>>();
    auto future = promise->get_future();
    cp0_bluez_dbus::set_power_async(
        1, [promise](int code, const std::string &data) { promise->set_value({code, data}); });
    return future;
}

std::future<Result> start_reset()
{
    auto promise = std::make_shared<std::promise<Result>>();
    auto future = promise->get_future();
    cp0_bluez_dbus::reset_async(
        [promise](int code, const std::string &data) { promise->set_value({code, data}); });
    return future;
}

void scenario_no_bus()
{
    Fixture fixture = make_soft_fixture("worker-nobus");
    const std::string marker = fixture.root + "/argv";
    REQUIRE(bluetooth_rfkill_test::write_script(fixture.command,
        "printf '%s\\n' \"$@\" > \"" + marker + "\"\n"
        "printf '0\\n' > \"" + fixture.sysfs + "/rfkill0/soft\"\n"));
    cp0_bluez_dbus::set_rfkill_environment_for_test(rfkill_config(fixture));
    g_setenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/tmp/cp0-rfkill-no-such-system-bus", true);
    cp0_bluez_dbus::initialize();

    auto status = start_rfkill_status();
    const Result status_result = wait_result(status);
    CHECK((status_result.first == 0 && status_result.second == "soft"));

    auto unblock = start_rfkill_unblock();
    const Result unblock_result = wait_result(unblock);
    CHECK((unblock_result.first == 0 && unblock_result.second.empty()));
    CHECK(bluetooth_rfkill_test::read_state_file(fixture.sysfs + "/rfkill0/soft") == "0");
    CHECK(bluetooth_rfkill_test::read_state_file(marker) == "unblock");

    // The adapter gate still applies to ordinary BlueZ commands.
    auto power = start_power_on();
    const Result power_result = wait_result(power, 8000ms);
    CHECK(power_result.first != 0);
    CHECK(power_result.second.find("adapter") != std::string::npos);
    cp0_bluez_dbus::shutdown();
}

struct EmptyBluezService {
    GDBusConnection *connection = nullptr;
    std::vector<guint> registrations;
};

void empty_method(GDBusConnection *, const gchar *, const gchar *, const gchar *,
                  const gchar *name, GVariant *, GDBusMethodInvocation *call, gpointer)
{
    if (g_str_equal(name, "GetManagedObjects")) {
        GVariantBuilder builder;
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{oa{sa{sv}}}"));
        g_dbus_method_invocation_return_value(call, g_variant_new("(a{oa{sa{sv}}})", &builder));
        return;
    }
    g_dbus_method_invocation_return_value(call, nullptr);
}

void scenario_no_adapter()
{
    Fixture fixture = make_soft_fixture("worker-noadapter");
    const std::string marker = fixture.root + "/argv";
    REQUIRE(bluetooth_rfkill_test::write_script(fixture.command,
        "printf '%s\\n' \"$@\" > \"" + marker + "\"\n"
        "printf '0\\n' > \"" + fixture.sysfs + "/rfkill0/soft\"\n"));
    cp0_bluez_dbus::set_rfkill_environment_for_test(rfkill_config(fixture));

    GTestDBus *bus = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(bus);
    g_setenv("DBUS_SYSTEM_BUS_ADDRESS", g_test_dbus_get_bus_address(bus), true);
    GError *error = nullptr;
    auto *connection = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    REQUIRE((connection && !error));
    auto *name_reply = g_dbus_connection_call_sync(connection, "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
        g_variant_new("(su)", "org.bluez", 0u), nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, &error);
    REQUIRE((name_reply && !error));
    g_variant_unref(name_reply);

    auto *node = g_dbus_node_info_new_for_xml(
        "<node>"
        "<interface name='org.freedesktop.DBus.ObjectManager'>"
        "<method name='GetManagedObjects'><arg type='a{oa{sa{sv}}}' direction='out'/></method>"
        "</interface>"
        "<interface name='org.bluez.AgentManager1'>"
        "<method name='RegisterAgent'><arg type='o' direction='in'/><arg type='s' direction='in'/></method>"
        "<method name='RequestDefaultAgent'><arg type='o' direction='in'/></method>"
        "<method name='UnregisterAgent'><arg type='o' direction='in'/></method>"
        "</interface>"
        "</node>", &error);
    REQUIRE((node && !error));
    static const GDBusInterfaceVTable vtable = {empty_method, nullptr, nullptr, {}};
    const char *paths[] = {"/", "/org/bluez"};
    std::vector<guint> registrations;
    for (int index = 0; index < 2; ++index) {
        registrations.push_back(g_dbus_connection_register_object(
            connection, paths[index], node->interfaces[index], &vtable, nullptr, nullptr, &error));
        REQUIRE((registrations.back() && !error));
    }

    cp0_bluez_dbus::initialize();
    // Let the worker finish its empty object-manager setup so the snapshot is
    // known to have no adapter.
    const auto settle_deadline = std::chrono::steady_clock::now() + 200ms;
    while (std::chrono::steady_clock::now() < settle_deadline) {
        while (g_main_context_iteration(nullptr, false)) {
        }
        std::this_thread::sleep_for(1ms);
    }

    auto status = start_rfkill_status();
    const Result status_result = wait_result(status);
    CHECK((status_result.first == 0 && status_result.second == "soft"));

    auto unblock = start_rfkill_unblock();
    const Result unblock_result = wait_result(unblock);
    CHECK((unblock_result.first == 0 && unblock_result.second.empty()));
    CHECK(bluetooth_rfkill_test::read_state_file(fixture.sysfs + "/rfkill0/soft") == "0");

    auto power = start_power_on();
    const Result power_result = wait_result(power, 8000ms);
    CHECK(power_result.first != 0);
    CHECK(power_result.second.find("adapter") != std::string::npos);

    auto shutdown_promise = std::make_shared<std::promise<void>>();
    auto shutdown_future = shutdown_promise->get_future();
    std::thread shutdown_thread([shutdown_promise] {
        cp0_bluez_dbus::shutdown();
        shutdown_promise->set_value();
    });
    REQUIRE(wait_until([&] { return shutdown_future.wait_for(0ms) == std::future_status::ready; }, 5000ms));
    shutdown_thread.join();
    for (guint id : registrations)
        g_dbus_connection_unregister_object(connection, id);
    g_dbus_node_info_unref(node);
    g_object_unref(connection);
    g_test_dbus_down(bus);
    g_object_unref(bus);
}

bool powered = true;
std::vector<bool> power_requests;

void reset_method(GDBusConnection *, const gchar *, const gchar *, const gchar *,
                  const gchar *name, GVariant *, GDBusMethodInvocation *call, gpointer)
{
    if (g_str_equal(name, "GetManagedObjects")) {
        GError *error = nullptr;
        auto *objects = g_variant_parse(G_VARIANT_TYPE("(a{oa{sa{sv}}})"),
            "({'/org/bluez/hci0': {'org.bluez.Adapter1': {"
            "'Powered': <true>, 'Discoverable': <false>, 'Address': <'11:22:33:44:55:66'>}}},)",
            nullptr, nullptr, &error);
        CHECK(error == nullptr);
        CHECK(objects != nullptr);
        if (error != nullptr)
            g_error_free(error);
        if (objects == nullptr) {
            g_dbus_method_invocation_return_value(call, nullptr);
            return;
        }
        g_dbus_method_invocation_return_value(call, objects);
        return;
    }
    g_dbus_method_invocation_return_value(call, nullptr);
}

GVariant *reset_get_property(GDBusConnection *, const gchar *, const gchar *, const gchar *,
                             const gchar *name, GError **, gpointer)
{
    if (g_str_equal(name, "Powered"))
        return g_variant_new_boolean(powered);
    return g_variant_new_string("11:22:33:44:55:66");
}

gboolean reset_set_property(GDBusConnection *, const gchar *, const gchar *, const gchar *,
                            const gchar *name, GVariant *value, GError **, gpointer)
{
    CHECK(g_str_equal(name, "Powered"));
    if (!g_str_equal(name, "Powered"))
        return false;
    const bool next = g_variant_get_boolean(value);
    power_requests.push_back(next);
    powered = next;
    return true;
}

void scenario_reset_cancels_unblock()
{
    Fixture fixture = make_soft_fixture("worker-reset");
    const std::string pid_file = fixture.root + "/pid";
    REQUIRE(bluetooth_rfkill_test::write_script(fixture.command,
        "echo $$ > \"" + pid_file + "\"\nexec sleep 5\n"));
    cp0_bluez_dbus::set_rfkill_environment_for_test(rfkill_config(fixture, 3000));
    powered = true;
    power_requests.clear();

    GTestDBus *bus = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(bus);
    g_setenv("DBUS_SYSTEM_BUS_ADDRESS", g_test_dbus_get_bus_address(bus), true);
    GError *error = nullptr;
    auto *connection = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    REQUIRE((connection && !error));
    auto *name_reply = g_dbus_connection_call_sync(connection, "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
        g_variant_new("(su)", "org.bluez", 0u), nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, &error);
    REQUIRE((name_reply && !error));
    g_variant_unref(name_reply);
    auto *node = g_dbus_node_info_new_for_xml(
        "<node>"
        "<interface name='org.freedesktop.DBus.ObjectManager'>"
        "<method name='GetManagedObjects'><arg type='a{oa{sa{sv}}}' direction='out'/></method>"
        "</interface>"
        "<interface name='org.bluez.Adapter1'>"
        "<property name='Powered' type='b' access='readwrite'/>"
        "<property name='Address' type='s' access='read'/>"
        "</interface>"
        "<interface name='org.bluez.AgentManager1'>"
        "<method name='RegisterAgent'><arg type='o' direction='in'/><arg type='s' direction='in'/></method>"
        "<method name='RequestDefaultAgent'><arg type='o' direction='in'/></method>"
        "<method name='UnregisterAgent'><arg type='o' direction='in'/></method>"
        "</interface>"
        "</node>", &error);
    REQUIRE((node && !error));
    static const GDBusInterfaceVTable object_manager_vtable = {reset_method, nullptr, nullptr, {}};
    static const GDBusInterfaceVTable adapter_vtable = {reset_method, reset_get_property, reset_set_property, {}};
    const char *paths[] = {"/", "/org/bluez/hci0", "/org/bluez"};
    std::vector<guint> registrations;
    registrations.push_back(g_dbus_connection_register_object(
        connection, paths[0], node->interfaces[0], &object_manager_vtable, nullptr, nullptr, &error));
    REQUIRE((registrations.back() && !error));
    registrations.push_back(g_dbus_connection_register_object(
        connection, paths[1], node->interfaces[1], &adapter_vtable, nullptr, nullptr, &error));
    REQUIRE((registrations.back() && !error));
    registrations.push_back(g_dbus_connection_register_object(
        connection, paths[2], node->interfaces[2], &object_manager_vtable, nullptr, nullptr, &error));
    REQUIRE((registrations.back() && !error));

    cp0_bluez_dbus::initialize();
    CHECK(wait_until([] { return cp0_bluez_dbus::status().address[0] != '\0'; }, 5000ms));

    auto unblock = start_rfkill_unblock();
    CHECK(bluetooth_rfkill_test::wait_for_file(pid_file, 2000ms));
    auto reset = start_reset();
    const Result unblock_result = wait_result(unblock, 6000ms);
    CHECK((unblock_result.first != 0 && unblock_result.second == "cancelled"));
    const Result reset_result = wait_result(reset, 8000ms);
    CHECK(reset_result.first == 0);
    CHECK((power_requests == std::vector<bool>{false, true}));
    CHECK((powered && cp0_bluez_dbus::status().powered));
    const pid_t pid = bluetooth_rfkill_test::read_pid_file(pid_file);
    REQUIRE(pid > 0);
    CHECK(bluetooth_rfkill_test::wait_for_process_exit(pid, 1500ms));

    auto shutdown_promise = std::make_shared<std::promise<void>>();
    auto shutdown_future = shutdown_promise->get_future();
    std::thread shutdown_thread([shutdown_promise] {
        cp0_bluez_dbus::shutdown();
        shutdown_promise->set_value();
    });
    REQUIRE(wait_until([&] { return shutdown_future.wait_for(0ms) == std::future_status::ready; }, 5000ms));
    shutdown_thread.join();
    for (guint id : registrations)
        g_dbus_connection_unregister_object(connection, id);
    g_dbus_node_info_unref(node);
    g_object_unref(connection);
    g_test_dbus_down(bus);
    g_object_unref(bus);
}

} // namespace

TEST_CASE("bluetooth rfkill worker no-bus")
{
    scenario_no_bus();
}

TEST_CASE("bluetooth rfkill worker no-adapter")
{
    scenario_no_adapter();
}

TEST_CASE("bluetooth rfkill worker reset")
{
    scenario_reset_cancels_unblock();
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "usage: test_bluetooth_rfkill_worker <no-bus|no-adapter|reset>\n");
        return 2;
    }
    const char *scenario = argv[1];
    const char *test_case = nullptr;
    if (std::strcmp(scenario, "no-bus") == 0) {
        test_case = "bluetooth rfkill worker no-bus";
    } else if (std::strcmp(scenario, "no-adapter") == 0) {
        test_case = "bluetooth rfkill worker no-adapter";
    } else if (std::strcmp(scenario, "reset") == 0) {
        test_case = "bluetooth rfkill worker reset";
    } else {
        std::fprintf(stderr, "unknown scenario: %s\n", scenario);
        return 2;
    }

    doctest::Context context;
    context.setOption("test-case", test_case);
    const int result = context.run();
    if (result == 0)
        std::printf("bluetooth rfkill worker scenario %s passed\n", scenario);
    return result;
}
