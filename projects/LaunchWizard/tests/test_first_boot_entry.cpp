/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

// Covers the first-boot entry flow shared by main.cpp and the configured-skip
// retry policy, including rearm/full-OOBE APPLaunch stop handling and the
// actual main() argument/exit behaviour.

#include "application.h"
#include "first_boot_entry.h"
#include "wizard_key_sound.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

int failures = 0;

void expect(bool condition, const std::string &message)
{
    if (!condition) {
        std::cerr << "first boot entry test failed: " << message << '\n';
        ++failures;
    }
}

class SilenceStdio {
public:
    SilenceStdio()
    {
        std::fflush(stdout);
        std::fflush(stderr);
        saved_out_ = dup(STDOUT_FILENO);
        saved_err_ = dup(STDERR_FILENO);
        const int null_fd = open("/dev/null", O_WRONLY);
        if (null_fd >= 0) {
            dup2(null_fd, STDOUT_FILENO);
            dup2(null_fd, STDERR_FILENO);
            close(null_fd);
        }
    }

    ~SilenceStdio()
    {
        std::fflush(stdout);
        std::fflush(stderr);
        if (saved_out_ >= 0) {
            dup2(saved_out_, STDOUT_FILENO);
            close(saved_out_);
        }
        if (saved_err_ >= 0) {
            dup2(saved_err_, STDERR_FILENO);
            close(saved_err_);
        }
    }

private:
    int saved_out_ = -1;
    int saved_err_ = -1;
};

struct StubState {
    bool should_run = false;
    bool applaunch_active = false;
    int lvgl_result = 0;
    std::vector<int> finish_results;
    std::size_t finish_index = 0;
    std::vector<std::string> stop_results;
    std::size_t stop_index = 0;
    std::vector<std::string> calls;
};

StubState g_stub;

}  // namespace

int lvgl_main()
{
    g_stub.calls.push_back("lvgl_main");
    return g_stub.lvgl_result;
}

bool launch_wizard_should_run()
{
    g_stub.calls.push_back("should_run");
    return g_stub.should_run;
}

int launch_wizard_finish_configured_system()
{
    g_stub.calls.push_back("finish");
    if (g_stub.finish_index < g_stub.finish_results.size())
        return g_stub.finish_results[g_stub.finish_index++];
    return 0;
}

bool launch_wizard_applaunch_is_active()
{
    g_stub.calls.push_back("applaunch_active");
    return g_stub.applaunch_active;
}

std::string launch_wizard_stop_applaunch_for_oobe()
{
    g_stub.calls.push_back("stop_applaunch");
    if (g_stub.stop_index < g_stub.stop_results.size())
        return g_stub.stop_results[g_stub.stop_index++];
    return {};
}

void launch_wizard_run_keyboard_guide()
{
    g_stub.calls.push_back("keyboard_guide");
}

namespace launch_wizard {

int run_key_sound_worker()
{
    g_stub.calls.push_back("key_sound_worker");
    return 0;
}

}  // namespace launch_wizard

// Include the real program entry with its main renamed so the test can call it
// with controlled wrapper stubs.
#define main launch_wizard_program_main
#include "../main/src/main.cpp"
#undef main

namespace {

int run_program(const std::vector<std::string> &arguments)
{
    unsetenv("LAUNCH_WIZARD_FORCE");
    unsetenv("LAUNCH_WIZARD_PREVIEW");
    std::vector<std::string> storage = arguments;
    std::vector<char *> argv;
    argv.reserve(storage.size() + 1);
    for (std::string &argument : storage)
        argv.push_back(argument.data());
    argv.push_back(nullptr);
    return launch_wizard_program_main(static_cast<int>(storage.size()), argv.data());
}

bool calls_are(const std::vector<std::string> &expected)
{
    return g_stub.calls == expected;
}

void reset_main_stub()
{
    g_stub = {};
    unsetenv("LAUNCH_WIZARD_FORCE");
    unsetenv("LAUNCH_WIZARD_PREVIEW");
}

void test_entry_policy()
{
    using namespace launch_wizard;
    static_assert(static_cast<int>(FirstBootEntryOutcome::ExitAlreadyActive) == 2,
                  "ExitAlreadyActive must stay numeric 2");
    static_assert(static_cast<int>(FirstBootEntryOutcome::ExitConfiguredFailure) == 3,
                  "ExitConfiguredFailure must stay numeric 3");

    struct OpsState {
        bool should_run = false;
        bool active = false;
        std::vector<int> active_results;
        std::vector<int> finish_results;
        std::vector<std::string> stop_results;
        std::size_t finish_index = 0;
        std::size_t active_index = 0;
        std::size_t stop_index = 0;
        int wizard_result = 7;
        int should_run_calls = 0;
        int guide_calls = 0;
        int finish_calls = 0;
        int active_calls = 0;
        int stop_calls = 0;
        int sleep_calls = 0;
        int wizard_calls = 0;
        std::vector<std::string> events;
        std::vector<std::string> log;
    };

    const auto make_ops = [](OpsState &state) {
        FirstBootEntryOps ops;
        ops.should_run_wizard = [&state] {
            ++state.should_run_calls;
            state.events.push_back("should_run");
            return state.should_run;
        };
        ops.run_keyboard_guide = [&state] {
            ++state.guide_calls;
            state.events.push_back("guide");
        };
        ops.finish_configured_system = [&state] {
            ++state.finish_calls;
            state.events.push_back("finish");
            if (state.finish_index < state.finish_results.size())
                return state.finish_results[state.finish_index++];
            return 0;
        };
        ops.applaunch_is_active = [&state] {
            ++state.active_calls;
            state.events.push_back("active");
            if (state.active_index < state.active_results.size())
                return state.active_results[state.active_index++] != 0;
            return state.active;
        };
        ops.stop_applaunch_for_oobe = [&state] {
            ++state.stop_calls;
            state.events.push_back("stop");
            if (state.stop_index < state.stop_results.size())
                return state.stop_results[state.stop_index++];
            return std::string();
        };
        ops.run_wizard = [&state] {
            ++state.wizard_calls;
            state.events.push_back("wizard");
            return state.wizard_result;
        };
        ops.log = [&state](const std::string &message) { state.log.push_back(message); };
        ops.sleep_before_retry = [&state] {
            ++state.sleep_calls;
            state.events.push_back("sleep");
        };
        return ops;
    };

    const auto log_contains = [](const OpsState &state, const std::string &needle) {
        for (const std::string &line : state.log) {
            if (line.find(needle) != std::string::npos)
                return true;
        }
        return false;
    };

    // Normal full OOBE (factory or rearm): stop APPLaunch before the guide and
    // again before the wizard, then show both.
    {
        OpsState state;
        state.should_run = true;
        state.stop_results = {"", ""};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::HandedOff;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 7, "full OOBE did not propagate the wizard exit code");
        expect(outcome == FirstBootEntryOutcome::WizardRan, "full OOBE outcome mismatch");
        expect(state.events ==
                   std::vector<std::string>({"should_run", "stop", "guide", "stop",
                                             "wizard"}),
               "full OOBE did not stop APPLaunch around the guide and wizard");
        expect(state.guide_calls == 1 && state.wizard_calls == 1 &&
                   state.finish_calls == 0 && state.active_calls == 0 &&
                   state.stop_calls == 2,
               "full OOBE ran unexpected steps");
    }

    // Rearm (or legacy piwiz) full OOBE with APPLaunch active: must still show
    // the keyboard guide and OOBE, never suppress them via the active check.
    {
        OpsState state;
        state.should_run = true;
        state.active = true;
        state.stop_results = {"", ""};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::HandedOff;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 7, "rearm OOBE with active APPLaunch was skipped or failed");
        expect(outcome == FirstBootEntryOutcome::WizardRan,
               "rearm OOBE outcome mismatch");
        expect(state.events ==
                   std::vector<std::string>({"should_run", "stop", "guide", "stop",
                                             "wizard"}),
               "rearm OOBE did not show the guide/wizard after stopping APPLaunch");
        expect(state.guide_calls == 1 && state.wizard_calls == 1 &&
                   state.active_calls == 0,
               "rearm OOBE used the skip-path active suppression");
    }

    // Factory first-boot abnormal state (APPLaunch active): stop succeeds/fails
    // explicitly, but the OOBE still runs because factory setup must not be
    // suppressed.
    {
        OpsState state;
        state.should_run = true;
        state.active = true;
        state.stop_results = {"", "still active"};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::HandedOff;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 7, "factory OOBE with active APPLaunch was skipped");
        expect(outcome == FirstBootEntryOutcome::WizardRan,
               "factory OOBE active outcome mismatch");
        expect(state.events ==
                   std::vector<std::string>({"should_run", "stop", "guide", "stop",
                                             "wizard"}),
               "factory OOBE active did not reach guide/wizard");
        expect(log_contains(state, "could not stop APPLaunch before the setup wizard") &&
                   log_contains(state, "still active"),
               "stop failure before the wizard was not reported explicitly");
        expect(state.guide_calls == 1 && state.wizard_calls == 1,
               "factory OOBE active did not show guide and wizard");
    }

    // Stop failure on both phases: explicit errors, retries owned by the stop
    // helper, and the wizard still appears (stop is best-effort).
    {
        OpsState state;
        state.should_run = true;
        state.stop_results = {"stop failed", "stop failed"};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::HandedOff;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 7, "full OOBE with stop failure did not run the wizard");
        expect(outcome == FirstBootEntryOutcome::WizardRan,
               "full OOBE stop failure outcome mismatch");
        expect(log_contains(state, "could not stop APPLaunch before the keyboard guide") &&
                   log_contains(state, "could not stop APPLaunch before the setup wizard"),
               "stop failures were not reported for both drawing phases");
        expect(state.guide_calls == 1 && state.wizard_calls == 1,
               "full OOBE stop failure suppressed the guide or wizard");
    }

    // Force/test mode bypasses detection, skip handling, active suppression and
    // the APPLaunch stop guard.
    {
        OpsState state;
        state.should_run = false;
        state.active = true;
        state.finish_results = {3};
        state.stop_results = {"stop failed"};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::HandedOff;
        const int code = run_first_boot_entry(true, make_ops(state), &outcome);
        expect(code == 7, "force mode did not propagate the wizard exit code");
        expect(outcome == FirstBootEntryOutcome::WizardRan, "force mode outcome mismatch");
        expect(state.events == std::vector<std::string>({"wizard"}),
               "force mode did not bypass first-boot detection");
    }

    // Skip path, APPLaunch inactive: run the keyboard guide, then finalize.
    {
        OpsState state;
        state.should_run = false;
        state.active_results = {0};
        state.finish_results = {0};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::ExitConfiguredFailure;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 0, "successful skip handoff returned a non-zero code");
        expect(outcome == FirstBootEntryOutcome::HandedOff, "skip handoff outcome mismatch");
        expect(state.events ==
                   std::vector<std::string>({"should_run", "active", "guide", "finish"}),
               "skip handoff did not check active after path decision");
        expect(state.finish_calls == 1 && state.guide_calls == 1 &&
                   state.sleep_calls == 0 && state.wizard_calls == 0 &&
                   state.stop_calls == 0,
               "successful skip handoff ran unexpected steps");
    }

    // Skip path where a previous boot left APPLaunch active: no guide/wizard,
    // but finalization still runs to disable LaunchWizard and clear markers.
    {
        OpsState state;
        state.should_run = false;
        state.active_results = {1};
        state.finish_results = {0};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::ExitConfiguredFailure;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 0, "active retry cleanup returned a non-zero code");
        expect(outcome == FirstBootEntryOutcome::ExitAlreadyActive,
               "active retry cleanup outcome mismatch");
        expect(state.events ==
                   std::vector<std::string>({"should_run", "active", "finish"}),
               "active retry cleanup drew a guide/wizard or stopped APPLaunch");
        expect(state.guide_calls == 0 && state.wizard_calls == 0 &&
                   state.stop_calls == 0 && state.finish_calls == 1,
               "active retry cleanup ran unexpected steps");
    }

    // finish_configured_system() returning 2 means APPLaunch is active: exit
    // immediately without retry or wizard.
    {
        OpsState state;
        state.should_run = false;
        state.active_results = {0};
        state.finish_results = {2};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::HandedOff;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 0, "active skip exit returned a non-zero code");
        expect(outcome == FirstBootEntryOutcome::ExitAlreadyActive,
               "active skip outcome mismatch");
        expect(state.finish_calls == 1 && state.sleep_calls == 0 &&
                   state.wizard_calls == 0 && state.active_calls == 1 &&
                   state.stop_calls == 0,
               "active skip exit retried, stopped APPLaunch or queried active again");
    }

    // Early handoff failure with APPLaunch already active (previous boot): exit
    // without retry or wizard.
    {
        OpsState state;
        state.should_run = false;
        state.active = true;
        state.finish_results = {3};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::HandedOff;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 0, "early failure with active APPLaunch returned a non-zero code");
        expect(outcome == FirstBootEntryOutcome::ExitAlreadyActive,
               "early failure active outcome mismatch");
        expect(state.events ==
                   std::vector<std::string>({"should_run", "active", "finish", "active"}),
               "early failure with active APPLaunch retried or drew the wizard");
        expect(state.finish_calls == 1 && state.active_calls == 2 &&
                   state.sleep_calls == 0 && state.guide_calls == 0 &&
                   state.wizard_calls == 0 && state.stop_calls == 0,
               "early failure with active APPLaunch ran unexpected steps");
    }

    // Early handoff failure where APPLaunch was not active before the guide but
    // is active when the failure is classified: no retry and no wizard.
    {
        OpsState state;
        state.should_run = false;
        state.active_results = {0, 1};
        state.finish_results = {3};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::HandedOff;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 0, "early failure with late active APPLaunch returned non-zero");
        expect(outcome == FirstBootEntryOutcome::ExitAlreadyActive,
               "early failure late-active outcome mismatch");
        expect(state.events == std::vector<std::string>(
                                   {"should_run", "active", "guide", "finish", "active"}),
               "early failure late-active did not run the expected skip steps");
        expect(state.guide_calls == 1 && state.finish_calls == 1 &&
                   state.active_calls == 2 && state.sleep_calls == 0 &&
                   state.wizard_calls == 0 && state.stop_calls == 0,
               "early failure late-active retried or drew the wizard");
    }

    // First configured-skip attempt fails, second succeeds: bounded retry.
    {
        OpsState state;
        state.should_run = false;
        state.active_results = {0, 0};
        state.finish_results = {3, 0};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::ExitConfiguredFailure;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 0, "successful retry returned a non-zero code");
        expect(outcome == FirstBootEntryOutcome::HandedOff, "retry outcome mismatch");
        expect(state.events ==
                   std::vector<std::string>({"should_run", "active", "guide", "finish",
                                             "active", "sleep", "finish"}),
               "configured-skip retry did not run exactly one retry");
        expect(state.finish_calls == 2 && state.sleep_calls == 1 &&
                   state.wizard_calls == 0 && state.stop_calls == 0,
               "configured-skip retry ran unexpected steps");
    }

    // Persistent configured-skip failure: bounded retries, then exit without
    // full OOBE fallback.
    {
        OpsState state;
        state.should_run = false;
        state.active_results = {0, 0, 0};
        state.finish_results = {3, 3};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::HandedOff;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 0, "exhausted skip failure returned a non-zero exit code");
        expect(outcome == FirstBootEntryOutcome::ExitConfiguredFailure,
               "exhausted skip failure outcome mismatch");
        expect(state.events == std::vector<std::string>(
                                   {"should_run", "active", "guide", "finish", "active",
                                    "sleep", "finish", "active"}),
               "exhausted skip failure ran unexpected steps");
        expect(state.finish_calls == kConfiguredSkipAttempts &&
                   state.sleep_calls == kConfiguredSkipAttempts - 1 &&
                   state.wizard_calls == 0 && state.stop_calls == 0,
               "exhausted skip failure duplicated the OOBE or retried too often");
    }

    // Second attempt observes APPLaunch active (e.g. it started meanwhile).
    {
        OpsState state;
        state.should_run = false;
        state.finish_results = {3, 3};
        state.active_results = {0, 0, 1};
        FirstBootEntryOutcome outcome = FirstBootEntryOutcome::ExitConfiguredFailure;
        const int code = run_first_boot_entry(false, make_ops(state), &outcome);
        expect(code == 0, "late-active skip exit returned a non-zero code");
        expect(outcome == FirstBootEntryOutcome::ExitAlreadyActive,
               "late-active skip outcome mismatch");
        expect(state.finish_calls == 2 && state.active_calls == 3 &&
                   state.sleep_calls == 1 && state.wizard_calls == 0 &&
                   state.stop_calls == 0,
               "late-active skip exit did not stop after the first retry");
    }
}

void test_main_exit_behaviour()
{
    {
        SilenceStdio silence;
        reset_main_stub();
        g_stub.should_run = false;
        g_stub.finish_results = {0};
        const int code = run_program({"LaunchWizard"});
        expect(code == 0, "main skip success did not exit 0");
        expect(calls_are({"should_run", "applaunch_active", "keyboard_guide", "finish"}),
               "main skip success ran unexpected calls");
    }

    {
        SilenceStdio silence;
        reset_main_stub();
        g_stub.should_run = false;
        g_stub.finish_results = {2};
        const int code = run_program({"LaunchWizard"});
        expect(code == 0, "main active skip exit did not exit 0");
        expect(calls_are({"should_run", "applaunch_active", "keyboard_guide", "finish"}),
               "main active skip exit drew the wizard or retried");
    }

    {
        SilenceStdio silence;
        reset_main_stub();
        g_stub.should_run = false;
        g_stub.applaunch_active = true;
        g_stub.finish_results = {0};
        const int code = run_program({"LaunchWizard"});
        expect(code == 0, "main active retry cleanup did not exit 0");
        expect(calls_are({"should_run", "applaunch_active", "finish"}),
               "main active retry cleanup drew the guide or wizard");
    }

    {
        SilenceStdio silence;
        reset_main_stub();
        g_stub.should_run = false;
        g_stub.finish_results = {3};
        g_stub.applaunch_active = true;
        const int code = run_program({"LaunchWizard"});
        expect(code == 0, "main early failure with active APPLaunch did not exit 0");
        expect(calls_are({"should_run", "applaunch_active", "finish", "applaunch_active"}),
               "main early failure with active APPLaunch retried or drew the wizard");
    }

    {
        SilenceStdio silence;
        reset_main_stub();
        g_stub.should_run = false;
        g_stub.finish_results = {3, 0};
        const int code = run_program({"LaunchWizard"});
        expect(code == 0, "main skip retry success did not exit 0");
        expect(calls_are({"should_run", "applaunch_active", "keyboard_guide", "finish",
                          "applaunch_active", "finish"}),
               "main skip retry did not attempt exactly one retry");
    }

    {
        SilenceStdio silence;
        reset_main_stub();
        g_stub.should_run = false;
        g_stub.finish_results = {3, 3};
        const int code = run_program({"LaunchWizard"});
        expect(code == 0, "main exhausted skip failure did not exit 0");
        expect(calls_are({"should_run", "applaunch_active", "keyboard_guide", "finish",
                          "applaunch_active", "finish", "applaunch_active"}),
               "main exhausted skip failure fell back to the full OOBE");
    }

    {
        SilenceStdio silence;
        reset_main_stub();
        g_stub.should_run = true;
        g_stub.stop_results = {"", ""};
        g_stub.lvgl_result = 7;
        const int code = run_program({"LaunchWizard"});
        expect(code == 7, "main full OOBE did not propagate the wizard exit code");
        expect(calls_are({"should_run", "stop_applaunch", "keyboard_guide",
                          "stop_applaunch", "lvgl_main"}),
               "main full OOBE ran unexpected calls");
    }

    // Rearm / full OOBE with APPLaunch active must still run guide + wizard.
    {
        SilenceStdio silence;
        reset_main_stub();
        g_stub.should_run = true;
        g_stub.applaunch_active = true;
        g_stub.stop_results = {"", ""};
        g_stub.lvgl_result = 7;
        const int code = run_program({"LaunchWizard"});
        expect(code == 7, "main rearm OOBE with active APPLaunch was skipped");
        expect(calls_are({"should_run", "stop_applaunch", "keyboard_guide",
                          "stop_applaunch", "lvgl_main"}),
               "main rearm OOBE did not show guide/wizard after stopping APPLaunch");
    }

    // Stop failure is explicit but does not suppress the full OOBE.
    {
        SilenceStdio silence;
        reset_main_stub();
        g_stub.should_run = true;
        g_stub.applaunch_active = true;
        g_stub.stop_results = {"stop failed", "stop failed"};
        g_stub.lvgl_result = 7;
        const int code = run_program({"LaunchWizard"});
        expect(code == 7, "main OOBE with stop failure did not run the wizard");
        expect(calls_are({"should_run", "stop_applaunch", "keyboard_guide",
                          "stop_applaunch", "lvgl_main"}),
               "main OOBE with stop failure suppressed the guide or wizard");
    }

    {
        SilenceStdio silence;
        reset_main_stub();
        g_stub.should_run = false;
        g_stub.applaunch_active = true;
        g_stub.finish_results = {3};
        g_stub.stop_results = {"stop failed"};
        g_stub.lvgl_result = 7;
        const int code = run_program({"LaunchWizard", "--test"});
        expect(code == 7, "main --test did not run the forced preview");
        expect(calls_are({"lvgl_main"}), "main --test bypassed detection incorrectly");
    }

    {
        SilenceStdio silence;
        reset_main_stub();
        const int help_code = run_program({"LaunchWizard", "--help"});
        expect(help_code == 0, "main --help did not exit 0");
        expect(g_stub.calls.empty(), "main --help touched first-boot logic");
        reset_main_stub();
        const int bad_code = run_program({"LaunchWizard", "--not-an-option"});
        expect(bad_code == 2, "main unknown option did not exit 2");
        expect(g_stub.calls.empty(), "main unknown option touched first-boot logic");
        reset_main_stub();
        const int worker_code = run_program({"LaunchWizard", "--key-sound-worker"});
        expect(worker_code == 0, "main --key-sound-worker did not exit 0");
        expect(calls_are({"key_sound_worker"}),
               "main --key-sound-worker did not dispatch to the worker");
    }
}

}  // namespace

int main()
{
    test_entry_policy();
    test_main_exit_behaviour();
    if (failures != 0) {
        std::cerr << "first boot entry tests failed (" << failures << ")\n";
        return 1;
    }
    std::cout << "first boot entry tests passed\n";
    return 0;
}
