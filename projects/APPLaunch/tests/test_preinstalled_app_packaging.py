# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

import subprocess
import sys
import tempfile
from pathlib import Path


PROJECT_ROOT = Path(__file__).resolve().parents[1]
REPOSITORY_ROOT = PROJECT_ROOT.parents[1]
RELEASE_SCRIPT = (
    REPOSITORY_ROOT / "scripts/build_cardputerzero_release_local.sh"
).read_text(encoding="utf-8")
MANIFEST = (
    PROJECT_ROOT / "APPLaunch/preinstalled-desktop-apps.tsv"
).read_text(encoding="utf-8")
IDENTITY_VERIFIER = PROJECT_ROOT / "build_support/verify_preinstalled_desktop.py"


def test_release_aggregation_validates_preinstalled_desktop_identity():
    identity = (
        "zclaw.desktop\tZClaw\tshare/images/claw_100.png\t"
        "/usr/share/APPLaunch/bin/ZClaw\tfalse\ttrue"
    )
    assert identity in MANIFEST
    assert 'cp -a "$ROOT/projects/ZClaw/dist/APPLaunch/."' in RELEASE_SCRIPT
    assert "PREINSTALLED_MANIFEST=" in RELEASE_SCRIPT
    assert "ZCLAW_DESKTOP=" in RELEASE_SCRIPT
    assert "build_support/verify_preinstalled_desktop.py" in RELEASE_SCRIPT
    assert "./usr/share/APPLaunch/preinstalled-desktop-apps.tsv$" in RELEASE_SCRIPT


def run_verifier(manifest: str, desktop: str) -> subprocess.CompletedProcess[str]:
    with tempfile.TemporaryDirectory() as temp_dir:
        root = Path(temp_dir)
        manifest_path = root / "preinstalled-desktop-apps.tsv"
        desktop_path = root / "zclaw.desktop"
        manifest_path.write_text(manifest, encoding="utf-8")
        desktop_path.write_text(desktop, encoding="utf-8")
        return subprocess.run(
            [
                sys.executable,
                str(IDENTITY_VERIFIER),
                str(manifest_path),
                str(desktop_path),
                "zclaw.desktop",
            ],
            capture_output=True,
            text=True,
            check=False,
        )


def test_identity_verifier_accepts_matching_desktop_defaults():
    result = run_verifier(
        "zclaw.desktop\tZClaw\tclaw.png\t/usr/bin/zclaw\tfalse\ttrue\n",
        "[Desktop Entry]\nName=ZClaw\nIcon=claw.png\nExec=/usr/bin/zclaw\nType=Application\n",
    )
    assert result.returncode == 0, result.stderr


def test_identity_verifier_rejects_desktop_drift():
    result = run_verifier(
        "zclaw.desktop\tZClaw\tclaw.png\t/usr/bin/zclaw\tfalse\ttrue\n",
        "[Desktop Entry]\nName=ZClaw Next\nIcon=claw.png\nExec=/usr/bin/zclaw\n",
    )
    assert result.returncode != 0
    assert "Name: manifest='ZClaw', desktop='ZClaw Next'" in result.stderr


def test_page_ui_lock_wrapper_is_installed_in_applaunch_package():
    """C7: the device-visible ui_lock.py wrapper must ship in the APPLaunch .deb."""
    import importlib.util

    packager_path = REPOSITORY_ROOT / "scripts/debian_packager.py"
    spec = importlib.util.spec_from_file_location("applaunch_debian_packager", packager_path)
    assert spec is not None and spec.loader is not None
    packager = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = packager
    try:
        spec.loader.exec_module(packager)
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            src_dir = root / "dist"
            src_dir.mkdir()
            package_root = root / "package"
            bin_dir = package_root / "usr/share/APPLaunch/bin"
            bin_dir.mkdir(parents=True)
            copied = packager._copy_optional_binaries(src_dir, package_root, packager.PackageConfig())
            assert "ui_lock.py" in copied, copied
            installed = bin_dir / "ui_lock.py"
            assert installed.is_file()
            assert (installed.stat().st_mode & 0o777) == 0o755
            assert installed.read_bytes() == (REPOSITORY_ROOT / "scripts/ui_lock.py").read_bytes()
    finally:
        sys.modules.pop("applaunch_debian_packager", None)


def test_page_ui_lock_wrapper_is_required_in_applaunch_package():
    import importlib.util

    packager_path = REPOSITORY_ROOT / "scripts/debian_packager.py"
    spec = importlib.util.spec_from_file_location("applaunch_debian_packager_missing", packager_path)
    assert spec is not None and spec.loader is not None
    packager = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = packager
    try:
        spec.loader.exec_module(packager)
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            scripts_dir = root / "scripts"
            scripts_dir.mkdir()
            packager.__file__ = str(scripts_dir / "debian_packager.py")
            src_dir = root / "dist"
            src_dir.mkdir()
            package_root = root / "package"
            (package_root / "usr/share/APPLaunch/bin").mkdir(parents=True)
            try:
                packager._copy_optional_binaries(src_dir, package_root, packager.PackageConfig())
            except packager.PackError:
                pass
            else:
                raise AssertionError("missing ui_lock.py must fail the APPLaunch package")
    finally:
        sys.modules.pop(spec.name, None)


def test_page_ui_lock_wrapper_is_absent_from_other_packages():
    import importlib.util

    packager_path = REPOSITORY_ROOT / "scripts/debian_packager.py"
    spec = importlib.util.spec_from_file_location("applaunch_debian_packager_other", packager_path)
    assert spec is not None and spec.loader is not None
    packager = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = packager
    try:
        spec.loader.exec_module(packager)
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            src_dir = root / "dist"
            (src_dir / "bin").mkdir(parents=True)
            (src_dir / "bin/ui_lock.py").write_text("# decoy\n", encoding="utf-8")
            package_root = root / "package"
            (package_root / "usr/share/OtherApp/bin").mkdir(parents=True)
            config = packager.PackageConfig(
                package_name="otherapp",
                app_name="OtherApp",
                bin_name="OtherApp",
            )
            copied = packager._copy_optional_binaries(src_dir, package_root, config)
            assert "ui_lock.py" not in copied, copied
            assert list(package_root.rglob("ui_lock.py")) == []
    finally:
        sys.modules.pop(spec.name, None)


if __name__ == "__main__":
    test_release_aggregation_validates_preinstalled_desktop_identity()
    test_identity_verifier_accepts_matching_desktop_defaults()
    test_identity_verifier_rejects_desktop_drift()
    test_page_ui_lock_wrapper_is_installed_in_applaunch_package()
    test_page_ui_lock_wrapper_is_required_in_applaunch_package()
    test_page_ui_lock_wrapper_is_absent_from_other_packages()
