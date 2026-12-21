#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Hold, inspect or run a program under APPLaunch's page UI lock.

APPLaunch's page UI lock (the "screen token") is an exclusive flock(LOCK_EX)
on a lock file. While another program holds it, APPLaunch pauses its UI; when
the token is released, an awake launcher resumes (C2 observed-busy auto-resume).
This wrapper is the recommended way for external programs and scripts to take
the screen token instead of a raw shell redirection:

  ui_lock.py run -- ./my_fullscreen_app        hold the token while the command runs
  ui_lock.py hold [--seconds N]                hold the token until a signal/timeout
  ui_lock.py status                            briefly probe the token (may pause/resume once)
  ui_lock.py path                              print the resolved lock file path

A raw `exec 9>>lock; flock 9` sequence has two problems this wrapper avoids:

  - the fd has no FD_CLOEXEC, so background children inherit the lock and keep
    the launcher paused after the script exits;
  - a writer that blocks in flock() can acquire a stale inode if the lock file
    was replaced while it waited.

The wrapper opens the lock file with O_CLOEXEC, verifies after acquiring (and
after any wait) that fstat(fd) and stat(path) name the same inode, reopens and
retries if the path was replaced, and runs `run` commands as children of the
lock-holding parent process. Child processes and background daemons therefore
never inherit the lock.

`run` starts the command in its own session/process group, forwards
SIGINT/SIGTERM/SIGHUP/SIGQUIT to the whole group, waits for it to exit (up to a
5 s grace period, then kills the group), and only then releases the token, so
terminating the wrapper does not leave the command or its shell-wrapped child
writing the framebuffer without the lock. If the wrapper itself is killed with
SIGKILL or dies from OOM, the kernel releases its flock while the command may
still run; terminate the wrapper with a catchable signal instead.

The default lock path follows APPLaunch's C++ resolver:
$XDG_RUNTIME_DIR/<name> when that is an absolute writable directory, else
/run/user/<euid>/<name> when writable, else the legacy /tmp/<name> with a
one-time [UI_LOCK] warning. The runtime path is per user, so a program running
as a different user (root or a system service) must pass the launcher user's
path explicitly with --lock /run/user/<uid>/<name>; `hold` and `run` refuse to
run as root without --lock.

Exit status:
  0   path printed / token unlocked / hold and run completed
  1   status found the token held by another program
  2   usage or lock-file error (and status probe errors)
  127/126  run could not start the command
  N   run propagates the command's exit status (128+N when killed by a signal,
      or 128+signal after the wrapper forwards a signal and force-kills it)
"""

from __future__ import annotations

import argparse
import errno
import fcntl
import math
import os
import signal
import stat
import subprocess
import sys
import time

LOCK_FILE_NAME = "M5CardputerZero-APPLaunch_fcntl.lock"
LEGACY_RUNTIME_DIR = "/tmp"
RUN_USER_ROOT = "/run/user"
MAX_INODE_RETRIES = 16
MAX_HOLD_SECONDS = 2**31
PROC_LOCKS = "/proc/locks"

_O_CLOEXEC = getattr(os, "O_CLOEXEC", 0)
_O_NOFOLLOW = getattr(os, "O_NOFOLLOW", 0)
_O_NONBLOCK = getattr(os, "O_NONBLOCK", 0)
_O_EXCL = getattr(os, "O_EXCL", 0)

_fallback_warned = False

FORWARDED_SIGNALS = tuple(
    signum
    for signum in (
        getattr(signal, "SIGHUP", None),
        signal.SIGINT,
        getattr(signal, "SIGQUIT", None),
        signal.SIGTERM,
    )
    if signum is not None
)


class LockError(RuntimeError):
    """The lock file could not be opened, locked or verified."""


class _StopRequested(Exception):
    """Raised by the termination-signal handler so cleanup runs in finally blocks."""

    def __init__(self, signum: int) -> None:
        super().__init__(signum)
        self.signum = signum


def _normalize_dir(path: str) -> str:
    if not path:
        return path
    stripped = path.rstrip("/")
    return stripped if stripped else "/"


def _dir_usable(path: str) -> bool:
    return bool(path) and os.path.isdir(path) and os.access(path, os.W_OK | os.X_OK)


def _warn_fallback_once(message: str) -> None:
    global _fallback_warned
    if _fallback_warned:
        return
    _fallback_warned = True
    print(message, file=sys.stderr)


def resolve_lock_path(
    lock: str | None = None,
    *,
    env: dict[str, str] | None = None,
    uid: int | None = None,
    runtime_root: str = RUN_USER_ROOT,
    warn=None,
) -> str:
    """Resolve the lock file path using the same rules as the C++ side.

    `lock`, when given, is used verbatim (--lock PATH). `env`, `uid`,
    `runtime_root` and `warn` exist so tests can exercise every branch without
    touching the real runtime directory.
    """
    if lock:
        return lock

    environment = os.environ if env is None else env
    xdg_runtime_dir = environment.get("XDG_RUNTIME_DIR", "")
    if xdg_runtime_dir and os.path.isabs(xdg_runtime_dir) and _dir_usable(xdg_runtime_dir):
        return os.path.join(_normalize_dir(xdg_runtime_dir), LOCK_FILE_NAME)

    effective_uid = os.geteuid() if uid is None else uid
    run_user_dir = os.path.join(_normalize_dir(runtime_root), str(effective_uid))
    if _dir_usable(run_user_dir):
        return os.path.join(run_user_dir, LOCK_FILE_NAME)

    legacy = os.path.join(LEGACY_RUNTIME_DIR, LOCK_FILE_NAME)
    message = (
        "[UI_LOCK] page UI lock runtime dir unavailable "
        f"(XDG_RUNTIME_DIR={xdg_runtime_dir or '<unset>'}, {run_user_dir} not usable); "
        f"falling back to legacy lock path {legacy}"
    )
    if warn is None:
        _warn_fallback_once(message)
    else:
        warn(message)
    return legacy


def _open_lock_file(path: str) -> int:
    if not path:
        raise LockError("empty lock path")
    flags = os.O_RDWR | os.O_CREAT | _O_CLOEXEC | _O_NOFOLLOW | _O_NONBLOCK
    created = False
    try:
        try:
            fd = os.open(path, flags | _O_EXCL, 0o644)
            created = True
        except OSError as error:
            if error.errno != errno.EEXIST:
                raise
            fd = os.open(path, flags, 0o644)
    except OSError as error:
        if error.errno in (errno.EACCES, errno.EROFS):
            # Another user may have created the file with restrictive
            # permissions; flock() works on a read-only fd too.
            try:
                fd = os.open(path, os.O_RDONLY | _O_CLOEXEC | _O_NOFOLLOW | _O_NONBLOCK)
            except OSError as fallback_error:
                raise LockError(f"cannot open lock file {path}: {fallback_error.strerror}") from fallback_error
        else:
            raise LockError(f"cannot open lock file {path}: {error.strerror}") from error

    try:
        info = os.fstat(fd)
    except OSError as error:
        os.close(fd)
        raise LockError(f"cannot inspect lock file {path}: {error.strerror}") from error
    if not stat.S_ISREG(info.st_mode):
        os.close(fd)
        raise LockError(f"lock path {path} is not a regular file")
    if created and info.st_uid == os.geteuid() and stat.S_IMODE(info.st_mode) != 0o644:
        try:
            os.fchmod(fd, 0o644)
        except OSError:
            pass
    if (
        os.path.dirname(os.path.abspath(path)) == LEGACY_RUNTIME_DIR
        and os.path.basename(path) == LOCK_FILE_NAME
        and info.st_uid != os.geteuid()
    ):
        _warn_fallback_once(f"[UI_LOCK] legacy lock file {path} is owned by uid {info.st_uid}, not {os.geteuid()}")
    return fd


def _fd_matches_path(fd: int, path: str) -> bool:
    try:
        opened = os.fstat(fd)
        named = os.stat(path)
    except OSError:
        return False
    return stat.S_ISREG(opened.st_mode) and (opened.st_dev, opened.st_ino) == (named.st_dev, named.st_ino)


def _acquire_lock(path: str, *, blocking: bool, attempts: int = MAX_INODE_RETRIES) -> int | None:
    """Acquire the token on the inode currently named by `path`.

    blocking=True returns an fd holding LOCK_EX (or raises LockError).
    blocking=False returns an fd holding LOCK_EX, or None when the token is
    busy (another holder), or raises LockError on an unusable lock path.

    After flock() returns, the opened inode is compared with stat(path). If the
    path was replaced while waiting, the stale inode is unlocked/closed and the
    loop reopens the new path, so a writer never keeps a lock on an inode the
    path no longer names.
    """
    last_error: OSError | None = None
    max_attempts = max(1, attempts)
    for _ in range(max_attempts):
        fd = _open_lock_file(path)
        keep = False
        try:
            operation = fcntl.LOCK_EX if blocking else (fcntl.LOCK_EX | fcntl.LOCK_NB)
            try:
                fcntl.flock(fd, operation)
            except OSError as error:
                last_error = error
                if not blocking and error.errno in (errno.EWOULDBLOCK, errno.EAGAIN):
                    if _fd_matches_path(fd, path):
                        return None
                # Either a replaced path for a nonblocking probe, or a
                # transient error such as EINTR: retry against the current path.
                continue

            # Validate after any blocking wait (and after an immediate acquire):
            # never keep a lock on a stale inode.
            if _fd_matches_path(fd, path):
                keep = True
                return fd

            try:
                fcntl.flock(fd, fcntl.LOCK_UN)
            except OSError:
                pass
            last_error = OSError(errno.ESTALE, "lock file path was replaced while waiting")
            continue
        finally:
            if not keep:
                os.close(fd)

    detail = last_error.strerror if last_error is not None else "lock path kept changing"
    raise LockError(f"cannot lock {path} after {max_attempts} attempts: {detail}")


def _release_lock(fd: int, path: str) -> None:
    try:
        fcntl.flock(fd, fcntl.LOCK_UN)
    except OSError as error:
        print(f"ui_lock: cannot unlock {path}: {error.strerror}", file=sys.stderr)
    finally:
        try:
            os.close(fd)
        except OSError:
            pass


def _flock_holder_pid(dev: int, ino: int) -> int | None:
    """Best-effort holder pid lookup from Linux /proc/locks (diagnostic only)."""
    try:
        with open(PROC_LOCKS, "r", encoding="utf-8", errors="replace") as proc_locks:
            lines = proc_locks.readlines()
    except OSError:
        return None

    try:
        want_major = os.major(dev)
        want_minor = os.minor(dev)
    except (AttributeError, ValueError):
        return None

    for line in lines:
        fields = line.split()
        # "1: FLOCK ADVISORY WRITE 1234 103:05:6332402 0 EOF"
        # Blocked waiters look like "2: -> FLOCK ..." and are skipped.
        if len(fields) < 7 or fields[1] != "FLOCK":
            continue
        if fields[2] != "ADVISORY" or fields[3] != "WRITE":
            continue
        try:
            pid = int(fields[4])
            major_text, minor_text, inode_text = fields[5].split(":")
            major = int(major_text, 16)
            minor = int(minor_text, 16)
            inode = int(inode_text)
        except (ValueError, IndexError):
            continue
        if major == want_major and minor == want_minor and inode == ino:
            return pid
    return None


def _format_holder(path: str, pid: int | None) -> str:
    return f"locked {path} holder pid={'unknown' if pid is None else pid}"


def _resolve_cli_lock_path(args: argparse.Namespace, *, require_explicit_if_root: bool = False) -> str | None:
    if args.lock == "":
        print("ui_lock: --lock must not be empty", file=sys.stderr)
        return None
    if args.lock is None and os.geteuid() == 0:
        if require_explicit_if_root:
            print(
                "ui_lock: running as root requires --lock /run/user/<uid>/M5CardputerZero-APPLaunch_fcntl.lock",
                file=sys.stderr,
            )
            return None
        path = resolve_lock_path(args.lock)
        print(
            "[UI_LOCK] running as root without --lock; "
            f"{path} is a per-user path, pass the launcher user's path explicitly with --lock",
            file=sys.stderr,
        )
        return path
    return resolve_lock_path(args.lock)


def _cmd_path(args: argparse.Namespace) -> int:
    path = _resolve_cli_lock_path(args)
    if path is None:
        return 2
    print(path)
    return 0


def _cmd_status(args: argparse.Namespace) -> int:
    path = _resolve_cli_lock_path(args)
    if path is None:
        return 2
    try:
        fd = _acquire_lock(path, blocking=False)
    except LockError as error:
        print(f"ui_lock: {error}", file=sys.stderr)
        return 2

    if fd is None:
        # Another program holds the token: report who, when Linux /proc/locks
        # can tell us. The probe never blocks and holds the lock for at most an
        # instant; if it races with a launcher frame probe, APPLaunch can
        # briefly observe busy and pause/resume, so do not poll status tightly.
        pid = None
        try:
            info = os.stat(path)
            pid = _flock_holder_pid(info.st_dev, info.st_ino)
        except OSError:
            pid = None
        print(_format_holder(path, pid))
        return 1

    try:
        fcntl.flock(fd, fcntl.LOCK_UN)
    finally:
        os.close(fd)
    print(f"unlocked {path}")
    return 0


def _cmd_hold(args: argparse.Namespace) -> int:
    path = _resolve_cli_lock_path(args, require_explicit_if_root=True)
    if path is None:
        return 2
    seconds = args.seconds
    if seconds is not None and (not math.isfinite(seconds) or seconds < 0 or seconds > MAX_HOLD_SECONDS):
        print(f"ui_lock: --seconds must be a finite number between 0 and {MAX_HOLD_SECONDS}", file=sys.stderr)
        return 2

    stop_signum: int | None = None

    def on_signal(signum, _frame):
        nonlocal stop_signum
        if stop_signum is None:
            stop_signum = signum
        raise _StopRequested(signum)

    previous_handlers = {signum: signal.signal(signum, on_signal) for signum in FORWARDED_SIGNALS}
    fd: int | None = None
    try:
        try:
            fd = _acquire_lock(path, blocking=True)
        except _StopRequested:
            print("ui_lock: interrupted before acquiring the lock", file=sys.stderr)
            return 128 + (stop_signum or signal.SIGINT)
        except LockError as error:
            print(f"ui_lock: {error}", file=sys.stderr)
            return 2

        try:
            print(f"held {path} (pid={os.getpid()})", flush=True)
            if seconds is None:
                while True:
                    signal.pause()
            elif seconds > 0:
                time.sleep(seconds)
        except _StopRequested:
            pass
        finally:
            _release_lock(fd, path)
            fd = None
            print(f"released {path}", flush=True)
        return 0
    except _StopRequested:
        # A signal arrived outside the wait loop (for example during the
        # held/released output); the finally above still released the token.
        return 0
    finally:
        for signum, handler in previous_handlers.items():
            signal.signal(signum, handler)


def _cmd_run(args: argparse.Namespace) -> int:
    path = _resolve_cli_lock_path(args, require_explicit_if_root=True)
    if path is None:
        return 2
    command = list(args.command)
    if command and command[0] == "--":
        command = command[1:]
    if not command:
        print("ui_lock: run needs a command (use: ui_lock.py run [--lock PATH] -- COMMAND [ARGS...])", file=sys.stderr)
        return 2

    try:
        fd = _acquire_lock(path, blocking=True)
    except LockError as error:
        print(f"ui_lock: {error}", file=sys.stderr)
        return 2

    child: subprocess.Popen[bytes] | None = None
    stop_signum = 0
    normal_exit = False
    previous_handlers: dict[int, object] = {}
    try:
        # Forward termination signals to the child and wait for it before
        # releasing the token. Without this, killing the wrapper would release
        # the lock while the child still owns/writes the framebuffer (C7).
        def signal_child_group(signum: int) -> None:
            if child is None:
                return
            try:
                os.killpg(child.pid, signum)
            except OSError:
                pass

        def on_signal(signum: int, _frame) -> None:
            nonlocal stop_signum
            if stop_signum == 0:
                stop_signum = signum
            signal_child_group(signum)

        for signum in FORWARDED_SIGNALS:
            previous_handlers[signum] = signal.getsignal(signum)
            signal.signal(signum, on_signal)

        try:
            child = subprocess.Popen(command, start_new_session=True)
        except FileNotFoundError:
            print(f"ui_lock: command not found: {command[0]}", file=sys.stderr)
            return 127
        except PermissionError:
            print(f"ui_lock: cannot execute {command[0]}: permission denied", file=sys.stderr)
            return 126
        except OSError as error:
            print(f"ui_lock: cannot run {command[0]}: {error}", file=sys.stderr)
            return 126

        if stop_signum != 0:
            signal_child_group(stop_signum)

        deadline: float | None = None
        returncode: int | None = None
        while returncode is None:
            try:
                returncode = child.wait(timeout=0.2)
            except subprocess.TimeoutExpired:
                if stop_signum != 0 and deadline is None:
                    # Give the child a bounded grace period to exit cleanly
                    # after the forwarded signal, then force it down.
                    deadline = time.monotonic() + 5.0
                if deadline is not None and time.monotonic() >= deadline:
                    signal_child_group(signal.SIGKILL)
                    child.wait()
                    normal_exit = True
                    return 128 + stop_signum
        if stop_signum != 0:
            # The direct child exited (for example a wrapper shell); make sure
            # no remaining process in its group can write the framebuffer after
            # the lock is released.
            signal_child_group(signal.SIGKILL)
        normal_exit = True
        if returncode < 0:
            return 128 + (-returncode)
        return returncode
    finally:
        for signum, handler in previous_handlers.items():
            signal.signal(signum, handler)
        if child is not None and not normal_exit:
            # Unexpected exception path: do not leave a command or its
            # processes writing the framebuffer after we drop the token.
            try:
                os.killpg(child.pid, signal.SIGKILL)
            except OSError:
                pass
            if child.poll() is None:
                try:
                    child.wait(timeout=5)
                except (OSError, subprocess.TimeoutExpired):
                    pass
        _release_lock(fd, path)


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="ui_lock.py",
        description=(
            "Hold, inspect or run a program under APPLaunch's page UI lock (screen token). "
            "Recommended over raw `exec 9>>...; flock 9` because the lock fd is CLOEXEC and "
            "the acquired inode is verified against the lock path."
        ),
        epilog=(
            "Examples:\n"
            "  ui_lock.py path\n"
            "  ui_lock.py status\n"
            "  ui_lock.py hold --seconds 5\n"
            "  ui_lock.py run -- ./my_fullscreen_app --some-option\n"
            "\n"
            "Notes:\n"
            "  Run one ui_lock.py wrapper per user at a time; each Python process\n"
            "  uses roughly 14 MB RSS (10 concurrent wrappers are about 138 MB).\n"
            "  status takes a brief probe lock; do not poll it in a tight loop.\n"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    subparsers = parser.add_subparsers(dest="subcommand", required=True)

    path_parser = subparsers.add_parser("path", help="print the resolved lock file path")
    path_parser.add_argument("--lock", metavar="PATH", help="explicit lock file path")
    path_parser.set_defaults(func=_cmd_path)

    status_parser = subparsers.add_parser(
        "status",
        help=(
            "briefly probe the token; may cause one pause/resume on the launcher, do not poll tightly "
            "(exit 0 unlocked, 1 held, 2 error)"
        ),
        description=(
            "Briefly probe the token (takes and releases flock; may trigger one launcher pause/resume, "
            "do not poll tightly). Prints `unlocked PATH` and exits 0 when free; "
            "prints `locked PATH holder pid=PID|unknown` and exits 1 when held; exits 2 on error."
        ),
    )
    status_parser.add_argument("--lock", metavar="PATH", help="explicit lock file path")
    status_parser.set_defaults(func=_cmd_status)

    hold_parser = subparsers.add_parser(
        "hold",
        help="hold the token until SIGINT/SIGTERM/SIGHUP/SIGQUIT (or --seconds N)",
        description=(
            "Acquire the token and hold it until SIGINT/SIGTERM/SIGHUP/SIGQUIT (Ctrl-C releases cleanly) "
            "or until --seconds N elapses. Prints `held PATH (pid=PID)` and `released PATH`."
        ),
    )
    hold_parser.add_argument("--lock", metavar="PATH", help="explicit lock file path")
    hold_parser.add_argument(
        "--seconds",
        metavar="N",
        type=float,
        default=None,
        help="hold for N seconds (fractional allowed; default: until SIGINT/SIGTERM/SIGHUP/SIGQUIT)",
    )
    hold_parser.set_defaults(func=_cmd_hold)

    run_parser = subparsers.add_parser(
        "run",
        help="hold the token while running a command; children do not inherit the lock",
        description=(
            "Acquire the token in this parent process, run COMMAND while holding it, release "
            "it in a finally block, and propagate the command's exit status. Because the lock "
            "fd is CLOEXEC, background children/daemons started by COMMAND do not inherit the lock."
        ),
    )
    run_parser.add_argument("--lock", metavar="PATH", help="explicit lock file path")
    run_parser.add_argument(
        "command",
        nargs=argparse.REMAINDER,
        metavar="-- COMMAND [ARGS...]",
        help="command to run (a leading -- separator is optional)",
    )
    run_parser.set_defaults(func=_cmd_run)

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = _build_parser()
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
