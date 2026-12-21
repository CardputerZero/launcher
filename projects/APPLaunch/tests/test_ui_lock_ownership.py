#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Ownership contract for the page UI lock after the C1 fix and C2 waiter.

APPLaunch alone implements the page UI lock (main/ui/launcher_ui_lock.*).
The shared cp0_lvgl component implements no screen ownership or UI lock, and
the other programs built on it (AppStore, ZClaw, HelloWorld, LaunchWizard)
never reference the lock, the screen token or its lock file.
C2's observed-busy wake waiter is APPLaunch-owned too: the blocking flock()
wait and the wake callback live only in launcher_ui_lock.*, and main.cpp wires
the callback to cp0_lvgl_wake() while the shared runner stays lock-free. The
unit tests live in test_ui_lock.cpp, test_launcher_ui_lock.cpp and
test_launcher_ui_lock_waiter.cpp; C6/C7/C9 coverage lives in
test_launcher_ui_lock_path.cpp and test_ui_lock_wrapper.py plus the
scripts/ui_lock.py writer wrapper.
"""

import os
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]
APP = ROOT / "projects/APPLaunch"
COMPONENT = ROOT / "ext_components/cp0_lvgl"
LOCK_HPP = APP / "main/ui/launcher_ui_lock.hpp"
LOCK_CPP = APP / "main/ui/launcher_ui_lock.cpp"
WRAPPER = ROOT / "scripts/ui_lock.py"

SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}
SKIP_DIRS = {
    ".git",
    "build",
    "dist",
    "generated",
    "third_party",
    "vendor",
    "node_modules",
    "static_lib",
    "_deps",
    "__pycache__",
    "assets",
}
DEFAULT_LOCK_PATH = "M5CardputerZero-APPLaunch_fcntl"


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace")


def source_files(root: Path):
    for path in sorted(root.rglob("*")):
        if not path.is_file() or path.suffix.lower() not in SOURCE_SUFFIXES:
            continue
        parts = path.relative_to(root).parts[:-1]
        if any(part in SKIP_DIRS or part.startswith("cmake-build-") for part in parts):
            continue
        yield path


# --- cp0_lvgl has no UI lock ------------------------------------------------

# The moved ScreenToken implementation and its component test are gone.
for rel in (
    "src/cp0_ui_lock.cpp",
    "src/cp0_ui_lock.hpp",
    "tests/test_ui_lock.cpp",
):
    path = COMPONENT / rel
    assert not path.exists(), f"{path.relative_to(ROOT)} must be removed from cp0_lvgl"
assert not list((COMPONENT / "src").rglob("*ui_lock*"))
assert not list((COMPONENT / "tests").rglob("*ui_lock*"))

# The runner only exposes neutral frame hooks; it keeps no token state.
RUNNER_FILES = (
    COMPONENT / "src/cp0_lvgl_app_runner.cpp",
    COMPONENT / "include/cp0_lvgl_app_runner.hpp",
)
for path in RUNNER_FILES:
    text = read(path)
    for token in (
        "on_ui_lock",
        "ScreenToken",
        "PageUiLock",
        "WakeCallback",
        "ui_lock",
        "flock",
        "lock_file",
    ):
        assert token not in text, (
            f"{path.relative_to(ROOT)} must not mention {token!r}"
        )

runner_header = read(RUNNER_FILES[1])
assert "#include <cstdint>" in runner_header
assert "update_gate" in runner_header
assert "before_sleep" in runner_header
assert "pause_retry_ms" in runner_header
assert (
    runner_header.index("bool wake_on_keyboard_input = false;")
    < runner_header.index("std::function<std::uint32_t()> pause_retry_ms;")
)
runner_source = read(RUNNER_FILES[0])
assert runner_source.count("cp0_keyboard_discard_pending_events();") >= 2
device_keyboard_source = read(COMPONENT / "src/cp0/cp0_keyboard_lvgl_input.c")
discard_start = device_keyboard_source.index("void cp0_keyboard_discard_pending_events(void)")
discard_body = device_keyboard_source[discard_start:]
discard_body = discard_body[: discard_body.index("}") + 1]
assert "cp0_keyboard_reset_lvgl_input_state();" in discard_body
# Comments must say the shared component implements no screen ownership/UI lock.
assert "screen ownership" in runner_header.lower()
assert "ui lock" in runner_header.lower()

# No component source keeps any UI-lock or lock_file plumbing.
COMPONENT_FORBIDDEN = (
    "on_ui_lock",
    "ScreenToken",
    "PageUiLock",
    "WakeCallback",
    "ui_lock",
    "lock_file",
    DEFAULT_LOCK_PATH,
)
for path in source_files(COMPONENT):
    text = read(path)
    for token in COMPONENT_FORBIDDEN:
        assert token not in text, (
            f"cp0_lvgl must not reference the UI lock ({token!r}): "
            f"{path.relative_to(ROOT)}"
        )

# --- other cp0_lvgl programs never touch the UI lock ------------------------

OTHER_PROJECTS = ("AppStore", "ZClaw", "HelloWorld", "LaunchWizard")
OTHER_FORBIDDEN = (
    "on_ui_lock",
    "ScreenToken",
    "PageUiLock",
    "WakeCallback",
    "launcher_ui_lock",
    "cp0_ui_lock",
    "ui_lock",
    "lock_file",
    DEFAULT_LOCK_PATH,
)
for name in OTHER_PROJECTS:
    project = ROOT / "projects" / name
    assert project.is_dir(), project
    for path in source_files(project):
        text = read(path)
        for token in OTHER_FORBIDDEN:
            assert token not in text, (
                f"{name} sources must not reference the UI lock ({token!r}): "
                f"{path.relative_to(ROOT)}"
            )

# --- APPLaunch owns the only page UI lock implementation --------------------

assert LOCK_HPP.is_file(), LOCK_HPP
assert LOCK_CPP.is_file(), LOCK_CPP
lock_hpp = read(LOCK_HPP)
lock_cpp = read(LOCK_CPP)

assert "namespace launcher_ui_lock" in lock_hpp
assert "class ScreenToken" in lock_hpp
assert "class PageUiLock" in lock_hpp
# C6: the hard-coded /tmp path constant is replaced by a runtime-directory
# resolver. The file name stays the same.
assert "kDefaultLockPath" not in lock_hpp
assert "kDefaultLockPath" not in lock_cpp
assert "kDefaultLockFileName" in lock_hpp
assert "M5CardputerZero-APPLaunch_fcntl.lock" in lock_hpp
assert "std::string default_lock_path();" in lock_hpp
assert "default_lock_path()" in lock_cpp
assert "static PageUiLock lock(default_lock_path());" in lock_cpp
for token in (
    "XDG_RUNTIME_DIR",
    "/run/user/",
    "geteuid",
    "runtime dir unavailable",
    "join_lock_path(\"/tmp\")",
):
    assert token in lock_cpp, f"default lock path resolver missing {token!r}"
# The header documents the runtime resolution order and the writer rules
# (scripts/ui_lock.py, CLOEXEC and fstat/stat inode verification).
assert "scripts/ui_lock.py" in lock_hpp
assert "O_CLOEXEC" in lock_hpp
assert "fstat(fd)" in lock_hpp
assert "default_lock_path()" in lock_hpp
for method in (
    "ScreenToken::try_acquire",
    "PageUiLock::begin_frame",
    "PageUiLock::end_frame",
    "PageUiLock::yield_for_external_app",
    "PageUiLock::reclaim_after_external_app",
):
    assert method in lock_cpp, method

# C2: the wake callback API keeps the two-argument PageUiLock constructor
# source-compatible, and the waiter implementation stays behind the APPLaunch
# lock module with a POSIX-only guard (Windows/Web/Emscripten keep unavailable).
assert "using WakeCallback = std::function<void()>;" in lock_hpp
assert "void set_wake_callback(WakeCallback wake);" in lock_hpp
assert (
    "PageUiLock(std::string lock_path, LockCallback callback = {}, "
    "WakeCallback wake = {});" in lock_hpp
)
assert "set_wake_callback" in lock_cpp
assert "WaiterControl" in lock_cpp
assert "worker_main" in lock_cpp
assert "helper_main" in lock_cpp
assert "#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)" in lock_cpp
assert "#include <thread>" in lock_cpp
assert "O_NOFOLLOW" in lock_cpp
assert "LOCK_EX" in lock_cpp
assert "kMaxHelperWaiters" in lock_cpp

# C9: diagnostics report holder pid (best effort from Linux /proc/locks),
# pause duration on release/reclaim, and one-time recovery from unavailable,
# plus a small non-POSIX status snapshot for tests/diagnostics.
assert '#include "sample_log.h"' in lock_cpp
assert "fprintf" not in lock_cpp
for token in (
    "[UI_LOCK] page UI lock held by another program",
    "holder pid=",
    "UI paused",
    "read_flock_holder_pid",
    "/proc/locks",
    "FLOCK",
    "[UI_LOCK] page UI lock released, UI resumed after",
    "steady_clock",
    "[UI_LOCK] page UI lock available again (",
    "warned_unavailable_ = false",
):
    assert token in lock_cpp, f"C9 observability contract missing {token!r}"
assert "<chrono>" in lock_hpp
assert "struct Status" in lock_hpp
assert "Status status() const;" in lock_hpp
assert "PageUiLock::status" in lock_cpp

# The header exposes no POSIX or thread types; all waiter plumbing lives in the
# implementation under the POSIX guard.
for token in ("pthread", "<thread>", "<mutex>", "<condition_variable>", "<sys/", "<fcntl.h>", "<unistd.h>"):
    assert token not in lock_hpp, (
        f"{LOCK_HPP.relative_to(ROOT)} must stay free of POSIX/thread types ({token!r})"
    )
assert "<memory>" in lock_hpp
assert "std::shared_ptr<detail::WaiterControl>" in lock_hpp

# C2 must not cancel blocked threads or use OFD locks; a blocked flock() simply
# wakes when the holder releases.
for token in ("pthread_kill", "pthread_cancel", "F_OFD_SETLKW"):
    assert token not in lock_cpp, f"launcher_ui_lock.cpp must not use {token}"

# Comments in the APPLaunch-owned module explain the separation: APPLaunch owns
# the page UI lock, cp0_lvgl has none, and external apps do not use it.
assert "cp0_lvgl" in lock_hpp
assert "external apps" in lock_hpp.lower()
assert "page ui lock" in lock_hpp.lower()
assert "cp0_lvgl" in lock_cpp
assert "external apps" in lock_cpp.lower()
assert "page ui lock" in lock_cpp.lower()

# The ScreenToken/PageUiLock implementation and the default lock file path may
# only be defined in launcher_ui_lock.*; other APPLaunch sources may only call
# into the module.
DEFINITION_MARKERS = (
    "class ScreenToken",
    "class PageUiLock",
    "ScreenToken::",
    "PageUiLock::",
    "namespace launcher_ui_lock",
    DEFAULT_LOCK_PATH,
)
for path in source_files(APP / "main"):
    if path in (LOCK_HPP, LOCK_CPP):
        continue
    text = read(path)
    assert "kDefaultLockPath" not in text, (
        f"stale kDefaultLockPath in {path.relative_to(ROOT)}; use default_lock_path()"
    )
    for marker in DEFINITION_MARKERS:
        assert marker not in text, (
            f"page UI lock implementation must live only in launcher_ui_lock.*, "
            f"found {marker!r} in {path.relative_to(ROOT)}"
        )
    assert "on_ui_lock" not in text, (
        f"{path.relative_to(ROOT)} still wires the removed cp0_lvgl on_ui_lock option"
    )

# flock() on the page UI lock is confined to the APPLaunch-owned lock module.
flock_users = [
    path
    for path in source_files(APP / "main")
    if re.search(r"\bflock\s*\(", read(path))
]
assert LOCK_CPP in flock_users
assert all(path in (LOCK_HPP, LOCK_CPP) for path in flock_users), [
    path.relative_to(ROOT) for path in flock_users
]

# The blocking flock syscall, its header and LOCK_EX/LOCK_UN stay confined to
# the APPLaunch lock module; no other APPLaunch source waits on the token.
flock_header_users = [
    path
    for path in source_files(APP / "main")
    if "#include <sys/file.h>" in read(path)
]
assert flock_header_users == [LOCK_CPP], [
    path.relative_to(ROOT) for path in flock_header_users
]
lock_ex_users = [
    path
    for path in source_files(APP / "main")
    if "LOCK_EX" in read(path)
]
assert all(path in (LOCK_HPP, LOCK_CPP) for path in lock_ex_users), [
    path.relative_to(ROOT) for path in lock_ex_users
]

# No APPLaunch source uses thread cancellation or OFD locks for the waiter.
for path in source_files(APP / "main"):
    text = read(path)
    for token in ("pthread_kill", "pthread_cancel", "F_OFD_SETLKW"):
        assert token not in text, (
            f"APPLaunch must not use {token!r}: {path.relative_to(ROOT)}"
        )

# main.cpp drives the lock through the runner's neutral frame hooks.
MAIN = read(APP / "main/src/main.cpp")
assert "launcher_ui_lock::instance()" in MAIN
assert ".set_callback(" in MAIN
assert "options.update_gate" in MAIN
assert "options.before_sleep" in MAIN
assert re.search(
    r"options\.pause_retry_ms\s*=\s*\[\s*\]\s*\(\s*\)\s*->\s*std::uint32_t\s*\{\s*"
    r"return\s+launcher_ui_lock::instance\(\)\.waiter_retry_required\(\)\s*\?\s*"
    r"1000u\s*:\s*0u\s*;\s*\};",
    MAIN,
), "main.cpp pause_retry_ms must return 1000 ms only while waiter_retry_required()"
assert "waiter_retry_required" in MAIN
assert ".begin_frame()" in MAIN
assert ".end_frame()" in MAIN

# C2: main.cpp wires the observed-busy wake callback to cp0_lvgl_wake(), and
# teardown shuts the lock (and its waiters) down before deinit.
assert "cp0_lvgl_wake" in MAIN
assert re.search(
    r"set_wake_callback\s*\(\s*\[\s*\]\s*\{\s*cp0_lvgl_wake\s*\(\s*\)\s*;\s*\}\s*\)",
    MAIN,
), "main.cpp must wire PageUiLock::set_wake_callback to cp0_lvgl_wake()"
teardown = MAIN[MAIN.index("options.teardown") :]
assert teardown.index("shutdown()") < teardown.index("launcher_ui::deinit()"), (
    "main.cpp teardown must shut down the page UI lock before UI deinit"
)
for path in source_files(APP / "main"):
    if path in (LOCK_HPP, LOCK_CPP, APP / "main/src/main.cpp"):
        continue
    assert "set_wake_callback" not in read(path), (
        f"only main.cpp wires the page UI lock wake callback: {path.relative_to(ROOT)}"
    )

# The waiter regression test is part of the APPLaunch test runner and links
# launcher_ui_lock.cpp with -pthread.
WAITER_TEST = APP / "tests/test_launcher_ui_lock_waiter.cpp"
assert WAITER_TEST.is_file(), WAITER_TEST
RUN_TESTS = read(APP / "tests/run_tests.sh")
for test_name in ("test_ui_lock.cpp", "test_launcher_ui_lock.cpp", "test_launcher_ui_lock_waiter.cpp"):
    idx = RUN_TESTS.index(test_name)
    rule_start = RUN_TESTS.rfind("${CXX:-g++}", 0, idx)
    assert rule_start >= 0 and "-pthread" in RUN_TESTS[rule_start:idx], (
        f"{test_name} must be compiled with -pthread"
    )

# C6: the path-resolution regression test is part of the APPLaunch test runner
# and links launcher_ui_lock.cpp with -pthread.
PATH_TEST = APP / "tests/test_launcher_ui_lock_path.cpp"
assert PATH_TEST.is_file(), PATH_TEST
path_idx = RUN_TESTS.index("test_launcher_ui_lock_path.cpp")
path_rule_start = RUN_TESTS.rfind("${CXX:-g++}", 0, path_idx)
path_rule_end = RUN_TESTS.find("${CXX:-g++}", path_idx)
path_rule = RUN_TESTS[path_rule_start : path_rule_end if path_rule_end >= 0 else len(RUN_TESTS)]
assert path_rule_start >= 0 and "-pthread" in path_rule and "launcher_ui_lock.cpp" in path_rule, (
    "test_launcher_ui_lock_path.cpp must be compiled with -pthread and launcher_ui_lock.cpp"
)

# C7: scripts/ui_lock.py is the recommended CLOEXEC/inode-verifying writer
# wrapper and its contract test runs with the other Python contracts.
assert WRAPPER.is_file(), WRAPPER
assert os.access(WRAPPER, os.X_OK), f"{WRAPPER.relative_to(ROOT)} must be executable"
wrapper_text = read(WRAPPER)
assert wrapper_text.startswith("#!/usr/bin/env python3\n")
assert "SPDX-License-Identifier: MIT" in wrapper_text
for token in (
    "O_CLOEXEC",
    "O_NOFOLLOW",
    "fcntl.flock",
    "LOCK_EX",
    "LOCK_NB",
    "subprocess.Popen",
    "signal.SIGTERM",
    "os.killpg",
    "start_new_session=True",
    "_fd_matches_path",
    "os.fstat",
    "os.stat",
    "/proc/locks",
    "XDG_RUNTIME_DIR",
    "/run/user/",
):
    assert token in wrapper_text, f"scripts/ui_lock.py missing {token!r}"
for subcommand in ("path", "status", "hold", "run"):
    assert re.search(rf'add_parser\(\s*"{subcommand}"', wrapper_text), (
        f"scripts/ui_lock.py must expose the {subcommand!r} subcommand"
    )

wrapper_test = APP / "tests/test_ui_lock_wrapper.py"
assert wrapper_test.is_file(), wrapper_test
wrapper_idx = RUN_TESTS.index("test_ui_lock_wrapper.py")
assert wrapper_idx < RUN_TESTS.index("build_dir="), (
    "test_ui_lock_wrapper.py must run with the Python contract tests before the C++ builds"
)

# C7 wrapper must be installed by the APPLaunch package so device users can
# run the documented /usr/share/APPLaunch/bin/ui_lock.py path.
packager_text = read(ROOT / "scripts/debian_packager.py")
assert '"ui_lock.py"' in packager_text and 'Path(__file__).resolve().parents[1] / "scripts"' in packager_text, (
    "scripts/debian_packager.py must install scripts/ui_lock.py as executable"
)
