/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/board_info_model.hpp"
#include "cp0_cpos_kv.h"
#include "cp0_enum_cast.h"

#include <cstdio>
#include <fstream>
#include <string>

namespace {

using launcher_board_info::BoardType;
using launcher_board_info::board_name;
using launcher_board_info::board_type;
using launcher_board_info::board_type_for_compatible;
using launcher_board_info::home_title;

void test_board_type_mapping_for_compatible_entries()
{
    CHECK(board_type_for_compatible("raspberrypi,0-compute-module") ==
           BoardType::CardputerZero);
    CHECK(board_type_for_compatible("arduino,imola") == BoardType::CardputerQ);
}

void test_unmatched_entries_map_to_unknown()
{
    CHECK(board_type_for_compatible("raspberrypi,5-compute-module") == BoardType::Unknown);
    CHECK(board_type_for_compatible("m5stack,cardputerzero") == BoardType::Unknown);
    CHECK(board_type_for_compatible("raspberrypi,0-compute-module-extra") ==
           BoardType::Unknown);
    CHECK(board_type_for_compatible("arduino,imola-v2") == BoardType::Unknown);
    CHECK(board_type_for_compatible("RASPBERRYPI,0-COMPUTE-MODULE") == BoardType::Unknown);
    CHECK(board_type_for_compatible("unknown") == BoardType::Unknown);
    CHECK(board_type_for_compatible("") == BoardType::Unknown);
}

void test_board_type_and_home_title_read_kv_enum()
{
    cp0_cpos_kv_clear();
    CHECK(board_type() == BoardType::Unknown);
    CHECK(home_title() == "PowerM5stack");
    CHECK(board_name() == "PowerM5stack");

    CHECK(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                               CP0_ENUM_CAST_INT(BoardType::CardputerZero)) == 1);
    CHECK(board_type() == BoardType::CardputerZero);
    CHECK(home_title() == "ZERO");
    CHECK(board_name() == "CardputerZero");

    CHECK(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                               CP0_ENUM_CAST_INT(BoardType::CardputerQ)) == 1);
    CHECK(board_type() == BoardType::CardputerQ);
    CHECK(home_title() == "Cardputer.Q");
    CHECK(board_name() == "Cardputer.Q");

    CHECK(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                               CP0_ENUM_CAST_INT(BoardType::Unknown)) == 1);
    CHECK(board_type() == BoardType::Unknown);
    CHECK(home_title() == "PowerM5stack");
    CHECK(board_name() == "PowerM5stack");
}

void test_out_of_range_or_wrong_type_board_type_is_unknown()
{
    CHECK(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey, 99) == 1);
    CHECK(board_type() == BoardType::Unknown);
    CHECK(home_title() == "PowerM5stack");
    CHECK(board_name() == "PowerM5stack");

    CHECK(cp0_cpos_kv_set_str(launcher_board_info::kBoardTypeKvKey, "1") == 1);
    CHECK(board_type() == BoardType::Unknown);
    CHECK(home_title() == "PowerM5stack");
    CHECK(board_name() == "PowerM5stack");
}

void test_home_title_follows_board_type_not_compatible_string()
{
    // The enum is the single source for the title; a differing compatible
    // string must not override it.
    CHECK(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey,
                               "raspberrypi,0-compute-module\nbrcm,bcm2712") == 1);
    CHECK(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                               CP0_ENUM_CAST_INT(BoardType::CardputerQ)) == 1);
    CHECK(home_title() == "Cardputer.Q");

    cp0_cpos_kv_remove(launcher_board_info::kCompatibleKvKey);
    CHECK(home_title() == "Cardputer.Q");

    cp0_cpos_kv_remove(launcher_board_info::kBoardTypeKvKey);
    CHECK(home_title() == "PowerM5stack");
}

void test_cache_populates_the_enum_used_by_home_title()
{
    const std::string path = "/tmp/applaunch-home-title-compatible.txt";
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        CHECK(static_cast<bool>(file));
        const std::string raw =
            std::string("arduino,imola") + '\0' + "brcm,bcm2712" + '\0';
        file.write(raw.data(), static_cast<std::streamsize>(raw.size()));
    }
    CHECK(launcher_board_info::cache_compatible_file(path));
    CHECK(launcher_board_info::board_type() == BoardType::CardputerQ);
    CHECK(home_title() == "Cardputer.Q");
    std::remove(path.c_str());
}

} // namespace

TEST_CASE("board_info_model: board type mapping, home title and compatible cache")
{
    cp0_cpos_kv_clear();
    test_board_type_mapping_for_compatible_entries();
    test_unmatched_entries_map_to_unknown();
    test_board_type_and_home_title_read_kv_enum();
    test_out_of_range_or_wrong_type_board_type_is_unknown();
    test_home_title_follows_board_type_not_compatible_string();
    test_cache_populates_the_enum_used_by_home_title();
    cp0_cpos_kv_clear();
}
