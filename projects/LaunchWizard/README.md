# LaunchWizard

LaunchWizard is the first-boot setup application for CardputerZero and
CardputerQ. Its own code uses a conventional C++ project layout; the hardware
GUI is integrated through the repository SDK's SCons component system.

## Layout

```text
main/src/               Application and LVGL runtime entry points
main/ui/wizard_model.*  UI-independent Model and validation rules
main/ui/wizard_view.cpp LVGL View and interaction coordinator
main/ui/wizard_service.* Platform Service implementation
tests/                  Host-side unit tests
main/                   Thin SDK/SCons component adapter
```

## Host build and tests

The reusable, platform-independent code is a regular CMake target and does not
require the device SDK:

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

Consumers can link the `LaunchWizard::core` target through `add_subdirectory`
or an installed `find_package(LaunchWizard CONFIG REQUIRED)` package.
The CTest suite covers the apply/skip pipelines, the handoff command ordering,
the first-boot policy, the first-boot entry/exit behaviour, and the desktop
first-boot finalization described below, plus the CardputerQ platform defaults,
fixed account, apply/skip paths and handoff.

## CardputerZero and CardputerQ

At startup LaunchWizard reads the kernel devicetree property
`/sys/firmware/devicetree/base/compatible` once (a NUL-separated list; tests may
also use newline or carriage-return separators) and caches the result in the
process-wide `cp0_cpos_kv` database. The content is split on NUL, newline and
carriage return, each segment is trimmed of leading/trailing ASCII whitespace,
empty segments are ignored, and the non-empty entries are joined with newlines
into `board.compatible`; the first non-empty entry also selects the `board_type`
int enum, whose values match APPLaunch (`0`=Unknown, `1`=CardputerZero,
`2`=CardputerQ). `arduino,imola` caches `2`; `raspberrypi,0-compute-module`
caches `1`; any other entry, or a missing/unreadable/empty property, caches `0`
and still runs the CardputerZero path. Runtime platform decisions only read the
cached `board_type` integer and never touch sysfs again; only `2` selects
CardputerQ. A non-empty `APPLAUNCH_BOARD_COMPATIBLE` environment value replaces
the devicetree read: it is parsed as the compatible content and cached directly
(newline-separated entries allowed; an empty value is treated as unset).
Dry-run/test and SDL builds additionally accept
`LAUNCH_WIZARD_PLATFORM=cardputerq` or `cardputerzero` (an unknown value falls
back to the cached `board_type`); production builds never read that environment
variable.

| | CardputerZero | CardputerQ |
| --- | --- | --- |
| Brand / default hostname | `CardputerZero` | `CardputerQ` |
| Default account | `pi` / `pi` (editable username) | `arduino` / `arduino` (fixed username) |
| Factory account | `pi` / `raspberry` | `arduino` / `arduino` |
| First-boot stack | pi-gen, LightDM, `raspi-config`, `piwiz`/`userconfig` | UNO Q, no LightDM/`raspi-config`; systemd `ssh.service` |

On CardputerQ the wizard applies the `CardputerQ`/`arduino` defaults and starts
the account form on PASSWORD; USERNAME is fixed and keyboard focus skips it.
The account step only changes the existing UID 1000 `arduino` password with
`chpasswd`; it never renames the user/group, moves the home directory, writes
an account migration journal, or edits the Zero pi sudoers file. It then runs
`chage -d 1 -M 99999 -I -1 -E -1 arduino` so a device RTC/boot clock earlier
than the image build date cannot mark the fresh password expired or force a
password change.

The apply pipeline keeps the same 9 steps and labels on both products, but Q
skips the Zero desktop finalization (`piwiz`, `userconfig`,
`99-cardputerzero-firstboot.conf`, LightDM) and the `raspi-config
--expand-rootfs` step, and configures SSH directly through `systemctl`
(`enable`/`start` plus `is-active`, or `disable --now` plus `is-enabled` and
`is-active` verification). The configured-skip path
(`finish_configured_system()`) on Q likewise skips desktop finalization and
root expansion, still installs sample files best effort, hands off to APPLaunch
for `arduino` (linger, `user@1000`, user-scoped `APPLaunch.service`), removes
both OOBE markers, and disables `LaunchWizard.service` without `--now`.

Before the keyboard guide, Q passes `KEYBOARD_GUIDE_KEYBOARD_DEVICE` with
`/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event`
because Keyboard-Guide v1.0.1 defaults to CardputerZero's I2C by-path; Q uses
the TCA8418 SPI node and the guide's evdev modifier fallback (no modifier I2C
environment is set). Because Q images pre-enable the per-user APPLaunch unit
and linger, `run_keyboard_guide()` also stops APPLaunch best-effort after
starting `user@1000` for audio and before spawning the guide, logging a failure
but continuing, so the guide cannot overlap APPLaunch.

## GUI application

The complete executable depends on the repository-specific LVGL, display,
keyboard, audio, and radio components. Build it from this directory using the
SDK entry point:

```sh
# Native SDL development build (default on x86_64 Linux)
scons -j8

# CardputerZero cross build
CardputerZero=y scons -j8
```

The device service contract is:

```text
ExecStart=/usr/share/APPLaunch/bin/LaunchWizard
WorkingDirectory=/usr/share/APPLaunch
```

Install `dist/LaunchWizard` at that exact path and merge `dist/APPLaunch/` into
`/usr/share/APPLaunch/` to deploy the audio resources as well. The local release
script and CI bundle both into the APPLaunch package.

Both build paths follow the same `main/src` and `main/ui` layout as the
HelloWorld reference project.

The SDL acceptance pages can be opened directly with:

```sh
./dist/LaunchWizard --preview-configuring
./dist/LaunchWizard --preview-restart
```

The UI follows an MSV boundary: `WizardModel` owns setup state and validation,
platform operations are isolated from it, and the LVGL source owns view objects
and translates input events into model changes.

## Timezone modes

The timezone list shows only standard UTC offsets, without city or region names.
After selecting an offset, choose a time mode:

- **Winter** (default): keep the displayed standard offset throughout the year.
- **Summer**: keep the mapped daylight saving offset throughout the year. This
  option is offered only for mappings with a configured daylight saving adjustment,
  which may be 30 minutes rather than one hour.

For the UTC-05:00 selection, Winter always uses UTC-05:00 and Summer always
uses UTC-04:00. UTC+08:00 offers only Winter. The internal IANA mapping is used
only to determine whether a Summer option exists; it is not shown in the UI.

Manual modes use fixed `Etc/GMT` zones for whole hours. Fractional offsets are
compiled using `zic` (provided by `libc-bin` on the Debian device image) into
`/usr/share/zoneinfo/LaunchWizard/`. Applying a timezone requires `timedatectl`
and root access; failure stops setup and offers retry. Host timezone tests use
temporary files and never change the host's timezone.

## Hostname

Applying the hostname writes `/etc/hostname` through `hostnamectl` and updates
the `127.0.1.1` mapping in `/etc/hosts` in place. Other hosts entries
(localhost, IPv6 aliases, user additions) are preserved, and a missing mapping
is appended. Without that mapping, tools such as `sudo` print
`unable to resolve host <name>` on every invocation. Re-running the wizard from
APPLaunch's "Run Setup Again" re-applies the hostname step, which repairs
devices provisioned by older images.

## Root filesystem expansion

This section applies to CardputerZero; CardputerQ has no `raspi-config` root
expansion and skips the step.

On the first boot the wizard grows the root filesystem just before it finishes.
The expansion is the second-to-last step of the apply pipeline: it runs after
the timezone, hostname, account, network, and SSH steps and before the final step
that drops the OOBE markers and disables `LaunchWizard.service`, so it always
happens before the restart that ends the OOBE. It runs the packaged
`/usr/bin/raspi-config --expand-rootfs`, which recreates the root partition with
the card's full length and installs `/etc/init.d/resize2fs_once`; the actual
`resize2fs` then runs during that reboot.

The final apply step removes and syncs both OOBE markers first and only then
disables `LaunchWizard.service` (without `--now`). If a marker cannot be removed,
the service stays enabled so the next boot can retry; if the unit cannot be
disabled, the markers are already gone, so the next boot uses the skip path
instead of replaying the full OOBE.

The step only runs while the OOBE is configuring the device. It is skipped when
the OOBE was re-armed from APPLaunch's "Run Setup Again" entry, because that card
is already expanded and its partition table must not be rewritten again; a
factory marker that is still present always wins, so a re-arm that races an
unfinished first boot cannot leave the card unexpanded.

### Skipped first boot

A factory image that was provisioned before its first boot (Raspberry Pi Imager
renamed the user or set a password) skips the OOBE, so the apply pipeline — and
with it the expansion step — would never run. After the keyboard guide, the skip
path first runs the desktop first-boot finalization (see the next section) and
then expands the root filesystem itself and reboots instead of starting
APPLaunch: it runs the same `/usr/bin/raspi-config --expand-rootfs`, drops the
OOBE markers, and issues `systemctl reboot`, so `resize2fs_once` grows the
filesystem during that reboot. The next boot sees no factory marker, runs the
desktop finalization again (idempotently), and hands off to APPLaunch without
touching the partition table. If the expansion cannot be scheduled, or the marker
cannot be dropped, the wizard falls back to the normal handoff and warns on
stderr rather than rebooting into a repeat expansion.

Running the desktop finalization before the expansion reboot is deliberate: the
factory image still carries `piwiz.desktop`, `userconfig.service`, and
`99-cardputerzero-firstboot.conf` with `autologin-user=rpi-first-boot-wizard`.
If they survived the reboot, `should_run()` would treat the legacy piwiz signal
as an unfinished first boot and show the OOBE again instead of handing off.

The image gets exactly one expansion attempt for its whole lifetime. Before
`raspi-config` runs, the wizard records the attempt in
`/var/lib/LaunchWizard/rootfs-expansion-attempted` and never removes it, so a
successful expansion, a failed one, and an interrupted apply or reboot all
consume the attempt: nothing retries it automatically, neither a re-run of the
OOBE nor a later boot. To retry a genuinely failed expansion by hand, run
`sudo raspi-config --expand-rootfs` and reboot (the marker only stops the wizard,
not the command).

Expansion is best effort. `raspi-config` exits 0 even when it refuses to
repartition (for example when the root partition is not the last one), so the
wizard verifies that `resize2fs_once` was installed, warns on stderr otherwise,
and never blocks the rest of the setup. If the apply is interrupted after this
step, the init script stays armed and the next boot still expands the card; if
the command itself failed, the one-shot attempt is already consumed, so the card
stays unexpanded until the command is run manually.
The image must provide the `raspi-config` package with `parted`, `fdisk`, and
`resize2fs` (`e2fsprogs`).

### Skip-path failures and APPLaunch-active retries

A desktop-finalization failure on the skip path never falls back to the full
OOBE or account setup. The configured-skip entry retries
`finish_configured_system()` at most once (two attempts in total, one second
apart), logs the failure, and exits without starting the LVGL wizard. A
transient failure therefore recovers on the retry, while a persistent failure
stops for this boot and leaves `LaunchWizard.service` enabled for the next boot.

The entry point decides between the full OOBE and the configured-skip path
before drawing anything. **Only the configured-skip path** uses APPLaunch
active state to suppress UI: it queries the actual UID 1000 user's
`APPLaunch.service` (`systemctl --user is-active --quiet APPLaunch.service`)
before the keyboard guide. If APPLaunch is already active, the guide and wizard
are not drawn, but the skip finalization still runs without UI so LaunchWizard
can disable itself and finish its markers. Before retrying or giving up, and
whenever handoff fails before its own `is-active` check, the skip path queries
APPLaunch again. If APPLaunch is already active and finalizing the configured
system cannot complete (desktop finalization, early handoff step or marker
cleanup fails), `finish_configured_system()` returns 2; other configured-skip
failures return 3. In both cases the program exits without drawing the wizard,
so the two UIs never overlap.

The **full OOBE path** (factory marker, rearm marker from "Run Setup Again", or
legacy piwiz) is never suppressed by APPLaunch active state: it must keep
showing the keyboard guide and wizard. Before drawing the guide and again
before drawing the wizard, `stop_applaunch_for_oobe()` stops the UID 1000
user-mode `APPLaunch.service` best-effort:

- It queries APPLaunch state as UID 1000. If the user manager is unreachable on
  a normal factory first boot (no linger) there is no user-scoped APPLaunch to
  stop. On a lingering/rearm boot (`/var/lib/systemd/linger/<user>` or
  `/run/user/1000` present), it polls up to 8 times at 250 ms intervals for the
  user manager to come up before concluding it is unreachable.
- It issues a non-blocking `systemctl --user --no-block stop APPLaunch.service`
  and polls `is-active` up to 8 times at 250 ms intervals, with a second stop
  round if needed. Active/activating states are both stopped.
- If APPLaunch remains active or the expected user manager stays unreachable,
  the failure is reported explicitly on stderr (`could not stop APPLaunch before
  ...: ...; continuing with the OOBE`) and the guide/wizard still proceeds,
  because a failed stop must not make "Run Setup Again" unusable. Factory
  first-boot APPLaunch active is treated as this abnormal case: the OOBE still
  runs after the same stop attempt.

Only explicit test/preview mode (`--test`, `--preview-configuring`,
`--preview-restart`, or `LAUNCH_WIZARD_FORCE=1`) bypasses the active check and
the APPLaunch stop guard.

For these handled exits the process uses exit status 0 even though the
decision layer reports 2 or 3. The installed unit uses `Restart=on-failure` with
`StartLimitInterval=0`; returning non-zero here would make systemd restart the
wizard immediately and repeatedly rerun desktop/B4 commands. Exiting 0 stops
this boot's attempts while keeping the unit enabled so the next boot retries.

## Desktop first-boot finalization (Zero image)

The full OOBE (apply step 6, "Configuring desktop login...") and the Imager skip
path share `finalize_first_boot_desktop()`. It is idempotent and writes only to
the desktop first-boot state owned by this product:

1. Detects LightDM, `raspi-config`, and desktop session directories. On a lite
   image (or any image without LightDM/desktop) it logs the missing desktop,
   cleans up the upstream first-boot leftovers below, and succeeds without
   running graphical setup, so the required step never fails for missing desktop
   tools. The TTY1 autologin drop-in is left untouched on lite images: lite
   never runs `raspi-config` B4 and may have user-configured console login, so
   that cleanup is desktop-only.
2. Stops and disables `userconfig.service` when its unit or enablement link is
   present, removes `/var/lib/userconf-pi/autologin` (and the directory if
   empty), and, when `piwiz` is present, stops/hides it: kills a running
   process, removes `dpkg-*` leftovers, and writes hidden autostart entries to
   `/etc/xdg/autostart/piwiz.desktop` and the UID 1000 user's
   `~/.config/autostart/piwiz.desktop`.
3. Removes the product's `99-cardputerzero-firstboot.conf` after preserving its
   `autologin-session`, preserves that session from any previous/renamed
   LaunchWizard autologin fragment when the factory file is already gone or has
   no session, and removes the obsolete `50-launchwizard-autologin.conf` plus
   any earlier LaunchWizard autologin fragment. Non-product LightDM
   configuration files are left untouched.
4. On a desktop image, sets `graphical.target` as the default boot target and
   runs `raspi-config nonint do_boot_behaviour B4` for the actual UID 1000 user
   when `raspi-config` and `/etc/init.d/lightdm` are present. It then writes an
   autologin fragment whose filename sorts last in
   `/etc/lightdm/lightdm.conf.d/` (`zz-launchwizard-autologin.conf`, prefixed
   with more `z` characters if another `.conf` sorts later) targeting that user
   with `autologin-user-timeout=0`. Any active conflicting `autologin-user` in
   `/etc/lightdm/lightdm.conf` (including the one raspi-config B4 can write) is
   updated in place; only that key is rewritten and all other lines (other
   settings, comments, other sections) stay unchanged.
   The TTY1 autologin cleanup is deliberately conservative: only a drop-in
   consisting solely of `[Service]`, optional empty `ExecStart=` resets, and
   exactly one `agetty --autologin <current user|rpi-first-boot-wizard>` command
   is removed (followed by `systemctl daemon-reload`). A drop-in with any other
   `[Service]` setting, non-autologin command, another user, duplicate
   autologin line, comment or backup note is left intact (and logged when it
   still contains a product autologin line); sibling backup files are never
   deleted.
5. Verifies the effective merged configuration with `lightdm --show-config` when
   the binary is available, falling back to parsing the LightDM configuration
   files in LightDM's load order otherwise. Verification must report the actual
   UID 1000 user without seat conflicts; otherwise the step fails and the
   OOBE can be retried.

In production the account step always resolves and verifies the actual UID 1000
username before this helper writes autologin state. Tests and dry-run runs set
`LAUNCH_WIZARD_DESKTOP_ROOT` to a temporary root so the same file logic runs
without touching the host's `/etc`. This override is compiled only into
dry-run/test builds (`LAUNCH_WIZARD_DRY_RUN=1`, including the SDL preview);
production builds never read it and always use `/`.

## APPLaunch handoff and self-stop cleanup

On the skip path, after the desktop finalization and any expansion reboot,
`finish_configured_system()` hands off to APPLaunch:

1. Enables and starts the user-scoped APPLaunch service with `enable --now` and
   confirms it with `is-active --quiet` (the configured user's manager and
   linger are prepared as before).
2. Only after APPLaunch is active, removes and syncs the OOBE markers.
3. Disables `LaunchWizard.service` **without** `--now`, then returns so the
   wizard process exits normally.

Disabling without `--now` is required: a self-issued `systemctl disable --now
LaunchWizard.service` can terminate this process before the marker cleanup and
sync finish. The marker cleanup also runs before the unit is disabled, so a power
loss or cleanup failure cannot leave stale factory markers on a boot where
LaunchWizard is already disabled. If marker cleanup fails, LaunchWizard stays
enabled and the next boot retries; if disabling fails, the markers are already
gone and the next boot retries the handoff instead of re-entering the OOBE.
When APPLaunch has already been confirmed active and a later cleanup or disable
step fails, the handoff exits without starting the LVGL wizard so the wizard
cannot draw over the running launcher; `LaunchWizard.service` remains enabled so
the next boot retries. The same no-wizard exit applies when an early handoff
step fails and the subsequent UID 1000 `is-active` query reports APPLaunch
already running. Full-OOBE draws are never suppressed by the active check; they
stop APPLaunch before drawing as described above.

## Key sound

The wizard uses the same six active cues and per-cue volumes as Keyboard-Guide:

| Feedback | Local WAV | Trigger |
| --- | --- | --- |
| Typing | `launch-wizard-key.wav` | Text entry, navigation, back, and focus switching |
| Lock | `launch-wizard-lock.wav` | Hide a password |
| Unlock | `launch-wizard-unlock.wav` | Show a password |
| Error | `launch-wizard-error.wav` | Validation, connection, apply, or reboot failure |
| Confirm | `launch-wizard-notification.wav` | Confirm an action or complete a Wi-Fi connection |
| Complete | `launch-wizard-achievement.wav` | Successfully apply configuration |

Each initial key press selects one cue after processing the action; releases
and auto-repeat do not trigger another sound. Asynchronous results have their
own feedback. The CC0 files live in `APPLaunch/share/audio/`, alongside their
license notice. The tutorial's two currently unused assets (`mechanical-complete`
and `mechanical-progress-step`) are not included.
Like ZClaw, the project uses SCons `STATIC_FILES` to copy the resource tree to
`dist/APPLaunch/`. It has no build-time dependency on Keyboard-Guide's assets.
Playback resolves resources relative to the executable in both the `dist/`
layout and the installed `/usr/share/APPLaunch/` layout, regardless of the
working directory.

An exec'ed audio helper preloads the cues with miniaudio and plays them through
PulseAudio at 48 kHz stereo, with the same 1.5 master gain as the tutorial. New
feedback replaces the current sound, except that the completion cue is allowed
to finish before more key sounds play. When the wizard runs as root, only the helper drops to UID 1000
and connects to that user's audio session. Playback requests are nonblocking;
audio initialization failures are logged and leave the wizard usable silently.
The helper is stopped and reaped before account migration, restarted when apply
finishes, and stopped during UI teardown.
