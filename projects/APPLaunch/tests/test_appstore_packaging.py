#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

repo = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("debian_packager", repo / "scripts/debian_packager.py")
packager = importlib.util.module_from_spec(spec)
assert spec.loader
sys.modules[spec.name] = packager
spec.loader.exec_module(packager)

APPSTORE_SERVICE = "usr/lib/systemd/user/appstore.service"
APPSTORE_TIMER = "usr/lib/systemd/user/appstore.timer"
APPSTORE_BINARY = "usr/share/APPLaunch/bin/M5CardputerZero-AppStore"

def _write_executable(path: Path, body: str) -> None:
    path.write_text("#!/bin/sh\n" + body, encoding="utf-8")
    path.chmod(0o755)

def _fixture(
    root: Path,
    config: packager.PackageConfig | None = None,
    *,
    appstore: bool = True,
    python_only: bool = False,
    images: bool = False,
) -> packager.Paths:
    config = config or packager.PackageConfig()
    project_dir = root / "project"
    src_dir = project_dir / "dist"
    (src_dir / config.app_name / "share").mkdir(parents=True)
    (src_dir / config.app_name / "share" / "marker.txt").write_text("resource\n", encoding="utf-8")
    if images:
        image_dir = src_dir / config.app_name / "share" / "images"
        source_images = project_dir / config.app_name / "share" / "images"
        image_dir.mkdir(parents=True)
        source_images.mkdir(parents=True)
        for name in (
            "appstore.png",
            "appstore-shortcut-settings.png",
            "appstore-shortcut-install.png",
            "appstore-shortcut-detail.png",
            "store_wordmark.png",
            "store_arrow_left.png",
        ):
            (image_dir / name).write_bytes(b"png")
        (source_images / "source-only.png").write_bytes(b"not a build output")
    (src_dir / config.bin_name).write_bytes(b"launcher binary\n")
    bin_dir = src_dir / "bin"
    bin_dir.mkdir(parents=True, exist_ok=True)
    if appstore:
        path = bin_dir / packager.APPSTORE_BIN_NAME
        path.write_bytes(b"native appstore\n")
        path.chmod(0o755)
    if python_only:
        (bin_dir / "appstore.py").write_text("#!/usr/bin/env python3\n", encoding="utf-8")
    paths = packager.Paths(
        repo_root=repo,
        tool_dir=root / "scripts",
        project_dir=project_dir,
        src_dir=src_dir,
        output_dir=root / "out",
        work_dir=root / "staging",
        package_root=root / "staging" / f"debian-{config.app_name}",
        package_file=root / "out" / config.file_name,
    )
    packager.prepare_package_tree(config, paths)
    return paths

def _make_sandbox(root: Path, *, online: bool) -> dict[str, object]:
    sandbox = root / "sandbox"
    for relative in (
        "home/tester",
        "usr/share/APPLaunch/bin",
        "usr/lib/systemd/user",
        "var/cache",
        "usr/lib/tmpfiles.d",
    ):
        (sandbox / relative).mkdir(parents=True, exist_ok=True)
    if online:
        (sandbox / "run/systemd/system").mkdir(parents=True)
    fake_bin = sandbox / "fake-bin"
    fake_bin.mkdir()
    log = sandbox / "commands.log"
    log.write_text("", encoding="utf-8")
    _write_executable(fake_bin / "ps", "echo systemd\n")
    _write_executable(
        fake_bin / "getent",
        r"""
[ "${TEST_NO_USER:-0}" = 1 ] && exit 1
[ "$1" = passwd ] && [ "$2" = 1000 ] || exit 1
echo "tester:x:1000:1000:Test User:${TEST_APP_HOME}:/bin/sh"
""",
    )
    _write_executable(
        fake_bin / "systemctl",
        r"""
echo "systemctl $*" >>"$TEST_COMMAND_LOG"
case "${TEST_FAIL_MODE:-}" in
  user) case "$*" in *--user*) exit 1;; esac;;
  system-reload) case "$*" in daemon-reload) exit 1;; esac;;
  launcher-start) case "$*" in *"restart APPLaunch.service"*|*"start APPLaunch.service"*) exit 1;; esac;;
  launcher-enable) case "$*" in *"enable APPLaunch.service"*) exit 1;; esac;;
  appstore) case "$*" in *appstore*) exit 1;; esac;;
esac
""",
    )
    _write_executable(
        fake_bin / "loginctl",
        'echo "loginctl $*" >>"$TEST_COMMAND_LOG"\nexit 0\n',
    )
    _write_executable(
        fake_bin / "runuser",
        r"""
echo "runuser $*" >>"$TEST_COMMAND_LOG"
target=""
while [ $# -gt 0 ]; do
  case "$1" in
    -u) target=$2; shift 2;;
    --) shift; break;;
    *) shift;;
  esac
done
TEST_RUNUSER_TARGET="$target"
export TEST_RUNUSER_TARGET
exec "$@"
""",
    )
    for name in ("chown", "chmod", "systemd-tmpfiles"):
        _write_executable(fake_bin / name, f'echo "{name} $*" >>"$TEST_COMMAND_LOG"\nexit 0\n')
    for name in ("mkdir", "ln", "rm"):
        real = shutil.which(name)
        assert real is not None, name
        _write_executable(
            fake_bin / name,
            f'echo "[as=${{TEST_RUNUSER_TARGET:-root}}] {name} $*" >>"$TEST_COMMAND_LOG"\n'
            f'exec "{real}" "$@"\n',
        )
    _write_executable(
        fake_bin / "install",
        'echo "install $*" >>"$TEST_COMMAND_LOG"\nexit 1\n',
    )
    return {"root": sandbox, "home": sandbox / "home/tester", "fake_bin": fake_bin, "log": log}

def _install_sandbox_units(
    sandbox: dict[str, object],
    config: packager.PackageConfig | None = None,
    *,
    appstore: bool,
) -> None:
    config = config or packager.PackageConfig()
    unit_dir = Path(sandbox["root"]) / "usr/lib/systemd/user"
    (unit_dir / f"{config.app_name}.service").write_text("[Unit]\nDescription=test service\n", encoding="utf-8")
    service = unit_dir / "appstore.service"
    timer = unit_dir / "appstore.timer"
    if appstore:
        service.write_text(packager._appstore_service_text(), encoding="utf-8")
        timer.write_text(packager._appstore_timer_text(), encoding="utf-8")
    else:
        service.unlink(missing_ok=True)
        timer.unlink(missing_ok=True)

def _run_maintainer(
    script_text: str,
    sandbox: dict[str, object],
    action: str | None = None,
    env_extra: dict[str, str] | None = None,
    env_unset: tuple[str, ...] = (),
) -> tuple[subprocess.CompletedProcess[str], str]:
    sandbox_root = Path(sandbox["root"])
    mapping = {
        "/run/systemd/system": str(sandbox_root / "run/systemd/system"),
        "/usr/share/APPLaunch": str(sandbox_root / "usr/share/APPLaunch"),
        "/usr/lib/systemd/user": str(sandbox_root / "usr/lib/systemd/user"),
        "/var/cache/APPLaunch": str(sandbox_root / "var/cache/APPLaunch"),
        "/usr/lib/tmpfiles.d": str(sandbox_root / "usr/lib/tmpfiles.d"),
    }
    transformed = script_text
    for source in sorted(mapping, key=len, reverse=True):
        transformed = transformed.replace(source, mapping[source])
    script_path = sandbox_root / "maintainer.sh"
    script_path.write_text(transformed, encoding="utf-8")
    env = os.environ.copy()
    env["PATH"] = f"{sandbox['fake_bin']}:{env['PATH']}"
    env["TEST_COMMAND_LOG"] = str(sandbox["log"])
    env["TEST_APP_HOME"] = str(sandbox["home"])
    if env_extra:
        env.update(env_extra)
    for name in env_unset:
        env.pop(name, None)
    command = ["sh", str(script_path)]
    if action:
        command.append(action)
    result = subprocess.run(command, env=env, capture_output=True, text=True, check=False)
    return result, Path(sandbox["log"]).read_text(encoding="utf-8")

def _scenario(
    root: Path,
    *,
    appstore: bool = True,
    python_only: bool = False,
    config: packager.PackageConfig | None = None,
    online: bool = True,
    sandbox_units: bool | None = None,
    action: str = "configure",
    env_extra: dict[str, str] | None = None,
    env_unset: tuple[str, ...] = (),
    prepare=None,
):
    paths = _fixture(root / "package", config, appstore=appstore, python_only=python_only)
    sandbox = _make_sandbox(root / "run", online=online)
    _install_sandbox_units(
        sandbox, config, appstore=appstore if sandbox_units is None else sandbox_units
    )
    home = Path(sandbox["home"])
    event, legacy = _queue(home)
    prepared = prepare(sandbox, home) if prepare else None
    script_name = "postinst" if action == "configure" else "prerm"
    script = (paths.package_root / "DEBIAN" / script_name).read_text(encoding="utf-8")
    result, commands = _run_maintainer(script, sandbox, action, env_extra, env_unset)
    assert event.read_text(encoding="utf-8") == '{"id":"case-1","state":"pending"}\n'
    assert legacy.read_text(encoding="utf-8") == '{"entries":[{"id":"legacy-1"}]}\n'
    _assert_no_root_home_mutation(commands, home)
    return result, commands, sandbox, home, prepared

def _systemctl(commands: str) -> list[str]:
    return [line for line in commands.splitlines() if line.startswith("systemctl ")]

def _assert_markers(haystack, markers) -> None:
    for marker in markers:
        assert marker in haystack, (marker, haystack)

def _assert_syntax(name: str, text: str) -> None:
    result = subprocess.run(["sh", "-n"], input=text, text=True, capture_output=True, check=False)
    assert result.returncode == 0, (name, result.stderr)

def _assert_no_root_home_mutation(commands: str, home: Path) -> None:
    home_text = str(home)
    lines = commands.splitlines()
    for line in lines:
        if line.startswith(("chown ", "chmod ")):
            assert home_text not in line and ".config" not in line, line
        if line.startswith("[as=") and home_text in line:
            assert line.startswith("[as=tester] "), line
    assert not any(line.startswith("chmod ") for line in lines), lines

def _queue(home: Path) -> tuple[Path, Path]:
    state = home / ".local/share/cardputerzero-appstore"
    (state / "install-reports.d").mkdir(parents=True, exist_ok=True)
    event = state / "install-reports.d" / "case-1.json"
    event.write_text('{"id":"case-1","state":"pending"}\n', encoding="utf-8")
    legacy = state / "install-reports.json"
    legacy.write_text('{"entries":[{"id":"legacy-1"}]}\n', encoding="utf-8")
    return event, legacy

def _owned_links(sandbox: dict[str, object]) -> tuple[Path, Path]:
    home = Path(sandbox["home"])
    unit_dir = Path(sandbox["root"]) / "usr/lib/systemd/user"
    timer_link = home / ".config/systemd/user/timers.target.wants/appstore.timer"
    service_link = home / ".config/systemd/user/default.target.wants/appstore.service"
    timer_link.parent.mkdir(parents=True, exist_ok=True)
    service_link.parent.mkdir(parents=True, exist_ok=True)
    timer_link.symlink_to(unit_dir / "appstore.timer")
    service_link.symlink_to(unit_dir / "appstore.service")
    return timer_link, service_link

def _prepare_owned(sandbox: dict[str, object], home: Path):
    timer_link, service_link = _owned_links(sandbox)
    unrelated = home / ".config/systemd/user/timers.target.wants/other.timer"
    unrelated.symlink_to(Path(sandbox["root"]) / "usr/lib/systemd/user/other.timer")
    return timer_link, service_link, unrelated

def _prepare_owned_with_inode(sandbox: dict[str, object], home: Path):
    timer_link, service_link, unrelated = _prepare_owned(sandbox, home)
    return timer_link, service_link, unrelated, os.lstat(timer_link).st_ino

def _prepare_foreign(sandbox: dict[str, object], home: Path):
    unit_dir = Path(sandbox["root"]) / "usr/lib/systemd/user"
    timer_link = home / ".config/systemd/user/timers.target.wants/appstore.timer"
    service_link = home / ".config/systemd/user/default.target.wants/appstore.service"
    timer_link.parent.mkdir(parents=True, exist_ok=True)
    service_link.parent.mkdir(parents=True, exist_ok=True)
    custom = home / ".config/systemd/user/custom"
    custom.mkdir(parents=True, exist_ok=True)
    foreign_timer = custom / "appstore.timer"
    foreign_service = custom / "appstore.service"
    foreign_timer.write_text("[Unit]\n", encoding="utf-8")
    foreign_service.write_text("[Unit]\n", encoding="utf-8")
    timer_link.symlink_to(foreign_timer)
    service_link.symlink_to(foreign_service)
    return timer_link, service_link, foreign_timer, foreign_service

def _unit_sections(text: str) -> dict[str, list[str]]:
    sections: dict[str, list[str]] = {}
    current = ""
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("[") and line.endswith("]"):
            current = line
            sections.setdefault(current, [])
        else:
            sections.setdefault(current, []).append(line)
    return sections

def test_base_package_contents():
    with tempfile.TemporaryDirectory() as temp_dir:
        root = Path(temp_dir)
        paths = _fixture(root, appstore=False, images=True)
        package_root = paths.package_root
        packaged_images = package_root / "usr/share/APPLaunch/share/images"
        assert len(list(packaged_images.glob("*.png"))) == 6
        assert not (packaged_images / "source-only.png").exists()
        assert (package_root / "usr/libexec/applaunch-updater").stat().st_mode & 0o111
        assert (package_root / "usr/lib/systemd/system/applaunch-updater.service").is_file()
        assert (package_root / "usr/lib/systemd/system/applaunch-apt-update.service").is_file()
        assert not (package_root / APPSTORE_SERVICE).exists()
        assert not (package_root / APPSTORE_TIMER).exists()
        assert not (package_root / APPSTORE_BINARY).exists()
        assert (package_root / "usr/share/polkit-1/rules.d/60-applaunch-updater.rules").is_file()
        network_rule = package_root / "usr/share/polkit-1/rules.d/60-applaunch-network.rules"
        assert network_rule.read_text(encoding="utf-8") == packager._network_polkit_text()
        assert (network_rule.stat().st_mode & 0o777) == 0o644
        doc_dir = package_root / "usr/share/doc/applaunch"
        for relative in (
            "projects/APPLaunch/APPLaunch/share/font/Montserrat-OFL.txt",
            "LICENSES/Noto-CJK-OFL.txt",
            "LICENSES/FontAwesome5-LVGL-LICENSE.txt",
            "LICENSES/DejaVu-LICENSE.txt",
        ):
            source = repo / relative
            assert (doc_dir / source.name).read_bytes() == source.read_bytes()

def test_standard_package_contents():
    with tempfile.TemporaryDirectory() as temp_dir:
        root = Path(temp_dir)
        paths = _fixture(root, appstore=True)
        package_root = paths.package_root
        service = package_root / APPSTORE_SERVICE
        timer = package_root / APPSTORE_TIMER
        assert service.read_text(encoding="utf-8") == packager._appstore_service_text()
        assert timer.read_text(encoding="utf-8") == packager._appstore_timer_text()
        assert (service.stat().st_mode & 0o777) == 0o644
        assert (timer.stat().st_mode & 0o777) == 0o644
        assert not (package_root / "usr/lib/systemd/system/appstore.service").exists()
        assert not (package_root / "usr/lib/systemd/system/appstore.timer").exists()
        binary = package_root / APPSTORE_BINARY
        assert (binary.stat().st_mode & 0o777) == 0o755
        postinst = (package_root / "DEBIAN/postinst").read_text(encoding="utf-8")
        prerm = (package_root / "DEBIAN/prerm").read_text(encoding="utf-8")
        _assert_syntax("postinst", postinst)
        _assert_syntax("prerm", prerm)
        assert 'systemctl --global disable "$APPSTORE_TIMER_NAME"' not in postinst + prerm
        assert "repair_user_unit_dirs" not in postinst + prerm
        assert 'systemctl --user disable "$APPSTORE_SERVICE_NAME"' not in postinst + prerm
        assert 'systemctl --user disable "$APPSTORE_TIMER_NAME"' not in postinst + prerm
        if shutil.which("dpkg-deb"):
            packager.build_deb(package_root, paths.package_file, builder="dpkg-deb")
            extract_dir, control_dir = root / "extract", root / "control"
            subprocess.run(["dpkg-deb", "-x", str(paths.package_file), str(extract_dir)], check=True)
            subprocess.run(["dpkg-deb", "-e", str(paths.package_file), str(control_dir)], check=True)
            assert (extract_dir / APPSTORE_SERVICE).read_text(encoding="utf-8") == packager._appstore_service_text()
            assert (extract_dir / APPSTORE_TIMER).read_text(encoding="utf-8") == packager._appstore_timer_text()
            assert (extract_dir / APPSTORE_BINARY).read_bytes() == b"native appstore\n"
            assert (control_dir / "postinst").read_text(encoding="utf-8") == postinst
            assert (control_dir / "prerm").read_text(encoding="utf-8") == prerm
            assert (control_dir / "postinst").stat().st_mode & 0o111
            assert (control_dir / "prerm").stat().st_mode & 0o111

def test_unit_contract_and_systemd_analyze():
    service = packager._appstore_service_text()
    timer = packager._appstore_timer_text()
    service_sections = _unit_sections(service)
    timer_sections = _unit_sections(timer)
    assert "StartLimitIntervalSec=0" in service_sections["[Unit]"]
    assert "StartLimitIntervalSec=0" in timer_sections["[Unit]"]
    assert service_sections["[Service]"].count(
        "ExecStart=/usr/share/APPLaunch/bin/M5CardputerZero-AppStore --install-report-tick"
    ) == 1
    for required in ("Type=oneshot", "TimeoutStartSec=infinity", "UMask=0077", "NoNewPrivileges=true"):
        assert required in service_sections["[Service]"], required
    assert not any(
        line.startswith(("Restart=", "RemainAfterExit=", "PartOf="))
        for line in service_sections["[Service]"]
    )
    assert "[Install]" not in service_sections
    assert all(token not in service for token in ("network.target", "network-online.target", "apt ", "dpkg", "polkit"))
    assert timer_sections["[Timer]"] == [
        "OnActiveSec=1s",
        "OnUnitInactiveSec=30s",
        "AccuracySec=1s",
        "Unit=appstore.service",
    ]
    assert timer_sections["[Install]"] == ["WantedBy=timers.target"]
    assert "[Service]" not in timer_sections
    systemd_analyze = shutil.which("systemd-analyze")
    if systemd_analyze:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            unit_dir = root / "units"
            unit_dir.mkdir()
            executable = root / "M5CardputerZero-AppStore"
            _write_executable(executable, "exit 0\n")
            substituted = service.replace(
                "/usr/share/APPLaunch/bin/M5CardputerZero-AppStore", str(executable)
            )
            service_file, timer_file = unit_dir / "appstore.service", unit_dir / "appstore.timer"
            service_file.write_text(substituted, encoding="utf-8")
            timer_file.write_text(timer, encoding="utf-8")
            runtime_dir = root / "runtime"
            runtime_dir.mkdir(mode=0o700)
            env = os.environ.copy()
            env["HOME"] = str(root)
            env["XDG_RUNTIME_DIR"] = str(runtime_dir)
            env.pop("DBUS_SESSION_BUS_ADDRESS", None)
            result = subprocess.run(
                [systemd_analyze, "--user", "verify", str(service_file), str(timer_file)],
                env=env,
                capture_output=True,
                text=True,
                check=False,
            )
            assert result.returncode == 0, (result.stdout, result.stderr)

def test_units_excluded_without_native_executable_and_for_other_scope():
    for python_only in (False, True):
        with tempfile.TemporaryDirectory() as temp_dir:
            paths = _fixture(Path(temp_dir), appstore=False, python_only=python_only)
            package_root = paths.package_root
            assert not (package_root / APPSTORE_SERVICE).exists()
            assert not (package_root / APPSTORE_TIMER).exists()
            postinst = (package_root / "DEBIAN/postinst").read_text(encoding="utf-8")
            _assert_syntax("postinst-no-units", postinst)
            _assert_syntax("prerm-no-units", (package_root / "DEBIAN/prerm").read_text(encoding="utf-8"))
            assert "enable_appstore_timer_offline" not in postinst
            assert 'user_systemctl enable "$APPSTORE_TIMER_NAME"' not in postinst
    for name, config, options in (
        ("other", packager.PackageConfig(app_name="OtherApp", package_name="other", bin_name="OtherBin"), {"python_only": True}),
        ("system", packager.PackageConfig(service_scope="system"), {}),
    ):
        with tempfile.TemporaryDirectory() as temp_dir:
            paths = _fixture(Path(temp_dir), config, appstore=True, **options)
            package_root = paths.package_root
            assert not (package_root / APPSTORE_SERVICE).exists()
            assert not (package_root / APPSTORE_TIMER).exists()
            if name == "other":
                assert (package_root / "usr/share/OtherApp/bin/M5CardputerZero-AppStore").is_file()
                assert not (package_root / "usr/share/polkit-1/rules.d").exists()
            else:
                assert (package_root / "usr/lib/systemd/system/APPLaunch.service").is_file()
            for script in ("postinst", "prerm"):
                text = (package_root / "DEBIAN" / script).read_text(encoding="utf-8")
                _assert_syntax(script, text)
                assert "appstore." not in text, (name, script)
                assert "link_user_unit" not in text, (name, script)
                assert "repair_user_unit_dirs" not in text, (name, script)
                if name == "other" and script == "postinst":
                    assert 'install -d -m 0755 -o "$APP_UID" -g "$APP_GID" "$USER_WANTS"' in text
                    assert 'chown -h "$APP_UID:$APP_GID" "$USER_WANTS/$SERVICE_NAME"' in text

def test_online_install_and_upgrade():
    with tempfile.TemporaryDirectory() as temp_dir:
        root = Path(temp_dir)
        result, commands, _, _, _ = _scenario(root)
        assert result.returncode == 0, (result.stdout, result.stderr)
        systemctl = _systemctl(commands)
        _assert_markers(systemctl, (
            "systemctl daemon-reload",
            "systemctl start user@1000.service",
            "systemctl --user daemon-reload",
            "systemctl --user enable APPLaunch.service",
            "systemctl --user restart APPLaunch.service",
            "systemctl --user enable appstore.timer",
            "systemctl --user --no-block restart appstore.timer",
        ))
        assert systemctl.index("systemctl --user enable appstore.timer") < systemctl.index(
            "systemctl --user --no-block restart appstore.timer"
        )
        assert not any(
            token in "\n".join(systemctl)
            for token in (
                "--global disable appstore",
                "stop appstore",
                "enable appstore.service",
                "restart appstore.service",
                "start appstore.service",
            )
        )
        assert "enabled AppStore install report timer for UID 1000" in result.stderr
        assert "on first boot" not in result.stderr
        assert "install " not in commands.splitlines()
    with tempfile.TemporaryDirectory() as temp_dir:
        root = Path(temp_dir)
        for online in (True, False):
            result, commands, _, _, prepared = _scenario(
                root / f"upgrade-{online}",
                online=online,
                prepare=_prepare_owned_with_inode,
                action="configure",
            )
            timer_link, service_link, unrelated, timer_inode = prepared
            assert result.returncode == 0, (online, result.stdout, result.stderr)
            assert timer_link.is_symlink()
            assert os.lstat(timer_link).st_ino == timer_inode
            assert os.readlink(timer_link) == str(
                Path(temp_dir)
                / f"upgrade-{online}"
                / "run/sandbox/usr/lib/systemd/user/appstore.timer"
            )
            assert not service_link.is_symlink()
            assert unrelated.is_symlink()
            assert not any("stop appstore" in line for line in _systemctl(commands))
            assert not any("enable appstore.timer" in line for line in _systemctl(commands))
            assert not any(
                "appstore.timer" in line and (" rm " in line or " ln " in line)
                for line in commands.splitlines()
            ), commands

def test_offline_bus_unavailable_and_failure_semantics():
    for finder, online, env_extra, env_unset, launcher_link, timer_link in (
        ("offline", False, {}, (), True, True),
        (
            "bus-unavailable",
            True,
            {"TEST_FAIL_MODE": "user"},
            ("XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS"),
            True,
            True,
        ),
        ("optional-timer", True, {"TEST_FAIL_MODE": "appstore"}, (), False, True),
    ):
        with tempfile.TemporaryDirectory() as temp_dir:
            result, commands, sandbox, home, _ = _scenario(
                Path(temp_dir),
                online=online,
                env_extra=env_extra or None,
                env_unset=env_unset,
            )
            assert result.returncode == 0, (finder, result.stdout, result.stderr)
            unit_dir = Path(sandbox["root"]) / "usr/lib/systemd/user"
            launcher = home / ".config/systemd/user/default.target.wants/APPLaunch.service"
            timer = home / ".config/systemd/user/timers.target.wants/appstore.timer"
            assert launcher.is_symlink() == launcher_link, finder
            assert timer.is_symlink() == timer_link, finder
            if launcher_link:
                assert os.readlink(launcher) == str(unit_dir / "APPLaunch.service")
            if timer_link:
                assert os.readlink(timer) == str(unit_dir / "appstore.timer")
            systemctl = _systemctl(commands)
            assert not any("--global disable appstore" in line for line in systemctl)
            if not online:
                assert not any("--user" in line for line in systemctl)
            if finder == "bus-unavailable":
                assert "user manager unavailable" in result.stderr
            if finder == "optional-timer":
                assert "falling back to offline link" in result.stderr
            if finder == "offline":
                assert any(
                    line.startswith("[as=tester] mkdir ")
                    and str(home / ".config") in line
                    for line in commands.splitlines()
                ), commands
            if timer_link:
                assert any(
                    line.startswith("[as=tester] ln ")
                    and str(timer) in line
                    for line in commands.splitlines()
                ), commands
            assert "install " not in commands.splitlines()
    for fail_mode in ("launcher-start", "launcher-enable"):
        with tempfile.TemporaryDirectory() as temp_dir:
            result, commands, _, home, _ = _scenario(
                Path(temp_dir), env_extra={"TEST_FAIL_MODE": fail_mode}
            )
            assert result.returncode != 0, (fail_mode, result.stdout, result.stderr)
            assert not (
                home / ".config/systemd/user/default.target.wants/APPLaunch.service"
            ).is_symlink(), fail_mode
            assert "falling back to offline link" not in result.stderr
            assert "user manager unavailable" not in result.stderr
    for fail_mode in ("user", "system-reload"):
        with tempfile.TemporaryDirectory() as temp_dir:
            other = packager.PackageConfig(app_name="OtherApp", package_name="other", bin_name="OtherBin")
            result, _, _, _, _ = _scenario(
                Path(temp_dir),
                config=other,
                python_only=True,
                sandbox_units=False,
                env_extra={"TEST_FAIL_MODE": fail_mode},
            )
            assert result.returncode != 0, (fail_mode, result.stdout, result.stderr)

def test_missing_user_and_empty_home():
    for name, env_extra in (
        ("missing-user", {"TEST_NO_USER": "1"}),
        ("empty-home", {"TEST_APP_HOME": ""}),
    ):
        with tempfile.TemporaryDirectory() as temp_dir:
            result, commands, _, home, _ = _scenario(
                Path(temp_dir), online=False, env_extra=env_extra
            )
            assert result.returncode == 0, (name, result.stdout, result.stderr)
            assert not (home / ".config").exists(), name
            assert "skip" in result.stderr, (name, result.stderr)
            assert "--global disable appstore" not in commands

def test_foreign_same_name_links_not_overwritten():
    with tempfile.TemporaryDirectory() as temp_dir:
        result, _, _, _, prepared = _scenario(
            Path(temp_dir), online=False, prepare=_prepare_foreign
        )
        timer_link, service_link, foreign_timer, foreign_service = prepared
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert os.readlink(timer_link) == str(foreign_timer)
        assert os.readlink(service_link) == str(foreign_service)
        assert (Path(temp_dir) / "run/sandbox/home/tester/.config/systemd/user/default.target.wants/APPLaunch.service").is_symlink()
        assert not (
            Path(temp_dir)
            / "run/sandbox/home/tester/.config/systemd/user/default.target.wants/appstore.timer"
        ).exists()
        assert "kept existing" in result.stderr
    with tempfile.TemporaryDirectory() as temp_dir:
        result, commands, _, _, prepared = _scenario(
            Path(temp_dir), online=True, action="remove", prepare=_prepare_foreign
        )
        timer_link, service_link, foreign_timer, foreign_service = prepared
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert os.readlink(timer_link) == str(foreign_timer)
        assert os.readlink(service_link) == str(foreign_service)
        assert not any("disable appstore" in line for line in _systemctl(commands))

def _prepare_user_same_name(sandbox: dict[str, object], home: Path):
    unit_dir = home / ".config/systemd/user"
    unit_dir.mkdir(parents=True)
    (unit_dir / "appstore.service").write_text("[Unit]\n", encoding="utf-8")
    (unit_dir / "appstore.timer").write_text("[Unit]\n", encoding="utf-8")
    return unit_dir

def test_no_appstore_no_legacy_leaves_same_name_service_alone():
    for action in ("configure", "remove"):
        with tempfile.TemporaryDirectory() as temp_dir:
            result, commands, _, _, unit_dir = _scenario(
                Path(temp_dir),
                appstore=False,
                python_only=True,
                action=action,
                prepare=_prepare_user_same_name,
            )
            assert result.returncode == 0, (action, result.stdout, result.stderr)
            assert not any("appstore" in line for line in _systemctl(commands))
            assert (unit_dir / "appstore.service").read_text(encoding="utf-8") == "[Unit]\n"
            assert (unit_dir / "appstore.timer").read_text(encoding="utf-8") == "[Unit]\n"
    for action in ("configure", "remove"):
        with tempfile.TemporaryDirectory() as temp_dir:
            result, commands, _, _, prepared = _scenario(
                Path(temp_dir),
                appstore=False,
                python_only=True,
                action=action,
                prepare=_prepare_foreign,
            )
            timer_link, service_link, foreign_timer, foreign_service = prepared
            assert result.returncode == 0, (action, result.stdout, result.stderr)
            assert not any("appstore" in line for line in _systemctl(commands))
            assert os.readlink(timer_link) == str(foreign_timer)
            assert os.readlink(service_link) == str(foreign_service)

def test_upgrade_without_appstore_cleans_owned_links():
    for online in (True, False):
        with tempfile.TemporaryDirectory() as temp_dir:
            result, commands, _, _, prepared = _scenario(
                Path(temp_dir),
                appstore=False,
                python_only=True,
                online=online,
                prepare=_prepare_owned,
            )
            timer_link, service_link, unrelated = prepared
            assert result.returncode == 0, (online, result.stdout, result.stderr)
            assert not timer_link.is_symlink()
            assert not service_link.is_symlink()
            assert unrelated.is_symlink()
            lines = commands.splitlines()
            timer_rm = next(
                i for i, line in enumerate(lines)
                if line.startswith("[as=tester] rm ")
                and line.endswith("/timers.target.wants/appstore.timer")
            )
            service_rm = next(
                i for i, line in enumerate(lines)
                if line.startswith("[as=tester] rm ")
                and line.endswith("/default.target.wants/appstore.service")
            )
            systemctl = _systemctl(commands)
            joined = "\n".join(systemctl)
            assert "--global disable appstore" not in joined
            assert "disable appstore" not in joined
            assert not any(marker in joined for marker in ("enable appstore.timer", "restart appstore.timer", "enable appstore.service"))
            if online:
                _assert_markers(systemctl, (
                    "systemctl --user --no-block stop appstore.timer",
                    "systemctl --user --no-block stop appstore.service",
                    "systemctl --user daemon-reload",
                ))
                timer_stop = lines.index("systemctl --user --no-block stop appstore.timer")
                service_stop = lines.index("systemctl --user --no-block stop appstore.service")
                daemon_reload = next(
                    i for i, line in enumerate(lines)
                    if line == "systemctl --user daemon-reload"
                )
                assert max(timer_stop, service_stop) < min(timer_rm, service_rm) < daemon_reload
            else:
                assert not any("--user" in line for line in systemctl)

def _prepare_owned_with_user_data(sandbox: dict[str, object], home: Path):
    timer_link, service_link, unrelated = _prepare_owned(sandbox, home)
    fallback_timer = home / ".config/systemd/user/default.target.wants/appstore.timer"
    fallback_timer.symlink_to(Path(sandbox["root"]) / "usr/lib/systemd/user/appstore.timer")
    user_note = home / ".local/share/cardputerzero-appstore/user-note.json"
    user_note.write_text('{"keep":true}\n', encoding="utf-8")
    user_config = home / ".config/cardputerzero/config.json"
    user_config.parent.mkdir(parents=True, exist_ok=True)
    user_config.write_text('{"keep":true}\n', encoding="utf-8")
    return timer_link, service_link, unrelated, fallback_timer, user_note, user_config

def test_prerm_remove_deconfigure_and_upgrade():
    for action, online in (("remove", True), ("deconfigure", True), ("remove", False)):
        with tempfile.TemporaryDirectory() as temp_dir:
            result, commands, _, _, prepared = _scenario(
                Path(temp_dir),
                online=online,
                action=action,
                prepare=_prepare_owned_with_user_data,
            )
            timer_link, service_link, unrelated, fallback_timer, user_note, user_config = prepared
            assert result.returncode == 0, (action, online, result.stdout, result.stderr)
            assert not timer_link.is_symlink()
            assert not service_link.is_symlink()
            assert not fallback_timer.is_symlink()
            assert unrelated.is_symlink()
            assert user_note.read_text(encoding="utf-8") == '{"keep":true}\n'
            assert user_config.read_text(encoding="utf-8") == '{"keep":true}\n'
            systemctl = _systemctl(commands)
            joined = "\n".join(systemctl)
            assert "--global disable appstore" not in joined
            assert "disable appstore" not in joined
            assert not any(marker in joined for marker in ("enable appstore.timer", "restart appstore.timer", "enable appstore.service"))
            lines = commands.splitlines()
            appstore_rm_lines = [
                i for i, line in enumerate(lines)
                if line.startswith("[as=tester] rm ")
                and ("/appstore.timer" in line or "/appstore.service" in line)
            ]
            assert len(appstore_rm_lines) >= 3, lines
            if online:
                _assert_markers(systemctl, (
                    "systemctl --user --no-block stop appstore.timer",
                    "systemctl --user --no-block stop appstore.service",
                    "systemctl --user stop APPLaunch.service",
                    "systemctl --user disable APPLaunch.service",
                    "systemctl --user daemon-reload",
                ))
                timer_stop = lines.index("systemctl --user --no-block stop appstore.timer")
                service_stop = lines.index("systemctl --user --no-block stop appstore.service")
                daemon_reload = next(
                    i for i, line in enumerate(lines)
                    if line == "systemctl --user daemon-reload"
                )
                assert max(timer_stop, service_stop) < min(appstore_rm_lines) < daemon_reload
            else:
                assert not any("--user" in line for line in systemctl)
    with tempfile.TemporaryDirectory() as temp_dir:
        result, commands, _, _, prepared = _scenario(
            Path(temp_dir), online=True, action="upgrade", prepare=_prepare_owned
        )
        timer_link, service_link, _ = prepared
        assert result.returncode == 0, (result.stdout, result.stderr)
        assert commands == ""
        assert timer_link.is_symlink() and service_link.is_symlink()

def test_unwritable_timer_dirs_preserve_or_fallback():
    with tempfile.TemporaryDirectory() as temp_dir:
        readonly: list[Path] = []
        def prepare_existing(sandbox, home):
            timer_link, service_link, unrelated = _prepare_owned(sandbox, home)
            timer_dir = timer_link.parent
            readonly.append(timer_dir)
            os.chmod(timer_dir, 0o555)
            return timer_link, service_link, unrelated, os.lstat(timer_link).st_ino, timer_dir

        try:
            result, commands, sandbox, home, prepared = _scenario(
                Path(temp_dir) / "existing",
                online=False,
                prepare=prepare_existing,
            )
            timer_link, _, unrelated, timer_inode, timer_dir = prepared
            assert result.returncode == 0, (result.stdout, result.stderr)
            assert timer_link.is_symlink()
            assert os.lstat(timer_link).st_ino == timer_inode
            assert unrelated.is_symlink()
            assert (timer_dir.stat().st_mode & 0o777) == 0o555
            assert not any(
                "appstore.timer" in line and (" rm " in line or " ln " in line)
                for line in commands.splitlines()
            ), commands
        finally:
            for path in readonly:
                if path.exists():
                    os.chmod(path, 0o755)
    with tempfile.TemporaryDirectory() as temp_dir:
        readonly = []
        def prepare_fallback(sandbox, home):
            base = home / ".config/systemd/user"
            timers = base / "timers.target.wants"
            default = base / "default.target.wants"
            timers.mkdir(parents=True)
            default.mkdir(parents=True)
            readonly.append(timers)
            os.chmod(timers, 0o555)
            return timers, default

        try:
            result, commands, sandbox, home, prepared = _scenario(
                Path(temp_dir) / "fallback",
                online=False,
                prepare=prepare_fallback,
            )
            timers, default = prepared
            unit_dir = Path(sandbox["root"]) / "usr/lib/systemd/user"
            fallback_link = default / "appstore.timer"
            assert result.returncode == 0, (result.stdout, result.stderr)
            assert not (timers / "appstore.timer").exists()
            assert fallback_link.is_symlink()
            assert os.readlink(fallback_link) == str(unit_dir / "appstore.timer")
            assert "created user-level fallback link" in result.stderr
            assert any(
                line.startswith("[as=tester] ln ")
                and str(fallback_link) in line
                for line in commands.splitlines()
            ), commands
        finally:
            for path in readonly:
                if path.exists():
                    os.chmod(path, 0o755)
    with tempfile.TemporaryDirectory() as temp_dir:
        readonly = []
        def prepare_failure(sandbox, home):
            unit_dir = Path(sandbox["root"]) / "usr/lib/systemd/user"
            base = home / ".config/systemd/user"
            timers = base / "timers.target.wants"
            default = base / "default.target.wants"
            timers.mkdir(parents=True)
            default.mkdir(parents=True)
            launcher_link = default / "APPLaunch.service"
            launcher_link.symlink_to(unit_dir / "APPLaunch.service")
            user_note = home / ".config/cardputerzero/config.json"
            user_note.parent.mkdir(parents=True, exist_ok=True)
            user_note.write_text('{"keep":true}\n', encoding="utf-8")
            readonly.extend((timers, default))
            os.chmod(timers, 0o555)
            os.chmod(default, 0o555)
            return timers, default, launcher_link, os.lstat(launcher_link).st_ino, user_note

        try:
            result, commands, sandbox, home, prepared = _scenario(
                Path(temp_dir) / "failure",
                online=False,
                prepare=prepare_failure,
            )
            timers, default, launcher_link, launcher_inode, user_note = prepared
            assert result.returncode == 0, (result.stdout, result.stderr)
            assert not (timers / "appstore.timer").exists()
            assert not (default / "appstore.timer").exists()
            assert launcher_link.is_symlink()
            assert os.lstat(launcher_link).st_ino == launcher_inode
            assert user_note.read_text(encoding="utf-8") == '{"keep":true}\n'
            assert "failed to create user unit link" in result.stderr
            assert (
                "failed to enable AppStore install report timer offline for UID 1000; "
                "left existing path unchanged"
            ) in result.stderr
            assert (timers.stat().st_mode & 0o777) == 0o555
            assert (default.stat().st_mode & 0o777) == 0o555
        finally:
            for path in readonly:
                if path.exists():
                    os.chmod(path, 0o755)

if __name__ == "__main__":
    test_base_package_contents()
    test_standard_package_contents()
    test_unit_contract_and_systemd_analyze()
    test_units_excluded_without_native_executable_and_for_other_scope()
    test_online_install_and_upgrade()
    test_offline_bus_unavailable_and_failure_semantics()
    test_missing_user_and_empty_home()
    test_foreign_same_name_links_not_overwritten()
    test_no_appstore_no_legacy_leaves_same_name_service_alone()
    test_upgrade_without_appstore_cleans_owned_links()
    test_prerm_remove_deconfigure_and_upgrade()
    test_unwritable_timer_dirs_preserve_or_fallback()
