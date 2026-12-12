/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace cp0_external_app_runner {

struct Outcome {
    bool suspended = false; // true: the group is SIGSTOPped and waits for resume()/terminate()
    int exit_code = -1;     // valid when !suspended
    int pgid = 0;           // valid when suspended
};

int run(const char *command, bool keep_root);

// Like run(), but Alt+Tab (pressed, then fully released) stops the whole
// process group, saves the framebuffer and returns control to the launcher.
Outcome run_switchable(const char *command, bool keep_root);

// Restores the saved framebuffer, discards input the stopped app queued and
// continues a group previously suspended by run_switchable()/resume().
Outcome resume(int pgid);

// Terminates a suspended group. Returns 0 on success, -1 for an unknown pgid.
int terminate(int pgid);

} // namespace cp0_external_app_runner
