/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "first_boot_entry.h"

namespace launch_wizard {
namespace {

void set_outcome(FirstBootEntryOutcome *outcome, FirstBootEntryOutcome value)
{
    if (outcome)
        *outcome = value;
}

bool query_applaunch_active(const FirstBootEntryOps &ops)
{
    return ops.applaunch_is_active && ops.applaunch_is_active();
}

int run_configured_skip(const FirstBootEntryOps &ops,
                        const std::function<void(const std::string &)> &log,
                        FirstBootEntryOutcome *outcome, bool active_observed)
{
    log("first-boot desktop is not active");
    for (int attempt = 1; attempt <= kConfiguredSkipAttempts; ++attempt) {
        const int result =
            ops.finish_configured_system ? ops.finish_configured_system() : 3;
        if (result == 0) {
            // If APPLaunch was already active before skip finalization, report
            // that outcome even when the cleanup/handoff completed cleanly.
            set_outcome(outcome, active_observed
                                     ? FirstBootEntryOutcome::ExitAlreadyActive
                                     : FirstBootEntryOutcome::HandedOff);
            return 0;
        }
        const bool active = result == 2 || query_applaunch_active(ops);
        if (active) {
            log("APPLaunch is already active; exiting without drawing the wizard");
            set_outcome(outcome, FirstBootEntryOutcome::ExitAlreadyActive);
            return 0;
        }
        if (attempt < kConfiguredSkipAttempts) {
            log("configured-system handoff failed; retrying");
            if (ops.sleep_before_retry)
                ops.sleep_before_retry();
        }
    }
    log("configured-system handoff failed; exiting without starting the OOBE; "
        "LaunchWizard.service remains enabled for the next boot");
    set_outcome(outcome, FirstBootEntryOutcome::ExitConfiguredFailure);
    return 0;
}

}  // namespace

int run_first_boot_entry(bool force, const FirstBootEntryOps &ops,
                         FirstBootEntryOutcome *outcome)
{
    const auto log = [&ops](const std::string &message) {
        if (ops.log)
            ops.log(message);
    };

    if (force) {
        set_outcome(outcome, FirstBootEntryOutcome::WizardRan);
        return ops.run_wizard ? ops.run_wizard() : 1;
    }

    // Decide the path before drawing anything so only configured-skip boots
    // suppress UI when APPLaunch already owns the display. Full OOBE (factory or
    // rearm) always shows the guide and wizard.
    const bool should_run = ops.should_run_wizard && ops.should_run_wizard();
    if (!should_run) {
        if (query_applaunch_active(ops)) {
            log("APPLaunch is already active; skipping the keyboard guide and wizard");
            return run_configured_skip(ops, log, outcome, true);
        }
        if (ops.run_keyboard_guide)
            ops.run_keyboard_guide();
        return run_configured_skip(ops, log, outcome, false);
    }

    // Full OOBE (factory first boot, rearm, or legacy piwiz): never skip the
    // guide/wizard. Best-effort stop APPLaunch before each drawing phase so two
    // UIs do not overlap; a stop failure is reported explicitly, and the OOBE
    // still proceeds because rearm must remain usable.
    const auto stop_before_drawing = [&ops, &log](const char *phase) {
        if (!ops.stop_applaunch_for_oobe)
            return;
        const std::string error = ops.stop_applaunch_for_oobe();
        if (!error.empty()) {
            log(std::string("could not stop APPLaunch before ") + phase + ": " +
                error + "; continuing with the OOBE");
        }
    };

    stop_before_drawing("the keyboard guide");
    if (ops.run_keyboard_guide)
        ops.run_keyboard_guide();
    stop_before_drawing("the setup wizard");

    set_outcome(outcome, FirstBootEntryOutcome::WizardRan);
    return ops.run_wizard ? ops.run_wizard() : 1;
}

}  // namespace launch_wizard
