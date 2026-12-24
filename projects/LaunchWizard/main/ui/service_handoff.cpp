/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "service_handoff.h"

#include <sstream>

namespace launch_wizard {
namespace {

std::string command_error(const char *step, const HandoffCommandResult &result)
{
    std::string error = step;
    if (!result.output.empty()) error += ": " + result.output;
    return error;
}

std::string trimmed_line(const std::string &line)
{
    const std::string whitespace = " \t\r\n";
    const std::string::size_type first = line.find_first_not_of(whitespace);
    if (first == std::string::npos)
        return {};
    const std::string::size_type last = line.find_last_not_of(whitespace);
    return line.substr(first, last - first + 1);
}

const char *state_name(AppLaunchUserState state)
{
    switch (state) {
    case AppLaunchUserState::Active:
        return "active";
    case AppLaunchUserState::Transitional:
        return "activating/deactivating";
    case AppLaunchUserState::Inactive:
        return "inactive";
    case AppLaunchUserState::Unavailable:
        return "unavailable";
    }
    return "unknown";
}

}  // namespace

std::string install_sample_files(const std::string &user,
                                 const HandoffCommandRunner &run)
{
    HandoffCommandResult result = run(
        {"runuser", "-u", user, "--", "sh", "-c",
         "[ ! -e /var/template.zip ] || "
         "unzip -nq /var/template.zip -d \"$HOME/Downloads\""});
    if (result.code != 0)
        return command_error("Failed to copy the sample files", result);
    result = run({"rm", "-f", "/var/template.zip"});
    return result.code == 0
        ? std::string()
        : command_error("Failed to remove /var/template.zip", result);
}

std::string enable_applaunch_after_reboot(const std::string &user,
                                          unsigned int uid,
                                          const HandoffCommandRunner &run)
{
    const std::string uid_text = std::to_string(uid);
    const std::string runtime_dir = "XDG_RUNTIME_DIR=/run/user/" + uid_text;
    const std::string bus_address =
        "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/" + uid_text + "/bus";
    const std::vector<std::vector<std::string>> commands = {
        {"systemctl", "--global", "disable", "APPLaunch.service"},
        {"loginctl", "enable-linger", user},
        {"systemctl", "daemon-reload"},
        {"systemctl", "start", "user@" + uid_text + ".service"},
        {"runuser", "-u", user, "--", "env", runtime_dir, bus_address,
         "systemctl", "--user", "daemon-reload"},
        {"runuser", "-u", user, "--", "env", runtime_dir, bus_address,
         "systemctl", "--user", "enable", "APPLaunch.service"},
    };
    for (const auto &command : commands) {
        const HandoffCommandResult result = run(command);
        if (result.code != 0)
            return command_error(
                "Failed to enable APPLaunch.service for the configured user",
                result);
    }
    return {};
}

bool applaunch_service_is_active(const std::string &user, unsigned int uid,
                                 const HandoffCommandRunner &run,
                                 std::string *error)
{
    if (error)
        error->clear();
    const std::string uid_text = std::to_string(uid);
    const HandoffCommandResult result = run({
        "runuser", "-u", user, "--", "env",
        "XDG_RUNTIME_DIR=/run/user/" + uid_text,
        "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/" + uid_text + "/bus",
        "systemctl", "--user", "is-active", "--quiet", "APPLaunch.service",
    });
    if (result.code == 0)
        return true;
    if (error && !result.output.empty())
        *error = result.output;
    return false;
}

AppLaunchStateQuery query_applaunch_state(const std::string &user,
                                          unsigned int uid,
                                          const HandoffCommandRunner &run)
{
    const std::string uid_text = std::to_string(uid);
    const HandoffCommandResult result = run({
        "runuser", "-u", user, "--", "env",
        "XDG_RUNTIME_DIR=/run/user/" + uid_text,
        "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/" + uid_text + "/bus",
        "systemctl", "--user", "is-active", "APPLaunch.service",
    });
    AppLaunchStateQuery query;
    query.code = result.code;
    query.output = result.output;

    bool saw_inactive = false;
    std::istringstream lines(result.output);
    std::string line;
    while (std::getline(lines, line)) {
        const std::string token = trimmed_line(line);
        if (token == "active") {
            query.state = AppLaunchUserState::Active;
            return query;
        }
        if (token == "activating" || token == "deactivating" ||
            token == "reloading") {
            query.state = AppLaunchUserState::Transitional;
            return query;
        }
        if (token == "inactive" || token == "failed" || token == "unknown" ||
            token == "maintenance")
            saw_inactive = true;
    }
    if (saw_inactive) {
        query.state = AppLaunchUserState::Inactive;
    } else if (result.code == 0) {
        query.state = AppLaunchUserState::Active;
    } else {
        query.state = AppLaunchUserState::Unavailable;
    }
    return query;
}

AppLaunchStopResult stop_applaunch_service_for_oobe(
    const std::string &user, unsigned int uid,
    const HandoffCommandRunner &run,
    const std::function<void()> &sleep_before_retry,
    int max_stop_rounds, int verify_attempts, bool wait_for_user_manager)
{
    AppLaunchStopResult result;
    if (user.empty() || user == "root") {
        result.error = "UID 1000 user is unavailable; cannot stop APPLaunch.service";
        return result;
    }
    if (max_stop_rounds < 1)
        max_stop_rounds = 1;
    if (verify_attempts < 1)
        verify_attempts = 1;

    AppLaunchStateQuery state = query_applaunch_state(user, uid, run);
    result.last_state = state.state;
    if (state.state == AppLaunchUserState::Unavailable) {
        if (!wait_for_user_manager) {
            // No user manager means no user-scoped APPLaunch process can own
            // the display (the factory first-boot case before the keyboard
            // guide starts the user manager).
            result.stopped = true;
            return result;
        }
        // A lingering user manager/rearm boot may still be starting up; wait
        // for it before deciding there is nothing to stop.
        for (int poll = 2; poll <= verify_attempts; ++poll) {
            if (sleep_before_retry)
                sleep_before_retry();
            state = query_applaunch_state(user, uid, run);
            result.last_state = state.state;
            if (state.state != AppLaunchUserState::Unavailable)
                break;
        }
        if (state.state == AppLaunchUserState::Unavailable) {
            result.error = "UID 1000 user manager is unreachable; cannot confirm "
                           "APPLaunch.service is inactive";
            return result;
        }
    }

    const std::string uid_text = std::to_string(uid);
    const std::vector<std::string> stop_command = {
        "runuser", "-u", user, "--", "env",
        "XDG_RUNTIME_DIR=/run/user/" + uid_text,
        "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/" + uid_text + "/bus",
        "systemctl", "--user", "--no-block", "stop", "APPLaunch.service",
    };
    std::string last_stop_output;
    for (int round = 1; round <= max_stop_rounds; ++round) {
        ++result.stop_attempts;
        const HandoffCommandResult stop = run(stop_command);
        if (stop.code != 0 && !stop.output.empty())
            last_stop_output = stop.output;
        for (int verify = 1; verify <= verify_attempts; ++verify) {
            state = query_applaunch_state(user, uid, run);
            result.last_state = state.state;
            if (state.state == AppLaunchUserState::Inactive ||
                state.state == AppLaunchUserState::Unavailable) {
                result.stopped = true;
                result.error.clear();
                return result;
            }
            if (verify < verify_attempts && sleep_before_retry)
                sleep_before_retry();
        }
        if (round < max_stop_rounds && sleep_before_retry)
            sleep_before_retry();
    }

    result.stopped = false;
    result.error = "APPLaunch.service for UID " + uid_text + " remained " +
                   state_name(result.last_state) + " after " +
                   std::to_string(result.stop_attempts) + " stop attempt(s)";
    if (!last_stop_output.empty())
        result.error += ": " + last_stop_output;
    return result;
}

std::string handoff_to_applaunch(
    const std::string &user, unsigned int uid,
    const HandoffCommandRunner &run,
    const std::function<std::string()> &finalize_before_disable,
    bool *applaunch_active)
{
    if (applaunch_active)
        *applaunch_active = false;
    const std::string uid_text = std::to_string(uid);
    const std::string runtime_dir = "XDG_RUNTIME_DIR=/run/user/" + uid_text;
    const std::string bus_address =
        "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/" + uid_text + "/bus";
    const std::vector<std::string> user_systemctl = {
        "runuser", "-u", user, "--", "env", runtime_dir, bus_address,
        "systemctl", "--user",
    };

    const auto required = [&run](const char *step,
                                 const std::vector<std::string> &args) {
        HandoffCommandResult result = run(args);
        return result.code == 0 ? std::string() : command_error(step, result);
    };

    std::string error = required(
        "Failed to remove global APPLaunch enablement",
        {"systemctl", "--global", "disable", "APPLaunch.service"});
    if (!error.empty()) return error;

    error = required(
        "Failed to enable the APPLaunch user manager",
        {"loginctl", "enable-linger", user});
    if (!error.empty()) return error;

    error = required("Failed to reload system services",
                     {"systemctl", "daemon-reload"});
    if (!error.empty()) return error;

    error = required("Failed to start the APPLaunch user manager",
                     {"systemctl", "start", "user@" + uid_text + ".service"});
    if (!error.empty()) return error;

    std::vector<std::string> args = user_systemctl;
    args.push_back("daemon-reload");
    error = required("Failed to reload APPLaunch user services", args);
    if (!error.empty()) return error;

    args = user_systemctl;
    args.insert(args.end(), {"enable", "--now", "APPLaunch.service"});
    error = required("Failed to enable and start APPLaunch.service", args);
    if (!error.empty()) return error;

    std::string active_error;
    if (!applaunch_service_is_active(user, uid, run, &active_error)) {
        error = "APPLaunch.service did not become active";
        if (!active_error.empty())
            error += ": " + active_error;
        return error;
    }
    if (applaunch_active)
        *applaunch_active = true;

    if (finalize_before_disable) {
        error = finalize_before_disable();
        if (!error.empty()) return error;
    }

    // Disable without --now: stopping LaunchWizard here would terminate this
    // process before the caller has persisted the first-boot marker cleanup
    // and synced it to disk. The caller exits normally after this returns.
    return required("APPLaunch is active, but LaunchWizard could not be disabled",
                    {"systemctl", "disable", "LaunchWizard.service"});
}

}  // namespace launch_wizard
