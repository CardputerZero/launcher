/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "application.h"
#include "first_boot_entry.h"
#include "wizard_key_sound.h"
#include "wizard_platform.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

int main(int argc, char *argv[])
{
    if (argc == 2 && strcmp(argv[1], "--key-sound-worker") == 0)
        return launch_wizard::run_key_sound_worker();

    // Allow forcing the OOBE for previews/demos on an already-configured device
    // (e.g. LAUNCH_WIZARD_FORCE=1 or passing --test/--force).
    const char *force_env = getenv("LAUNCH_WIZARD_FORCE");
    bool force = (force_env && force_env[0] && strcmp(force_env, "0") != 0);
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--test") == 0 || strcmp(argv[i], "--force") == 0) {
            force = true;
        } else if (strcmp(argv[i], "--preview-configuring") == 0) {
            force = true;
            setenv("LAUNCH_WIZARD_PREVIEW", "configuring", 1);
        } else if (strcmp(argv[i], "--preview-restart") == 0) {
            force = true;
            setenv("LAUNCH_WIZARD_PREVIEW", "restart", 1);
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: %s [--test|--preview-configuring|--preview-restart]\n", argv[0]);
            printf("  --test  show the setup wizard on an already-configured device\n");
            return 0;
        } else {
            fprintf(stderr, "LaunchWizard: unknown option: %s\n", argv[i]);
            fprintf(stderr, "Try '%s --help' for usage.\n", argv[0]);
            return 2;
        }
    }

    if (force)
        printf("LaunchWizard: test mode, bypassing first-boot detection\n");

    // Read the devicetree compatible property once and cache the product enum
    // in the process-wide cp0_cpos_kv database; platform decisions below only
    // read the cached board_type entry. The result is advisory: a missing or
    // unknown devicetree keeps the CardputerZero path.
    (void)launch_wizard::cache_platform_at_startup();

    launch_wizard::FirstBootEntryOps ops;
    ops.run_keyboard_guide = [] { launch_wizard_run_keyboard_guide(); };
    ops.should_run_wizard = [] { return launch_wizard_should_run(); };
    ops.finish_configured_system = [] {
        return launch_wizard_finish_configured_system();
    };
    ops.applaunch_is_active = [] { return launch_wizard_applaunch_is_active(); };
    ops.stop_applaunch_for_oobe = [] {
        return launch_wizard_stop_applaunch_for_oobe();
    };
    ops.run_wizard = [] { return lvgl_main(); };
    ops.log = [](const std::string &message) {
        fprintf(stderr, "LaunchWizard: %s\n", message.c_str());
    };
    ops.sleep_before_retry = [] {
        std::this_thread::sleep_for(
            std::chrono::milliseconds(launch_wizard::kConfiguredSkipRetryDelayMs));
    };
    return launch_wizard::run_first_boot_entry(force, ops);
}
