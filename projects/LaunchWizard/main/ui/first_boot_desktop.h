/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef LAUNCH_WIZARD_FIRST_BOOT_DESKTOP_H
#define LAUNCH_WIZARD_FIRST_BOOT_DESKTOP_H

#include <functional>
#include <string>
#include <vector>

namespace launch_wizard {

struct DesktopCommandResult {
    int code = 0;
    std::string output;
};

using DesktopCommandRunner =
    std::function<DesktopCommandResult(const std::vector<std::string> &)>;

struct LightdmAutologinConfig {
    bool found = false;
    bool ambiguous = false;
    std::string user;
};

// Reads the LightDM configuration files below `root` in LightDM's load order:
// /usr/share/lightdm/lightdm.conf.d, /usr/local/share/lightdm/lightdm.conf.d,
// /etc/xdg/lightdm/lightdm.conf.d and /etc/lightdm/lightdm.conf.d (each sorted
// by filename), followed by /etc/lightdm/lightdm.conf, which has the highest
// priority. It reports the effective [Seat:*] autologin-user and flags
// conflicting seat-specific overrides.
LightdmAutologinConfig read_lightdm_autologin_config(const std::string &root);

// Parses the output of `lightdm --show-config` and reports the effective
// autologin-user in the same form as read_lightdm_autologin_config().
LightdmAutologinConfig parse_lightdm_show_config(const std::string &output);

// Resolves the filesystem root used by desktop finalization. The
// LAUNCH_WIZARD_DESKTOP_ROOT override is honored only when allow_override is
// true (dry-run/test builds); production builds always use "/".
std::string resolve_desktop_finalize_root(bool allow_override,
                                          const char *override_root);

struct DesktopFinalizeOptions {
    // Filesystem root: "/" on the device, a temporary directory in tests.
    std::string root = "/";
    std::function<void(const std::string &)> log;
    // chown the per-user piwiz autostart entry to the UID 1000 account. Only
    // effective when the process runs as root; tests can disable it.
    bool apply_user_ownership = true;
};

struct DesktopFinalizeResult {
    bool lightdm_present = false;
    bool raspi_config_present = false;
    bool desktop_present = false;
    bool ran_desktop_setup = false;
    bool verified = false;
    bool verified_via_tool = false;
    std::string autologin_conf_path;
    std::string error;
};

// Finishes first-boot desktop state on a CardputerZero image. Used both by the
// full OOBE (apply step 6) and by the Imager skip path before the APPLaunch
// handoff. Idempotent. On a lite image without LightDM/desktop only the
// upstream first-boot leftovers are cleaned and the run succeeds, so the
// required apply step never fails because desktop tools are missing.
DesktopFinalizeResult finalize_first_boot_desktop(
    const std::string &user, const DesktopCommandRunner &run,
    const DesktopFinalizeOptions &options = {});

}  // namespace launch_wizard

#endif
