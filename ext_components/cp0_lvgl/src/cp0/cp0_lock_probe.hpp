/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string_view>

namespace cp0_lock_probe {

// Identity of a file in `/proc/locks` terms: device major/minor plus inode.
// Linux prints the device numbers in hexadecimal (`%02x:%02x` in fs/locks.c),
// for example `103:05:123456` for major 259, minor 5 and inode 123456, and the
// inode in decimal. Build this from fstat(2) using major()/minor().
struct LockFileId {
    unsigned device_major = 0;
    unsigned device_minor = 0;
    unsigned long long inode = 0;
};

// One parsed `/proc/locks` record.
struct ProcLockEntry {
    bool waiting = false;   // true for blocked ("->") records
    std::string_view type;  // "FLOCK", "POSIX", "OFDLCK", ...
    bool write = false;     // true for WRITE, false for READ
    int pid = 0;            // owner PID; -1 for OFD locks
    LockFileId file;
};

// Parse one `/proc/locks` line (see proc_locks(5)). Returns false for malformed
// lines. Blocked ("->") records parse successfully with entry.waiting == true.
bool parse_proc_locks_entry(std::string_view line, ProcLockEntry &entry);

// Search `/proc/locks` content for the first active (non-waiting) record that
// matches `file` and, when `type` is non-empty, `type`. Returns the owner PID
// (> 0), or 0 when no matching record with a discoverable PID is found.
int find_proc_lock_holder_pid(std::string_view proc_locks, const LockFileId &file,
                              std::string_view type = {});

// Convenience wrapper: find an active FLOCK holder for `file`.
inline int find_flock_holder_pid(std::string_view proc_locks, const LockFileId &file)
{
    return find_proc_lock_holder_pid(proc_locks, file, "FLOCK");
}

// Probe whether `path` is currently locked by a POSIX record lock (fcntl(2)
// F_SETLK/F_SETLKW) or a BSD flock(2), which is the protocol used by the page
// UI lock. Both lock families are independent on Linux, so a POSIX check alone
// misses flock holders.
//
// The file is opened with O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW (mode 0644; the
// parent directory must exist) and, on EACCES/EROFS, with
// O_RDONLY|O_CLOEXEC|O_NOFOLLOW (O_NONBLOCK is also set so special files cannot
// block the probe). The opened file must be a regular file; symlinks,
// directories and FIFOs return -1. POSIX record locks are checked first with
// F_GETLK, preserving the previous behavior. flock is then detected by taking
// LOCK_EX|LOCK_NB and releasing it immediately: an unlocked file is briefly
// locked by this probe, while a locked file is never modified. Because of that
// brief exclusive probe, two concurrent probes of the same unlocked file in one
// process can transiently observe each other as busy; CheckLock is a best-effort
// diagnostic, not an ownership primitive. On Linux, a POSIX record lock owned by
// the calling process is not reported by F_GETLK, so it is recovered from
// /proc/locks; note that closing the probe fd drops POSIX locks the calling
// process itself holds on the file (POSIX close semantics), while flock holders
// are unaffected.
//
// Return value:
//   0   - not locked; *holder_pid = 0.
//  >0   - locked. *holder_pid holds the owner PID when discoverable (POSIX
//         F_GETLK, or Linux /proc/locks for FLOCK and same-process POSIX
//         locks); otherwise *holder_pid = 0 and the return value is 1.
//         Historically F_GETLK returned the PID as the return value, so this
//         function still returns the PID when it is known.
//  -1   - error: null or empty path, null holder_pid, open/stat failure,
//         non-regular file, or a failed/unsupported probe (including Windows).
int probe_lock(const char *path, int *holder_pid);

} // namespace cp0_lock_probe
