/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "bluetooth_rfkill_policy.hpp"
#include "launcher_platform.hpp"

#include <string>

// Bridges the shared product-identity probe to the Bluetooth/rfkill policy.
// Only a trusted CardputerZero identity may run automatic Bluetooth actions;
// CardputerQ and a fail-closed identity (damaged/conflicting marker) both use
// the explicit Q safety path, and fail-closed additionally skips every
// automatic action and records the fixed, content-free reason once.
namespace launcher_bluetooth_platform {

struct ResolvedPlatform
{
    launcher_bluetooth_rfkill::PlatformMode mode =
        launcher_bluetooth_rfkill::PlatformMode::CardputerZero;
    bool fail_closed = false;
    // True only on the first call that emitted the rate-limited invalid
    // identity message.  issue_message never contains marker/buildinfo bytes.
    bool log_emitted = false;
    std::string issue_message;
};

inline ResolvedPlatform resolve(const launcher_platform::ProductPlatformInspection &inspection)
{
    ResolvedPlatform result;
    const bool allows_zero_auto =
        launcher_platform::product_platform_allows_zero_auto(inspection.policy);
    result.fail_closed =
        launcher_platform::product_platform_is_fail_closed(inspection.policy);
    result.mode =
        launcher_bluetooth_rfkill::platform_mode_from_policy(allows_zero_auto, result.fail_closed);
    if (result.fail_closed) {
        result.log_emitted = launcher_platform::product_platform_log_issue_once(
            inspection, &result.issue_message);
    }
    return result;
}

inline ResolvedPlatform resolve_current()
{
    return resolve(launcher_platform::inspect_product_platform());
}

} // namespace launcher_bluetooth_platform
