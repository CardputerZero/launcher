/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "bluetooth_rfkill_policy.hpp"
#include "launcher_platform.hpp"

// Bridges the shared product-identity probe to the Bluetooth/rfkill policy.
// CardputerZero may run automatic Bluetooth actions; CardputerQ uses the
// explicit Q safety path.
namespace launcher_bluetooth_platform {

struct ResolvedPlatform
{
    launcher_bluetooth_rfkill::PlatformMode mode =
        launcher_bluetooth_rfkill::PlatformMode::CardputerZero;
};

inline ResolvedPlatform resolve(const launcher_platform::ProductPlatformInspection &inspection)
{
    ResolvedPlatform result;
    const bool allows_zero_auto =
        launcher_platform::product_platform_allows_zero_auto(inspection.policy);
    result.mode = launcher_bluetooth_rfkill::platform_mode_from_policy(allows_zero_auto);
    return result;
}

inline ResolvedPlatform resolve_current()
{
    return resolve(launcher_platform::inspect_product_platform());
}

} // namespace launcher_bluetooth_platform
