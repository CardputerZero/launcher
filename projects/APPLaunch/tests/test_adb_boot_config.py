#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cardputer-adb must keep config.txt and boot-guard tryboot.txt in sync."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = (ROOT / "APPLaunch/adb/cardputer-adb").read_text()
FUNCTIONS = SCRIPT.split('\ncase "$1" in', 1)[0]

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


def run_edit(work: Path, config_text: str, tryboot_text: str | None):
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
    result = subprocess.run(
        [
            "sh",
            "-c",
            'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; '
            'ensure_peripheral; echo "enable=$?"; ensure_host; echo "host=$?"',
            "sh",
            str(script),
        ],
        check=True,
        capture_output=True,
        text=True,
    )
    assert "enable=10" in result.stdout, result.stdout
    assert "host=0" in result.stdout, result.stdout
    return config.read_text(), tryboot.read_text() if tryboot.exists() else None


with tempfile.TemporaryDirectory(prefix="cardputer-adb-test-") as tmp:
    work = Path(tmp)
    tryboot_initial = INITIAL.replace(
        "kernel=cardputerzero-guard.img", "kernel=kernel8.img"
    )
    # Simulate the state after enable by capturing between ensure_peripheral and
    # ensure_host in one sourced shell. Run both phases separately instead, by
    # checking the combined final state below for restore and a direct enable
    # test with a small source wrapper.
    firmware = work / "firmware"
    firmware.mkdir(parents=True)
    config = firmware / "config.txt"
    tryboot = firmware / "tryboot.txt"
    config.write_text(INITIAL)
    tryboot.write_text(tryboot_initial)
    source = FUNCTIONS
    source = source.replace("CONFIG_TXT=/boot/firmware/config.txt", f"CONFIG_TXT={config}")
    source = source.replace('[ -f "$CONFIG_TXT" ] || CONFIG_TXT=/boot/config.txt', "")
    source = source.replace("TRYBOOT_TXT=/boot/firmware/tryboot.txt", f"TRYBOOT_TXT={tryboot}")
    source = source.replace('[ -f "$TRYBOOT_TXT" ] || TRYBOOT_TXT=/boot/tryboot.txt', "")
    script = work / "cardputer-adb-functions.sh"
    script.write_text(source)
    result = subprocess.run(
        [
            "sh",
            "-c",
            'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; ensure_peripheral; rc=$?; '
            'echo "enable=$rc"; grep -q "^dtoverlay=dwc2,dr_mode=peripheral$" "$2"; echo "cfg_enable=$?"; '
            'grep -q "^dtoverlay=dwc2,dr_mode=peripheral$" "$3"; echo "tb_enable=$?"; '
            'head -n1 "$2"; head -n1 "$3"',
            "sh",
            str(script),
            str(config),
            str(tryboot),
        ],
        check=True,
        capture_output=True,
        text=True,
    )
    assert "enable=10" in result.stdout, result.stdout
    assert "cfg_enable=0" in result.stdout, result.stdout
    assert "tb_enable=0" in result.stdout, result.stdout
    assert "kernel=cardputerzero-guard.img" in result.stdout
    assert "kernel=kernel8.img" in result.stdout

    # disable/host path restores both files
    result = subprocess.run(
        [
            "sh",
            "-c",
            'set +e; . "$1"; set +e; peripheral_ready() { return 1; }; ensure_host; echo "host=$?"; '
            'grep -q "^dtoverlay=dwc2,dr_mode=peripheral$" "$2"; echo "cfg_periph=$?"; '
            'grep -q "^dtoverlay=dwc2,dr_mode=peripheral$" "$3"; echo "tb_periph=$?"',
            "sh",
            str(script),
            str(config),
            str(tryboot),
        ],
        check=True,
        capture_output=True,
        text=True,
    )
    assert "host=0" in result.stdout, result.stdout
    assert "cfg_periph=1" in result.stdout, result.stdout
    assert "tb_periph=1" in result.stdout, result.stdout
    assert config.read_text().startswith("kernel=cardputerzero-guard.img\n")
    assert tryboot.read_text().startswith("kernel=kernel8.img\n")

    # Old image without tryboot.txt still works on config.txt alone.
    old_cfg, old_tb = run_edit(work / "old", INITIAL, None)
    assert old_tb is None
    assert "dtoverlay=dwc2,dr_mode=peripheral" not in old_cfg

print("cardputer-adb boot config sync checks passed")
