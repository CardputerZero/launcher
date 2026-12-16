/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>

extern "C" int cp0_device_config_file_get_int(const char *key, int default_value);
bool cp0_device_config_file_read_int(const std::string &path, const char *key,
                                     int default_value, int &value);
