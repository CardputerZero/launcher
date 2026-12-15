#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Ownership contract for the page UI lock after the C1 fix.

APPLaunch alone implements the page UI lock (main/ui/launcher_ui_lock.*).
The shared cp0_lvgl component implements no screen ownership or UI lock, and
the other programs built on it (AppStore, ZClaw, HelloWorld, LaunchWizard,
KeyboardTest) never reference the lock, the screen token or its lock file.
The unit tests live in test_ui_lock.cpp and test_launcher_ui_lock.cpp.
"""

import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]
APP = ROOT / "projects/APPLaunch"
COMPONENT = ROOT / "ext_components/cp0_lvgl"
LOCK_HPP = APP / "main/ui/launcher_ui_lock.hpp"
LOCK_CPP = APP / "main/ui/launcher_ui_lock.cpp"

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
    for token in ("on_ui_lock", "ScreenToken", "ui_lock", "flock", "lock_file"):
        assert token not in text, (
            f"{path.relative_to(ROOT)} must not mention {token!r}"
        )

runner_header = read(RUNNER_FILES[1])
assert "update_gate" in runner_header
assert "before_sleep" in runner_header
# Comments must say the shared component implements no screen ownership/UI lock.
assert "screen ownership" in runner_header.lower()
assert "ui lock" in runner_header.lower()

# No component source keeps any UI-lock or lock_file plumbing.
COMPONENT_FORBIDDEN = (
    "on_ui_lock",
    "ScreenToken",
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

OTHER_PROJECTS = ("AppStore", "ZClaw", "HelloWorld", "LaunchWizard", "KeyboardTest")
OTHER_FORBIDDEN = (
    "on_ui_lock",
    "ScreenToken",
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
assert "kDefaultLockPath" in lock_hpp
assert "/tmp/M5CardputerZero-APPLaunch_fcntl.lock" in lock_hpp
for method in (
    "ScreenToken::try_acquire",
    "PageUiLock::begin_frame",
    "PageUiLock::end_frame",
    "PageUiLock::yield_for_external_app",
    "PageUiLock::reclaim_after_external_app",
):
    assert method in lock_cpp, method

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

# main.cpp drives the lock through the runner's neutral frame hooks.
MAIN = read(APP / "main/src/main.cpp")
assert "launcher_ui_lock::instance()" in MAIN
assert ".set_callback(" in MAIN
assert "options.update_gate" in MAIN
assert "options.before_sleep" in MAIN
assert ".begin_frame()" in MAIN
assert ".end_frame()" in MAIN
