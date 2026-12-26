/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../../../SDK/components/utilities/include/doctest.h"

#include "service_handoff.h"

#include <string>
#include <vector>

namespace {

std::string joined(const std::vector<std::string> &args)
{
    std::string result;
    for (const std::string &arg : args) {
        if (!result.empty()) result += ' ';
        result += arg;
    }
    return result;
}

}  // namespace

TEST_CASE("service handoff")
{
    using namespace launch_wizard;

    std::vector<std::string> calls;
    std::string error = enable_applaunch_after_reboot(
        "cardputer", 1000,
        [&calls](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return HandoffCommandResult{};
        });
    CHECK_MESSAGE(error.empty(), "next-boot APPLaunch enable returned an error");
    CHECK_MESSAGE(calls.size() == 6, "next-boot enable did not run all user-scoped steps");
    if (calls.size() == 6) {
        CHECK_MESSAGE(calls[0] == "systemctl --global disable APPLaunch.service",
                      "next-boot enable did not remove legacy global configuration");
        CHECK_MESSAGE(calls[5].find("systemctl --user enable APPLaunch.service") !=
                          std::string::npos,
                      "next-boot enable was not scoped to the configured user");
        CHECK_MESSAGE(calls[5].find("--now") == std::string::npos,
                      "configuration phase attempted to start APPLaunch");
    }

    calls.clear();
    error = enable_applaunch_after_reboot(
        "cardputer", 1000,
        [&calls](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return HandoffCommandResult{1, "injected enable failure"};
        });
    CHECK_MESSAGE(error.find("injected enable failure") != std::string::npos,
                  "next-boot enable failure discarded diagnostics");

    calls.clear();
    bool active = false;
    error = handoff_to_applaunch(
        "cardputer", 1000,
        [&calls](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return HandoffCommandResult{};
        },
        {}, &active);
    CHECK_MESSAGE(error.empty(), "successful handoff returned an error");
    CHECK_MESSAGE(active, "successful handoff did not report APPLaunch active");
    CHECK_MESSAGE(calls.size() == 8, "successful handoff did not run all steps");
    if (calls.size() == 8) {
        CHECK_MESSAGE(calls[0] == "systemctl --global disable APPLaunch.service",
                      "handoff did not remove legacy global configuration");
        CHECK_MESSAGE(calls[5].find("enable --now APPLaunch.service") != std::string::npos,
                      "APPLaunch was not started while being enabled");
        CHECK_MESSAGE(calls[6].find("is-active --quiet APPLaunch.service") != std::string::npos,
                      "APPLaunch active state was not verified");
        CHECK_MESSAGE(calls[7] == "systemctl disable LaunchWizard.service",
                      "LaunchWizard was not disabled last");
        CHECK_MESSAGE(calls[7].find("--now") == std::string::npos,
                      "handoff attempted to stop LaunchWizard with --now");
    }

    for (size_t failed_step = 0; failed_step < 7; ++failed_step) {
        calls.clear();
        bool failed_active = true;
        error = handoff_to_applaunch(
            "cardputer", 1000,
            [&calls, failed_step](const std::vector<std::string> &args) {
                calls.push_back(joined(args));
                if (calls.size() == failed_step + 1)
                    return HandoffCommandResult{1, "injected failure"};
                return HandoffCommandResult{};
            },
            {}, &failed_active);
        CHECK_MESSAGE(!error.empty(), "handoff failure was not diagnosed");
        CHECK_MESSAGE(!failed_active, "pre-active handoff failure reported APPLaunch active");
        CHECK_MESSAGE(error.find("injected failure") != std::string::npos,
                      "command diagnostics were discarded");
        CHECK_MESSAGE(calls.size() == failed_step + 1,
                      "handoff continued after a required step failed");
        bool stopped_wizard = false;
        for (const std::string &call : calls)
            if (call.find("LaunchWizard") != std::string::npos)
                stopped_wizard = true;
        CHECK_MESSAGE(!stopped_wizard, "LaunchWizard was disabled before APPLaunch was active");
    }

    // Marker cleanup must run after APPLaunch is confirmed active and before
    // LaunchWizard.service is disabled. The disable command uses no --now, so
    // the wizard process can finish its own exit path.
    std::vector<std::string> ordered_events;
    bool callback_active = false;
    error = handoff_to_applaunch(
        "cardputer", 1000,
        [&ordered_events](const std::vector<std::string> &args) {
            ordered_events.push_back("cmd: " + joined(args));
            return HandoffCommandResult{};
        },
        [&ordered_events]() {
            ordered_events.push_back("finalize-before-disable");
            return std::string();
        },
        &callback_active);
    CHECK_MESSAGE(error.empty(), "handoff with cleanup callback returned an error");
    CHECK_MESSAGE(callback_active, "handoff with cleanup callback did not report APPLaunch active");
    CHECK_MESSAGE(ordered_events.size() == 9, "handoff did not run the cleanup callback once");
    if (ordered_events.size() == 9) {
        CHECK_MESSAGE(ordered_events[6].find("is-active --quiet APPLaunch.service") !=
                          std::string::npos,
                      "cleanup callback ran before APPLaunch was verified active");
        CHECK_MESSAGE(ordered_events[7] == "finalize-before-disable",
                      "cleanup callback did not run between verification and disable");
        CHECK_MESSAGE(ordered_events[8] == "cmd: systemctl disable LaunchWizard.service",
                      "LaunchWizard disable did not follow the cleanup callback");
        CHECK_MESSAGE(ordered_events[8].find("--now") == std::string::npos,
                      "LaunchWizard disable used --now after cleanup");
    }

    // If the cleanup callback fails, LaunchWizard must stay enabled so the next
    // boot can retry, and the error must be reported.
    calls.clear();
    bool cleanup_failure_active = false;
    error = handoff_to_applaunch(
        "cardputer", 1000,
        [&calls](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return HandoffCommandResult{};
        },
        []() { return std::string("injected marker cleanup failure"); },
        &cleanup_failure_active);
    CHECK_MESSAGE(error == "injected marker cleanup failure",
                  "cleanup callback failure was not propagated");
    CHECK_MESSAGE(cleanup_failure_active,
                  "cleanup callback failure did not report APPLaunch active");
    CHECK_MESSAGE(calls.size() == 7,
                  "handoff disabled LaunchWizard after marker cleanup failed");
    for (const std::string &call : calls)
        CHECK_MESSAGE(call.find("LaunchWizard") == std::string::npos,
                      "LaunchWizard was touched after marker cleanup failed");

    calls.clear();
    bool finalized_before_failed_disable = false;
    bool disable_failure_active = false;
    error = handoff_to_applaunch(
        "cardputer", 1000,
        [&calls](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            if (calls.size() == 8)
                return HandoffCommandResult{1, "disable failed"};
            return HandoffCommandResult{};
        },
        [&finalized_before_failed_disable]() {
            finalized_before_failed_disable = true;
            return std::string();
        },
        &disable_failure_active);
    CHECK_MESSAGE(error.find("APPLaunch is active") != std::string::npos,
                  "Wizard disable failure did not preserve handoff state in its diagnostic");
    CHECK_MESSAGE(error.find("disable failed") != std::string::npos,
                  "Wizard disable failure discarded command diagnostics");
    CHECK_MESSAGE((finalized_before_failed_disable && calls.size() == 8),
                  "marker cleanup did not finish before the failing disable command");
    CHECK_MESSAGE(disable_failure_active,
                  "disable failure after active APPLaunch did not report it active");

    calls.clear();
    error = install_sample_files(
        "cardputer", [&calls](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return HandoffCommandResult{};
        });
    CHECK_MESSAGE(error.empty(), "sample file install returned an error");
    CHECK_MESSAGE(calls.size() == 2, "sample file install did not extract and then delete");
    if (calls.size() == 2) {
        CHECK_MESSAGE(calls[0].rfind("runuser -u cardputer -- sh -c ", 0) == 0,
                      "samples were not extracted as the configured user");
        CHECK_MESSAGE(calls[0].find("unzip -nq /var/template.zip") != std::string::npos,
                      "samples were not extracted without overwriting");
        CHECK_MESSAGE(calls[1] == "rm -f /var/template.zip",
                      "template.zip was not deleted after extraction");
    }

    calls.clear();
    error = install_sample_files(
        "cardputer", [&calls](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return HandoffCommandResult{1, "injected unzip failure"};
        });
    CHECK_MESSAGE(error.find("injected unzip failure") != std::string::npos,
                  "sample extraction failure discarded diagnostics");
    CHECK_MESSAGE(calls.size() == 1, "template.zip was deleted after a failed extraction");

    // Active-state query used when handoff fails early or the wizard retries a
    // boot where APPLaunch is already running.
    calls.clear();
    std::string active_error = "stale error";
    const bool inactive = applaunch_service_is_active(
        "cardputer", 1000,
        [&calls](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return HandoffCommandResult{3, "inactive"};
        },
        &active_error);
    CHECK_MESSAGE(!inactive, "inactive APPLaunch was reported active");
    CHECK_MESSAGE((calls.size() == 1 &&
                   calls[0] ==
                       "runuser -u cardputer -- env XDG_RUNTIME_DIR=/run/user/1000 "
                       "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus "
                       "systemctl --user is-active --quiet APPLaunch.service"),
                  "active-state query did not use the UID 1000 user manager");
    CHECK_MESSAGE(active_error == "inactive", "active-state query discarded diagnostics");

    calls.clear();
    const bool queried_active = applaunch_service_is_active(
        "cardputer", 1000,
        [&calls](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return HandoffCommandResult{0, ""};
        },
        &active_error);
    CHECK_MESSAGE(queried_active, "active APPLaunch was not reported active");
    CHECK_MESSAGE(active_error.empty(), "successful active-state query kept a stale error");

    // Full-OOBE state query: active/transitional/inactive must be distinct from
    // an unreachable user manager, and must not use --quiet.
    const std::string expected_query =
        "runuser -u cardputer -- env XDG_RUNTIME_DIR=/run/user/1000 "
        "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus "
        "systemctl --user is-active APPLaunch.service";
    const std::string expected_stop =
        "runuser -u cardputer -- env XDG_RUNTIME_DIR=/run/user/1000 "
        "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus "
        "systemctl --user --no-block stop APPLaunch.service";
    const struct {
        int code;
        const char *output;
        AppLaunchUserState expected;
    } state_cases[] = {
        {0, "active\n", AppLaunchUserState::Active},
        {3, "activating\n", AppLaunchUserState::Transitional},
        {3, "deactivating\n", AppLaunchUserState::Transitional},
        {3, "inactive\n", AppLaunchUserState::Inactive},
        {3, "failed\n", AppLaunchUserState::Inactive},
        {1, "Failed to connect to bus: No such file or directory\n",
         AppLaunchUserState::Unavailable},
    };
    for (const auto &test_case : state_cases) {
        calls.clear();
        const AppLaunchStateQuery state = query_applaunch_state(
            "cardputer", 1000,
            [&calls, &test_case](const std::vector<std::string> &args) {
                calls.push_back(joined(args));
                return HandoffCommandResult{test_case.code, test_case.output};
            });
        const std::string wrong_state_message =
            "APPLaunch state query returned the wrong state for: " +
            std::string(test_case.output);
        CHECK_MESSAGE(state.state == test_case.expected, wrong_state_message);
        CHECK_MESSAGE((calls.size() == 1 && calls[0] == expected_query),
                      "APPLaunch state query used the wrong command");
    }

    // No user manager: no user-scoped APPLaunch can be running, so stopping is
    // a no-op success (factory first boot before the user manager starts).
    calls.clear();
    AppLaunchStopResult stop = stop_applaunch_service_for_oobe(
        "cardputer", 1000,
        [&calls](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return HandoffCommandResult{
                1, "Failed to connect to bus: No such file or directory\n"};
        },
        [] {});
    CHECK_MESSAGE((stop.stopped && stop.error.empty() && stop.stop_attempts == 0),
                  "unavailable user manager was not treated as nothing to stop");
    CHECK_MESSAGE((calls.size() == 1 && calls[0] == expected_query),
                  "unavailable user manager still issued a stop command");

    std::vector<HandoffCommandResult> scripted;
    std::size_t scripted_index = 0;
    int stop_sleeps = 0;

    // Lingering/rearm boot: the user manager may still be starting. Wait for it
    // and then stop an APPLaunch that came up.
    calls.clear();
    scripted = {
        {1, "Failed to connect to bus: No such file or directory\n"},
        {0, "active\n"},
        {0, ""},
        {3, "inactive\n"}};
    scripted_index = 0;
    stop_sleeps = 0;
    stop = stop_applaunch_service_for_oobe(
        "cardputer", 1000,
        [&calls, &scripted, &scripted_index](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return scripted[scripted_index++];
        },
        [&stop_sleeps] { ++stop_sleeps; }, 2, 2, true);
    CHECK_MESSAGE((stop.stopped && stop.error.empty() && stop.stop_attempts == 1),
                  "rearm stop did not wait for the user manager and stop APPLaunch");
    CHECK_MESSAGE(stop_sleeps == 1,
                  "rearm stop did not wait once for the starting user manager");
    CHECK_MESSAGE((calls.size() == 4 && calls[1] == expected_query &&
                   calls[2] == expected_stop),
                  "rearm stop issued unexpected commands after waiting for the manager");

    // Lingering/rearm boot whose user manager never becomes reachable: explicit
    // error instead of silently assuming nothing is running.
    calls.clear();
    scripted = {
        {1, "Failed to connect to bus: No such file or directory\n"},
        {1, "Failed to connect to bus: No such file or directory\n"}};
    scripted_index = 0;
    stop_sleeps = 0;
    stop = stop_applaunch_service_for_oobe(
        "cardputer", 1000,
        [&calls, &scripted, &scripted_index](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return scripted[scripted_index++];
        },
        [&stop_sleeps] { ++stop_sleeps; }, 2, 2, true);
    CHECK_MESSAGE((!stop.stopped && stop.stop_attempts == 0 &&
                   stop.error.find("user manager is unreachable") != std::string::npos),
                  "unreachable manager on a rearm boot was silently ignored");
    CHECK_MESSAGE(stop_sleeps == 1,
                  "rearm stop did not bound waiting for an unreachable user manager");

    // Reachable manager with APPLaunch inactive: issue a non-blocking stop and
    // verify inactive (no sleep needed).
    calls.clear();
    scripted = {
        {3, "inactive\n"}, {0, ""}, {3, "inactive\n"}};
    scripted_index = 0;
    stop_sleeps = 0;
    stop = stop_applaunch_service_for_oobe(
        "cardputer", 1000,
        [&calls, &scripted, &scripted_index](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return scripted[scripted_index++];
        },
        [&stop_sleeps] { ++stop_sleeps; });
    CHECK_MESSAGE((stop.stopped && stop.error.empty() && stop.stop_attempts == 1),
                  "inactive APPLaunch stop did not verify inactive");
    CHECK_MESSAGE(stop_sleeps == 0, "inactive APPLaunch stop slept unnecessarily");
    CHECK_MESSAGE((calls.size() == 3 && calls[0] == expected_query &&
                   calls[1] == expected_stop && calls[2] == expected_query),
                  "inactive APPLaunch stop issued unexpected commands");

    // Active -> stop -> still active once -> sleep -> inactive.
    calls.clear();
    scripted = {{0, "active\n"}, {0, ""}, {0, "active\n"}, {3, "inactive\n"}};
    scripted_index = 0;
    stop_sleeps = 0;
    stop = stop_applaunch_service_for_oobe(
        "cardputer", 1000,
        [&calls, &scripted, &scripted_index](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return scripted[scripted_index++];
        },
        [&stop_sleeps] { ++stop_sleeps; });
    CHECK_MESSAGE((stop.stopped && stop.error.empty() && stop.stop_attempts == 1),
                  "active APPLaunch stop did not wait for inactive");
    CHECK_MESSAGE(stop_sleeps == 1, "active APPLaunch stop did not delay before re-checking");
    CHECK_MESSAGE((calls.size() == 4 && calls[1] == expected_stop),
                  "active APPLaunch stop issued unexpected commands");

    // Transitional (activating) is treated as active and stopped.
    calls.clear();
    scripted = {{3, "activating\n"}, {0, ""}, {3, "inactive\n"}};
    scripted_index = 0;
    stop = stop_applaunch_service_for_oobe(
        "cardputer", 1000,
        [&calls, &scripted, &scripted_index](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return scripted[scripted_index++];
        },
        [] {});
    CHECK_MESSAGE((stop.stopped && stop.error.empty() && stop.stop_attempts == 1),
                  "activating APPLaunch was not stopped");

    // Persistent active state: bounded rounds/polls, explicit error, and no
    // silent success.
    calls.clear();
    int stop_commands = 0;
    int persistent_sleeps = 0;
    stop = stop_applaunch_service_for_oobe(
        "cardputer", 1000,
        [&calls, &stop_commands](const std::vector<std::string> &args) {
            const std::string command = joined(args);
            calls.push_back(command);
            if (command.find("--no-block stop APPLaunch.service") != std::string::npos) {
                ++stop_commands;
                return HandoffCommandResult{1, "stop failed"};
            }
            return HandoffCommandResult{0, "active\n"};
        },
        [&persistent_sleeps] { ++persistent_sleeps; }, 2, 2);
    CHECK_MESSAGE(!stop.stopped, "persistent active APPLaunch was reported stopped");
    CHECK_MESSAGE((stop.stop_attempts == 2 && stop_commands == 2),
                  "persistent active APPLaunch did not use exactly two stop rounds");
    CHECK_MESSAGE(persistent_sleeps == 3,
                  "persistent active APPLaunch did not bound its verification waits");
    CHECK_MESSAGE((stop.error.find("remained active") != std::string::npos &&
                   stop.error.find("stop failed") != std::string::npos),
                  "persistent active APPLaunch error did not report state and diagnostics");

    // Stop command failure is tolerated when the service is verified inactive.
    calls.clear();
    scripted = {{0, "active\n"}, {1, "stop failed"}, {3, "inactive\n"}};
    scripted_index = 0;
    stop = stop_applaunch_service_for_oobe(
        "cardputer", 1000,
        [&calls, &scripted, &scripted_index](const std::vector<std::string> &args) {
            calls.push_back(joined(args));
            return scripted[scripted_index++];
        },
        [] {});
    CHECK_MESSAGE((stop.stopped && stop.error.empty()),
                  "verified inactive APPLaunch was reported failed because stop returned non-zero");
}
