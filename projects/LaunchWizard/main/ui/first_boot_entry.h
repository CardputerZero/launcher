/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef LAUNCH_WIZARD_FIRST_BOOT_ENTRY_H
#define LAUNCH_WIZARD_FIRST_BOOT_ENTRY_H

#include <functional>
#include <string>

namespace launch_wizard {

// Number of configured-system skip attempts (initial attempt plus one retry)
// made in a single boot before leaving the unit enabled for the next boot.
inline constexpr int kConfiguredSkipAttempts = 2;
// Delay between configured-system skip attempts.
inline constexpr int kConfiguredSkipRetryDelayMs = 1000;

// Why run_first_boot_entry() ended. ExitAlreadyActive has numeric value 2,
// matching WizardService::finish_configured_system().
enum class FirstBootEntryOutcome {
    WizardRan = 0,
    HandedOff = 1,
    ExitAlreadyActive = 2,
    ExitConfiguredFailure = 3,
};

struct FirstBootEntryOps {
    std::function<void()> run_keyboard_guide;
    std::function<bool()> should_run_wizard;
    // Returns 0 on success, 2 when APPLaunch is active, 3 for a configured
    // skip failure that must not fall through to the full OOBE.
    std::function<int()> finish_configured_system;
    // Only used by the configured-skip path to avoid drawing over APPLaunch.
    std::function<bool()> applaunch_is_active;
    // Full-OOBE pre-draw guard: best-effort stop of UID 1000 APPLaunch.service
    // before the keyboard guide and before the wizard. Returns empty on
    // success/inactive or a diagnostic when APPLaunch remains active.
    std::function<std::string()> stop_applaunch_for_oobe;
    std::function<int()> run_wizard;
    std::function<void(const std::string &)> log;
    std::function<void()> sleep_before_retry;
};

// Runs the first-boot entry flow. Only the configured-skip path uses APPLaunch
// active state to suppress UI; a skip boot with APPLaunch already active runs
// its finalization without the keyboard guide or wizard. The full OOBE path
// (factory marker, rearm marker or legacy piwiz) always shows the keyboard
// guide and wizard: before each is drawn it calls stop_applaunch_for_oobe() and
// logs an explicit error if APPLaunch could not be stopped, but still proceeds
// so "Run Setup Again" remains usable. Returns the process exit code. Handled
// exits without a wizard (already-active skip, or a configured-skip failure
// after bounded retries) return 0 so systemd's Restart=on-failure does not
// immediately restart LaunchWizard in a loop; the unit stays enabled for the
// next boot to retry. `outcome` (when non-null) records why the flow ended.
int run_first_boot_entry(bool force, const FirstBootEntryOps &ops,
                         FirstBootEntryOutcome *outcome = nullptr);

}  // namespace launch_wizard

#endif
