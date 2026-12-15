#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

import hashlib
import importlib.util
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

repo = Path(__file__).resolve().parents[3]
module_path = repo / "scripts" / "debian_packager.py"
spec = importlib.util.spec_from_file_location("debian_packager_updater", module_path)
packager = importlib.util.module_from_spec(spec)
assert spec.loader
sys.modules[spec.name] = packager
spec.loader.exec_module(packager)


def executable(path: Path, text: str) -> None:
    path.write_text("#!/bin/sh\nset -eu\n" + text, encoding="utf-8")
    path.chmod(0o755)


def ar_members(data: bytes) -> dict[str, bytes]:
    assert data.startswith(b"!<arch>\n")
    members: dict[str, bytes] = {}
    offset = 8
    while offset < len(data):
        header = data[offset:offset + 60]
        assert len(header) == 60 and header[58:60] == b"`\n"
        name = header[:16].decode("ascii").rstrip().removesuffix("/")
        size = int(header[48:58])
        offset += 60
        members[name] = data[offset:offset + size]
        offset += size + (size % 2)
    return members


def run_update(fail_install: bool = False,
               provide_rollback: bool = True,
               fail_rollback: bool = False,
               fail_configure: bool = False,
               keep_audit_dirty: bool = False,
               unhealthy_process: bool = False,
               audit_required: bool = False,
               interrupted_candidate: bool = False,
               compatible: bool = True,
               cancel_during_download: bool = False,
               cancel_during_install: bool = False) -> tuple[subprocess.CompletedProcess[str], str, str]:
    with tempfile.TemporaryDirectory() as temp_dir:
        root = Path(temp_dir)
        fake_bin = root / "bin"
        release = root / "release"
        release_root = root / "releases"
        old_release = release_root / "launcher-v1.0"
        state = root / "state"
        cache = root / "cache"
        proc = root / "proc"
        fake_bin.mkdir()
        release.mkdir()
        old_release.mkdir(parents=True)
        (proc / "4242").mkdir(parents=True)
        app_executable = root / "M5CardputerZero-APPLaunch"
        app_executable.write_text("current executable", encoding="ascii")
        running_executable = root / "old-deleted-executable" if unhealthy_process else app_executable
        (proc / "4242" / "exe").symlink_to(running_executable)
        if interrupted_candidate:
            state.mkdir()
            (state / "status").write_text("installing:85\n", encoding="ascii")
        package = release / "applaunch_arm64.deb"
        package.write_bytes(b"trusted test package")
        digest = hashlib.sha256(package.read_bytes()).hexdigest()
        (release / "applaunch_arm64.deb.sha256").write_text(
            f"{digest}  applaunch_arm64.deb\n", encoding="ascii"
        )
        (release / "applaunch_arm64.deb.update-abi").write_text(
            "1\n" if compatible else "0\n", encoding="ascii"
        )
        if provide_rollback:
            old_package = old_release / "applaunch_1.0_arm64.deb"
            old_package.write_bytes(b"trusted previous package")
            old_digest = hashlib.sha256(old_package.read_bytes()).hexdigest()
            (old_release / "applaunch_arm64.deb.sha256").write_text(
                f"{old_digest}  applaunch_arm64.deb\n", encoding="ascii"
            )
        log = root / "commands.log"

        executable(
            fake_bin / "wget",
            'src=$5\ndst=$7\n'
            'case "$src" in */applaunch_arm64.deb) '
            '[ "${TEST_CANCEL_DOWNLOAD:-0}" != 1 ] || { kill -TERM "$PPID"; exit 143; };; esac\n'
            'cp "${src#file://}" "$dst"\n',
        )
        executable(
            fake_bin / "dpkg-deb",
            'case "$3" in Package) echo applaunch;; Architecture) echo arm64;; '
            'X-CardputerZero-Update-ABI) echo "${TEST_UPDATE_ABI:-1}";; '
            'Version) case "$2" in *installed.deb|*rollback.deb) echo 1.0;; *) echo 2.0;; esac;; esac\n',
        )
        executable(
            fake_bin / "dpkg-query",
            'case "$2" in *Status*) echo installed;; *) '
            'if [ -f "$TEST_MARKER" ]; then echo 2.0; else echo 1.0; fi;; esac\n',
        )
        executable(
            fake_bin / "dpkg",
            'echo "dpkg $*" >>"$TEST_LOG"\n'
            'case "$1" in --compare-versions) exit 0;; --audit) '
            '[ ! -f "$TEST_AUDIT_MARKER" ] || echo "package needs configuration";; --configure) '
            '[ "${TEST_FAIL_CONFIGURE:-0}" != 1 ] || exit 44; '
            '[ "${TEST_KEEP_AUDIT_DIRTY:-0}" = 1 ] || rm -f "$TEST_AUDIT_MARKER";; -i) '
            'case "$2" in *rollback.deb) [ "${TEST_FAIL_ROLLBACK:-0}" != 1 ] || exit 43; '
            'rm -f "$TEST_MARKER";; *) [ "${TEST_FAIL_INSTALL:-0}" != 1 ] || exit 42; '
            '[ "${TEST_CANCEL_INSTALL:-0}" != 1 ] || { kill -TERM "$PPID"; exit 143; }; '
            'touch "$TEST_MARKER";; esac;; esac\n',
        )
        executable(fake_bin / "systemctl", 'echo "systemctl $*" >>"$TEST_LOG"\n')
        executable(
            fake_bin / "runuser",
            'echo "runuser $*" >>"$TEST_LOG"\ncase "$*" in *is-active*) exit 0;; '
            '*property=MainPID*) echo 4242;; esac\n',
        )
        executable(fake_bin / "getent", 'echo "tester:x:1000:1000::/tmp:/bin/sh"\n')

        env = os.environ.copy()
        env.update(
            {
                "PATH": f"{fake_bin}:{env['PATH']}",
                "APPLAUNCH_UPDATE_RELEASE_URL": f"file://{release}",
                "APPLAUNCH_UPDATE_RELEASE_ROOT": f"file://{release_root}",
                "APPLAUNCH_UPDATE_STATE_DIR": str(state),
                "APPLAUNCH_UPDATE_CACHE_DIR": str(cache),
                "TEST_LOG": str(log),
                "TEST_MARKER": str(root / "installed.marker"),
                "TEST_FAIL_INSTALL": "1" if fail_install else "0",
                "TEST_FAIL_ROLLBACK": "1" if fail_rollback else "0",
                "TEST_FAIL_CONFIGURE": "1" if fail_configure else "0",
                "TEST_KEEP_AUDIT_DIRTY": "1" if keep_audit_dirty else "0",
                "TEST_AUDIT_MARKER": str(root / "audit.marker"),
                "APPLAUNCH_UPDATER_REEXEC": "1",
                "APPLAUNCH_UPDATE_EXECUTABLE": str(app_executable),
                "APPLAUNCH_UPDATE_PROC_ROOT": str(proc),
                "APPLAUNCH_UPDATE_HEALTH_CHECKS": "1",
                "TEST_UPDATE_ABI": "1" if compatible else "0",
                "TEST_CANCEL_DOWNLOAD": "1" if cancel_during_download else "0",
                "TEST_CANCEL_INSTALL": "1" if cancel_during_install else "0",
            }
        )
        if interrupted_candidate:
            Path(env["TEST_MARKER"]).touch()
        if audit_required:
            Path(env["TEST_AUDIT_MARKER"]).touch()
        result = subprocess.run(
            ["sh"], input=packager._updater_script_text(), text=True,
            env=env, capture_output=True, check=False,
        )
        status = (state / "status").read_text(encoding="utf-8").strip()
        commands = log.read_text(encoding="utf-8") if log.exists() else ""
        return result, status, commands


success, status, commands = run_update()
assert success.returncode == 0, (success.stderr, success.stdout, status, commands)
assert status == "succeeded:2.0"
assert "dpkg -i" in commands
assert "is-active --quiet APPLaunch.service" in commands
assert "property=MainPID" in commands

failure, status, commands = run_update(fail_install=True)
assert failure.returncode != 0
assert status == "failed:install"
assert "dpkg --configure -a" in commands

interrupted, status, commands = run_update(
    audit_required=True, interrupted_candidate=True
)
assert interrupted.returncode == 0
assert status == "succeeded:2.0"
assert "dpkg -i" not in commands
assert "restart APPLaunch.service" in commands
assert "restart APPLaunch.service" in commands

rollback_failure, status, commands = run_update(fail_install=True, fail_rollback=True)
assert rollback_failure.returncode != 0
assert status == "failed:install:rollback-install"

configure_failure, status, commands = run_update(
    fail_install=True, fail_configure=True
)
assert configure_failure.returncode != 0
assert status == "failed:install:rollback-configure"

audit_failure, status, commands = run_update(
    fail_install=True, audit_required=True, keep_audit_dirty=True
)
assert audit_failure.returncode != 0
assert status == "failed:install:rollback-audit"

process_failure, status, commands = run_update(unhealthy_process=True)
assert process_failure.returncode != 0
assert status == "failed:service-health:rollback-service-health"

repaired, status, commands = run_update(audit_required=True)
assert repaired.returncode == 0
assert status == "succeeded:2.0"
assert "dpkg --audit" in commands
assert "dpkg --configure -a" in commands

missing_rollback, status, commands = run_update(provide_rollback=False)
assert missing_rollback.returncode != 0
assert status == "failed:rollback-unavailable"

incompatible, status, commands = run_update(compatible=False)
assert incompatible.returncode != 0
assert status == "failed:incompatible"
assert "dpkg -i" not in commands
assert "applaunch_arm64.deb" not in commands

cancelled_download, status, commands = run_update(cancel_during_download=True)
assert cancelled_download.returncode == 0
assert status == "cancelled"
assert "dpkg -i" not in commands

cancelled_install, status, commands = run_update(cancel_during_install=True)
assert cancelled_install.returncode == 0
assert status == "cancelled"
assert "dpkg -i" in commands
assert "rollback.deb" in commands

old_source_date_epoch = os.environ.get("SOURCE_DATE_EPOCH")
try:
    os.environ["SOURCE_DATE_EPOCH"] = "1704067200"
    control = packager._control_text(packager.PackageConfig())
    assert "Packaged-Date: 2024-01-01 00:00:00 UTC\n" in control
    assert "X-CardputerZero-Update-ABI: 1\n" in control
    other_control = packager._control_text(
        packager.PackageConfig(app_name="OtherApp", package_name="other")
    )
    assert "X-CardputerZero-Update-ABI" not in other_control
    assert packager._ar_member_header("data.tar.gz", 1)[16:28].strip() == b"1704067200"

    with tempfile.TemporaryDirectory() as temp_dir:
        root = Path(temp_dir)
        package_root = root / "package"
        control_root = package_root / "DEBIAN"
        data_root = package_root / "usr" / "share" / "APPLaunch"
        control_root.mkdir(parents=True)
        data_root.mkdir(parents=True)
        (control_root / "control").write_text(control, encoding="utf-8")
        (control_root / "postinst").write_text("#!/bin/sh\n", encoding="ascii")
        (control_root / "prerm").write_text("#!/bin/sh\n", encoding="ascii")
        (data_root / "payload.txt").write_text("deterministic payload\n", encoding="ascii")

        first_deb = root / "first.deb"
        second_deb = root / "second.deb"
        packager.build_deb_with_python(package_root, first_deb)
        time.sleep(1.1)
        packager.build_deb_with_python(package_root, second_deb)

        first_bytes = first_deb.read_bytes()
        assert first_bytes == second_deb.read_bytes()
        members = ar_members(first_bytes)
        for name in ("control.tar.gz", "data.tar.gz"):
            compressed_tar = members[name]
            assert compressed_tar[:4] == b"\x1f\x8b\x08\x00"
            assert int.from_bytes(compressed_tar[4:8], "little") == 1704067200
finally:
    if old_source_date_epoch is None:
        os.environ.pop("SOURCE_DATE_EPOCH", None)
    else:
        os.environ["SOURCE_DATE_EPOCH"] = old_source_date_epoch

assert "/usr/share/APPLaunch/bin/M5CardputerZero-APPLaunch" in packager._updater_script_text()
assert 'mktemp -d "$state_root/self.XXXXXX"' in packager._updater_script_text()
assert "/run/applaunch-updater" not in packager._updater_script_text()
assert "TimeoutStartSec=20min" in packager._updater_service_text()
assert "TimeoutStopSec=5min" in packager._updater_service_text()
assert 'action.lookup("unit") == "applaunch-updater.service"' in packager._updater_polkit_text()
assert 'action.lookup("verb") == "stop"' in packager._updater_polkit_text()
assert "status downloading:5" in packager._updater_script_text()
assert "status installing:85" in packager._updater_script_text()
assert "status restarting:95" in packager._updater_script_text()
assert "applaunch-apps-updater.service" in packager._updater_polkit_text()
network_polkit = packager._network_polkit_text()
for action_id in (
    "org.freedesktop.NetworkManager.network-control",
    "org.freedesktop.NetworkManager.settings.modify.system",
    "org.freedesktop.NetworkManager.wifi.scan",
    "org.freedesktop.NetworkManager.enable-disable-wifi",
):
    assert f'action.id == "{action_id}"' in network_polkit
assert network_polkit.count("action.id ==") == 4
assert network_polkit.count("||") == 3
assert network_polkit.count("&&") == 1
assert network_polkit.count("polkit.addRule") == 1
assert network_polkit.count("return polkit.Result.YES") == 1
assert 'if ((action.id == "org.freedesktop.NetworkManager.network-control"' in network_polkit
assert 'org.freedesktop.NetworkManager.enable-disable-wifi") &&\n        subject.isInGroup("sudo")) {' in network_polkit
assert network_polkit.count("isInGroup") == 1
assert 'subject.isInGroup("sudo")' in network_polkit
assert "polkit.Result.YES" in network_polkit
assert "subject.local" not in network_polkit
assert "subject.active" not in network_polkit
assert "action.lookup" not in network_polkit
assert "TimeoutStartSec=30min" in packager._apps_updater_service_text()
assert "TimeoutStopSec=5min" in packager._apps_updater_service_text()
assert "apt-get install" in packager._apps_updater_script_text()
assert "m5cardputerzero-recorder" in packager._apps_updater_script_text()
assert "m5cardputerzero-keyboard-guide" in packager._apps_updater_script_text()
assert "/usr/libexec/applaunch-apps-updater" in packager._apps_updater_service_text()
assert subprocess.run(
    ["sh", "-n"], input=packager._apps_updater_script_text(), text=True,
    capture_output=True, check=False,
).returncode == 0
assert len(packager.APP_UPDATE_SPECS) == 14

workflow = (repo / ".github" / "workflows" / "launcher-build.yml").read_text(
    encoding="utf-8"
)
assert "branches: [master, ci/**]" in workflow
assert "if: ${{ inputs.publish == true && github.ref == 'refs/heads/master' }}" in workflow
assert "startsWith(github.ref, 'refs/heads/ci/')" not in workflow
# The update channel is refreshed by uploading assets only. PATCHing the
# release requires the `workflows` scope for a tag whose commit carries a
# different workflow tree, which GITHUB_TOKEN never has (#update-a-release).
# The publish job has no checkout either, so `gh` must not rely on a git remote
# to pick the repository: pin --repo on every channel upload.
assert "tag_name: launcher-latest" not in workflow
assert workflow.count(
    'gh release upload --repo "${GITHUB_REPOSITORY}" launcher-latest'
) == 2
assert (
    'gh release upload --repo "${GITHUB_REPOSITORY}" launcher-latest "$asset" --clobber'
    in workflow
)
assert (
    'gh release upload --repo "${GITHUB_REPOSITORY}" launcher-latest '
    "artifacts/applaunch_arm64.deb.update-info --clobber" in workflow
)
assert "scripts/build_cardputerzero_release_local.sh" in workflow
assert "python3 scripts/debian_packager.py --version" not in workflow
assert "artifacts/applaunch_arm64.deb.update-info" in workflow
assert "${{ steps.version.outputs.version }}" in workflow
assert "${GITHUB_SHA:0:12}" in workflow
# The release tag is pinned to the commit that was actually built.
assert "target_commitish: ${{ github.sha }}" in workflow
# A manual release is a normal GitHub Release; CI runs stay pre-releases.
assert "prerelease: ${{ !inputs.publish }}" in workflow
# Only the versioned (softprops) release rejects unmatched assets; the channel
# steps upload single files with `gh`, which fails on a missing asset by itself.
assert "softprops/action-gh-release" in workflow
assert workflow.count("fail_on_unmatched_files: true") == 1
assert "overwrite_files: true" in workflow
# The update metadata is uploaded after the payload it describes.
assert workflow.index("Publish launcher update channel (payload)") < workflow.index(
    "Publish launcher update channel (metadata)"
)
# Older updaters need the revision-free rollback alias asset.
assert 'cp "${package}" "artifacts/applaunch_${{ steps.version.outputs.version }}_arm64.deb"' in workflow
# Deleted releases and installed versions can still raise the version floor.
assert "LAUNCHER_RELEASE_FLOOR" in workflow
assert "git tag -l 'launcher-v[0-9]*'" in workflow
assert "10#${BASH_REMATCH[3]}" in workflow
assert "Publishing requires an explicit version" in workflow
assert "Verify release preconditions" in workflow
assert "environment: release" in workflow
# The SDK BSP cache key must come from the version file, not a SConstruct grep.
assert "tr -d '[:space:]' < ext_components/cp0_lvgl/sdk_version.txt" in workflow
assert "grep '^version' projects/APPLaunch/SConstruct" not in workflow
assert "persist-credentials: false" in workflow
assert "if-no-files-found: error" in workflow

release_workflow = (repo / ".github" / "workflows" / "launcher-release.yml").read_text(
    encoding="utf-8"
)
assert "workflow_dispatch:" in release_workflow
for trigger in ("push:", "pull_request:", "schedule:", "workflow_run:"):
    assert trigger not in release_workflow
assert "required: true" in release_workflow
assert "uses: ./.github/workflows/launcher-build.yml" in release_workflow
assert "publish: true" in release_workflow
assert "version: ${{ inputs.version }}" in release_workflow
assert "needs: guard" in release_workflow
assert "refs/heads/master" in release_workflow
assert "CONFIRM" in release_workflow
assert "timeout-minutes:" in release_workflow

release_builder = (repo / "scripts" / "build_cardputerzero_release_local.sh").read_text(
    encoding="utf-8"
)
assert 'CLEAN_BUILD=${CLEAN_BUILD:-1}' in release_builder
assert '"$ROOT/projects/$project/main/build"' in release_builder
assert "applaunch_arm64.deb.update-info" in release_builder
assert "printf 'format=1\\n'" in release_builder
assert "printf 'commit=%s\\n'" in release_builder


def run_apps_update(fail_install_for: str = "",
                    fail_download_for: str = "",
                    install_latest: bool = False,
                    fail_api: bool = False,
                    stale_cache: bool = False) -> tuple[
                        subprocess.CompletedProcess[str], str, str, str]:
    with tempfile.TemporaryDirectory() as temp_dir:
        root = Path(temp_dir)
        fake_bin = root / "bin"
        releases = root / "releases"
        json_dir = root / "json"
        installed = root / "installed"
        state = root / "state"
        cache = root / "cache"
        for directory in (fake_bin, releases, json_dir, installed):
            directory.mkdir()
        cache.mkdir()

        installed_versions = {
            "m5cardputerzero-recorder": "0.1.9" if install_latest else "0.1.8",
            "m5cardputerzero-compass": "0.2.4",
            "m5cardputerzero-files": "1.0.2" if install_latest else "1.0.0",
        }
        for package, version in installed_versions.items():
            (installed / package).write_text(version + "\n", encoding="ascii")

        assets = {
            "m5cardputerzero-recorder": (
                "m5cardputerzero-recorder", "0.1.9", "Recorder"),
            "m5cardputerzero-compass": (
                "m5cardputerzero-compass", "0.2.4", "Compass"),
            "m5cardputerzero-files": (
                "m5cardputerzero-files", "1.0.2", "Files"),
        }
        for package, (prefix, version, repo) in assets.items():
            asset = f"{prefix}_{version}_m5stack1_arm64.deb"
            (releases / asset).write_text(
                f"Package={package}\nArchitecture=arm64\nVersion={version}\n",
                encoding="ascii",
            )
            (json_dir / f"{repo}.json").write_text(
                '{"tag_name":"v1.0.0","assets":[{"name":"'
                + asset + '"}]}',
                encoding="ascii",
            )
            # Public release page used by the HTML fallback.
            (json_dir / f"{repo}.html").write_text(
                f'<a href=".../{asset}">{asset}</a>\n', encoding="ascii")

        if stale_cache:
            # Every repository already has a cache entry that predates the
            # release the launcher check reports (it names the installed
            # version).  A stale cache must not be trusted.
            for _package, (prefix, _version, repo_name) in assets.items():
                old_version = {
                    "Recorder": "0.1.8",
                    "Compass": "0.2.4",
                    "Files": "1.0.0",
                }[repo_name]
                cache_file = cache / f"{repo_name}.json"
                cache_file.write_text(
                    '{"tag_name":"v0.9.0","assets":[{"name":"'
                    f'{prefix}_{old_version}_m5stack1_arm64.deb"'
                    '}]}', encoding="ascii")
                old = time.time() - 3600
                os.utime(cache_file, (old, old))

        log = root / "commands.log"
        starting_log = root / "starting.log"
        executable(
            fake_bin / "curl",
            'url=""; dest=""; prev=""; effective=0\n'
            'for arg in "$@"; do\n'
            '  [ "$prev" = "-o" ] && dest=$arg\n'
            '  [ "$arg" = "%{url_effective}" ] && effective=1\n'
            '  case "$arg" in http*) url=$arg;; esac\n'
            '  prev=$arg\n'
            'done\n'
            'case "$url" in\n'
            '  *example.invalid*/releases/latest)\n'
            '    [ "${TEST_FAIL_API:-0}" = "1" ] && { echo "curl: (22) 403" >&2; exit 22; }\n'
            '    repo=$(printf "%s" "$url" | sed "s#.*/CardputerZero/##; s#/releases/latest##")\n'
            '    cp "$TEST_JSON_DIR/$repo.json" "$dest" ;;\n'
            '  *github.com*/releases/latest)\n'
            '    [ "${TEST_FAIL_HTML:-0}" = "1" ] && exit 22\n'
            '    repo=$(printf "%s" "$url" | sed "s#.*/CardputerZero/##; s#/releases/latest##")\n'
            '    [ "$effective" = "1" ] || exit 22\n'
            '    printf "https://github.com/CardputerZero/%s/releases/tag/v1.0.0\\n" "$repo" ;;\n'
            '  *github.com*/releases/expanded_assets/*)\n'
            '    repo=$(printf "%s" "$url" | sed "s#.*/CardputerZero/##; s#/releases/expanded_assets/.*##")\n'
            '    cat "$TEST_JSON_DIR/$repo.html" ;;\n'
            '  *) exit 22 ;;\n'
            'esac\n',
        )
        executable(
            fake_bin / "wget",
            'url=""; dest=""; prev=""\n'
            'for arg in "$@"; do\n'
            '  [ "$prev" = "-O" ] && dest=$arg\n'
            '  case "$arg" in http*) url=$arg;; esac\n'
            '  prev=$arg\n'
            'done\n'
            'case "${url##*/}" in\n'
            '  *"$TEST_FAIL_DOWNLOAD"*) if [ -n "$TEST_FAIL_DOWNLOAD" ]; then exit 4; fi ;;\n'
            'esac\n'
            'cp "$TEST_RELEASES/${url##*/}" "$dest"\n',
        )
        executable(
            fake_bin / "dpkg-query",
            'package=$3\n'
            'if [ -f "$TEST_INSTALLED/$package" ]; then cat "$TEST_INSTALLED/$package"; '
            'else exit 1; fi\n',
        )
        executable(
            fake_bin / "dpkg",
            'if [ "$1" = "--compare-versions" ]; then\n'
            '  higher=$(printf "%s\\n%s\\n" "$2" "$4" | sort -V | tail -1)\n'
            '  [ "$higher" = "$2" ] && [ "$2" != "$4" ]\n'
            '  exit $?\n'
            'fi\n'
            'exit 0\n',
        )
        executable(
            fake_bin / "dpkg-deb",
            'field=$3\n'
            'sed -n "s/^${field}=//p" "$2"\n',
        )
        executable(
            fake_bin / "apt-get",
            'case "$1" in\n'
            '  update)\n'
            '    [ -z "$TEST_STARTING_LOG" ] || cat "$APPLAUNCH_UPDATE_STATE_DIR/apps-status" > "$TEST_STARTING_LOG"\n'
            '    exit 0 ;;\n'
            'esac\n'
            'deb=""; for arg in "$@"; do deb=$arg; done\n'
            'package=$(sed -n "s/^Package=//p" "$deb")\n'
            'version=$(sed -n "s/^Version=//p" "$deb")\n'
            'echo "apt-get install $package $version" >> "$TEST_LOG"\n'
            'if [ -n "$TEST_FAIL_INSTALL" ] && [ "$package" = "$TEST_FAIL_INSTALL" ]; then exit 1; fi\n'
            'printf "%s\\n" "$version" > "$TEST_INSTALLED/$package"\n',
        )
        env = os.environ.copy()
        env.update(
            {
                "PATH": f"{fake_bin}:{env['PATH']}",
                "APPLAUNCH_UPDATE_STATE_DIR": str(state),
                "APPLAUNCH_APPS_UPDATE_CACHE_DIR": str(cache),
                "APPLAUNCH_APPS_UPDATE_API_ROOT": "https://example.invalid/CardputerZero",
                "APPLAUNCH_APPS_UPDATE_DOWNLOAD_ROOT": "https://example.invalid/dl",
                "TEST_JSON_DIR": str(json_dir),
                "TEST_RELEASES": str(releases),
                "TEST_INSTALLED": str(installed),
                "TEST_LOG": str(log),
                "TEST_FAIL_INSTALL": fail_install_for,
                "TEST_FAIL_DOWNLOAD": fail_download_for,
                "TEST_FAIL_API": "1" if fail_api else "0",
                "TEST_STARTING_LOG": str(starting_log),
            }
        )
        result = subprocess.run(
            ["sh"], input=packager._apps_updater_script_text(), text=True,
            env=env, capture_output=True, check=False,
        )
        status = (state / "apps-status").read_text(encoding="utf-8").strip()
        warnings_path = state / "apps-warnings"
        warnings = warnings_path.read_text(encoding="utf-8").strip() if warnings_path.exists() else ""
        starting = starting_log.read_text(encoding="utf-8").strip() if starting_log.exists() else ""
        return result, status, warnings, starting


def assert_apps_updater_contract() -> None:
    script = packager._apps_updater_script_text()
    # The launcher must be able to tell a fresh run apart from the previous
    # run's terminal status.
    assert "status starting" in script
    # Per-package failures survive progress updates.
    assert 'WARNING_FILE=$STATE_DIR/apps-warnings' in script
    assert "record_failure" in script
    # A stale cache must never replace the public release page fallback.
    assert "elif [ ! -f \"$cache_file\" ]" not in script
    assert "record_failure \"$package\" download" in script


assert_apps_updater_contract()

success, status, warnings, starting = run_apps_update()
assert success.returncode == 0, (success.stderr, success.stdout, status)
assert status == (
    "succeeded:updated=m5cardputerzero-recorder:0.1.9,"
    "m5cardputerzero-files:1.0.2|failed="
), status
assert warnings == "", warnings
# The very first status line appears before the slow apt-get refresh, so the
# launcher never mistakes the old run's terminal line for this run.
assert starting == "starting", starting

current, status, _warnings, _starting = run_apps_update(install_latest=True)
assert current.returncode == 0
assert status == "succeeded:updated=|failed=", status

partial, status, warnings, _starting = run_apps_update(
    fail_install_for="m5cardputerzero-files")
assert partial.returncode == 0
assert status == (
    "succeeded:updated=m5cardputerzero-recorder:0.1.9|"
    "failed=m5cardputerzero-files:install"
), status
assert warnings == "m5cardputerzero-files:install", warnings

# GitHub rejects unauthenticated API requests with HTTP 403 once the hourly
# quota is spent.  The public release page still works, and a stale cache that
# names the installed version must not mask the update.
fallback, status, warnings, _starting = run_apps_update(
    fail_api=True, stale_cache=True)
assert fallback.returncode == 0, (fallback.stderr, fallback.stdout, status)
assert status == (
    "succeeded:updated=m5cardputerzero-recorder:0.1.9,"
    "m5cardputerzero-files:1.0.2|failed="
), status
assert warnings == "", warnings

# A failed download is reported per package while the remaining packages are
# still installed, and the reason is appended to the warnings file.
download, status, warnings, _starting = run_apps_update(
    fail_download_for="_0.1.9_")
assert download.returncode == 0, (download.stderr, download.stdout, status)
assert status == (
    "succeeded:updated=m5cardputerzero-files:1.0.2|"
    "failed=m5cardputerzero-recorder:download"
), status
assert warnings == "m5cardputerzero-recorder:download", warnings
