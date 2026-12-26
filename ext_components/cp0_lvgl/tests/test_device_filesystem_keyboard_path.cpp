/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_lvgl_app.h"
#include "hal_lvgl_bsp.h"

#include <cstdlib>
#include <cstring>
#include <list>
#include <string>

eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_filesystem_api;

extern "C" void init_filesystem(void);
extern "C" void cp0_keyboard_device_clear_rejected_candidates(void);

/* Board-configuration layer stub: the filesystem test expects the compiled
 * default keyboard candidates and the default keymap path. */
extern "C" size_t cp0_cpos_keyboard_device_candidate_count(void)
{
    return 0;
}

extern "C" const char *cp0_cpos_keyboard_device_candidate_at(size_t)
{
    return "";
}

extern "C" const char *cp0_cpos_keyboard_map(void)
{
    return "/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map";
}

namespace {

constexpr const char *kI2c = "/dev/input/by-path/platform-3f804000.i2c-event";
constexpr const char *kSpi =
    "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event";

bool g_i2c_exists;
bool g_spi_exists;

} // namespace

extern "C" int __real_access(const char *path, int mode);
extern "C" int __wrap_access(const char *path, int mode)
{
    if (std::strcmp(path, kI2c) == 0) return g_i2c_exists ? 0 : -1;
    if (std::strcmp(path, kSpi) == 0) return g_spi_exists ? 0 : -1;
    return __real_access(path, mode);
}

TEST_CASE("device filesystem keyboard path and plain file path")
{
    CHECK(unsetenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE") == 0);
    CHECK(unsetenv("LV_LINUX_KEYBOARD_DEVICE") == 0);
    cp0_keyboard_device_clear_rejected_candidates();
    init_filesystem();

    g_i2c_exists = false;
    g_spi_exists = false;
    CHECK(cp0_file_path("keyboard_device") == kI2c);

    g_i2c_exists = true;
    CHECK(cp0_file_path("keyboard_device") == kI2c);
    g_i2c_exists = false;
    g_spi_exists = true;
    CHECK(cp0_file_path("keyboard_device") == kSpi);

    CHECK(std::strcmp(cp0_file_path_c("keyboard_device"), kSpi) == 0);
    g_spi_exists = false;
    g_i2c_exists = true;
    CHECK(std::strcmp(cp0_file_path_c("keyboard_device"), kI2c) == 0);

    const char *first_plain = cp0_file_path_c("plain.txt");
    const char *second_plain = cp0_file_path_c("plain.txt");
    REQUIRE(first_plain != nullptr);
    CHECK(second_plain == first_plain);
    CHECK(std::strcmp(first_plain, "plain.txt") == 0);
}
