#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cardputer-adb must keep config.txt and boot-guard tryboot.txt in sync."""

import os
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = (ROOT / "APPLaunch/adb/cardputer-adb").read_text()
FUNCTIONS = SCRIPT.split('\ncase "$1" in', 1)[0]
REAL_SED = shutil.which("sed")
REAL_CAT = shutil.which("cat")

INITIAL = """kernel=cardputerzero-guard.img
disable_splash=1
gpu_mem=128

[cm4]
otg_mode=1

[cm5]
dtoverlay=dwc2,dr_mode=host

[all]
enable_uart=1
"""
TRYBOOT_INITIAL = INITIAL.replace("kernel=cardputerzero-guard.img", "kernel=kernel8.img")


def setup_work(work: Path, config_text: str = INITIAL, tryboot_text: str | None = TRYBOOT_INITIAL):
    firmware = work / "firmware"
    firmware.mkdir(parents=True)
    config = firmware / "config.txt"
    config.write_text(config_text)
    tryboot = firmware / "tryboot.txt"
    if tryboot_text is not None:
        tryboot.write_text(tryboot_text)
    source = FUNCTIONS
    source = source.replace("CONFIG_TXT=/boot/firmware/config.txt", f"CONFIG_TXT={config}")
    source = source.replace('[ -f "$CONFIG_TXT" ] || CONFIG_TXT=/boot/config.txt', "")
    source = source.replace("TRYBOOT_TXT=/boot/firmware/tryboot.txt", f"TRYBOOT_TXT={tryboot}")
    source = source.replace('[ -f "$TRYBOOT_TXT" ] || TRYBOOT_TXT=/boot/tryboot.txt', "")
    script = work / "cardputer-adb-functions.sh"
    script.write_text(source)
    return work, config, tryboot, script


def run_shell(script: Path, body: str, *args: Path, env_extra: dict[str, str] | None = None):
    env = os.environ.copy()
    if env_extra:
        env.update(env_extra)
    return subprocess.run(
        ["sh", "-c", body, "sh", str(script), *map(str, args)],
        capture_output=True,
        text=True,
        env=env,
    )


def install_wrapper(bin_dir: Path, name: str, real: str, guard: str) -> None:
    bin_dir.mkdir(parents=True, exist_ok=True)
    wrapper = bin_dir / name
    wrapper.write_text(f'#!/bin/sh\n{guard}\nexec {real} "$@"\n')
    wrapper.chmod(0o755)


with tempfile.TemporaryDirectory(prefix="cardputer-adb-test-") as tmp:
    work = Path(tmp)

    # Enable writes both files and preserves each first line.
    case, config, tryboot, script = setup_work(work / "enable")
    result = run_shell(
        script,
        'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; ensure_peripheral; rc=$?; '
        'echo "enable=$rc"; grep -q "^dtoverlay=dwc2,dr_mode=peripheral$" "$2"; echo "cfg_enable=$?"; '
        'grep -q "^dtoverlay=dwc2,dr_mode=peripheral$" "$3"; echo "tb_enable=$?"; '
        'head -n1 "$2"; head -n1 "$3"',
        config,
        tryboot,
    )
    assert result.returncode == 0, result
    assert "enable=10" in result.stdout, result.stdout
    assert "cfg_enable=0" in result.stdout, result.stdout
    assert "tb_enable=0" in result.stdout, result.stdout
    assert "kernel=cardputerzero-guard.img" in result.stdout
    assert "kernel=kernel8.img" in result.stdout

    # Disable/host restores both files, including otg_mode and the host overlay.
    result = run_shell(
        script,
        'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; ensure_host; echo "host=$?"; '
        'grep -q "^dtoverlay=dwc2,dr_mode=peripheral$" "$2"; echo "cfg_periph=$?"; '
        'grep -q "^dtoverlay=dwc2,dr_mode=peripheral$" "$3"; echo "tb_periph=$?"',
        config,
        tryboot,
    )
    assert result.returncode == 0, result
    assert "host=0" in result.stdout, result.stdout
    assert "cfg_periph=1" in result.stdout, result.stdout
    assert "tb_periph=1" in result.stdout, result.stdout
    for restored in (config.read_text(), tryboot.read_text()):
        restored_lines = restored.splitlines()
        assert "otg_mode=1" in restored_lines
        assert "dtoverlay=dwc2,dr_mode=host" in restored_lines
    assert config.read_text().startswith("kernel=cardputerzero-guard.img\n")
    assert tryboot.read_text().startswith("kernel=kernel8.img\n")

    # Old image without tryboot.txt still works on config.txt alone.
    _, old_config, old_tryboot, old_script = setup_work(work / "old", INITIAL, None)
    result = run_shell(
        old_script,
        'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; ensure_peripheral; echo "enable=$?"; '
        'grep -q "^dtoverlay=dwc2,dr_mode=peripheral$" "$2"; echo "cfg_enable=$?"; '
        'ensure_host; echo "host=$?"; grep -q "^dtoverlay=dwc2,dr_mode=peripheral$" "$2"; echo "cfg_periph=$?"',
        old_config,
    )
    assert result.returncode == 0, result
    assert "enable=10" in result.stdout, result.stdout
    assert "cfg_enable=0" in result.stdout, result.stdout
    assert "host=0" in result.stdout, result.stdout
    assert "cfg_periph=1" in result.stdout, result.stdout
    assert not old_tryboot.exists()
    assert "dtoverlay=dwc2,dr_mode=peripheral" not in old_config.read_text()

    # A read-only tryboot.txt must fail before touching config.txt.
    if os.geteuid() != 0:
        _, ro_config, ro_tryboot, ro_script = setup_work(work / "readonly-tryboot")
        ro_tryboot.chmod(0o444)
        try:
            for body in (
                'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; ensure_peripheral',
                'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; ensure_host',
            ):
                result = run_shell(ro_script, body, ro_config, ro_tryboot)
                assert result.returncode != 0, result
                assert ro_config.read_text() == INITIAL
                assert ro_tryboot.read_text() == TRYBOOT_INITIAL
        finally:
            ro_tryboot.chmod(0o644)

        # A non-writable boot directory must fail before touching either file.
        _, dir_config, dir_tryboot, dir_script = setup_work(work / "readonly-dir")
        dir_firmware = dir_config.parent
        dir_firmware.chmod(0o555)
        try:
            result = run_shell(
                dir_script,
                'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; ensure_peripheral',
                dir_config,
                dir_tryboot,
            )
            assert result.returncode != 0, result
            assert dir_config.read_text() == INITIAL
            assert dir_tryboot.read_text() == TRYBOOT_INITIAL
        finally:
            dir_firmware.chmod(0o755)

    # A failed edit on the second file must leave both originals untouched.
    _, edit_config, edit_tryboot, edit_script = setup_work(work / "edit-fail")
    edit_bin = work / "edit-fail-bin"
    install_wrapper(
        edit_bin,
        "sed",
        REAL_SED,
        'if [ "${ADB_TEST_FAIL_SED:-}" = "1" ]; then\n'
        '    for arg in "$@"; do\n'
        '        case "$arg" in */new.1) exit 1 ;; esac\n'
        "    done\n"
        "fi",
    )
    result = run_shell(
        edit_script,
        'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; ensure_peripheral',
        edit_config,
        edit_tryboot,
        env_extra={"PATH": f"{edit_bin}:{os.environ['PATH']}", "ADB_TEST_FAIL_SED": "1"},
    )
    assert result.returncode != 0, result
    assert edit_config.read_text() == INITIAL
    assert edit_tryboot.read_text() == TRYBOOT_INITIAL

    # A failed write of the second file must roll back the first file.
    _, write_config, write_tryboot, write_script = setup_work(work / "write-fail")
    write_bin = work / "write-fail-bin"
    install_wrapper(
        write_bin,
        "cat",
        REAL_CAT,
        'if [ "${ADB_TEST_FAIL_CAT:-}" = "1" ]; then\n'
        '    for arg in "$@"; do\n'
        '        case "$arg" in */new.1) exit 1 ;; esac\n'
        "    done\n"
        "fi",
    )
    result = run_shell(
        write_script,
        'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; ensure_peripheral',
        write_config,
        write_tryboot,
        env_extra={"PATH": f"{write_bin}:{os.environ['PATH']}", "ADB_TEST_FAIL_CAT": "1"},
    )
    assert result.returncode != 0, result
    assert write_config.read_text() == INITIAL
    assert write_tryboot.read_text() == TRYBOOT_INITIAL

print("cardputer-adb boot config sync checks passed")
