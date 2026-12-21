/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "cp0_lvgl_app.h"

namespace cp0_process_lifecycle {

cp0_pid_t spawn(const char *command, bool keep_root);
void stop(cp0_pid_t pid);
// Probe whether `path` is locked by a POSIX record lock (fcntl(2)) or a BSD
// flock(2), delegating to cp0_lock_probe::probe_lock(). Returns 0 when
// unlocked (*holder_pid = 0), >0 when locked (*holder_pid is the holder PID
// when discoverable, otherwise 0 and the return value is 1), or -1 on error
// (including a null holder_pid; the C API wrapper cp0_process_check_lock
// accepts null and discards the PID).
int check_lock(const char *path, int *holder_pid);
void kill(int pid, int grace_ms);

} // namespace cp0_process_lifecycle
