/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/model/board_info_model.hpp"
#include "cp0_cpos_kv.h"
#include "cp0_enum_cast.h"

#include <cassert>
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
    assert(board_type_for_compatible("raspberrypi,0-compute-module") ==
           BoardType::CardputerZero);
    assert(board_type_for_compatible("arduino,imola") == BoardType::CardputerQ);
}

void test_unmatched_entries_map_to_unknown()
{
    assert(board_type_for_compatible("raspberrypi,5-compute-module") == BoardType::Unknown);
    assert(board_type_for_compatible("m5stack,cardputerzero") == BoardType::Unknown);
    assert(board_type_for_compatible("raspberrypi,0-compute-module-extra") ==
           BoardType::Unknown);
    assert(board_type_for_compatible("arduino,imola-v2") == BoardType::Unknown);
    assert(board_type_for_compatible("RASPBERRYPI,0-COMPUTE-MODULE") == BoardType::Unknown);
    assert(board_type_for_compatible("unknown") == BoardType::Unknown);
    assert(board_type_for_compatible("") == BoardType::Unknown);
}

void test_board_type_and_home_title_read_kv_enum()
{
    cp0_cpos_kv_clear();
    assert(board_type() == BoardType::Unknown);
    assert(home_title() == "PowerM5stack");
    assert(board_name() == "PowerM5stack");

    assert(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                               CP0_ENUM_CAST_INT(BoardType::CardputerZero)) == 1);
    assert(board_type() == BoardType::CardputerZero);
    assert(home_title() == "ZERO");
    assert(board_name() == "CardputerZero");

    assert(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                               CP0_ENUM_CAST_INT(BoardType::CardputerQ)) == 1);
    assert(board_type() == BoardType::CardputerQ);
    assert(home_title() == "Cardputer.Q");
    assert(board_name() == "Cardputer.Q");

    assert(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                               CP0_ENUM_CAST_INT(BoardType::Unknown)) == 1);
    assert(board_type() == BoardType::Unknown);
    assert(home_title() == "PowerM5stack");
    assert(board_name() == "PowerM5stack");
}

void test_out_of_range_or_wrong_type_board_type_is_unknown()
{
    assert(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey, 99) == 1);
    assert(board_type() == BoardType::Unknown);
    assert(home_title() == "PowerM5stack");
    assert(board_name() == "PowerM5stack");

    assert(cp0_cpos_kv_set_str(launcher_board_info::kBoardTypeKvKey, "1") == 1);
    assert(board_type() == BoardType::Unknown);
    assert(home_title() == "PowerM5stack");
    assert(board_name() == "PowerM5stack");
}

void test_home_title_follows_board_type_not_compatible_string()
{
    // The enum is the single source for the title; a differing compatible
    // string must not override it.
    assert(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey,
                               "raspberrypi,0-compute-module\nbrcm,bcm2712") == 1);
    assert(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                               CP0_ENUM_CAST_INT(BoardType::CardputerQ)) == 1);
    assert(home_title() == "Cardputer.Q");

    cp0_cpos_kv_remove(launcher_board_info::kCompatibleKvKey);
    assert(home_title() == "Cardputer.Q");

    cp0_cpos_kv_remove(launcher_board_info::kBoardTypeKvKey);
    assert(home_title() == "PowerM5stack");
}

void test_cache_populates_the_enum_used_by_home_title()
{
    const std::string path = "/tmp/applaunch-home-title-compatible.txt";
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        assert(file);
        const std::string raw =
            std::string("arduino,imola") + '\0' + "brcm,bcm2712" + '\0';
        file.write(raw.data(), static_cast<std::streamsize>(raw.size()));
    }
    assert(launcher_board_info::cache_compatible_file(path));
    assert(launcher_board_info::board_type() == BoardType::CardputerQ);
    assert(home_title() == "Cardputer.Q");
    std::remove(path.c_str());
}

} // namespace

int main()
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
