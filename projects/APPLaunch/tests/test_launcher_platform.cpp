/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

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

TEST_CASE("launcher_platform decode_field decodes percent escapes")
{
    std::string decoded;
    CHECK(launcher_platform::decode_field("normal.desktop", decoded));
    CHECK(decoded == "normal.desktop");
    CHECK(launcher_platform::decode_field("tab%09line%0Apercent%25.desktop", decoded));
    CHECK(decoded == "tab\tline\npercent%.desktop");
    CHECK(!launcher_platform::decode_field("bad%", decoded));
    CHECK(!launcher_platform::decode_field("bad%XZ", decoded));
}

TEST_CASE("launcher_board_info board types and KV key")
{
    CHECK(std::string(launcher_board_info::kBoardTypeKvKey) == "board_type");
    CHECK(board_type_value(launcher_board_info::BoardType::Unknown) == 0);
    CHECK(board_type_value(launcher_board_info::BoardType::CardputerZero) == 1);
    CHECK(board_type_value(launcher_board_info::BoardType::CardputerQ) == 2);
}

TEST_CASE("launcher_platform platform policy defaults when board_type is not cached")
{
    using launcher_platform::ProductPlatform;
    using launcher_platform::ProductPlatformInspection;
    using launcher_platform::ProductPlatformPolicy;

    // No cached board_type (startup cache never ran or failed): CardputerZero.
    cp0_cpos_kv_clear();
    const ProductPlatformInspection inspection =
        launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerZero);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
    CHECK(inspection.reason == "platform-board-type-unknown");
    CHECK(!inspection.board_type_cached);
    CHECK(!launcher_platform::product_is_cardputerq());
    CHECK(launcher_platform::product_platform_allows_zero_auto(inspection.policy));
    CHECK(!launcher_platform::product_platform_requires_q_safety(inspection.policy));
    CHECK(!launcher_platform::product_platform_locks_in_app_updates(inspection.policy));
}

TEST_CASE("launcher_platform platform policy follows cached CardputerZero board type")
{
    using launcher_platform::ProductPlatform;
    using launcher_platform::ProductPlatformInspection;
    using launcher_platform::ProductPlatformPolicy;

    // Cached CardputerZero board type keeps the CardputerZero policy.
    seed_board_type(launcher_board_info::BoardType::CardputerZero);
    const ProductPlatformInspection inspection =
        launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerZero);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
    CHECK(inspection.reason == "platform-board-type");
    CHECK(inspection.board_type_cached);
    CHECK(!launcher_platform::product_is_cardputerq());
    CHECK(launcher_platform::product_platform_allows_zero_auto(inspection.policy));
    CHECK(!launcher_platform::product_platform_requires_q_safety(inspection.policy));
    CHECK(!launcher_platform::product_platform_locks_in_app_updates(inspection.policy));
}

TEST_CASE("launcher_platform platform policy follows cached CardputerQ board type")
{
    using launcher_platform::ProductPlatform;
    using launcher_platform::ProductPlatformInspection;
    using launcher_platform::ProductPlatformPolicy;

    // Cached CardputerQ board type selects the Q policy.
    seed_board_type(launcher_board_info::BoardType::CardputerQ);
    const ProductPlatformInspection inspection =
        launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerQ);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerQ);
    CHECK(inspection.reason == "platform-board-type");
    CHECK(inspection.board_type_cached);
    CHECK(launcher_platform::product_is_cardputerq());
    CHECK(!launcher_platform::product_platform_allows_zero_auto(inspection.policy));
    CHECK(launcher_platform::product_platform_requires_q_safety(inspection.policy));
    CHECK(launcher_platform::product_platform_locks_in_app_updates(inspection.policy));
}

TEST_CASE("launcher_platform treats out-of-range or wrong-typed board type as Unknown")
{
    using launcher_platform::ProductPlatform;
    using launcher_platform::ProductPlatformInspection;
    using launcher_platform::ProductPlatformPolicy;

    // Out-of-range or wrong-typed KV values read as Unknown (CardputerZero).
    cp0_cpos_kv_clear();
    CHECK(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey, 99) == 1);
    ProductPlatformInspection inspection = launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerZero);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
    CHECK(inspection.reason == "platform-board-type-unknown");
    CHECK(!inspection.board_type_cached);
    CHECK(!launcher_platform::product_is_cardputerq());

    CHECK(cp0_cpos_kv_set_str(launcher_board_info::kBoardTypeKvKey, "2") == 1);
    inspection = launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerZero);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
    CHECK(inspection.reason == "platform-board-type-unknown");
    CHECK(!inspection.board_type_cached);
    CHECK(!launcher_platform::product_is_cardputerq());
}

TEST_CASE("launcher_board_info cache_compatible_file feeds the platform policy")
{
    using launcher_platform::ProductPlatform;
    using launcher_platform::ProductPlatformInspection;
    using launcher_platform::ProductPlatformPolicy;

    // End-to-end: the startup cache reads the compatible property into
    // cp0_cpos_kv (board.compatible + board_type) and the policy reads only KV.
    TempDir dir;
    const std::string compatible = dir.path + "/compatible";

    CHECK(write_regular(compatible,
                        nul_list({"arduino,imola", "brcm,bcm2712"})));
    CHECK(launcher_board_info::cache_compatible_file(compatible));
    std::string stored;
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "arduino,imola\nbrcm,bcm2712");
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 2);
    ProductPlatformInspection inspection = launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerQ);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerQ);
    CHECK(inspection.reason == "platform-board-type");
    CHECK(inspection.board_type_cached);
    CHECK(launcher_platform::product_is_cardputerq());

    CHECK(write_regular(compatible,
                        nul_list({"raspberrypi,0-compute-module", "brcm,bcm2712"})));
    CHECK(launcher_board_info::cache_compatible_file(compatible));
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 1);
    inspection = launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerZero);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
    CHECK(inspection.reason == "platform-board-type");
    CHECK(inspection.board_type_cached);
    CHECK(!launcher_platform::product_is_cardputerq());

    CHECK(write_regular(compatible, nul_list({"unknown,board"})));
    CHECK(launcher_board_info::cache_compatible_file(compatible));
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 0);
    inspection = launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerZero);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
    CHECK(inspection.reason == "platform-board-type-unknown");
    CHECK(!inspection.board_type_cached);
    CHECK(!launcher_platform::product_is_cardputerq());

    // A missing compatible property clears the cache; the policy then stays
    // on the CardputerZero default without touching the filesystem.
    CHECK(!launcher_board_info::cache_compatible_file(dir.path + "/missing"));
    CHECK(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 0);
    CHECK(cp0_cpos_kv_has(launcher_board_info::kBoardTypeKvKey) == 0);
    inspection = launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerZero);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
    CHECK(inspection.reason == "platform-board-type-unknown");
    CHECK(!inspection.board_type_cached);
    CHECK(!launcher_platform::product_is_cardputerq());
}

TEST_CASE("launcher_platform default probe matches cached board type")
{
    using launcher_platform::ProductPlatform;
    using launcher_platform::ProductPlatformInspection;
    using launcher_platform::ProductPlatformPolicy;

    // The default probe compiles and matches the cached board type on this host.
    cp0_cpos_kv_clear();
    const ProductPlatformInspection inspection = launcher_platform::inspect_product_platform();
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
    CHECK(inspection.reason == "platform-board-type-unknown");
    CHECK(launcher_platform::product_is_cardputerq() ==
          (inspection.platform == ProductPlatform::CardputerQ));
}

TEST_CASE("launcher_board_info cache_compatible_at_startup honours env override")
{
    using launcher_platform::ProductPlatform;
    using launcher_platform::ProductPlatformInspection;
    using launcher_platform::ProductPlatformPolicy;

    // APPLAUNCH_BOARD_COMPATIBLE replaces the devicetree read at startup.
    ::setenv(launcher_board_info::kCompatibleEnv, "arduino,imola", 1);
    cp0_cpos_kv_clear();
    CHECK(launcher_board_info::cache_compatible_at_startup());
    std::string stored;
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "arduino,imola");
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 2);
    ProductPlatformInspection inspection = launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerQ);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerQ);
    CHECK(launcher_platform::product_is_cardputerq());

    ::setenv(launcher_board_info::kCompatibleEnv,
             "  arduino,imola \n brcm,bcm2712 ", 1);
    CHECK(launcher_board_info::cache_compatible_at_startup());
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "arduino,imola\nbrcm,bcm2712");
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 2);

    ::setenv(launcher_board_info::kCompatibleEnv, "raspberrypi,0-compute-module", 1);
    CHECK(launcher_board_info::cache_compatible_at_startup());
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 1);
    inspection = launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerZero);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
    CHECK(!launcher_platform::product_is_cardputerq());

    ::setenv(launcher_board_info::kCompatibleEnv, "unknown,board", 1);
    CHECK(launcher_board_info::cache_compatible_at_startup());
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "unknown,board");
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 0);
    inspection = launcher_platform::inspect_product_platform();
    CHECK(inspection.platform == ProductPlatform::CardputerZero);
    CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
    CHECK(inspection.reason == "platform-board-type-unknown");
    CHECK(!inspection.board_type_cached);

    // An empty environment value falls back to the devicetree path.
    ::setenv(launcher_board_info::kCompatibleEnv, "", 1);
    cp0_cpos_kv_clear();
    if (::access(launcher_board_info::kCompatiblePath, F_OK) != 0) {
        CHECK(!launcher_board_info::cache_compatible_at_startup());
        CHECK(cp0_cpos_kv_has(launcher_board_info::kBoardTypeKvKey) == 0);
        CHECK(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 0);
    }
    ::unsetenv(launcher_board_info::kCompatibleEnv);
}
