/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/bluetooth_platform_policy.hpp"
#include "cp0_cpos_kv.h"
#include "cp0_enum_cast.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <unistd.h>

using launcher_bluetooth_rfkill::PlatformMode;

namespace {

struct TempDir {
    std::string path;

    TempDir()
    {
        char pattern[] = "/tmp/applaunch-bt-platform-test-XXXXXX";
        char *created = ::mkdtemp(pattern);
        CHECK(created != nullptr);
        if (created == nullptr) return;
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

std::string devicetree_list(const std::string &first, const std::string &second)
{
    std::string result = first;
    result.push_back('\0');
    result += second;
    result.push_back('\0');
    return result;
}

void seed_board_type(launcher_board_info::BoardType type)
{
    cp0_cpos_kv_clear();
    CHECK(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                              CP0_ENUM_CAST_INT(type)) == 1);
}

} // namespace

TEST_CASE("bluetooth platform policy resolves board mode from cached board_type")
{
    using launcher_platform::ProductPlatform;
    using launcher_platform::ProductPlatformInspection;
    using launcher_platform::ProductPlatformPolicy;
    using launcher_bluetooth_platform::ResolvedPlatform;

    // No cached board_type (cache missing or failed): CardputerZero mode and
    // Zero automatic actions.
    {
        cp0_cpos_kv_clear();
        const auto inspection = launcher_platform::inspect_product_platform();
        CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
        const ResolvedPlatform resolved = launcher_bluetooth_platform::resolve(inspection);
        CHECK(resolved.mode == PlatformMode::CardputerZero);
        CHECK(launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(resolved.mode));
        CHECK(!launcher_bluetooth_rfkill::requires_q_rfkill_safety(resolved.mode));
    }

    // Unknown or out-of-range cached board_type values keep the CardputerZero
    // mode rather than guessing CardputerQ.
    {
        cp0_cpos_kv_clear();
        CHECK(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                                  CP0_ENUM_CAST_INT(launcher_board_info::BoardType::Unknown)) == 1);
        ProductPlatformInspection inspection = launcher_platform::inspect_product_platform();
        CHECK(inspection.platform == ProductPlatform::CardputerZero);
        CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
        ResolvedPlatform resolved = launcher_bluetooth_platform::resolve(inspection);
        CHECK(resolved.mode == PlatformMode::CardputerZero);
        CHECK(launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(resolved.mode));

        CHECK(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey, 99) == 1);
        resolved = launcher_bluetooth_platform::resolve(
            launcher_platform::inspect_product_platform());
        CHECK(resolved.mode == PlatformMode::CardputerZero);

        CHECK(cp0_cpos_kv_set_str(launcher_board_info::kBoardTypeKvKey, "1") == 1);
        resolved = launcher_bluetooth_platform::resolve(
            launcher_platform::inspect_product_platform());
        CHECK(resolved.mode == PlatformMode::CardputerZero);
    }

    // Cached CardputerZero board type selects CardputerZero mode and automatic
    // actions.
    {
        seed_board_type(launcher_board_info::BoardType::CardputerZero);
        const auto inspection = launcher_platform::inspect_product_platform();
        CHECK(inspection.platform == ProductPlatform::CardputerZero);
        CHECK(inspection.policy == ProductPlatformPolicy::CardputerZero);
        const ResolvedPlatform resolved = launcher_bluetooth_platform::resolve(inspection);
        CHECK(resolved.mode == PlatformMode::CardputerZero);
        CHECK(launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(resolved.mode));
        CHECK(!launcher_bluetooth_rfkill::requires_q_rfkill_safety(resolved.mode));
    }

    // Cached CardputerQ board type selects CardputerQ mode: no automatic
    // page-open unblock and Q safety for explicit toggles.
    {
        seed_board_type(launcher_board_info::BoardType::CardputerQ);
        const auto inspection = launcher_platform::inspect_product_platform();
        CHECK(inspection.platform == ProductPlatform::CardputerQ);
        CHECK(inspection.policy == ProductPlatformPolicy::CardputerQ);
        const ResolvedPlatform resolved = launcher_bluetooth_platform::resolve(inspection);
        CHECK(resolved.mode == PlatformMode::CardputerQ);
        CHECK(!launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(resolved.mode));
        CHECK(launcher_bluetooth_rfkill::requires_q_rfkill_safety(resolved.mode));
        launcher_bluetooth_rfkill::RfkillSample soft;
        soft.state = launcher_bluetooth_rfkill::RfkillState::Soft;
        CHECK(launcher_bluetooth_rfkill::plan_manual_power(resolved.mode, true, soft).action ==
              launcher_bluetooth_rfkill::ManualPowerAction::UnblockThenPowerOn);
    }

    // Explicit toggles under Q mode follow Q safety, never Zero's direct path:
    // soft block unblocks first, hard/mixed refuse.
    {
        launcher_bluetooth_rfkill::RfkillSample soft;
        soft.state = launcher_bluetooth_rfkill::RfkillState::Soft;
        launcher_bluetooth_rfkill::RfkillSample hard;
        hard.state = launcher_bluetooth_rfkill::RfkillState::Hard;
        launcher_bluetooth_rfkill::RfkillSample mixed;
        mixed.state = launcher_bluetooth_rfkill::RfkillState::Mixed;
        CHECK(launcher_bluetooth_rfkill::plan_manual_power(PlatformMode::CardputerQ, true, soft).action ==
              launcher_bluetooth_rfkill::ManualPowerAction::UnblockThenPowerOn);
        CHECK(launcher_bluetooth_rfkill::plan_manual_power(PlatformMode::CardputerQ, true, hard).action ==
              launcher_bluetooth_rfkill::ManualPowerAction::Refuse);
        CHECK(launcher_bluetooth_rfkill::plan_manual_power(PlatformMode::CardputerQ, true, mixed).action ==
              launcher_bluetooth_rfkill::ManualPowerAction::Refuse);
        CHECK(launcher_bluetooth_rfkill::plan_manual_power(PlatformMode::CardputerZero, true, soft).action ==
              launcher_bluetooth_rfkill::ManualPowerAction::PowerOn);
    }

    // End-to-end: the startup cache writes board_type into KV and the Bluetooth
    // policy reads only that cached enum.
    {
        TempDir dir;
        const std::string compatible = dir.path + "/compatible";

        CHECK(write_regular(compatible, devicetree_list("arduino,imola", "brcm,bcm2712")));
        CHECK(launcher_board_info::cache_compatible_file(compatible));
        CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 2);
        CHECK(launcher_bluetooth_platform::resolve_current().mode == PlatformMode::CardputerQ);

        CHECK(write_regular(compatible,
                            devicetree_list("raspberrypi,0-compute-module", "brcm,bcm2712")));
        CHECK(launcher_board_info::cache_compatible_file(compatible));
        CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 1);
        CHECK(launcher_bluetooth_platform::resolve_current().mode == PlatformMode::CardputerZero);

        CHECK(!launcher_board_info::cache_compatible_file(dir.path + "/missing"));
        CHECK(launcher_bluetooth_platform::resolve_current().mode == PlatformMode::CardputerZero);
    }

    // resolve_current() matches resolving the shared inspection on this host.
    {
        const ProductPlatformInspection inspection = launcher_platform::inspect_product_platform();
        const ResolvedPlatform current = launcher_bluetooth_platform::resolve_current();
        CHECK(current.mode == launcher_bluetooth_platform::resolve(inspection).mode);
    }

    // APPLAUNCH_BOARD_COMPATIBLE replaces the devicetree read at startup and
    // feeds the Bluetooth policy through the cached board_type.
    {
        ::setenv(launcher_board_info::kCompatibleEnv, "arduino,imola", 1);
        cp0_cpos_kv_clear();
        CHECK(launcher_board_info::cache_compatible_at_startup());
        CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 2);
        CHECK(launcher_bluetooth_platform::resolve_current().mode == PlatformMode::CardputerQ);

        ::setenv(launcher_board_info::kCompatibleEnv, "raspberrypi,0-compute-module", 1);
        CHECK(launcher_board_info::cache_compatible_at_startup());
        CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) == 1);
        CHECK(launcher_bluetooth_platform::resolve_current().mode == PlatformMode::CardputerZero);
        ::unsetenv(launcher_board_info::kCompatibleEnv);
    }
}
