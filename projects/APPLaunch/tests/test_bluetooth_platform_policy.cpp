/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/model/bluetooth_platform_policy.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

using launcher_bluetooth_rfkill::PlatformMode;

namespace {

struct TempDir {
    std::string path;

    TempDir()
    {
        char pattern[] = "/tmp/applaunch-bt-platform-test-XXXXXX";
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

bool write_regular(const std::string &file_path, const std::string &content,
                   mode_t mode = 0644)
{
    std::ofstream output(file_path, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output.write(content.data(), static_cast<std::streamsize>(content.size()));
    output.close();
    return output.good() && ::chmod(file_path.c_str(), mode) == 0;
}

launcher_platform::ProductMarkerPolicy current_user_policy()
{
    launcher_platform::ProductMarkerPolicy policy;
    policy.owner = static_cast<uid_t>(::geteuid());
    policy.group = static_cast<gid_t>(::getegid());
    policy.mode = 0644;
    return policy;
}

} // namespace

int main()
{
    using launcher_platform::ProductMarkerPolicy;
    using launcher_platform::ProductPlatformPolicy;
    using launcher_platform::ProductPlatformInspection;
    using launcher_bluetooth_platform::ResolvedPlatform;

    const ProductMarkerPolicy policy = current_user_policy();

    // Trusted CardputerZero (no marker, no UNO Q provenance): the only policy
    // that keeps Zero's automatic page-open unblock and direct power toggle.
    {
        TempDir dir;
        const auto inspection = launcher_platform::inspect_product_platform(
            dir.path + "/platform", dir.path + "/buildinfo", policy);
        assert(inspection.policy == ProductPlatformPolicy::CardputerZero);
        const ResolvedPlatform resolved = launcher_bluetooth_platform::resolve(inspection);
        assert(resolved.mode == PlatformMode::CardputerZero);
        assert(!resolved.fail_closed);
        assert(!resolved.log_emitted);
        assert(launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(resolved.mode));
        assert(!launcher_bluetooth_rfkill::requires_q_rfkill_safety(resolved.mode));
        assert(launcher_bluetooth_rfkill::startup_restore_allowed(resolved.mode));
    }

    // Trusted Q marker and legacy Q buildinfo fallback both use Q behavior.
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        const std::string buildinfo = dir.path + "/buildinfo";
        assert(write_regular(marker, "cardputerq\n"));
        const auto inspection = launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.policy == ProductPlatformPolicy::CardputerQ);
        const ResolvedPlatform resolved = launcher_bluetooth_platform::resolve(inspection);
        assert(resolved.mode == PlatformMode::CardputerQ);
        assert(!resolved.fail_closed);
        assert(!resolved.log_emitted);
        assert(!launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(resolved.mode));
        assert(launcher_bluetooth_rfkill::requires_q_rfkill_safety(resolved.mode));
        assert(launcher_bluetooth_rfkill::startup_restore_allowed(resolved.mode));
    }
    {
        TempDir dir;
        const std::string buildinfo = dir.path + "/buildinfo";
        assert(write_regular(buildinfo, "PIPELINE=unoq-image-pipeline\n"));
        const auto inspection = launcher_platform::inspect_product_platform(
            dir.path + "/platform", buildinfo, policy);
        assert(inspection.policy == ProductPlatformPolicy::CardputerQ);
        const ResolvedPlatform resolved = launcher_bluetooth_platform::resolve(inspection);
        assert(resolved.mode == PlatformMode::CardputerQ);
        assert(!resolved.fail_closed);
        assert(!resolved.log_emitted);
        assert(!launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(resolved.mode));
        assert(launcher_bluetooth_rfkill::requires_q_rfkill_safety(resolved.mode));
        assert(launcher_bluetooth_rfkill::startup_restore_allowed(resolved.mode));
    }

    // A conflicting identity is fail-closed: no page-open auto-unblock, no
    // startup action, Q safety for explicit toggles, and one content-free log.
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        const std::string buildinfo = dir.path + "/buildinfo";
        assert(write_regular(marker, "cardputerq\n"));
        assert(write_regular(buildinfo, "PRODUCT=cardputerzero\n"));
        const auto inspection = launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "buildinfo-conflict");
        const ResolvedPlatform resolved = launcher_bluetooth_platform::resolve(inspection);
        assert(resolved.mode == PlatformMode::FailClosed);
        assert(resolved.fail_closed);
        assert(resolved.log_emitted);
        assert(resolved.issue_message.find("buildinfo-conflict") != std::string::npos);
        // The log message never echoes marker/buildinfo content or paths.
        assert(resolved.issue_message.find("cardputerzero") == std::string::npos);
        assert(resolved.issue_message.find(dir.path) == std::string::npos);
        assert(!launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(resolved.mode));
        assert(launcher_bluetooth_rfkill::requires_q_rfkill_safety(resolved.mode));
        assert(!launcher_bluetooth_rfkill::startup_restore_allowed(resolved.mode));

        // The invalid-identity log is rate-limited to one line per process.
        const ResolvedPlatform second = launcher_bluetooth_platform::resolve(inspection);
        assert(second.mode == PlatformMode::FailClosed);
        assert(second.fail_closed);
        assert(!second.log_emitted);
        assert(second.issue_message.empty());
    }

    // A damaged marker is also fail-closed, never falling back to Zero; its
    // reason is not logged a second time in the same process.
    {
        TempDir dir;
        const std::string marker = dir.path + "/platform";
        const std::string buildinfo = dir.path + "/buildinfo";
        assert(write_regular(marker, "cardputerzero\n"));
        const auto inspection = launcher_platform::inspect_product_platform(marker, buildinfo, policy);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "marker-invalid-content");
        const std::string marker_message =
            launcher_platform::product_platform_issue_message(inspection);
        assert(marker_message.find("marker-invalid-content") != std::string::npos);
        assert(marker_message.find("cardputerzero") == std::string::npos);
        assert(marker_message.find(dir.path) == std::string::npos);
        const ResolvedPlatform resolved = launcher_bluetooth_platform::resolve(inspection);
        assert(resolved.mode == PlatformMode::FailClosed);
        assert(resolved.fail_closed);
        assert(!resolved.log_emitted);
        assert(resolved.issue_message.empty());
        assert(!launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(resolved.mode));
        assert(launcher_bluetooth_rfkill::requires_q_rfkill_safety(resolved.mode));
        assert(!launcher_bluetooth_rfkill::startup_restore_allowed(resolved.mode));
    }
    {
        TempDir dir;
        const std::string target = dir.path + "/target";
        const std::string marker = dir.path + "/platform";
        assert(write_regular(target, "cardputerq\n"));
        assert(::symlink(target.c_str(), marker.c_str()) == 0);
        const auto inspection = launcher_platform::inspect_product_platform(
            marker, dir.path + "/buildinfo", policy);
        assert(inspection.policy == ProductPlatformPolicy::FailClosed);
        assert(inspection.reason == "marker-invalid-symlink");
        const ResolvedPlatform resolved = launcher_bluetooth_platform::resolve(inspection);
        assert(resolved.mode == PlatformMode::FailClosed);
        assert(resolved.fail_closed);
        assert(!resolved.log_emitted);
    }

    // Explicit toggles under fail-closed follow Q safety, never Zero's direct
    // path: soft block unblocks first, hard/mixed refuse.
    {
        launcher_bluetooth_rfkill::RfkillSample soft;
        soft.state = launcher_bluetooth_rfkill::RfkillState::Soft;
        launcher_bluetooth_rfkill::RfkillSample hard;
        hard.state = launcher_bluetooth_rfkill::RfkillState::Hard;
        launcher_bluetooth_rfkill::RfkillSample mixed;
        mixed.state = launcher_bluetooth_rfkill::RfkillState::Mixed;
        assert(launcher_bluetooth_rfkill::plan_manual_power(PlatformMode::FailClosed, true, soft).action ==
               launcher_bluetooth_rfkill::ManualPowerAction::UnblockThenPowerOn);
        assert(launcher_bluetooth_rfkill::plan_manual_power(PlatformMode::FailClosed, true, hard).action ==
               launcher_bluetooth_rfkill::ManualPowerAction::Refuse);
        assert(launcher_bluetooth_rfkill::plan_manual_power(PlatformMode::FailClosed, true, mixed).action ==
               launcher_bluetooth_rfkill::ManualPowerAction::Refuse);
    }

    return 0;
}
