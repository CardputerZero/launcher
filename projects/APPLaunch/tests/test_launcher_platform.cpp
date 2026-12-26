/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "launcher_platform.hpp"
#include "cp0_cpos_kv.h"
#include "cp0_enum_cast.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <string>
#include <unistd.h>

namespace {

struct TempDir {
    std::string path;

    TempDir()
    {
        char pattern[] = "/tmp/applaunch-platform-test-XXXXXX";
        char *created = ::mkdtemp(pattern);
        assert(created != nullptr);
        path = created;
    }

    ~TempDir()
    {
        if (!path.empty()) {
            const std::string command = "rm -rf -- '" + path + "'";
            (void)std::system(command.c_str());
        }
    }
};

bool write_regular(const std::string &file_path, const std::string &content)
{
    std::ofstream output(file_path, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output.write(content.data(), static_cast<std::streamsize>(content.size()));
    output.close();
    return output.good();
}

std::string nul_list(std::initializer_list<const char *> entries)
{
    std::string result;
    for (const char *entry : entries) {
        result += entry;
        result.push_back('\0');
    }
    return result;
}

int board_type_value(launcher_board_info::BoardType type)
{
    return CP0_ENUM_CAST_INT(type);
}

void seed_board_type(launcher_board_info::BoardType type)
{
    cp0_cpos_kv_clear();
    assert(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey, board_type_value(type)) == 1);
}

} // namespace

int main()
{
    std::string decoded;
    assert(launcher_platform::decode_field("normal.desktop", decoded));
    assert(decoded == "normal.desktop");
    assert(launcher_platform::decode_field("tab%09line%0Apercent%25.desktop", decoded));
    assert(decoded == "tab\tline\npercent%.desktop");
    assert(!launcher_platform::decode_field("bad%", decoded));
    assert(!launcher_platform::decode_field("bad%XZ", decoded));

    using launcher_platform::ProductPlatform;
    using launcher_platform::ProductPlatformInspection;
    using launcher_platform::ProductPlatformPolicy;

    assert(std::string(launcher_board_info::kBoardTypeKvKey) == "board_type");
    assert(board_type_value(launcher_board_info::BoardType::Unknown) == 0);
    assert(board_type_value(launcher_board_info::BoardType::CardputerZero) == 1);
    assert(board_type_value(launcher_board_info::BoardType::CardputerQ) == 2);

    // No cached board_type (startup cache never ran or failed): CardputerZero.
    {
        cp0_cpos_kv_clear();
        const ProductPlatformInspection inspection =
            launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerZero);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(inspection.reason == "platform-board-type-unknown");
        assert(!inspection.board_type_cached);
        assert(!launcher_platform::product_is_cardputerq());
        assert(launcher_platform::product_platform_allows_zero_auto(inspection.policy));
        assert(!launcher_platform::product_platform_requires_q_safety(inspection.policy));
        assert(!launcher_platform::product_platform_locks_in_app_updates(inspection.policy));
    }

    // Cached CardputerZero board type keeps the CardputerZero policy.
    {
        seed_board_type(launcher_board_info::BoardType::CardputerZero);
        const ProductPlatformInspection inspection =
            launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerZero);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(inspection.reason == "platform-board-type");
        assert(inspection.board_type_cached);
        assert(!launcher_platform::product_is_cardputerq());
        assert(launcher_platform::product_platform_allows_zero_auto(inspection.policy));
        assert(!launcher_platform::product_platform_requires_q_safety(inspection.policy));
        assert(!launcher_platform::product_platform_locks_in_app_updates(inspection.policy));
    }

    // Cached CardputerQ board type selects the Q policy.
    {
        seed_board_type(launcher_board_info::BoardType::CardputerQ);
        const ProductPlatformInspection inspection =
            launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerQ);
        assert(inspection.policy == ProductPlatformPolicy::CardputerQ);
        assert(inspection.reason == "platform-board-type");
        assert(inspection.board_type_cached);
        assert(launcher_platform::product_is_cardputerq());
        assert(!launcher_platform::product_platform_allows_zero_auto(inspection.policy));
        assert(launcher_platform::product_platform_requires_q_safety(inspection.policy));
        assert(launcher_platform::product_platform_locks_in_app_updates(inspection.policy));
    }

    // Out-of-range or wrong-typed KV values read as Unknown (CardputerZero).
    {
        cp0_cpos_kv_clear();
        assert(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey, 99) == 1);
        ProductPlatformInspection inspection = launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerZero);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(inspection.reason == "platform-board-type-unknown");
        assert(!inspection.board_type_cached);
        assert(!launcher_platform::product_is_cardputerq());

        assert(cp0_cpos_kv_set_str(launcher_board_info::kBoardTypeKvKey, "2") == 1);
        inspection = launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerZero);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(inspection.reason == "platform-board-type-unknown");
        assert(!inspection.board_type_cached);
        assert(!launcher_platform::product_is_cardputerq());
    }

    // End-to-end: the startup cache reads the compatible property into
    // cp0_cpos_kv (board.compatible + board_type) and the policy reads only KV.
    {
        TempDir dir;
        const std::string compatible = dir.path + "/compatible";

        assert(write_regular(compatible,
                             nul_list({"arduino,imola", "brcm,bcm2712"})));
        assert(launcher_board_info::cache_compatible_file(compatible));
        std::string stored;
        assert(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
        assert(stored == "arduino,imola\nbrcm,bcm2712");
        assert(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 2);
        ProductPlatformInspection inspection = launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerQ);
        assert(inspection.policy == ProductPlatformPolicy::CardputerQ);
        assert(inspection.reason == "platform-board-type");
        assert(inspection.board_type_cached);
        assert(launcher_platform::product_is_cardputerq());

        assert(write_regular(compatible,
                             nul_list({"raspberrypi,0-compute-module", "brcm,bcm2712"})));
        assert(launcher_board_info::cache_compatible_file(compatible));
        assert(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 1);
        inspection = launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerZero);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(inspection.reason == "platform-board-type");
        assert(inspection.board_type_cached);
        assert(!launcher_platform::product_is_cardputerq());

        assert(write_regular(compatible, nul_list({"unknown,board"})));
        assert(launcher_board_info::cache_compatible_file(compatible));
        assert(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 0);
        inspection = launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerZero);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(inspection.reason == "platform-board-type-unknown");
        assert(!inspection.board_type_cached);
        assert(!launcher_platform::product_is_cardputerq());

        // A missing compatible property clears the cache; the policy then stays
        // on the CardputerZero default without touching the filesystem.
        assert(!launcher_board_info::cache_compatible_file(dir.path + "/missing"));
        assert(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 0);
        assert(cp0_cpos_kv_has(launcher_board_info::kBoardTypeKvKey) == 0);
        inspection = launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerZero);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(inspection.reason == "platform-board-type-unknown");
        assert(!inspection.board_type_cached);
        assert(!launcher_platform::product_is_cardputerq());
    }

    // The default probe compiles and matches the cached board type on this host.
    {
        cp0_cpos_kv_clear();
        const ProductPlatformInspection inspection = launcher_platform::inspect_product_platform();
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(inspection.reason == "platform-board-type-unknown");
        assert(launcher_platform::product_is_cardputerq() ==
               (inspection.platform == ProductPlatform::CardputerQ));
    }

    // APPLAUNCH_BOARD_COMPATIBLE replaces the devicetree read at startup.
    {
        ::setenv(launcher_board_info::kCompatibleEnv, "arduino,imola", 1);
        cp0_cpos_kv_clear();
        assert(launcher_board_info::cache_compatible_at_startup());
        std::string stored;
        assert(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
        assert(stored == "arduino,imola");
        assert(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 2);
        ProductPlatformInspection inspection = launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerQ);
        assert(inspection.policy == ProductPlatformPolicy::CardputerQ);
        assert(launcher_platform::product_is_cardputerq());

        ::setenv(launcher_board_info::kCompatibleEnv,
                 "  arduino,imola \n brcm,bcm2712 ", 1);
        assert(launcher_board_info::cache_compatible_at_startup());
        assert(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
        assert(stored == "arduino,imola\nbrcm,bcm2712");
        assert(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 2);

        ::setenv(launcher_board_info::kCompatibleEnv, "raspberrypi,0-compute-module", 1);
        assert(launcher_board_info::cache_compatible_at_startup());
        assert(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 1);
        inspection = launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerZero);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(!launcher_platform::product_is_cardputerq());

        ::setenv(launcher_board_info::kCompatibleEnv, "unknown,board", 1);
        assert(launcher_board_info::cache_compatible_at_startup());
        assert(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
        assert(stored == "unknown,board");
        assert(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 0);
        inspection = launcher_platform::inspect_product_platform();
        assert(inspection.platform == ProductPlatform::CardputerZero);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        assert(inspection.reason == "platform-board-type-unknown");
        assert(!inspection.board_type_cached);

        // An empty environment value falls back to the devicetree path.
        ::setenv(launcher_board_info::kCompatibleEnv, "", 1);
        cp0_cpos_kv_clear();
        if (::access(launcher_board_info::kCompatiblePath, F_OK) != 0) {
            assert(!launcher_board_info::cache_compatible_at_startup());
            assert(cp0_cpos_kv_has(launcher_board_info::kBoardTypeKvKey) == 0);
            assert(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 0);
        }
        ::unsetenv(launcher_board_info::kCompatibleEnv);
    }

    return 0;
}
