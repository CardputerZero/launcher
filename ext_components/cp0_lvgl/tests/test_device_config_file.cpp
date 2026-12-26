/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0/cp0_keyboard_hotplug_policy.h"
#include "cp0_device_config_file.hpp"
#include "hal_lvgl_bsp.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <list>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_config_api;

namespace {

std::string g_config_path;

void write_config(const std::string &content)
{
    std::ofstream file(g_config_path, std::ios::binary | std::ios::trunc);
    REQUIRE(file.good());
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
    file.close();
    REQUIRE(file.good());
}

int read_flag()
{
    int value = -1;
    if (!cp0_device_config_file_read_int(g_config_path, "external_keyboard", 0, value))
        return 0;
    return cp0_keyboard_external_config_enabled_int(value);
}

}  // namespace

TEST_CASE("device config file external_keyboard parsing and error handling")
{
    char directory[] = "/tmp/cp0-device-config-XXXXXX";
    REQUIRE(mkdtemp(directory) != nullptr);
    const std::filesystem::path config_dir =
        std::filesystem::path(directory) / ".config" / "cardputerzero";
    std::filesystem::create_directories(config_dir);
    g_config_path = (config_dir / "config.json").string();
    REQUIRE(setenv("HOME", directory, 1) == 0);

    CHECK(read_flag() == 0);

    write_config("{\"external_keyboard\": 1}\n");
    CHECK(read_flag() == 1);
    write_config("{\"external_keyboard\": 0}\n");
    CHECK(read_flag() == 0);
    write_config("{\"external_keyboard\": \"1\"}\n");
    CHECK(read_flag() == 1);
    write_config("{\"external_keyboard\": \"01\"}\n");
    CHECK(read_flag() == 0);
    write_config("{\"external_keyboard\": \"1abc\"}\n");
    CHECK(read_flag() == 0);
    write_config("{\"external_keyboard\": \"1.5\"}\n");
    CHECK(read_flag() == 0);
    write_config("{\"external_keyboard\": \" 1\"}\n");
    CHECK(read_flag() == 0);
    write_config("{\"external_keyboard\": 2}\n");
    CHECK(read_flag() == 0);
    write_config("{\"external_keyboard\": -1}\n");
    CHECK(read_flag() == 0);
    write_config("{\"other\": 1}\n");
    CHECK(read_flag() == 0);
    write_config("{\"external_keyboard\": 1");
    CHECK(read_flag() == 0);
    write_config(std::string(1024u * 1024u + 1u, ' '));
    CHECK(read_flag() == 0);

    std::filesystem::remove(g_config_path);
    std::filesystem::create_directory(g_config_path);
    CHECK(read_flag() == 0);
    std::filesystem::remove(g_config_path);
    std::filesystem::remove_all(directory);
}
