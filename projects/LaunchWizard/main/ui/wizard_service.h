/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef LAUNCH_WIZARD_WIZARD_SERVICE_H
#define LAUNCH_WIZARD_WIZARD_SERVICE_H

#include "wizard_model.h"

#include <string>
#include <vector>
#include <functional>

namespace launch_wizard {

struct WifiScanResult {
    std::vector<WifiNetwork> networks;
    int error = 0;
};

struct ProgressEvent {
    int step;
    int total;
    std::string label;
};

class WizardService {
public:
    static WifiScanResult scan_wifi();
    static WifiConnectionStatus read_wifi_status();
    static std::string connect_wifi(const std::string &ssid,
                                    const std::string &password,
                                    std::string *connected_ip = nullptr,
                                    bool hidden = false);
    static std::string set_manual_time(const std::string &date,
                                       const std::string &time);
    static std::string apply(const WizardModel &model,
                             const std::function<void(const ProgressEvent &)> &progress,
                             const std::function<bool()> &cancelled = {});
    static std::string reboot();
    static bool should_run();
    // Skip-path first boot: when the OOBE is skipped on a factory card (the
    // account was configured by Raspberry Pi Imager), the apply pipeline never
    // runs, so expand the root filesystem here and reboot to let
    // resize2fs_once grow it. The image gets one attempt only: it is recorded
    // before raspi-config runs, so a failure or a reboot request that fails is
    // never retried. Returns true when a reboot was issued and the caller must
    // exit; false when the caller should continue with the normal APPLaunch
    // handoff (already expanded, already attempted, or expansion failed).
    static bool expand_rootfs_for_skipped_boot();
    // Skip-path handoff to APPLaunch. Returns 0 on success, 2 when APPLaunch is
    // active (desktop/handoff failed with APPLaunch already running), and 3 for
    // any other configured-skip failure. Callers must exit without drawing the
    // full OOBE for 2/3; LaunchWizard.service remains enabled for the next boot
    // to retry. The return value never selects the full wizard fallback.
    static int finish_configured_system();
    // Queries UID 1000's user-mode APPLaunch.service. Dry-run/test builds use
    // the LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE hook and never touch systemd.
    static bool applaunch_is_active();
    // Full-OOBE pre-draw guard: best-effort stop and verify inactive of UID
    // 1000 user-mode APPLaunch.service so the keyboard guide and wizard never
    // draw over the running launcher. Returns empty on success/inactive, or a
    // diagnostic when APPLaunch remains active after bounded retries.
    static std::string stop_applaunch_for_oobe();
    // Consumes pi-gen's one-shot marker and runs the keyboard tutorial before
    // the OOBE decision. Returns once the guide exits or fails to start.
    static void run_keyboard_guide();
};

}  // namespace launch_wizard

#endif
