#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Tests for scripts/ui_lock.py (C6/C7/C9 page UI lock wrapper).

Covers the runtime-directory path resolver, status/hold/run subcommands,
CLOEXEC-safe inheritance for child/background processes, exit-code propagation,
inode-replacement verification, and the Python-side fallback warning.
"""

from __future__ import annotations

import contextlib
import fcntl
import importlib.util
import io
import os
import shlex
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

ROOT = Path(__file__).resolve().parents[3]
WRAPPER = ROOT / "scripts/ui_lock.py"
LOCK_NAME = "M5CardputerZero-APPLaunch_fcntl.lock"
PROC_LOCKS = Path("/proc/locks")


def load_wrapper_module():
    spec = importlib.util.spec_from_file_location("ui_lock_wrapper_under_test", WRAPPER)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def env_with_xdg(value: str | None) -> dict[str, str]:
    env = os.environ.copy()
    if value is None:
        env.pop("XDG_RUNTIME_DIR", None)
    else:
        env["XDG_RUNTIME_DIR"] = value
    return env


def expected_runtime_path() -> str:
    run_user = Path(f"/run/user/{os.geteuid()}")
    if run_user.is_dir() and os.access(run_user, os.W_OK | os.X_OK):
        return str(run_user / LOCK_NAME)
    return str(Path("/tmp") / LOCK_NAME)


def proc_locks_readable() -> bool:
    if not PROC_LOCKS.is_file():
        return False
    try:
        PROC_LOCKS.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return False
    return True


def run_wrapper(args: list[str], *, env: dict[str, str] | None = None, timeout: float = 10.0):
    return subprocess.run(
        [sys.executable, str(WRAPPER), *args],
        cwd=str(ROOT),
        env=env,
        capture_output=True,
        text=True,
        timeout=timeout,
    )


def run_cli_path(args: list[str], env: dict[str, str] | None = None):
    completed = run_wrapper(["path", *args], env=env)
    assert completed.returncode == 0, completed
    return completed.stdout.strip(), completed.stderr


class UiLockWrapperTest(unittest.TestCase):
    def test_path_resolution_uses_xdg_runtime_dir(self):
        with tempfile.TemporaryDirectory() as temporary_directory:
            runtime_dir = Path(temporary_directory)
            expected = str(runtime_dir / LOCK_NAME)

            stdout, stderr = run_cli_path([], env=env_with_xdg(str(runtime_dir)))
            self.assertEqual(stdout, expected)
            if os.geteuid() == 0:
                self.assertIn("running as root without --lock", stderr)
            else:
                self.assertEqual(stderr, "")

            stdout, _ = run_cli_path([], env=env_with_xdg(str(runtime_dir) + "/"))
            self.assertEqual(stdout, expected)

            stdout, _ = run_cli_path([], env=env_with_xdg(str(runtime_dir) + "///"))
            self.assertEqual(stdout, expected)

            # Relative, nonexistent and empty XDG values fall through to the
            # runtime directory or the legacy /tmp fallback, never a relative
            # path.
            fallback_expected = expected_runtime_path()
            for value in ("relative/runtime", str(runtime_dir / "missing"), "", None):
                stdout, _ = run_cli_path([], env=env_with_xdg(value))
                self.assertEqual(stdout, fallback_expected, value)
                self.assertTrue(Path(stdout).is_absolute())

            # --lock overrides path resolution verbatim.
            stdout, _ = run_cli_path(["--lock", "/custom/screen.lock"], env=env_with_xdg(str(runtime_dir)))
            self.assertEqual(stdout, "/custom/screen.lock")

    def test_internal_resolver_fallback_and_one_time_warning(self):
        module = load_wrapper_module()
        with tempfile.TemporaryDirectory() as temporary_directory:
            root = Path(temporary_directory)
            missing_runtime_root = root / "no-such-runtime"
            warnings: list[str] = []

            resolved = module.resolve_lock_path(
                env={},
                uid=12345,
                runtime_root=str(missing_runtime_root),
                warn=warnings.append,
            )
            legacy = str(Path("/tmp") / LOCK_NAME)
            self.assertEqual(resolved, legacy)
            self.assertEqual(len(warnings), 1)
            self.assertIn("[UI_LOCK]", warnings[0])
            self.assertIn("runtime dir unavailable", warnings[0])
            self.assertIn(legacy, warnings[0])

            # A writable /run/user/<uid> takes precedence over /tmp without a warning.
            user_dir = missing_runtime_root / "12345"
            user_dir.mkdir(parents=True)
            warnings.clear()
            resolved = module.resolve_lock_path(
                env={},
                uid=12345,
                runtime_root=str(missing_runtime_root),
                warn=warnings.append,
            )
            self.assertEqual(resolved, str(user_dir / LOCK_NAME))
            self.assertEqual(warnings, [])

            # $XDG_RUNTIME_DIR wins over /run/user/<uid>.
            xdg_dir = root / "xdg"
            xdg_dir.mkdir()
            resolved = module.resolve_lock_path(
                env={"XDG_RUNTIME_DIR": str(xdg_dir)},
                uid=12345,
                runtime_root=str(missing_runtime_root),
                warn=warnings.append,
            )
            self.assertEqual(resolved, str(xdg_dir / LOCK_NAME))
            self.assertEqual(warnings, [])

            # An existing but non-writable XDG directory is rejected too.
            if os.geteuid() != 0:
                read_only = root / "readonly-xdg"
                read_only.mkdir()
                read_only.chmod(0o555)
                try:
                    resolved = module.resolve_lock_path(
                        env={"XDG_RUNTIME_DIR": str(read_only)},
                        uid=12345,
                        runtime_root=str(missing_runtime_root),
                        warn=warnings.append,
                    )
                    self.assertEqual(resolved, str(user_dir / LOCK_NAME))
                finally:
                    read_only.chmod(0o700)

            # The default warn path logs the fallback warning once per process.
            buffer = io.StringIO()
            with contextlib.redirect_stderr(buffer):
                first = module.resolve_lock_path(env={}, uid=54321, runtime_root=str(root / "absent"))
                second = module.resolve_lock_path(env={}, uid=54321, runtime_root=str(root / "absent"))
            self.assertEqual(first, legacy)
            self.assertEqual(second, legacy)
            self.assertEqual(buffer.getvalue().count("[UI_LOCK]"), 1)

            # An owner-created lock file is normalized to 0644 even under umask 077.
            lock_file = root / "mode.lock"
            old_umask = os.umask(0o077)
            try:
                fd = module._open_lock_file(str(lock_file))
                try:
                    self.assertEqual(os.fstat(fd).st_mode & 0o777, 0o644)
                finally:
                    os.close(fd)
            finally:
                os.umask(old_umask)

            # Opening an existing file must not change its permissions.
            existing_file = root / "existing.lock"
            existing_file.write_text("", encoding="utf-8")
            existing_file.chmod(0o600)
            fd = module._open_lock_file(str(existing_file))
            try:
                self.assertEqual(os.fstat(fd).st_mode & 0o777, 0o600)
            finally:
                os.close(fd)

            # Root hold/run refuses a missing or empty --lock.
            with mock.patch.object(module.os, "geteuid", return_value=0):
                with contextlib.redirect_stderr(io.StringIO()):
                    self.assertIsNone(
                        module._resolve_cli_lock_path(SimpleNamespace(lock=None), require_explicit_if_root=True)
                    )
                    self.assertIsNone(
                        module._resolve_cli_lock_path(SimpleNamespace(lock=""), require_explicit_if_root=True)
                    )

    def test_status_free_locked_and_error(self):
        with tempfile.TemporaryDirectory() as temporary_directory:
            lock_path = Path(temporary_directory) / "screen.lock"

            completed = run_wrapper(["status", "--lock", str(lock_path)])
            self.assertEqual(completed.returncode, 0, completed)
            self.assertIn("unlocked", completed.stdout)
            self.assertIn(str(lock_path), completed.stdout)

            # Empty --lock is rejected instead of falling back to the default path.
            completed = run_wrapper(["status", "--lock", ""])
            self.assertEqual(completed.returncode, 2)
            self.assertIn("--lock must not be empty", completed.stderr)

            # Missing parent directory: unusable lock path is a probe error.
            bad_path = Path(temporary_directory) / "missing" / "screen.lock"
            completed = run_wrapper(["status", "--lock", str(bad_path)])
            self.assertEqual(completed.returncode, 2)
            self.assertIn("ui_lock:", completed.stderr)

            # A symlink at the lock path is refused (O_NOFOLLOW).
            target = Path(temporary_directory) / "target.lock"
            target.write_text("", encoding="utf-8")
            symlink = Path(temporary_directory) / "symlink.lock"
            symlink.symlink_to(target)
            completed = run_wrapper(["status", "--lock", str(symlink)])
            self.assertEqual(completed.returncode, 2)
            self.assertIn("ui_lock:", completed.stderr)

            # A directory at the lock path is not a regular lock file.
            directory_path = Path(temporary_directory) / "dir.lock"
            directory_path.mkdir()
            completed = run_wrapper(["status", "--lock", str(directory_path)])
            self.assertEqual(completed.returncode, 2)
            self.assertIn("ui_lock:", completed.stderr)

            # A read-only FIFO must be rejected promptly instead of blocking in open().
            fifo_path = Path(temporary_directory) / "fifo.lock"
            os.mkfifo(fifo_path, 0o444)
            completed = run_wrapper(["status", "--lock", str(fifo_path)], timeout=2.0)
            self.assertEqual(completed.returncode, 2, completed)
            self.assertIn("not a regular file", completed.stderr)

    def test_hold_prints_held_released_and_status_sees_holder(self):
        with tempfile.TemporaryDirectory() as temporary_directory:
            lock_path = Path(temporary_directory) / "screen.lock"
            holder = subprocess.Popen(
                [sys.executable, str(WRAPPER), "hold", "--lock", str(lock_path)],
                cwd=str(ROOT),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            try:
                assert holder.stdout is not None
                first_line = holder.stdout.readline()
                self.assertEqual(first_line.strip(), f"held {lock_path} (pid={holder.pid})")

                completed = run_wrapper(["status", "--lock", str(lock_path)])
                self.assertEqual(completed.returncode, 1, completed)
                self.assertIn("locked", completed.stdout)
                self.assertIn(str(lock_path), completed.stdout)
                if proc_locks_readable():
                    self.assertIn(f"holder pid={holder.pid}", completed.stdout)
                else:
                    self.assertIn("holder pid=unknown", completed.stdout)

                # Ctrl-C (SIGINT) releases cleanly and reports the release.
                holder.send_signal(signal.SIGINT)
                remaining_stdout, remaining_stderr = holder.communicate(timeout=5)
                self.assertEqual(holder.returncode, 0)
                self.assertIn(f"released {lock_path}", remaining_stdout)
                self.assertEqual(remaining_stderr, "")
            finally:
                if holder.poll() is None:
                    holder.kill()
                    holder.wait(timeout=5)

            completed = run_wrapper(["status", "--lock", str(lock_path)])
            self.assertEqual(completed.returncode, 0, completed)
            self.assertIn("unlocked", completed.stdout)

            # SIGTERM/SIGHUP/SIGQUIT are handled the same way as SIGINT.
            for signum in (
                signal.SIGTERM,
                getattr(signal, "SIGHUP", None),
                getattr(signal, "SIGQUIT", None),
            ):
                if signum is None:
                    continue
                holder = subprocess.Popen(
                    [sys.executable, str(WRAPPER), "hold", "--lock", str(lock_path)],
                    cwd=str(ROOT),
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                )
                try:
                    assert holder.stdout is not None
                    self.assertIn("held ", holder.stdout.readline())
                    holder.send_signal(signum)
                    stdout, stderr = holder.communicate(timeout=5)
                    self.assertEqual(holder.returncode, 0)
                    self.assertIn(f"released {lock_path}", stdout)
                    self.assertEqual(stderr, "")
                finally:
                    if holder.poll() is None:
                        holder.kill()
                        holder.wait(timeout=5)

            # Non-finite or negative durations are rejected before taking the lock.
            for bad_seconds in ("nan", "inf", "-inf", "-1", "1e308"):
                completed = run_wrapper(["hold", "--lock", str(lock_path), "--seconds", bad_seconds])
                self.assertEqual(completed.returncode, 2, completed)
                self.assertIn("--seconds", completed.stderr)

            # Timed hold returns by itself and leaves the token free.
            completed = run_wrapper(["hold", "--lock", str(lock_path), "--seconds", "0.2"])
            self.assertEqual(completed.returncode, 0, completed)
            self.assertIn(f"held {lock_path}", completed.stdout)
            self.assertIn(f"released {lock_path}", completed.stdout)
            completed = run_wrapper(["status", "--lock", str(lock_path)])
            self.assertEqual(completed.returncode, 0, completed)
            self.assertIn("unlocked", completed.stdout)

    def test_run_holds_releases_and_propagates_exit_code(self):
        with tempfile.TemporaryDirectory() as temporary_directory:
            lock_path = Path(temporary_directory) / "screen.lock"

            completed = run_wrapper(["run", "--lock", str(lock_path), "--", "/bin/true"])
            self.assertEqual(completed.returncode, 0, completed)
            self.assertEqual(completed.stdout, "")
            self.assertEqual(completed.stderr, "")

            completed = run_wrapper(
                ["run", "--lock", str(lock_path), "--", sys.executable, "-c", "import sys; sys.exit(7)"]
            )
            self.assertEqual(completed.returncode, 7, completed)
            self.assertIn("unlocked", run_wrapper(["status", "--lock", str(lock_path)]).stdout)

            completed = run_wrapper(["run", "--lock", str(lock_path), "/bin/echo", "hello"])
            self.assertEqual(completed.returncode, 0, completed)
            self.assertEqual(completed.stdout, "hello\n")

            completed = run_wrapper(["run", "--lock", str(lock_path), "--", "/definitely/not/a/command"])
            self.assertEqual(completed.returncode, 127, completed)
            self.assertIn("command not found", completed.stderr)
            self.assertIn("unlocked", run_wrapper(["status", "--lock", str(lock_path)]).stdout)

            # The token is held for the entire command duration.
            child = subprocess.Popen(
                [
                    sys.executable,
                    str(WRAPPER),
                    "run",
                    "--lock",
                    str(lock_path),
                    "--",
                    sys.executable,
                    "-c",
                    "import time; print('ready', flush=True); time.sleep(0.5)",
                ],
                cwd=str(ROOT),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            try:
                assert child.stdout is not None
                self.assertEqual(child.stdout.readline().strip(), "ready")
                status = run_wrapper(["status", "--lock", str(lock_path)])
                self.assertEqual(status.returncode, 1, status)
                self.assertIn("locked", status.stdout)
                stdout, stderr = child.communicate(timeout=5)
                self.assertEqual(child.returncode, 0)
                self.assertEqual(stdout, "")
                self.assertEqual(stderr, "")
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait(timeout=5)
            self.assertIn("unlocked", run_wrapper(["status", "--lock", str(lock_path)]).stdout)

    def test_run_forwards_sigterm_and_holds_token_until_child_exits(self):
        """Killing the wrapper must not drop the token while the child is alive (C7)."""
        with tempfile.TemporaryDirectory() as temporary_directory:
            lock_path = Path(temporary_directory) / "screen.lock"
            pid_file = Path(temporary_directory) / "child.pid"
            child_code = (
                "import os, pathlib, signal, time\n"
                f"pathlib.Path({str(pid_file)!r}).write_text(str(os.getpid()))\n"
                "stopped = False\n"
                "def stop(signum, frame):\n"
                "    global stopped\n"
                "    stopped = True\n"
                "signal.signal(signal.SIGTERM, stop)\n"
                "while not stopped:\n"
                "    time.sleep(0.02)\n"
                "time.sleep(0.6)\n"
                "raise SystemExit(42)\n"
            )
            wrapper = subprocess.Popen(
                [
                    sys.executable,
                    str(WRAPPER),
                    "run",
                    "--lock",
                    str(lock_path),
                    "--",
                    sys.executable,
                    "-c",
                    child_code,
                ],
                cwd=str(ROOT),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            child_pid = None
            try:
                deadline = time.monotonic() + 5.0
                while time.monotonic() < deadline:
                    if pid_file.is_file():
                        text = pid_file.read_text(encoding="utf-8").strip()
                        if text:
                            child_pid = int(text)
                            break
                    time.sleep(0.02)
                self.assertIsNotNone(child_pid, "child did not publish its pid")
                self.assertIn("locked", run_wrapper(["status", "--lock", str(lock_path)]).stdout)

                wrapper.send_signal(signal.SIGTERM)
                time.sleep(0.25)
                # The wrapper forwarded SIGTERM, but the child is still inside
                # its 0.6 s graceful-shutdown delay; the token must stay held.
                self.assertIsNone(wrapper.poll(), "wrapper exited before its child")
                self.assertIn("locked", run_wrapper(["status", "--lock", str(lock_path)]).stdout)

                _stdout, _stderr = wrapper.communicate(timeout=8)
                self.assertEqual(wrapper.returncode, 42, (wrapper.returncode, _stdout, _stderr))
                self.assertIn("unlocked", run_wrapper(["status", "--lock", str(lock_path)]).stdout)
                deadline = time.monotonic() + 3.0
                while time.monotonic() < deadline:
                    try:
                        os.kill(child_pid, 0)
                    except ProcessLookupError:
                        break
                    time.sleep(0.02)
                else:
                    self.fail("child process is still alive after the wrapper exited")
            finally:
                if wrapper.poll() is None:
                    wrapper.kill()
                    wrapper.wait(timeout=5)
                if child_pid is not None:
                    try:
                        os.kill(child_pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass

            # A shell-wrapped command in the same run must be killed as a
            # process group; the token is released only after the group exits.
            group_pid_file = Path(temporary_directory) / "group-child.pid"
            group_script = Path(temporary_directory) / "group-child.py"
            group_script.write_text(
                "import os, pathlib, signal, time\n"
                "signal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
                f"pathlib.Path({str(group_pid_file)!r}).write_text(str(os.getpid()))\n"
                "time.sleep(60)\n",
                encoding="utf-8",
            )
            wrapper = subprocess.Popen(
                [
                    sys.executable,
                    str(WRAPPER),
                    "run",
                    "--lock",
                    str(lock_path),
                    "--",
                    "/bin/sh",
                    "-c",
                    f"{shlex.quote(sys.executable)} {shlex.quote(str(group_script))} & wait",
                ],
                cwd=str(ROOT),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            group_child_pid = None
            try:
                deadline = time.monotonic() + 5.0
                while time.monotonic() < deadline:
                    if group_pid_file.is_file():
                        text = group_pid_file.read_text(encoding="utf-8").strip()
                        if text:
                            group_child_pid = int(text)
                            break
                    time.sleep(0.02)
                self.assertIsNotNone(group_child_pid, "group child did not publish its pid")
                self.assertIn("locked", run_wrapper(["status", "--lock", str(lock_path)]).stdout)
                wrapper.send_signal(signal.SIGTERM)
                _stdout, _stderr = wrapper.communicate(timeout=8)
                self.assertEqual(wrapper.returncode, 143, (wrapper.returncode, _stdout, _stderr))
                self.assertIn("unlocked", run_wrapper(["status", "--lock", str(lock_path)]).stdout)
                deadline = time.monotonic() + 3.0
                while time.monotonic() < deadline:
                    try:
                        os.kill(group_child_pid, 0)
                    except ProcessLookupError:
                        break
                    time.sleep(0.02)
                else:
                    self.fail("shell-wrapped child is still alive after the wrapper exited")
            finally:
                if wrapper.poll() is None:
                    wrapper.kill()
                    wrapper.wait(timeout=5)
                if group_child_pid is not None:
                    try:
                        os.kill(group_child_pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass

    def test_run_child_does_not_inherit_lock_fd_and_background_children_do_not_hold_it(self):
        with tempfile.TemporaryDirectory() as temporary_directory:
            lock_path = Path(temporary_directory) / "screen.lock"
            probe = (
                "import os, sys\n"
                "target = os.stat(sys.argv[1])\n"
                "want = (target.st_dev, target.st_ino)\n"
                "leaked = []\n"
                "for directory in ('/proc/self/fd', '/dev/fd'):\n"
                "    if not os.path.isdir(directory):\n"
                "        continue\n"
                "    for entry in os.listdir(directory):\n"
                "        try:\n"
                "            info = os.fstat(int(entry))\n"
                "        except (ValueError, OSError):\n"
                "            continue\n"
                "        if (info.st_dev, info.st_ino) == want:\n"
                "            leaked.append(int(entry))\n"
                "    break\n"
                "print('LEAKED=' + ','.join(str(fd) for fd in sorted(set(leaked))))\n"
            )
            completed = run_wrapper(
                ["run", "--lock", str(lock_path), "--", sys.executable, "-c", probe, str(lock_path)]
            )
            self.assertEqual(completed.returncode, 0, completed)
            self.assertEqual(completed.stdout.strip(), "LEAKED=")

            # The command's background child outlives the run wrapper. Because
            # the wrapper's lock fd is CLOEXEC, that daemon never inherits the
            # token: once the direct child exits the token is free even while
            # the background process is still alive.
            pid_file = Path(temporary_directory) / "background.pid"
            background_code = (
                "import subprocess, sys\n"
                "child = subprocess.Popen(\n"
                "    [sys.executable, '-c', 'import time; time.sleep(1.5)'],\n"
                "    stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,\n"
                ")\n"
                f"open({str(pid_file)!r}, 'w', encoding='utf-8').write(str(child.pid))\n"
            )
            completed = run_wrapper(["run", "--lock", str(lock_path), "--", sys.executable, "-c", background_code])
            self.assertEqual(completed.returncode, 0, completed)
            background_pid = int(pid_file.read_text(encoding="utf-8"))
            try:
                os.kill(background_pid, 0)
                self.assertIn("unlocked", run_wrapper(["status", "--lock", str(lock_path)]).stdout)
            finally:
                try:
                    os.kill(background_pid, signal.SIGKILL)
                except OSError:
                    pass

    @unittest.skipUnless(proc_locks_readable(), "needs Linux /proc/locks to observe the blocked flock waiter")
    def test_inode_replacement_reopens_new_path(self):
        with tempfile.TemporaryDirectory() as temporary_directory:
            lock_path = Path(temporary_directory) / "screen.lock"
            holder_fd = os.open(lock_path, os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o644)
            try:
                fcntl.flock(holder_fd, fcntl.LOCK_EX)
                old_info = os.fstat(holder_fd)
                old_dev, old_ino = old_info.st_dev, old_info.st_ino

                helper = (
                    "import importlib.util, os, sys\n"
                    "spec = importlib.util.spec_from_file_location('ui_lock_mod', sys.argv[1])\n"
                    "mod = importlib.util.module_from_spec(spec)\n"
                    "spec.loader.exec_module(mod)\n"
                    "fd = mod._acquire_lock(sys.argv[2], blocking=True)\n"
                    "try:\n"
                    "    info = os.fstat(fd)\n"
                    "    print(f'{info.st_dev} {info.st_ino}', flush=True)\n"
                    "finally:\n"
                    "    os.close(fd)\n"
                )
                child = subprocess.Popen(
                    [sys.executable, "-c", helper, str(WRAPPER), str(lock_path)],
                    cwd=str(ROOT),
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                )
                try:
                    self.assertTrue(
                        self._wait_for_blocked_waiter(old_dev, old_ino),
                        "child never blocked in flock() on the old lock inode",
                    )
                    # Replace the lock path while the writer is blocked on the
                    # old inode, then release the old holder.
                    lock_path.unlink()
                    replacement_fd = os.open(lock_path, os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o644)
                    os.close(replacement_fd)
                    new_ino = os.stat(lock_path).st_ino
                    self.assertNotEqual(old_ino, new_ino)

                    fcntl.flock(holder_fd, fcntl.LOCK_UN)
                    os.close(holder_fd)
                    holder_fd = -1

                    stdout, stderr = child.communicate(timeout=10)
                    self.assertEqual(child.returncode, 0, stderr)
                    fields = stdout.strip().splitlines()[-1].split()
                    self.assertEqual(len(fields), 2, stdout)
                    opened_dev, opened_ino = int(fields[0]), int(fields[1])
                    self.assertEqual(opened_dev, old_dev)
                    self.assertEqual(opened_ino, new_ino)
                    self.assertNotEqual(opened_ino, old_ino)
                finally:
                    if child.poll() is None:
                        child.kill()
                        child.wait(timeout=5)
            finally:
                if holder_fd >= 0:
                    os.close(holder_fd)

            self.assertIn("unlocked", run_wrapper(["status", "--lock", str(lock_path)]).stdout)

    def _wait_for_blocked_waiter(self, dev: int, ino: int, timeout: float = 5.0) -> bool:
        want_major = os.major(dev)
        want_minor = os.minor(dev)
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                lines = PROC_LOCKS.read_text(encoding="utf-8", errors="replace").splitlines()
            except OSError:
                return False
            for line in lines:
                fields = line.split()
                # Blocked watchers look like:
                # "141: -> FLOCK  ADVISORY  WRITE <pid> 103:05:<ino> 0 EOF"
                if len(fields) < 7 or fields[1] != "->" or fields[2] != "FLOCK":
                    continue
                try:
                    major_text, minor_text, inode_text = fields[6].split(":")
                    major = int(major_text, 16)
                    minor = int(minor_text, 16)
                    inode = int(inode_text)
                except (ValueError, IndexError):
                    continue
                if (major, minor, inode) == (want_major, want_minor, ino):
                    return True
            time.sleep(0.02)
        return False


if __name__ == "__main__":
    unittest.main(verbosity=2)
