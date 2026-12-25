/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef LAUNCH_WIZARD_SERVICE_HANDOFF_H
#define LAUNCH_WIZARD_SERVICE_HANDOFF_H

#include <functional>
#include <string>
#include <vector>

namespace launch_wizard {

struct HandoffCommandResult {
    int code = 0;
    std::string output;
};

using HandoffCommandRunner =
    std::function<HandoffCommandResult(const std::vector<std::string> &)>;

// Enables APPLaunch only for the configured account. The user manager is
// started explicitly so this does not create a global link for greeter users.
std::string enable_applaunch_after_reboot(const std::string &user,
                                          unsigned int uid,
                                          const HandoffCommandRunner &run);

// Queries the configured user's systemd manager for APPLaunch.service. Returns
// true only when `systemctl --user is-active --quiet APPLaunch.service` exits 0;
// `error` receives command output when the query failed.
bool applaunch_service_is_active(const std::string &user, unsigned int uid,
                                 const HandoffCommandRunner &run,
                                 std::string *error = nullptr);

enum class AppLaunchUserState {
    Active,
    Transitional,
    Inactive,
    Unavailable,
};

struct AppLaunchStateQuery {
    AppLaunchUserState state = AppLaunchUserState::Unavailable;
    int code = -1;
    std::string output;
};

// Queries the configured user's systemd manager for APPLaunch.service, keeping
// active/activating states distinct from an unreachable user manager.
AppLaunchStateQuery query_applaunch_state(const std::string &user,
                                          unsigned int uid,
                                          const HandoffCommandRunner &run);

inline constexpr int kAppLaunchStopRounds = 2;
inline constexpr int kAppLaunchStopVerifyAttempts = 8;
inline constexpr int kAppLaunchStopPollMs = 250;

struct AppLaunchStopResult {
    bool stopped = false;
    int stop_attempts = 0;
    AppLaunchUserState last_state = AppLaunchUserState::Unavailable;
    std::string error;
};

// Stops and verifies inactive UID 1000 user-mode APPLaunch.service before the
// full OOBE draws the keyboard guide or wizard. An unreachable user manager
// means no user-scoped APPLaunch can be running and is treated as success,
// unless wait_for_user_manager is set (lingering/rearm boot): then the manager
// is polled up to verify_attempts times and an unreachable manager is reported
// as an error. Stop commands are non-blocking (`--no-block`); the state is then
// polled up to retries * verify_attempts times. Returns a diagnostic when the
// service stays active after all bounded retries.
AppLaunchStopResult stop_applaunch_service_for_oobe(
    const std::string &user, unsigned int uid,
    const HandoffCommandRunner &run,
    const std::function<void()> &sleep_before_retry,
    int max_stop_rounds = kAppLaunchStopRounds,
    int verify_attempts = kAppLaunchStopVerifyAttempts,
    bool wait_for_user_manager = false);

// Starts and verifies APPLaunch before disabling LaunchWizard. On failure the
// remaining commands are not run, so the currently visible wizard stays up.
// `finalize_before_disable` runs after APPLaunch is confirmed active and before
// LaunchWizard.service is disabled, so the caller can persist the first-boot
// marker cleanup before the unit stops being enabled. LaunchWizard is disabled
// without `--now`: the caller exits normally after this returns, so the
// cleanup is never cut short by a self-stop signal.
// When `applaunch_active` is non-null it reports whether APPLaunch.service was
// confirmed active before a later cleanup/disable step failed, so the caller
// can avoid drawing another UI over the running launcher.
std::string handoff_to_applaunch(
    const std::string &user, unsigned int uid,
    const HandoffCommandRunner &run,
    const std::function<std::string()> &finalize_before_disable = {},
    bool *applaunch_active = nullptr);

// Copies the image's sample files into the user's ~/Downloads, then deletes
// /var/template.zip so this happens exactly once per image. The zip is deleted
// only after a successful extraction; nothing here blocks the handoff, so the
// caller only logs a returned warning.
std::string install_sample_files(const std::string &user,
                                 const HandoffCommandRunner &run);

}  // namespace launch_wizard

#endif
