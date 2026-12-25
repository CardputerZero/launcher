# AGENTS.md — Working Index for the launcher Repository

This file is **navigation + hard rules**, written for AI agents and newcomers working in this repo.
It does not replace the long-form material under `docs/`; it only tells you **what to read first, what the commands are, where to change things, and which traps to avoid**.

> **The one thing that matters most**: this repo is being developed by multiple people and multiple agents in parallel, and branches switch frequently.
> `docs/` and code comments lag behind. **The code is the single source of truth**; every path and symbol in this file is worth one `grep` before you rely on it.

Related files (all worth a quick scan):

| File | Purpose |
| --- | --- |
| [`README_ZH.md`](README_ZH.md) / [`README.md`](README.md) / [`README_JA.md`](README_JA.md) | Dependency install, per-platform builds, running. **Start here for build problems** |
| [`projects/APPLaunch/AGENTS.md`](projects/APPLaunch/AGENTS.md) | APPLaunch specifics: `compile_commands.json` prerequisite, `CP0_ENUM_CAST` macro conventions |
| [`ext_components/cp0_lvgl/AGENTS.md`](ext_components/cp0_lvgl/AGENTS.md) | **Platform-layer contract**; required reading before touching `cp0_signal_*` |
| [`projects/LaunchWizard/AGENTS.md`](projects/LaunchWizard/AGENTS.md) | LaunchWizard's single hard rule: UI font size ≥ 12px |
| [`docs/current-implementation-and-components.md`](docs/current-implementation-and-components.md) | Self-declared source-of-truth implementation snapshot + component inventory |

**Contents**:
[§1 Repository at a Glance](#1-repository-at-a-glance) ·
[§2 Quick Start](#2-quick-start-60-seconds) ·
[§3 Project Cheat Sheet](#3-project-cheat-sheet) ·
[§4 Build System](#4-build-system) ·
[§5 Architecture Entry Points](#5-applaunch-architecture-entry-points) ·
[§6 App/Page Framework](#6-app-model-and-page-framework) ·
[§7 Resources and Config](#7-resources-paths-and-configuration) ·
[§8 Code Style](#8-code-style-and-hard-rules) ·
[§9 Tests](#9-tests) ·
[§10 Common Pitfalls](#10-common-pitfalls-most-likely-first) ·
[§11 Documentation Map](#11-documentation-map) ·
[§12 Task Routing](#12-task-routing-table) ·
[§13 Collaboration](#13-collaboration-and-commits) ·
[§14 Checklist](#14-pre-delivery-checklist)

**The three most frequently violated rules** (memorize these first):

1. **Run `scons` inside `projects/<project>/`, and run `scons distclean` before switching profiles** (§4.1).
2. **`generated/page_app.h` is a build artifact — never edit it by hand, never commit it**; adding a page means touching only `page_app/` + `BUILTIN_APPS[]` (§6.2).
3. **Run `git status --short` before you start; never `git add -A`, never commit submodule pointer drift or untracked leftover directories** (§10.3, §13).

---

## 1. Repository at a Glance

```
launcher/
├── AGENTS.md                  # ← this file
├── README{,_ZH,_JA}.md        # trilingual READMEs: deps / build / run / packaging
├── SDK/                       # [submodule] M5Stack_Linux_Libs: component libs + SCons toolchain + 3rd-party source cache
├── ext_components/            # vendored external components (cp0_lvgl is the core platform layer)
│   ├── cp0_lvgl/              #   ★ platform adapter: LVGL runner, AppPage bases, cp0_signal_* service bus
│   ├── Miniaudio/ Sigslot/ SmoothUI/ Spdlog/ bluectl/ nmtui/
│   └── THIRD_PARTY_NOTICES.md
├── projects/
│   ├── APPLaunch/             # ★ core: on-device launcher (carousel home + built-in pages + .desktop app management)
│   │   ├── SConstruct         #   project entry: pick config → invoke SDK build
│   │   ├── *_config_defaults.mk  # 7 build profiles (see §4.1)
│   │   ├── main/              #   main/{src,ui,ui/{animation,model,page_app,settings},include}/ + main/SConstruct
│   │   ├── APPLaunch/         #   runtime resource tree (copied wholesale into dist/): bin share lib applications adb
│   │   ├── tests/             #   59 .cpp test files + 29 Python tests (28 source contracts + wrapper behavior) + run_tests.sh (+ low_battery_ui/ runner)
│   │   └── dist/ build/       #   artifacts (git-ignored, wholly replaced on every build)
│   ├── ZClaw/                 # ZeroClaw chat/config frontend (SCons, 37 tests)
│   ├── LaunchWizard/          # OOBE first-boot wizard (SCons for the GUI + CMake for pure-logic tests)
│   ├── CardputerZero-Emulator/ # desktop/web device emulator (**CMake**, reuses APPLaunch/main at source level)
│   ├── HelloWorld/ UserDemo/  # minimal example / official demo
│   ├── AppStore/              # [submodule] app store
│   ├── Calculator/            # [submodule] calculator
│   ├── CameraApp/             # body lives here; main_CameraApp/ is a [submodule]
│   └── Keyboard-Guide/        # directory lives here; main_Keyboard-Guide/ is a [submodule] (currently uninitialized)
├── docs/                      # three parallel 13-part launcher guides (zh/en/ja) + topical docs (see §11)
├── scripts/                   # packaging / release / RPC / logging / hotplug scripts + ui_lock.py (page UI lock wrapper; installed as /usr/share/APPLaunch/bin/ui_lock.py in the APPLaunch .deb)
├── LICENSES/                  # verbatim third-party licenses (this does NOT relicense the repo)
├── .github/workflows/         # CI: launcher-build.yml / launcher-release.yml / emulator-build.yml
├── .clang-format              # Google-derived, see §8
└── tests/                     # empty directory, no content — NOT a test entry point
```

---

## 2. Quick Start (60 Seconds)

```bash
# 0. Always inspect workspace state first. This is a shared checkout; others may be editing right now
git status --short && git branch --show-current && git submodule status

# 1. Fastest local verification: SDL2 simulator (x86_64 host)
cd projects/APPLaunch
export CONFIG_DEFAULT_FILE=linux_x86_sdl2_config_defaults.mk
scons distclean && scons -j$(nproc)
cd dist && ./M5CardputerZero-APPLaunch        # needs SDL2 + FreeType

# 2. Produce on-device artifacts: cross-compile to aarch64
cd projects/APPLaunch
export CONFIG_DEFAULT_FILE=linux_x86_cross_cp0_config_defaults.mk
scons distclean && scons -j$(nproc)
file dist/M5CardputerZero-APPLaunch            # expect ARM aarch64

# 3. Run tests after changing code (CI unit-tests runs all three suites)
sh projects/APPLaunch/tests/run_tests.sh          # 57 C++ + 29 Python tests
bash projects/APPLaunch/tests/low_battery_ui/run_tests.sh   # 2 LVGL UI .cpp test files (device + SDL backends)
sh ext_components/cp0_lvgl/tests/run_tests.sh     # 88 C++ + 12 C

# 4. Build the .deb (**does not compile anything** — packages the existing dist/)
python3 scripts/debian_packager.py

# 5. Generate compile_commands.json (for clangd / code navigation)
cd projects/APPLaunch && bear -- scons -j$(nproc)
```

Dependency install is documented in the "编译程序" (Build) section of [`README_ZH.md`](README_ZH.md): `python3 python3-pip build-essential pkg-config libffi-dev libsdl2-dev libfreetype6-dev` plus `pip3 install parse scons requests tqdm setuptools-rust paramiko scp`. `libglib2.0-dev` (provides `gio-2.0`) is also required for the local `ext_components/cp0_lvgl` test runner (Bluetooth/rfkill tests).

---

## 3. Project Cheat Sheet

> Run commands **inside each project directory**; when `CONFIG_DEFAULT_FILE` is unset, an x86_64 host defaults to SDL2;
> `CardputerZero=y` is equivalent to forcing `linux_x86_cross_cp0_config_defaults.mk`. Artifacts are relative to `projects/<X>/dist/`.

| Project | Purpose | Build | Artifacts | Host SDL2 | Repo nature |
| --- | --- | --- | --- | --- | --- |
| **APPLaunch** | Launcher: carousel home, built-in pages, `.desktop` app management | SCons | `M5CardputerZero-APPLaunch` + `APPLaunch/` resource tree | ✅ | plain directory |
| ZClaw | Chat/config frontend (WS or webhook) | SCons | `ZClaw` + `dist/APPLaunch/` | ✅ | plain directory |
| LaunchWizard | OOBE first-boot wizard | SCons (GUI) / CMake `ctest --preset dev` (tests) | `LaunchWizard` (CI copies it into `APPLaunch/bin/`) | ✅ | plain directory |
| HelloWorld / UserDemo | Minimal example / official demo | SCons | `HelloWorld` / `M5CardputerZero-UserDemo` | ✅ | plain directory |
| CardputerZero-Emulator | Desktop/web device emulator | **CMake** (not SCons) | `cardputer-zero-emu`; web `index.html/js/wasm/data` | ✅ | plain directory (`lib/lvgl` is a submodule) |
| AppStore | App store (registry→md5→dpkg) | SCons | `M5CardputerZero-AppStore` | ✅ | **submodule** |
| Calculator | Calculator | SCons | `Calculator` | ✅ | **submodule** |
| CameraApp | Camera (libcamera ≥ 0.7.2) | CMake presets (the SCons path is unsuitable for x86) | `CameraApp` / `.deb` presets | ⚠️ | body lives here, `main_CameraApp/` is a **submodule** |
| Keyboard-Guide | Keyboard tutorial | CMake `./bootstrap.sh` | `M5CardputerZero-Keyboard-Guide` | ✅ | **submodule** (uninitialized) |
| FactoryTest | Historical factory test | **no working entry point** | none | ❌ | untracked leftover, see §10.3 |

---

## 4. Build System

### 4.1 Seven profiles — select with `CONFIG_DEFAULT_FILE`, never hand-edit

| File | Target |
| --- | --- |
| `config_defaults.mk` | **Native build on device** (aarch64, FBDEV + EVDEV) |
| `linux_x86_sdl2_config_defaults.mk` | **Linux host SDL2 simulator** (default for day-to-day work) |
| `linux_x86_cross_cp0_config_defaults.mk` | Linux x86_64 → aarch64 cross-compile |
| `darwin_config_defaults.mk` | macOS native SDL |
| `mac_cross_cp0_config_defaults.mk` | macOS → aarch64 cross-compile |
| `win_x86_sdl2_config_defaults.mk` | Windows MSYS2/MinGW SDL2 |
| `win_x86_cross_config_defaults.mk` | Windows SysGCC → aarch64 cross-compile |

**Hard rules**:

1. **You must run `scons` inside `projects/<project>/`.** Running it from the repo root fails — `CONFIG_DEFAULT_FILE` is a bare filename and the SDK resolves it with `resolve()` relative to the CWD.
2. **Run `scons distclean` before switching profiles.** APPLaunch's `SConstruct` has no config-invalidation logic (other projects have a `selected-defaults.txt` mechanism). When `build/config/global_config.mk` already exists the SDK will not regenerate the config → you will compile arm64 while believing you are on SDL2.
3. **Do not run `scons save`**, which writes back into the shared `*_config_defaults.mk` — those are public profiles used by everyone.

### 4.2 Artifacts and directories

```
projects/APPLaunch/
├── build/config/{global_config.mk, global_config.h, lvgl_config.h, config_tmp.mk}
├── build/<Component>/*.o                # cp0_lvgl / lvgl_component / eventpp / Miniaudio ...
├── main/build/generated/include/generated/page_app.h   # ← auto-generated; do not edit or commit
├── main/build/static/APPLaunch/         # staged resource tree (re-copied on every scons run)
└── dist/
    ├── M5CardputerZero-APPLaunch        # executable
    └── APPLaunch/{adb,applications,bin,lib,share}/ + preinstalled-desktop-apps.tsv
```

- **`dist/` is wholly replaced on every build** (`rmtree` + `copytree`). Never place things there by hand.
- **Changing resources requires a rebuild**: the copy `projects/APPLaunch/APPLaunch/**` → `main/build/static/` → `dist/APPLaunch/` happens at build time.
- `build/`, `dist/`, and `compile_commands.json` are all git-ignored.

### 4.3 `compile_commands.json`

SCons itself **does not** generate it. The `bbear -- scons` command in `projects/APPLaunch/AGENTS.md` cannot run on this machine (there is no `bbear`, only `bear`):

```bash
cd projects/APPLaunch && bear -- scons -j$(nproc)   # writes ./compile_commands.json (do not commit)
```

### 4.4 CI and release

| Workflow | Trigger | Purpose |
| --- | --- | --- |
| `.github/workflows/launcher-build.yml` | push to `master`/`ci/**` (path-filtered), PR, manual | Cross-builds APPLaunch/AppStore/Calculator/LaunchWizard/ZClaw → aggregates → `debian_packager.py` produces the `.deb`; a separate `unit-tests` job runs the `cp0_lvgl` tests |
| `.github/workflows/launcher-release.yml` | manual | Release publishing (whether prereleases are published automatically varies by branch, see §10.1) |
| `.github/workflows/emulator-build.yml` | push/PR (paths such as `projects/CardputerZero-Emulator/**`) | 4 jobs: macos / linux / windows / web; macOS/Linux build a production package (`BUILD_TESTING=OFF`) and a test binary (`BUILD_TESTING=ON`) and run CTest and the instrumentation guard; the three native packages are smoke-tested after unpacking, and the Web package is smoke-tested in headless Chromium |

Release pipeline (local equivalent): `scripts/build_cardputerzero_release_local.sh <ver> m5stack1`
→ cross-build the five projects → aggregate `dist/` → build `cardputer-adb-hotplug` → `scripts/debian_packager.py` → `applaunch_<ver>-m5stack1_arm64.deb`.

**Note**: `debian_packager.py` only packages the **already-existing** `projects/APPLaunch/dist/APPLaunch`; it will not compile for you. The claim in `09-*.md` that packaging prefers the source tree is out of date.
`debian_packager.py` also copies `scripts/ui_lock.py` into the APPLaunch package as `/usr/share/APPLaunch/bin/ui_lock.py` (mode 0755; APPLaunch package only, verified by `test_page_ui_lock_wrapper_is_installed_in_applaunch_package` in `tests/test_preinstalled_app_packaging.py`).

### 4.5 Other build notes

- **Automation environments must `export CONFIG_REPO_AUTOMATION=y`**: otherwise, when third-party sources are missing, `SDK/tools/scons/SConstruct_tool.py` blocks on an `input()` prompt.
- **Semantic version**: `APPLAUNCH_VERSION` must be `X.Y.Z[-tag]` (`main/SConstruct` validates it with a regex and raises otherwise); there are also `APPLAUNCH_CHANNEL` and `SOURCE_DATE_EPOCH`.
- **Cross-compile sysroot**: `SDK/github_source/static_lib_<ver>`, with the version read from `ext_components/cp0_lvgl/sdk_version.txt` (currently `v0.0.7`; **the file must not end with a newline**). Downloaded automatically on first use (about 1.3G).
- **The third-party source cache does not validate versions**: after changing a pin you must delete `SDK/github_source/<repo>` to force a re-fetch.

---

## 5. APPLaunch Architecture Entry Points

### 5.1 Boot chain (from `main()` to the main loop)

```
main/src/main.cpp  main()
  ├─ options.after_resource_init          # backlight to 0 → restore previous brightness
  ├─ options.setup   → launcher_ui::init() + ui_screensaver_init()
  ├─ options.teardown → launcher_ui_lock::instance().shutdown() + launcher_ui::deinit()
  ├─ options.update_gate / before_sleep   # APPLaunch's page UI lock (launcher_ui_lock); neutral runner hooks
  ├─ set_callback / set_wake_callback     # busy/release → launcher_ui::set_external_ui_lock(); C2 wake → cp0_lvgl_wake()
  └─ cp0_lvgl_run(options)                # ★ the real main loop
        [ext_components/cp0_lvgl/src/cp0_lvgl_app_runner.cpp  cp0_lvgl_run()]
        lv_init() → cp0_lvgl_init() → setup() → first-frame sync lv_refr_now() (the only sync repaint) →
        while: update_gate() (PageUiLock::begin_frame; false while another program holds the token → sleep, skip LVGL);
               else ms = lv_timer_handler() (pending full repaints run here via request_full_repaint():
                    lv_obj_invalidate + lv_timer_ready(lv_display_get_refr_timer));
               before_sleep() (PageUiLock::end_frame, drops token); semaphore wait ms → teardown()
```

- **The main loop is not under `projects/APPLaunch/main/`**; it lives in `ext_components/cp0_lvgl/src/cp0_lvgl_app_runner.cpp`.
- `cp0_lvgl_run()` implements **no UI lock / screen ownership of its own**; it only calls the neutral `update_gate` / `before_sleep` hooks. APPLaunch's page UI lock (and its C2 blocking-flock waiter, which calls `cp0_lvgl_wake()` through the callback wired in `main/src/main.cpp`) lives in `main/ui/launcher_ui_lock.{hpp,cpp}` (§6.1).
- **Runner refresh (C4 P0)**: the first frame is the only synchronous `lv_refr_now()` the runner performs (and only when not idle). After a pause, an idle wait or `LV_NO_TIMER_READY` it sets `pending_full_repaint`; on the next active iteration `request_full_repaint()` calls `lv_obj_invalidate(lv_screen_active())` and `lv_timer_ready(lv_display_get_refr_timer())`, so the repaint runs inside `lv_timer_handler()` with timers enabled. Never render synchronously while the runner is idle or LVGL timers are disabled.
- **C4 P2 audit (off-thread LVGL calls)**: an audit of APPLaunch worker/audio/sudo/config/process/camera callbacks found one concrete worker→`lv_async_call` path in the startup sound (`ui_launch_page_startup.cpp`). The `SystemSoundPlay` completion callback runs on the system-sound player worker; the APPLaunch callback now only publishes atomics into `StartupSoundAsyncState`, and the existing LVGL-thread retry timer (`startup_sound_timer_cb`) consumes them. It allocates nothing itself and performs no page access or LVGL call (the audio service still constructs/copies its status string, as before). `ui_app_ssh.cpp`'s `lv_async_call` is LVGL-thread only (`UISTPage` timers/events). Deep-sleep wake must be checked on the device when changing this path (including `ui_lock.py status` unlocked in deep sleep); physical-key wake and LVGL 9.5 SW-draw/dispatch internals remain unproven; other projects/components were not audited (camera frame callbacks in `cp0_lvgl` run off-thread). Pinned for the app-side handoff by `tests/test_startup_sound_handoff_contract.py`.
- **C3 handover**: when the page UI lock reports busy/release, `launcher_ui::set_external_ui_lock()` runs `ui_screensaver_external_handover_begin/end`, which snapshot/freeze and restore the lock-screen, deep-sleep and backlight state instead of calling `ui_screensaver_set_foreground()`.
- To wake the UI from another thread use `cp0_lvgl_wake()`. **Never** spin up your own thread to touch LVGL.
- `ui/ui.cpp:36` `launcher_ui::init()`: installs the global key handler → constructs `LauncherUiRuntime` → `start()`.

### 5.2 The display backend is selected at **compile time**

`CONFIG_V9_5_LV_USE_SDL` decides whether `ext_components/cp0_lvgl/SConstruct` collects `src/sdl/*` or `src/cp0/*`, and injects `-DHAL_PLATFORM_SDL=1`.
APPLaunch has only two `#ifdef HAL_PLATFORM_SDL` branches: `ui/launcher_ui_runtime.cpp` (skips the boot GIF) and `ui/builtin_app_registry.cpp` (SSH / IP Panel are device-only).
Screen geometry: **320×170**, a 20px top bar plus a 320×150 content area.

### 5.3 "I want to change X → open Y"

> Line numbers drift across branches — **search by symbol name first**.

| Goal | File | Key symbols |
| --- | --- | --- |
| Add/remove a built-in app | `main/ui/builtin_app_registry.cpp` | `BUILTIN_APPS[]`, `append_page_app<PageT>`, `append_cli_app` |
| Change app fields / origin semantics | `main/ui/app_registry.h` | `AppDescriptor`, `LauncherAppOrigin` |
| Enable/disable an app | `main/ui/app_registry.cpp` | `launcher_app_registry_is_enabled/_set_enabled/_notify_changed` |
| Change home app ordering | `main/ui/app_display_order.cpp` | `kBuiltInAppOrder`, `launcher_builtin_app_display_order` |
| `.desktop` parsing (add a field) | `main/ui/desktop_entry.cpp` + `tests/test_desktop_entry.cpp` | `parse_desktop_entry`, `desktop_entry.h` |
| `.desktop` scanning/filtering/limit | `main/ui/desktop_app_loader.cpp` | `launcher_append_desktop_apps` (limit 128, `desktop_app_loader.hpp`) |
| `.desktop` directory watching | `main/ui/app_directory_watcher.cpp` | `WATCH_POLL_PERIOD_MS` (3000ms) |
| External app launch / return home | `main/ui/launch.cpp` | `Launch::launch_Exec` (C1: `yield_for_external_app()` before `ExecBlocking`, `reclaim_after_external_app()` before repaint; explicit launch still calls `ui_screensaver_set_foreground(0/1)` to clear/restart the lock screen; C2 waiter is disarmed for the `ExecBlocking` window; ordering is locked by `tests/test_external_framebuffer_ownership.py`) |
| UI lock / page UI lock (APPLaunch yields the screen to an outside program) | `projects/APPLaunch/main/ui/launcher_ui_lock.{hpp,cpp}` + `main/src/main.cpp` runner hooks; `launcher_ui::set_external_ui_lock` in `main/ui/ui.cpp`; `scripts/ui_lock.py` (external writer wrapper; installed as `/usr/share/APPLaunch/bin/ui_lock.py` in the APPLaunch `.deb`) | `launcher_ui_lock::ScreenToken` (`try_acquire`/`release`/`unavailable`), `PageUiLock` (`begin_frame`/`end_frame`/`yield_for_external_app`/`reclaim_after_external_app`/`set_wake_callback`/`status`/`Status`), `default_lock_path()`/`kDefaultLockFileName`, C2 blocking-flock waiter (`worker_main`/`helper_main`/`WaiterControl`), `instance()`, C9 logs (`[UI_LOCK] page UI lock held ... holder pid=...`, `... released, UI resumed after N ms`, `... available again`), C7 wrapper signal forwarding + 5 s grace; C3 `ui_screensaver_external_handover_begin/end` in `ui/ui_screensaver.{h,cpp}`; tested by `tests/test_ui_lock.cpp`, `tests/test_launcher_ui_lock.cpp`, `tests/test_launcher_ui_lock_waiter.cpp`, `tests/test_launcher_ui_lock_path.cpp` (C6/C9), `tests/test_ui_lock_ownership.py`, `tests/test_ui_lock_wrapper.py` (C7, 8 cases), `tests/test_lockscreen_contract.py`, and `test_preinstalled_app_packaging.py` (wrapper installed 0755). `cp0_lvgl` has no UI lock and only offers the neutral `Cp0LvglRunOptions::update_gate` / `before_sleep` hooks |
| Runner refresh / deferred full repaint (C4) | `ext_components/cp0_lvgl/src/cp0_lvgl_app_runner.cpp` | `first_frame` sync `lv_refr_now()` only; `pending_full_repaint` + `request_full_repaint()` = `lv_obj_invalidate` + `lv_timer_ready(lv_display_get_refr_timer())`; runs inside `lv_timer_handler()`, never synchronously while idle or while timers are disabled; pinned by `tests/test_runner_refresh_contract.py`; C4 P2 app-side handoff pinned by `tests/test_startup_sound_handoff_contract.py` |
| Lock-file diagnostics (`CheckLock`, wrapper `status`) | `ext_components/cp0_lvgl/src/cp0/cp0_lock_probe.{hpp,cpp}` + `cp0_process_lifecycle.cpp`; `ui_lock.py status` (`scripts/ui_lock.py` in a checkout, `/usr/share/APPLaunch/bin/ui_lock.py` on device) | `cp0_process_check_lock(path, NULL)` allowed (code only; only `probe_lock`/`check_lock` reject null `holder_pid`); detects POSIX record locks and BSD `flock`, holder PID best effort (`F_GETLK`, Linux `/proc/locks`); generic diagnostic probe, not UI-lock ownership; native Windows SDL2 profile delegates to probe → `-1`, while CMake emulator Win32 HAL stub and web stub return `0`; pinned by `tests/test_process_check_lock.cpp` and `tests/test_ui_lock_wrapper.py` |
| Terminal app (PTY) | `main/ui/page_app/ui_app_st_session.cpp` | `pty_open`, `poll_cb`, `stop_pty` |
| Terminal rendering / escape sequences | `main/ui/page_app/ui_app_st_parser.cpp`, `ui_app_st_renderer.cpp` | parsing and rendering are separated |
| Terminal key encoding | `main/ui/model/st_key_encoder.cpp` + `tests/test_st_key_encoder.cpp` | — |
| CLI / Python help overlay text | `main/ui/cli_terminal_help.cpp`, `python_terminal_help.cpp` | static text only |
| Carousel geometry (slot positions/sizes) | `main/ui/animation/launcher_carousel_layout.h` | `kSlots` (editing it trips `static_assert`; sync `UILaunchPage::LauncherCarouselElement`) |
| Carousel animation curve | `main/ui/animation/ui_launcher_animation.cpp` | `kLauncherAnimationTimeMs`, `launcher_home_animate` |
| Carousel left/right switching | `main/ui/ui_launch_page.cpp` | `switch_right` / `switch_left` ⚠️ see §10.2 |
| Card/title/progress-bar appearance | `main/ui/ui_launch_page_carousel_view.cpp` | constrained by `tests/test_carousel_border_contract.py` |
| Home-screen keys | `main/ui/ui_launch_page_input.cpp` | `handle_home_key`, `fzxc_to_arrow` |
| Boot logo / GIF / startup sound | `main/ui/ui_launch_page_startup.cpp` | worker completion publishes to atomic `StartupSoundAsyncState`; `startup_sound_timer_cb` consumes it on the LVGL thread (C4 P2); pinned by `tests/test_startup_sound_handoff_contract.py` |
| Icon pre-decode cache | `main/ui/home_icon_buffer_pool.cpp` | `kIconSize`, `rebuild`, `find` |
| Default placeholder icon | `main/ui/home_icon_fallback.c` | 50×50 ARGB8888; constrained by `tests/test_home_icon_fallback_contract.py` |
| Add a built-in page | `main/ui/page_app/` + `builtin_app_registry.cpp` | see §6 |
| Page base class / top bar / bottom bar | `ext_components/cp0_lvgl/include/ui_app_page.hpp` (**not in `main/ui/`**) | `AppPageRoot`, `AppPage`, `AppPageWithBottomBarLayout`, `cp0_lvgl_start_app_page` |
| Return-home state machine | `main/ui/model/launcher_navigation_model.hpp` | `LauncherPageLifecycleModel` |
| ESC long-press to return home | `main/ui/esc_hold_hint_controller.cpp` | `handle`, `poll` |
| Hang watchdog | `main/ui/esc_ui_watchdog.{h,cpp}` | `ESC_UI_RECOVERY_DELAY_MS` (exit code 75) |
| Global keyboard shortcuts | `main/ui/model/global_hint_policy.cpp` + `ui_global_hint.cpp` | `action_for` |
| Volume/brightness stepping and persistence | `main/ui/launcher_media_controls.cpp` + `model/setup_value_policy.hpp` | — |
| Volume/brightness OSD | `main/ui/launcher_media_osd.cpp` | `model/launcher_media_model.hpp` |
| Toast styling | `main/ui/launcher_toast.cpp` | `kShowDurationMs` |
| Loading overlay | `main/ui/ui_loading.cpp` | `show` / `hide` |
| Lock screen (timeout/unlock/PIN/wallpaper) | `main/ui/ui_screensaver.cpp` + `model/lockscreen_state_model.hpp`, `model/lockscreen_pin.*`, `model/screensaver_model.hpp`, `model/lockscreen_wallpaper.*`, `settings/settings_lock_pin_page.*` (PIN off by default; `lockscreen_pin` in shared config; wallpaper override in per-user `~/.config/APPLaunch/config.json`) | constrained by `tests/test_lockscreen_contract.py` and `tests/test_lockscreen_pin_contract.py` |
| Low-battery policy / appearance / sound cues | `main/ui/low_battery_flow.hpp` / `ui_low_battery.cpp` | the policy is pure logic and unit-tested; cues register with `RegisterSystemSounds` and play via `cp0_signal_system_play` |
| Settings menu structure | `main/ui/settings/settings_page.cpp` | `create_page_detail` (node order = menu order), `UISettingTreePage` |
| Settings entry policy/gating | `main/ui/settings/settings_tree_types.hpp` | `SettingEntry`, `SettingActivationPolicy`, `activation_gate` |
| Add a settings sub-page | new `*_page.{hpp,cpp}` in `main/ui/settings/` + a factory and tree node in `settings_page.cpp` | three-level value pages derive from `LvSettingValuePage3Base` |
| Settings value ranges (brightness/volume) | `main/ui/model/setup_value_policy.{hpp,cpp}` | unit-tested |
| Theme / display initialization | `main/ui/launcher_ui_runtime.cpp` | `create_display`, `build_launcher_home`, `show_initial_screen` |
| Resource install layout | `main/SConstruct` | `STATIC_FILES` ← `projects/APPLaunch/APPLaunch/` |
| Deployment / systemd | `scripts/debian_packager.py` | — |

---

## 6. App Model and Page Framework

### 6.1 Two launch paths — do not mix them

| Type | Entry point | Behavior |
| --- | --- | --- |
| **External executable** (`.desktop`, `Exec`) | `Launch::launch_Exec()` | `cp0_signal_process_api({"ExecBlocking", ...})` — **blocking**; meanwhile `lv_timer_enable(false)`, the launcher yields its page UI lock (C1) and the child process owns the framebuffer. **Do not** create timers / toasts / threads inside that window |
| **Terminal-style** (CLI, Python, `Terminal=true`) | `Launch::launch_Exec_in_terminal()` + `UISTPage` | goes through `cp0_signal_pty_api`, 30ms polling, ESC long-press to exit |

The framebuffer hand-off order for external apps is **asserted point by point** by `tests/test_external_framebuffer_ownership.py` — read that test before refactoring the code.

A third path hands the screen to a program APPLaunch did **not** start (SSH, systemd, a script): the **page UI lock / screen token**, an `flock(LOCK_EX)` on a path resolved by `launcher_ui_lock::default_lock_path()` in `projects/APPLaunch/main/ui/launcher_ui_lock.{hpp,cpp}` (`kDefaultLockFileName` = `M5CardputerZero-APPLaunch_fcntl.lock`, the `<name>` below; there is no `kDefaultLockPath` constant). Resolution rules (C6): (1) `$XDG_RUNTIME_DIR/<name>` when `XDG_RUNTIME_DIR` is an absolute, existing, writable directory; (2) `/run/user/<geteuid()>/<name>` when that directory is writable; (3) legacy `/tmp/<name>` only when neither runtime directory is usable, with a one-time `[UI_LOCK]` fallback warning. The device user service runs with `XDG_RUNTIME_DIR=/run/user/1000`, so the default token path there is `/run/user/1000/M5CardputerZero-APPLaunch_fcntl.lock`; the legacy `/tmp/...` path is a fallback, not the canonical device path. `default_lock_path()` re-reads the environment on every call (tests/diagnostics); `launcher_ui_lock::instance()` resolves it once at first use. The runtime path is per-user: a writer running as another user (root or a system service) must pass the launcher user's path explicitly (`--lock /run/user/<uid>/<name>` with `scripts/ui_lock.py` in a checkout or `/usr/share/APPLaunch/bin/ui_lock.py` on device). It is **not** a `cp0_file_path` key: `cp0_lvgl` has no UI lock, no `ScreenToken` and no `lock_file` path.

- **Ownership**: the page UI lock is APPLaunch-only (namespace `launcher_ui_lock`: `ScreenToken`, `PageUiLock`, `instance()`, `default_lock_path()`). The `cp0_lvgl` runner only exposes the neutral `Cp0LvglRunOptions::update_gate` and `before_sleep` hooks; `main/src/main.cpp` wires them to `PageUiLock::begin_frame()` / `end_frame()`. Other programs built on `cp0_lvgl` (AppStore, ZClaw, HelloWorld, LaunchWizard) never touch or use the UI lock; they simply run their own `cp0_lvgl_run()` / `cp0_lvgl_run_app()` loop. External writers and scripts should use `ui_lock.py` (stdlib Python, executable) rather than linking the C++ classes or hand-rolling shell redirections. In a repo checkout it is `scripts/ui_lock.py`; the APPLaunch `.deb` installs it as `/usr/share/APPLaunch/bin/ui_lock.py` (mode 0755, APPLaunch package only), so device commands are e.g. `python3 /usr/share/APPLaunch/bin/ui_lock.py status`.
- **Protocol**: **whoever writes the framebuffer holds `flock(LOCK_EX)` on the token file for as long as it owns the screen**. The kernel drops the lock when the holder dies (exit, crash, `SIGKILL`, OOM), so writers need no cleanup protocol and the launcher never depends on `/proc` or pids for locking decisions.
  - `python3 scripts/ui_lock.py path` prints the resolved token path (same rules as `default_lock_path()`).
  - `python3 scripts/ui_lock.py status` probes non-blocking: exit 0 prints `unlocked <path>`, exit 1 prints `locked <path> holder pid=<pid|unknown>`, exit 2 on error. A holder pid equal to APPLaunch is the launcher briefly holding the token around a frame, not an external takeover; in deep sleep/idle the token is free. The status probe briefly takes the lock: if it races a launcher frame probe, APPLaunch can pause/resume once and log it, so do not poll status tightly.
  - `python3 scripts/ui_lock.py hold [--seconds N]` holds until SIGINT/SIGTERM/SIGHUP/SIGQUIT (or N seconds) and prints `held <path> (pid=PID)` / `released <path>`.
  - `python3 scripts/ui_lock.py run -- ./my_fullscreen_app` holds the token in the parent while the child runs. It forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT to the child process group, waits up to 5 s grace for it to exit, then kills it; it releases the token only after the child has exited, and returns the child's exit status or `128+signal` (127/126 on start errors). The lock fd is `O_CLOEXEC`, so background children never inherit it.
  - The wrapper opens `O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW` (read-only fallback on EACCES/EROFS), rejects non-regular files, uses a blocking `flock`, and after acquiring (and after any wait) compares `fstat(fd)` with `stat(path)`; a stale/replaced inode is unlocked and retried (bounded 16 attempts).
  - Raw shell is still valid but has two traps (C6/C7): `exec 9>>"$(python3 scripts/ui_lock.py path)"; flock 9` has no `FD_CLOEXEC`, so close the fd (`9>&-`) before spawning background children or they keep the lock after the script exits; and after a blocking `flock`, compare `fstat(fd)` with `stat(path)` and reopen/retry if the inode was replaced while waiting. Prefer the wrapper.
  - On a device installed from the `.deb`, substitute `/usr/share/APPLaunch/bin/ui_lock.py` for `scripts/ui_lock.py` in the commands above (for example `python3 /usr/share/APPLaunch/bin/ui_lock.py path`).
  - `ui_lock.py` is a Python process (~14 MB RSS per wrapper measured on the host); run one wrapper per user at a time on a 352 MB device (10 concurrent wrappers are ~138 MB, above the usual 80–130 MB free) and do not queue them for the same screen.
- **APPLaunch's loop**: `PageUiLock::begin_frame()` (`update_gate`) tries the token before each update; `PageUiLock::end_frame()` (`before_sleep`) releases it before sleeping. While another process holds it the runner clears pending input, sets `LVGL_RUN_FLAGE = 0` and sleeps until the next wake (on the device `main.cpp` sets `wake_on_keyboard_input = true`, so it blocks until a keyboard wake or `cp0_lvgl_wake()`; the SDL backend retries every 100 ms) — it does **not** poll. `PageUiLock` reports busy/release transitions through `launcher_ui::set_external_ui_lock` (`main/ui/ui.cpp`, callback set in `main/src/main.cpp`): on busy it runs the C3 state-preserving handover (`ui_screensaver_external_handover_begin()`), saves and detaches the input group; on release it restores the input group and ends the handover (`ui_screensaver_external_handover_end()`). The runner re-checks `update_gate` after input dispatch and before `lv_timer_handler()`, because an input callback may block and change the token state.
- **C1 external app hand-off**: external apps do **not** use the page UI lock. `Launch::launch_Exec()` calls `launcher_ui_lock::instance().yield_for_external_app()` after `lv_timer_enable(false)` and before `ExecBlocking`, so the launcher does not hold the token while the child runs: child apps built on `cp0_lvgl` never touch the lock, and token-aware external programs can acquire it. After the child exits, `Launch::launch_Exec()` restores timers/home and calls `reclaim_after_external_app()` before the post-child repaint; it calls `lv_refr_now()` only when reclaim succeeds, otherwise the runner gate pauses on the next iteration. `reclaim_after_external_app()` only takes back a token that `yield_for_external_app()` actually yielded (or that was paused for another holder), so builds without the runner hooks (for example the desktop emulator's own loop) do not start owning the lock just because an external app was launched. The C2 wake waiter is disarmed for the `ExecBlocking` window because the runner is blocked there and cannot consume a wake; already-blocked waiters exit silently on release. Note this explicit path still calls `ui_screensaver_set_foreground(0/1)` (it clears the lock and restarts the idle interval), unlike the page UI lock handover. The order is asserted by `tests/test_external_framebuffer_ownership.py`.
- **C2 observed-busy auto-resume (fixed; observed-busy scope only)**: a `flock(LOCK_EX)` release produces no event, so when `begin_frame()` observes `Acquire::busy` `PageUiLock` arms a blocking-flock wake waiter (POSIX only; Windows/Web/Emscripten keep the thread-free `unavailable` behavior). The waiter opens the lock file on its own open file description and blocks in `flock(LOCK_EX)`; when the holder releases, it acquires the lock, unlocks and closes its fd (a brief hold), and only then invokes the wake callback wired in `main/src/main.cpp` to `cp0_lvgl_wake()`. The runner re-checks `begin_frame()` normally. There is **no polling** and no signal/thread cancellation: a blocked `flock()` simply wakes on release; `shutdown()` disarms, clears the callback under the waiter mutex (no callback runs after `shutdown()` returns) and releases the token without waiting for blocked threads, which exit silently on release. `begin_frame()` disarms stale waiters when the runner re-checks while paused and re-arms on every busy observation (chained holders). If no wake callback is configured (unit tests, emulators and other `PageUiLock` users that leave it empty; the local, gitignored `examples/ui-lock-demo` links only `ScreenToken`), no waiter thread is started. The wake callback runs on the waiter thread, must be thread-safe/non-reentrant and must not touch LVGL directly (`cp0_lvgl_wake()` only posts the runner semaphore). The lock file is bound to its inode: if the path is unlinked and recreated while the worker is blocked on the old inode, bounded one-shot helper watchers (`kMaxHelperWaiters = 4`) watch a new inode observed by the next busy probe; after the cap, a further replaced inode is not watched (logged once). **Scope limitation**: hidden holders during idle/deep sleep remain out of scope — the runner waits on the input semaphore without probing the gate, and a takeover that starts and finishes between gate probes is never observed as busy; no waiter is armed in those cases, so releasing the token does not wake the launcher (a key press or `cp0_lvgl_wake()` is still needed), and a replaced lock path that no busy probe ever observed is also not covered. If creating the waiter/helper thread fails while paused, or a waiter repeatedly cannot open the lock file while the runner is paused, `PageUiLock::waiter_retry_required()` becomes true and APPLaunch's `Cp0LvglRunOptions::pause_retry_ms` returns 1000 ms so the device runner re-checks the gate and retries with at least a 1 s interval (login/recovery logged once per failure episode); the normal path still blocks on the semaphore with no polling. Do not claim C2 covers those cases.
- **C3 state-preserving handover**: `launcher_ui::set_external_ui_lock()` calls `ui_screensaver_external_handover_begin()` / `ui_screensaver_external_handover_end()` instead of `ui_screensaver_set_foreground(0/1)`. Begin snapshots the lock-screen active flag/state, foreground flag, deep-sleep stage, status pause, raw backlight, screen-off backlight value and black-panel timestamp (`ExternalHandoverSnapshot`), pauses the lock timer, cancels a pending TAB long-press (and hides its hint) because its release may be lost while the runner is paused, and the key filter swallows keys while active. End shifts the stored timestamps by the takeover duration (`ScreensaverModel::shift_timestamps`, `LockscreenStateModel::shift_timestamps`) so idle/lock/black-panel countdowns resume with their remaining time, then re-asserts the captured backlight, panel blank, cpufreq powersave, status pause/LED and `cp0_lvgl_set_idle`/`lv_timer_enable` state. A takeover from the lock screen returns to the lock screen; one from deep sleep returns to deep sleep (dark panel, timers disabled) — it does not unlock or return to the desktop, except that an unlock exit animation already under way when the takeover began resumes and completes on release. Keys (press and release) are swallowed while the hand-over is active, and a release whose press was dropped while the runner was paused or cleared is swallowed too, so no stale key reaches the lock flow or the page underneath; hand-over calls `cp0_keyboard_set_external_handover(true/false)`, which resets the global ESC watchdog state on entry, suppresses ESC state updates while the page takeover is active and keeps stale repeats/release from an ESC held across the takeover from restoring the watchdog state afterwards (an explicit `Launch::launch_Exec()` launch keeps the injected ESC state path for automation); the runner calls `cp0_keyboard_resume_from_handover()` after restoring `LVGL_RUN_FLAGE=1` (and `Launch::launch_Exec()` does the same after its manual restore) to end that restore-window suppression before the next key, and a discarded Shift press/release clears the terminal's sticky Shift state; SDL keyboard/text/mouse events queued while paused are discarded on re-check/resume while window/quit events remain queued, a discarded press's later release/repeat/text events are swallowed across the pause boundary, and `cp0_keyboard_discard_pending_events()` resets LVGL keyboard and pointer input state (device and SDL), sends `LV_EVENT_INDEV_RESET` to pressed objects, and clears the SDL mouse driver pressed state so the first fresh key or click after resume works even when its release was lost while paused. A key pressed during a deep-sleep takeover does not wake the panel, and after release the launcher stays in deep sleep until the next key press. Logs: `[UI_LOCK] external process owns the screen; launcher state preserved` and `[UI_LOCK] screen returned to launcher; prior state restored`. The explicit `Launch::launch_Exec()` path intentionally keeps `ui_screensaver_set_foreground(0)` before `ExecBlocking` and `(1)` after restoring home.
- **C9 observability**: busy transition: `[UI_LOCK] page UI lock held by another program (<path>, holder pid=<pid|unknown>), UI paused`; release/reclaim: `[UI_LOCK] page UI lock released, UI resumed after <N> ms` (`steady_clock`); recovery after a prior `unavailable`: `[UI_LOCK] page UI lock available again (<path>)` (once); unavailable warning: `[UI_LOCK] cannot take <path>: <reason>; drawing without the page UI lock`; fallback warning: `[UI_LOCK] page UI lock runtime dir unavailable (...); falling back to legacy lock path ...`; waiter diagnostics: `[UI_LOCK] wake waiter cannot watch the page UI lock file (errno=...)`, `[UI_LOCK] page UI lock wake helper limit reached; keeping existing watchers`. Holder PID is best-effort from Linux `/proc/locks` and captured only at the **first busy transition**; it is kept for the whole pause, so a chained holder that takes over with no idle gap (C2 chain) does not update the logged/`status()` pid until the token is released. No polling or liveness dependence; non-Linux reports `unknown`. `PageUiLock::Status`/`status()` exposes `owns`/`paused`/`unavailable`/`holder_pid`/`paused_ms`; `ScreenToken::unavailable()` reports whether the token degraded to unavailable. `ui_lock.py status` and `CheckLock` (below) can transiently report locked with holder pid = APPLaunch itself because the launcher briefly holds the token around each LVGL frame; in deep sleep/idle the token is free.
- **C4 P0 deferred runner refresh**: the first frame is the only synchronous `lv_refr_now()` in `cp0_lvgl_run()`, and only when the runner is not idle. A pause/resume, an idle wait, and `LV_NO_TIMER_READY` set `pending_full_repaint`; on the next active iteration `request_full_repaint()` calls `lv_obj_invalidate(lv_screen_active())` and `lv_timer_ready(lv_display_get_refr_timer())`, so the full repaint runs inside `lv_timer_handler()` with LVGL timers enabled. Never render synchronously while the runner is idle or timers are disabled (the old deep-sleep `lv_refr_now` deadlock path). Pinned by `tests/test_runner_refresh_contract.py`. **C4 P2 status**: the off-thread LVGL candidate was audited and one concrete worker→`lv_async_call` path (startup sound) was fixed: the APPLaunch callback only publishes atomics and allocates nothing itself, with no page access or LVGL call (the audio service still constructs/copies its status string, as before); SSH `navigate_home` was confirmed LVGL-thread only; no other APPLaunch worker/audio/sudo/config/process/camera callback touches LVGL off-thread. Device checks for deep-sleep wake (token free in deep sleep, backlight/panel restored) are required when changing this path. Residual: LVGL 9.5 SW-draw/dispatch internals remain unproven; physical-key wake was not separately tested; other projects/components were not audited (camera frame callbacks in `cp0_lvgl` are off-thread). See §5.1.
- **C5 token constraints and audit**: the token is held across the **whole `lv_timer_handler()` call** (acquired in `begin_frame()`, released in `before_sleep()`), so any blocking inside an LVGL callback keeps the token held; treat this as a design constraint and keep callbacks short (the C1 `ExecBlocking` path is handled by yielding the token first). Known blocking spots (non-exhaustive, not a guarantee): `cp0_sudo`'s nested `lv_timer_handler()` loops exist only in `init_sudo_signals()` (before the runner loop/token) and `deinit_sudo()` (after APPLaunch teardown has shut the lock down); `finish_system_sound_prepare()` can block the LVGL thread on the audio-prepare future during lock exit while the token is held (bounded residual); the synchronous Ethernet process wait (`CaptureArgv` via `cp0_signal_process_api` in `execute_ethernet_operation`, `settings_page.cpp`) runs on the LVGL thread and can block while the token is held. Do not claim "no blocking ever". Rendering assumption: token-covers-rendering holds for the current fbdev PARTIAL+mmap configuration with synchronous `flush_cb` (`draw_buf_flush` waits for draw tasks), so the flush completes before the token is released; a DRM/double-buffered asynchronous-flush backend would need a different ownership/lock design. Multi-runner is unsupported: two launchers/processes have no foreground arbitration and per-frame token handoff can flicker; the protocol is one runner + external holders (or C3 takeover).
- **C8 lock diagnostics**: `cp0_process_check_lock`/`CheckLock` is a generic diagnostic probe, not UI-lock ownership. The C wrapper `cp0_process_check_lock(path, NULL)` is allowed and probes/discards the pid (returning the same code); only `cp0_lock_probe::probe_lock` and `cp0_process_lifecycle::check_lock` return `-1` for a null `holder_pid`. `cp0_process_lifecycle::check_lock` delegates to `cp0_lock_probe::probe_lock`, which detects both POSIX record locks (`F_GETLK`) and BSD `flock`, returns `0` unlocked / `>0` locked (holder PID when discoverable, otherwise `1` with `holder_pid=0`; known PIDs returned as before) / `-1` error (bad args, open/fstat/probe failure, non-regular file, unsupported probe), and reads Linux `/proc/locks` only best-effort for FLOCK/same-process PIDs. The probe opens the file (CLOEXEC/NOFOLLOW, read-only fallback, `O_NONBLOCK`, regular files only) and briefly takes/releases `LOCK_EX` when unlocked; closing the probe fd can drop POSIX record locks the caller itself holds on that file, and macOS detects flock but reports PID 0. The native Windows SDL2 SCons profile compiles `cp0_lock_probe`/`cp0_process_lifecycle` and the SDL HAL delegates to them, so it returns `-1`; only the CMake emulator's Win32 HAL stub (`cp0_hal_stubs_win32.c`) and the web stub (`cp0_hal_stubs_web.c`) return `0`. `cp0_lvgl` still implements no UI lock. See `docs/cp0_lvgl.{md,en,ja}.md`.
- **Resume**: when the token comes back (`begin_frame()` returns true), the runner sets `LVGL_RUN_FLAGE = 1` and requests the deferred full repaint (see C4): another process may have painted the framebuffer while the loop slept. The same deferred full repaint follows any unbounded semaphore wait once the loop is woken; a takeover during that sleep is not observed as busy (see C2 scope), so the wake must come from a key press or `cp0_lvgl_wake()`.
- The file content is ignored (an empty file is fine). The token is bound to the inode: do **not** delete or recreate the lock file while programs use it. There is **no** forced-exit key for a holder; kill it or wait for it to exit.
- `ScreenToken::try_acquire()` returns `busy` (another holder), `acquired`, or `unavailable`; on `unavailable` (Windows/Web, or an unreadable path) the launcher draws without the token instead of freezing the UI. `ScreenToken::unavailable()` stays true after a degradation until a later acquire succeeds and logs `[UI_LOCK] page UI lock available again (<path>)`.
- Do not reintroduce pid records, `/proc` liveness checks or periodic lock polling into the launcher loop (the C2 waiter must stay a blocking `flock()`, not a poll loop); `/proc/locks` is read only as best-effort diagnostics at a busy transition or by `cp0_lock_probe`. Do not move the UI lock back into `cp0_lvgl`.

### 6.2 Adding a built-in page (minimal checklist)

1. Create `ui_app_xxx.hpp` + `.cpp` (optionally `ui_app_xxx_view.cpp`) in `projects/APPLaunch/main/ui/page_app/`.
2. Every `.cpp` **must** carry `#define APP_PAGE_IMPLEMENTATION_UNIT` on **line 7** (`main/ui/ui.h` uses it to decide whether to pull launcher-internal headers into the page TU; omitting it causes type/header collisions).
3. Derive the page class from `AppPage` / `AppPageRoot` (`ext_components/cp0_lvgl/include/ui_app_page.hpp`).
4. Add one row with `append_page_app<YourPageT>` to `BUILTIN_APPS[]` in `main/ui/builtin_app_registry.cpp`.
5. **Do not touch** `generated/page_app.h` and **do not touch** `SConstruct`:
   - `main/ui/generate_page_app_includes.py` scans only top-level `page_app/*.hpp`, sorts them, and emits an include list;
   - `main/SConstruct` writes it to `main/build/generated/include/generated/page_app.h`;
   - `append_srcs_dir(ADir('ui'))` collects `.cpp` recursively, so new files join the build automatically.
6. Put the icon in `projects/APPLaunch/APPLaunch/share/images/` and reference it via `launcher_platform::path(...)`.
7. Run `sh projects/APPLaunch/tests/run_tests.sh`.

### 6.3 Adding an external `.desktop` app

Drop it into `projects/APPLaunch/APPLaunch/applications/` (installed as `/usr/share/APPLaunch/applications/`). **No code changes needed** — the directory watcher reloads within 3s.

```ini
[Desktop Entry]
Name=MyApp
Exec=/usr/share/APPLaunch/bin/my_app
Terminal=false
Icon=share/images/my_app_100.png
Type=Application
```

Only these keys are parsed: `Name` (≤128B, required), `Icon` (≤512B), `Exec` (≤512B, required), `Terminal`, `Sysplause` (default true), `Type` (must be `Application`), `Hidden`/`NoDisplay`. All other keys (including `TryExec`) are **ignored**.

Silently skipped when: the filename does not end in `.desktop`; it contains `/ \` or control characters; `Name`/`Exec` is missing; `Exec` fails the backend `DesktopExecIsSafe` check; `Exec` duplicates a built-in or an already-loaded entry; `Icon` cannot be resolved. **Check the stderr log — do not delete those rejection messages.**

To make it toggleable under Settings→Launcher: the filename must be listed in `kManagedDesktopFilenames` in `main/ui/app_display_order.cpp` and the label in `kBuiltInAppOrder`; otherwise its origin becomes `StoreInstalled` → `always_on` and it cannot be disabled. To be recognized as a product-preinstalled app it must also be listed in `projects/APPLaunch/APPLaunch/preinstalled-desktop-apps.tsv`.

---

## 7. Resources, Paths, and Configuration

| Resource | Development path | Access method |
| --- | --- | --- |
| Images | `projects/APPLaunch/APPLaunch/share/images/` | `launcher_platform::path("xxx.png")` / `path_c(...)` |
| Audio | `.../share/audio/` | `launcher_platform::path(...)` + `cp0_signal_audio_api` |
| Fonts | `.../share/font/` | `launcher_fonts().get(...)` (`main/ui/ui.h`; wraps `cp0_fonts()`) |
| External binaries | `.../bin/` | the `.desktop` `Exec` |
| App descriptors | `.../applications/*.desktop` | scanned automatically |
| Bundled libraries | `.../lib/` | handle `LD_LIBRARY_PATH` / rpath yourself |

- The device resource root is fixed at `/usr/share/APPLaunch` (`kAppRoot` in `ext_components/cp0_lvgl/src/cp0/cp0_lvgl_filesystem.cpp`); on SDL2 the root is inferred from the executable directory by `ext_components/cp0_lvgl/src/sdl/sdl_lvgl_filesystem.cpp` (default `./APPLaunch/share/images`).
- **Filename letter case must match exactly** (Linux).
- Settings persistence: `cp0_signal_config_api` (`GetInt`/`SetInt`/`GetStr`/`SetStr`/`Save`), backed by `ext_components/cp0_lvgl/src/cp0/cp0_lvgl_config.cpp`.

---

## 8. Code Style and Hard Rules

**.clang-format** (Google-derived, key effective settings): 4-space indent, `ColumnLimit: 120`, braces on a **new line for functions and class/struct**, same-line braces for `if`/`for`, `case` aligned with `switch`, left-aligned pointers/references `type *name`, `AllowShortFunctionsOnASingleLine: false`.

**Stable conventions in the actual code**:

- **C++ files mix `.hpp`/`.cpp` with `.h`**: prefer `.hpp` for new code (`page_app/`, `model/`, `settings/` all use `.hpp`); historic files such as `launch.h`, `app_registry.h`, `desktop_entry.h`, `ui.h` keep `.h`. **Follow the local directory's style.**
- New files carry an SPDX header:
  ```cpp
  /*
   * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
   *
   * SPDX-License-Identifier: MIT
   */
  ```
- **Logging uses `SLOG*`** (`SLOGI`/`SLOGE` from `sample_log.h`), **not spdlog** (spdlog is only used by side projects such as LaunchWizard/Keyboard-Guide).
- **`enum class` conversions use `CP0_ENUM_CAST`**: `#include "cp0_enum_cast.h"`, then `CP0_ENUM_CAST(Target, value)` or `CP0_ENUM_CAST_INT/SIZE_T/UINT8/...`. Do not add a project-local helper that merely wraps one of these casts; do not use them for pointer casts or for converting unvalidated external integers into enums. See [`projects/APPLaunch/AGENTS.md`](projects/APPLaunch/AGENTS.md).
- **Put new testable logic in `main/ui/model/`** (or `ui/settings/`): pure logic with no LVGL dependency is what makes unit tests possible outside the UI.
- **Do not reflow whole files**: format only the lines you changed; a large formatting sweep makes the diff unreviewable.
- **Worker-thread callbacks must marshal back to the LVGL thread** (callbacks of `cp0_signal_*` may run on worker threads).
- **All hardware/file/process/config access** goes through `cp0_signal_*` or `cp0_file_*` wrappers. Do not bypass the HAL with direct `open()`/`fork()`/`system()`.

---

## 9. Tests

| Scope | Command | Size (driven by that runner) | CI |
| --- | --- | --- | --- |
| APPLaunch | `sh projects/APPLaunch/tests/run_tests.sh` | 57 `.cpp` test sources + 29 Python tests | ✅ run |
| APPLaunch (LVGL UI) | `bash projects/APPLaunch/tests/low_battery_ui/run_tests.sh` | 2 `.cpp` test files + shared weak-stub helper (device + SDL keyboard backend runs; needs an LVGL build; CI passes `LVGL_ROOT`) | ✅ run |
| cp0_lvgl | `sh ext_components/cp0_lvgl/tests/run_tests.sh` | 88 `.cpp` + 12 `.c` test sources | ✅ run |
| cp0_lvgl (Bluetooth, on-device) | `run_bluetooth_reset_test.sh`, `build_bluetooth_backend_smoke.sh` | 2 `.cpp` (need real hardware) | ❌ |
| ZClaw | `sh projects/ZClaw/tests/run_tests.sh` | 37 | ❌ |
| LaunchWizard | `cmake --preset dev && ctest --preset dev` | 10 | ❌ |
| CardputerZero-Emulator | `cmake -S projects/CardputerZero-Emulator -B build/emulator -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON && cmake --build build/emulator && ctest --test-dir build/emulator --output-on-failure --no-tests=error` | 6 CTest cases | ✅ macOS/Linux (`emulator-build.yml`) |
| Repo-root `tests/` | — | **empty directory, not an entry point** | — |

The `APPLaunch` row counts files driven by `run_tests.sh`: 57 `.cpp` (including `low_battery_flow`, the four UI subdirectory tests and the source-contract compilations) plus all 29 `.py` tests (28 source contracts + the behavior `ui_lock.py` wrapper test). On-disk `projects/APPLaunch/tests/` holds 59 `.cpp` test files (+ the `low_battery_ui/platform_stubs.cpp` harness helper) + 29 `.py`; only `low_battery_ui/test_low_battery_ui.cpp` and `low_battery_ui/test_ui_lock_handover.cpp` are driven by their own runner. `ext_components/cp0_lvgl/tests/` holds 90 `.cpp` + 12 `.c`; `run_tests.sh` drives 88 `.cpp` + 12 `.c`, while the remaining two `.cpp` (`bluetooth_backend_smoke.cpp`, `test_bluetooth_reset.cpp`) are hardware-only. The CI `unit-tests` job runs all three suites (`run_tests.sh` for APPLaunch and cp0_lvgl, plus `bash low_battery_ui/run_tests.sh`). `low_battery_ui/run_tests.sh` is a bash script (`#!/usr/bin/env bash`, arrays and `[[`): run it with `bash` or directly, **not** `sh`; it honours `LVGL_ROOT`.

Page UI lock / C2 / C3 / C4 coverage: `tests/test_ui_lock.cpp`, `tests/test_launcher_ui_lock.cpp`, `tests/test_launcher_ui_lock_waiter.cpp`, `tests/test_launcher_ui_lock_path.cpp` (C6 path resolution/recovery + C9 status; all C++ lock tests compiled with `-pthread`), `tests/test_ui_lock_ownership.py`, `tests/test_ui_lock_wrapper.py` (C7 wrapper: path/status/hold/run/CLOEXEC/inode replacement, plus termination-signal forwarding (SIGINT/SIGTERM/SIGHUP/SIGQUIT) with the token held until child exit, 8 cases), `tests/test_external_framebuffer_ownership.py`, `tests/test_runner_refresh_contract.py`, `tests/test_startup_sound_handoff_contract.py` (C4 P2 startup sound worker handoff), `tests/test_lockscreen_contract.py`, `tests/test_lockscreen_state_model.cpp`, `tests/test_screensaver_model.cpp`, `tests/test_launcher_media_controls.cpp`, and the LVGL `tests/low_battery_ui/test_ui_lock_handover.cpp` C3 cases (same runner as `test_low_battery_ui.cpp`). C7 packaging coverage is `test_page_ui_lock_wrapper_is_installed_in_applaunch_package` in `tests/test_preinstalled_app_packaging.py` (APPLaunch `.deb` installs `/usr/share/APPLaunch/bin/ui_lock.py` mode 0755, APPLaunch package only). C8 probe/parser/lifecycle coverage is `ext_components/cp0_lvgl/tests/test_process_check_lock.cpp` (driven by the cp0_lvgl runner).

**Key insight**: `projects/APPLaunch/tests/` contains **28 Python "source contract" tests** plus the `ui_lock.py` behavior wrapper test (29 `.py` files total) that `read_text()` the `.cpp`/`.h` sources directly and assert on **textual structure, call ordering, and specific strings**. Therefore:

- changing UI source code can break a test **without a single compile error**;
- before refactoring, `grep projects/APPLaunch/tests/` for assertions covering the code you are about to touch;
- pattern for a new test: write `tests/test_xxx.cpp`, then append a `g++ -std=c++17 -Wall -Wextra -Werror ... -o ... && ./...` block to `run_tests.sh` (add `-pthread` if the test links `launcher_ui_lock.cpp`).

---

## 10. Common Pitfalls (most likely first)

### 10.1 Repository state changes; config/CI are branch-dependent

**This is pitfall number one**: the repo has many parallel branches and the same checkout can be switched away within minutes.

**Do this before starting**: `git branch --show-current && git status --short`.

Known **branch-dependent points** (never treat these as fixed facts):

- **Whether CI publishes prereleases automatically**, and which workflow files exist, vary by branch.
- **Whether `.workbuddy/` is git-ignored** varies by branch (some branches lack that line).

### 10.2 Semantic traps

- **`switch_right()` selects the previous item**: `UILaunchPage::switch_right` (`ui/ui_launch_page.cpp`) moves cards visually right and selects the **previous** entry, triggered by **←**; `switch_left()` is the one that advances. This is the easiest thing to get backwards when editing carousel navigation.
- **`page_app.h` is a build artifact**: hand edits are overwritten by the next `scons` run, and it must not be committed.
- **A `page_app/*.cpp` missing `#define APP_PAGE_IMPLEMENTATION_UNIT`** pulls in conflicting headers.
- **There is no `ui_app_page.hpp` in `main/ui/`**: the page base classes live in `ext_components/cp0_lvgl/include/`.
- **`ui_app_setup.hpp` does not exist**: the settings page is `UISettingTreePage` in `main/ui/settings/settings_page.cpp`.
- **LoRa moved out of this repo; the feature still exists**: the in-repo LoRa/Mesh pages, the cp0 LoRa service and `ext_components/RadioLib` were removed. LoRa now ships as the standalone `.desktop` apps `CardputerZero/Cap-LoRa-1262` and `CardputerZero/Cap-LoRa-1262-GPS`, which build RadioLib themselves. **Do not delete** the references that support those apps: `"lora"`/`"gps"` in `kBuiltInAppOrder` and `cap-lora-1262*.desktop` in `kManagedDesktopFilenames` (`main/ui/app_display_order.cpp`), the `cap-lora-1262*` package rows in `main/ui/settings/settings_software_model.cpp` and `scripts/debian_packager.py`, the RadioLib entry in the About license list (`main/ui/settings/settings_about_help_model.cpp`), and the tests that assert them.

### 10.3 Untracked leftover directories — do not `git add`

`git status` will always show these two untracked directories:

- `projects/FactoryTest/` (containing `main_FactoryTest/`, whose `.git` points into `.git/modules/...`)
- `projects/LaunchWizard/main_Keyboard_Guide/`

Both are **leftover clones of removed submodules** and are not part of the current build. If you need Keyboard-Guide, initialize the official path `projects/Keyboard-Guide/main_Keyboard-Guide` (currently an empty directory).

Likewise, submodule pointers (`M SDK`, `M projects/AppStore`, etc.) are often left unstaged as "new commits" — **do not commit them casually**.

### 10.4 Build / environment

- Running `scons` from the repo root → fails.
- Switching profiles without `distclean` → compiled with the wrong config.
- Changing resources without rebuilding → `dist/` still holds the old ones.
- Missing `CONFIG_REPO_AUTOMATION=y` → CI/automation hangs on `input()`.
- A trailing newline in `sdk_version.txt` → malformed sysroot path.
- Changing a third-party pin without deleting `SDK/github_source/<repo>` → the old sources are still used.
- `bbear` does not exist (use `bear`).
- Cross-compiling without `aarch64-linux-gnu-g++`.
- `scripts/create_settings_ui_worker.sh` is a **dead script** (the template `projects/ui_test` it copies was removed).

### 10.5 Known outdated documentation

| Location | Problem |
| --- | --- |
| `docs/launcher工程详细说明/12-*` and the en/ja versions | The `BUILTIN_APPS[]` sample is outdated (actual: Settings/Store/CLI/Python/SSH/IP Panel/Calculator/Snake/Tank); the referenced `ui_app_setup.hpp`, `main/ui/ui_app_page.hpp`, and old `page_app.h` paths do not exist |
| Several guides | Hardcoded absolute paths such as `/home/nihao/w2T/...` and `/home/pi/launcher` |
| `docs/.../08-build-and-compilation-guide.md` | Still says `static_lib_v0.0.6` (actual: `v0.0.7`); some FLAGS descriptions do not match the real `config_tmp.mk` |
| `docs/.../09-packaging-deployment-and-systemd.md` | Claims packaging prefers the source tree (it actually uses `dist/APPLaunch`); says nothing about the updater systemd unit / polkit / `/usr/libexec/applaunch-updater` |
| `docs/launcher-project-guide-ja/` parts 02/04/05/12 | **Pre-refactor versions** (they reference `ui_init()`, `LauncherFonts`, `make_photo`, etc., which no longer exist); the 02/04/06/10/11/12 runner/page-UI-lock/wrapper/diagnostics sections were refreshed for C2–C9 and C4 P2, but the rest remains old — do not use them as implementation references |
| `docs/current-implementation-and-components.md` | Still treats FactoryTest as an existing submodule; the `source-audit/README.md` link is broken |
| `docs/settings_ui_integration_task_assignment.md` | Outdated historical task sheet (references the deleted `docs/settings_ui_tasks/` and `projects/ui_test`) → **do not link to it** |
| `projects/APPLaunch/AGENTS.md` | Its `bbear` command cannot run on this machine |

---

## 11. Documentation Map

`docs/` contains **three parallel 13-part sets (zh/en/ja)** whose numbering maps 1:1.
⚠️ **The Chinese set uses Chinese filenames; the English and Japanese sets use English filenames** (they are not identically named):

| No. | Chinese file (`docs/launcher工程详细说明/`) | EN/JA file (`docs/launcher-project-guide{,-ja}/`) | Topic |
| --- | --- | --- | --- |
| 00 | `00-总览与阅读路线.md` | `00-overview-and-reading-path.md` | Positioning, reading order, terminology |
| 01 | `01-工程目录与模块职责.md` | `01-project-layout-and-module-responsibilities.md` | Directories, module dependencies, code style |
| 02 | `02-运行框架与启动流程.md` | `02-runtime-framework-and-boot-flow.md` | `main()` → `cp0_lvgl_run()` → first frame |
| 03 | `03-UI框架与首页轮播.md` | `03-ui-framework-and-home-carousel.md` | `UILaunchPage`, slots, switching/recentering |
| 04 | `04-应用模型与启动机制.md` | `04-application-model-and-launch-mechanism.md` | `app` model, launch paths, `.desktop` |
| 05 | `05-内置页面框架.md` | `05-built-in-page-framework.md` | `AppPage`, lifecycle, adding a page |
| 06 | `06-资源与配置系统.md` | `06-resources-and-configuration.md` | Resource tree, path resolution, config keys |
| 07 | `07-输入系统与按键映射.md` | `07-input-system-and-key-mapping.md` | Keyboard thread, evdev→LVGL, F/X/Z/C |
| 08 | `08-构建与编译指南.md` | `08-build-and-compilation-guide.md` | Build matrix, environment variables, common errors |
| 09 | `09-打包部署与systemd.md` | `09-packaging-deployment-and-systemd.md` | `.deb`, systemd, `scons push` |
| 10 | `10-扩展开发指南.md` | `10-extension-development-guide.md` | Adding pages/apps/resources/toggles |
| 11 | `11-调试与故障排查.md` | `11-debugging-and-troubleshooting.md` | Blank screen / resources / input / external apps |
| 12 | `12-常用修改入口速查.md` | `12-common-modification-entry-points.md` | Change→file→verification tables |

```
docs/launcher工程详细说明/        # Chinese (Chinese filenames) — first choice, closest to the code today
docs/launcher-project-guide/     # English — second choice; part 12 is a condensed table
docs/launcher-project-guide-ja/  # Japanese — parts 02/04/05/12 are old; do not use as implementation references
docs/launcher工程详细说明.md / launcher-project-guide.md / launcher-project-guide-ja.md  # three index pages
```

**All three guide sets were batch-snapshotted on 2026-09-23**; the code has kept refactoring since (settings pages migrated, `launcher_platform::path()` replacing the old API). Their 02/04/06/10/11/12 runner, page-UI-lock, wrapper and diagnostics sections were refreshed for C2–C9 and C4 P2, but the rest remains a snapshot. **Treat them as architecture tours, not API references.**

**Topical docs** (newer than the guides and mostly kept in sync with the code):

| File | Content |
| --- | --- |
| `docs/cp0_lvgl.md` / `.en.md` / `.ja.md` | ★ Complete `cp0_signal_*` usage, arguments, return formats, threading rules (required reading before touching the platform layer) |
| `docs/cpos-config.md` | Board hardware config (`/usr/share/APPLaunch/etc/cpos.conf`): flat dotted keys and defaults for input, framebuffer, backlight, ExtPort 5V; lazy-loaded once, never written back |
| `docs/current-implementation-and-components.md` | Implementation snapshot + component/dependency inventory |
| `docs/OPEN_SOURCE_COMPONENTS.md` + repo-root `LICENSES/` | Third-party components and license registration |
| `docs/automation-rpc.md` | Local automation RPC (key injection, screenshots) |
| `docs/adb-*.md` (4 files) | ADB debugging / shell / capabilities / hotplug |
| `docs/APPLaunch-App-打包指南.md` / `-ja.md` | App packaging (external apps as `.deb`) |
| `docs/file-transfer-performance.md` | File transfer performance |
| `docs/macos-docker-build.md` / `-ja.md` | macOS + Docker builds |

---

## 12. Task Routing Table

| I want to… | Read first | Then work on |
| --- | --- | --- |
| Get it running on the host | `README_ZH.md` build section + §2 of this file | `projects/APPLaunch` with `linux_x86_sdl2_config_defaults.mk` |
| Produce device/release artifacts | §4.4 of this file + `docs/.../09-*.md` (mind the outdated parts) | `scripts/build_cardputerzero_release_local.sh` → `scripts/debian_packager.py` |
| Add a home-screen app (built-in page) | §6.2 of this file + `docs/.../10-extension-development-guide.md` | `main/ui/page_app/` + `builtin_app_registry.cpp` |
| Add an external app (`.desktop`) | §6.3 of this file | `projects/APPLaunch/APPLaunch/applications/` |
| Change the carousel / home UI | `docs/.../03-ui-framework-and-home-carousel.md` | `main/ui/ui_launch_page*.cpp`, `animation/` |
| Change the settings page | §5.3 of this file, "Settings menu structure" | `main/ui/settings/` |
| Change keys/input | `docs/.../07-input-system-and-key-mapping.md` | `main/ui/ui_launch_page_input.cpp`, `model/global_hint_policy.cpp` |
| Change board hardware defaults / `cpos.conf` (keyboard, framebuffer, backlight, ExtPort 5V) | `docs/cpos-config.md` | `ext_components/cp0_lvgl/include/cp0_cpos_defaults.h`, `src/cp0_cpos_config.*`, `src/cp0/cp0_lvgl_settings.cpp` |
| Change platform capabilities (audio/network/process/config…) | `ext_components/cp0_lvgl/AGENTS.md` + `docs/cp0_lvgl.md` | `ext_components/cp0_lvgl/`, syncing the trilingual docs + contracts + tests |
| Change the camera | `docs/current-implementation-and-components.md` | `projects/CameraApp/` (note `main_CameraApp/` is a submodule) |
| Change the emulator | `projects/CardputerZero-Emulator/` | CMake, not SCons |
| Debug a blank screen / boot failure | `docs/.../11-debugging-and-troubleshooting.md` | `journalctl --user -u APPLaunch.service -f` |
| Debug an external app that never returns | §6.1 of this file + `tests/test_external_framebuffer_ownership.py` | `main/ui/launch.cpp` (C1 yield/reclaim around `ExecBlocking`; explicit launch still calls `ui_screensaver_set_foreground(0/1)`) |
| Change the page UI lock / screen token / external-app screen hand-off | §6.1 + the "UI lock" row in §5.3 + `examples/ui-lock-demo/README.md` (local, gitignored demo) | `projects/APPLaunch/main/ui/launcher_ui_lock.{hpp,cpp}` (`default_lock_path()`, C2 waiter + `set_wake_callback`, C9 `Status`/logs), `scripts/ui_lock.py` / device `/usr/share/APPLaunch/bin/ui_lock.py` (C7 external writer wrapper, `path`/`status`/`hold`/`run`; forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT to the child process group, 5 s grace, releases only after child exit), `main/src/main.cpp` hooks, `main/ui/ui_screensaver.{h,cpp}` C3 handover, `main/ui/launch.cpp`; keep `cp0_lvgl` free of UI-lock code; tests: `test_launcher_ui_lock_path.cpp`, `test_ui_lock_wrapper.py` (8 cases), `test_preinstalled_app_packaging.py` |
| Change the runner's deferred full repaint (C4) | §5.1/§6.1 + `docs/cp0_lvgl.{md,en,ja}.md` runner section | `ext_components/cp0_lvgl/src/cp0_lvgl_app_runner.cpp` (`first_frame`, `pending_full_repaint`, `request_full_repaint`), pinned by `tests/test_runner_refresh_contract.py`; never re-add sync `lv_refr_now()` outside the first frame. C4 P2 app-side handoff (startup sound worker→LVGL) pinned by `tests/test_startup_sound_handoff_contract.py`; check deep-sleep wake on the device when changing this path (see §5.1) |
| Launcher stops drawing / ignores keys for no visible reason | §6.1 (page UI lock); on device resolve the path with `python3 /usr/share/APPLaunch/bin/ui_lock.py path` (repo checkout: `python3 scripts/ui_lock.py path`; device path: `/run/user/1000/M5CardputerZero-APPLaunch_fcntl.lock`), run `python3 /usr/share/APPLaunch/bin/ui_lock.py status` (0 unlocked / 1 locked + initial busy holder pid) or `lsof`/`fuser` on that path, and look for `[UI_LOCK] page UI lock held by another program (<path>, holder pid=<pid|unknown>), UI paused` / `released, UI resumed after N ms` / `external process owns the screen; launcher state preserved` in the log. An observed-busy holder auto-resumes via C2; a hidden holder taken while the launcher was idle/deep asleep is not observed and needs a key or `cp0_lvgl_wake()`. A transient `locked` with holder pid = APPLaunch is the launcher's own per-frame token, not a takeover; in deep sleep/idle it is unlocked | `projects/APPLaunch/main/ui/launcher_ui_lock.cpp`, `main/ui/ui_screensaver.cpp`, `scripts/ui_lock.py` / `/usr/share/APPLaunch/bin/ui_lock.py` |
| Diagnose whether any lock file (flock or POSIX record lock) is held | §6.1 C8 + `docs/cp0_lvgl.{md,en,ja}.md` process section | `ext_components/cp0_lvgl/src/cp0/cp0_lock_probe.{hpp,cpp}` (`probe_lock`, `parse_proc_locks_entry`, `find_proc_lock_holder_pid`), `cp0_process_lifecycle::check_lock`, `cp0_signal_process_api({"CheckLock", path})`, `scripts/ui_lock.py status` (device: `/usr/share/APPLaunch/bin/ui_lock.py status`); `cp0_process_check_lock(path, NULL)` allowed; native Windows SDL2 → `-1`, CMake emulator Win32/web HAL stubs → `0`; tests: `ext_components/cp0_lvgl/tests/test_process_check_lock.cpp` |
| Run/hand the screen to an external program without a launcher restart | `examples/ui-lock-demo/README.md` (local, gitignored demo) + §6.1 | `python3 /usr/share/APPLaunch/bin/ui_lock.py run -- <command>` on device (`scripts/ui_lock.py` in a checkout; recommended for scripts; CLOEXEC + inode verification; forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT to the child process group, 5 s grace, releases only after child exit) or `hold`/`status`; `examples/ui-lock-demo/` (`build.sh` with `-pthread`, uses `default_lock_path()`, `--inject-wake-key` opt-in only) |

---

## 13. Collaboration and Commits

- **Commit messages**: Conventional Commits — `type(scope): one-line summary`, with type ∈ `feat|fix|chore|refactor|docs|ci|test|perf|style`; details go in the body as `-` bullets. Examples (from `git log`): `fix(audio): stop the saved-volume restore when audio tears down`, `feat(launchwizard): expand the root filesystem on first boot`.
- **Branches**: prefixes `fix/`, `feat/`, `feature/`, `refactor/`, `ci/`, `codex/`; PRs land on `master` via merge commits; release tags are `launcher-vX.Y.Z`.
- **There is no CONTRIBUTING file, no PR template, and no issue template.**
- **Licensing**: the root [`LICENSE`](LICENSE) is MIT (M5Stack code). [`LICENSES/`](LICENSES/) holds verbatim third-party texts plus provenance and **does not relicense this repo**.
  New third-party components must be registered following [`docs/OPEN_SOURCE_COMPONENTS.md`](docs/OPEN_SOURCE_COMPONENTS.md): the verbatim text in `LICENSES/` + a provenance row in `LICENSES/README.md` + a row in `OPEN_SOURCE_COMPONENTS.md` (plus `ext_components/THIRD_PARTY_NOTICES.md` if the component lives under `ext_components/`).
- **Never commit**: `build/`, `dist/`, `compile_commands.json`, `.workbuddy/`, or the leftover directories from §10.3.
- **Multi-agent / shared working tree**:
  1. run `git status --short` before touching anything;
  2. **never `git add -A`** — stage only the files you changed;
  3. **do not switch or reorder branches**, do not `git stash` other people's changes, do not `git checkout -- .`;
  4. if you find changes you do not recognize, stop and ask — do not overwrite them.

### Commit boundaries (submodules)

`SDK`, `projects/AppStore`, `projects/Calculator`, `projects/CameraApp/main_CameraApp`, `projects/Keyboard-Guide/main_Keyboard-Guide`, and `projects/CardputerZero-Emulator/lib/lvgl` are **git submodules**:

- changes inside them must be committed to **their own upstream repositories**; `git add` in the parent repo only records a gitlink;
- an `M <submodule>` entry here usually just means "pointer drift" and does not indicate a substantive change;
- `projects/Keyboard-Guide/main_Keyboard-Guide` may be empty in the current checkout (uninitialized); run `git submodule update --init` if you need it.

### How `ext_components` is consumed

- Among `ext_components`, APPLaunch **depends directly only on `cp0_lvgl`**. The base `REQUIREMENTS` list in `main/SConstruct` is `cp0_lvgl`, `eventpp`, `anyany`, `utilities`, `lvgl_component`, `freetype`, `pthread` — the latter six are SDK or system libraries, not `ext_components`. `cp0_lvgl` requires `ANYANY_ENABLED` and selects `ANYANY_SRC_ENABLED` for its runtime KV database (`src/cp0_cpos_kv.{h,cpp}`), so consumers link `anyany`. `Miniaudio` is pulled in transitively by `cp0_lvgl` via `CONFIG_CP0_LVGL_INIT_AUDIO`.
- `SmoothUI` / `Spdlog` are used only by Keyboard-Guide; `bluectl` / `nmtui` are currently **enabled by no project** (do not treat them as default dependencies); `Sigslot` is never `#include`d and serves only as an OR-gate in cp0_lvgl; `eventpp` is an SDK component and a global dependency.
- The cache of upstream-fetched components **does not validate versions**; after changing a pin you must delete `SDK/github_source/<repo>`.

---

## 14. Pre-Delivery Checklist

Before handing off, confirm each of the following:

- [ ] `git status --short` lists only files I intended to change (no `build/`, `dist/`, leftover directories, or submodule drift)
- [ ] `sh projects/APPLaunch/tests/run_tests.sh` passes (if APPLaunch was touched)
- [ ] `sh ext_components/cp0_lvgl/tests/run_tests.sh` passes (if the platform layer was touched)
- [ ] The SDL2 build passes: `cd projects/APPLaunch && CONFIG_DEFAULT_FILE=linux_x86_sdl2_config_defaults.mk scons -j$(nproc)`
- [ ] New UI text is at least 12px (a LaunchWizard hard rule; applies elsewhere too on a 320×170 screen)
- [ ] New/modified files carry an SPDX header
- [ ] If a `cp0_signal_*` signature or return format changed: trilingual docs + `*_contract.*` + C wrappers + all call sites + tests are all updated
- [ ] If resources changed: rebuilt, and `dist/APPLaunch/` actually contains the new files
- [ ] If the page UI lock / external-app hand-off changed: external apps still do not use the page UI lock; `launch_Exec` yields around `ExecBlocking` and still clears/restarts the lock screen via `ui_screensaver_set_foreground(0/1)`; page-lock takeover uses `ui_screensaver_external_handover_begin/end` (C3); the C2 waiter stays a blocking `flock()` (no polling) wired to `cp0_lvgl_wake()`; `cp0_lvgl` still has no UI lock / screen token; runner refresh never calls sync `lv_refr_now()` outside the first frame / `lv_timer_handler()` (check `tests/test_runner_refresh_contract.py`); the default lock path still resolves `$XDG_RUNTIME_DIR` → `/run/user/<euid>` → legacy `/tmp` fallback (C6), `ui_lock.py` (`scripts/ui_lock.py`; device package `/usr/share/APPLaunch/bin/ui_lock.py`, mode 0755, APPLaunch `.deb` only) stays CLOEXEC/inode-verifying and forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT with a 5 s grace, releasing the token only after the child exits (C7; `test_preinstalled_app_packaging.py` checks packaging); `CheckLock` still delegates to `cp0_lock_probe` (C8; `cp0_process_check_lock(path, NULL)` allowed, native Windows SDL2 returns `-1`, only CMake emulator Win32/web HAL stubs return `0`); C9 logs/`status()` stay accurate (holder PID is the initial busy transition and is kept across a chained holder); do not overclaim C4/C5 (C4 worker publishes atomics only; C5 callbacks must stay short and the known-blocking list is non-exhaustive; no multi-runner support / DRM async-flush support)
- [ ] If the local, gitignored `examples/ui-lock-demo` changed: `./build.sh` (cross, default) produces an aarch64 binary and `./build.sh --native` compiles; default run does not inject keys (`--inject-wake-key` is opt-in); README/log strings match the current `[UI_LOCK]` messages, `default_lock_path()` output and the historical-screenshot note
- [ ] The commit message follows Conventional Commits, and no one else's changes were swept into the commit
