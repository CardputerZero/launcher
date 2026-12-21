# ZClaw Configuration and Integration Notes

This document records the build and runtime assumptions in the current project implementation.

## Build entry point

Run SCons from `projects/ZClaw`:

```sh
cd projects/ZClaw
scons -j8
```

On an x86_64 host, `SConstruct` selects `linux_x86_sdl2_config_defaults.mk` when `CONFIG_DEFAULT_FILE` is not set. Set a configuration explicitly when targeting another environment:

```sh
CONFIG_DEFAULT_FILE=linux_x86_sdl2_config_defaults.mk scons -j8
CONFIG_DEFAULT_FILE=linux_x86_cross_cp0_config_defaults.mk scons -j8
CONFIG_DEFAULT_FILE=mac_cross_cp0_config_defaults.mk scons -j8
```

Setting the environment variable `CardputerZero=y` forces `linux_x86_cross_cp0_config_defaults.mk`.

## Configuration profiles

| File | Intended use | Display/input backend | Filesystem root |
| --- | --- | --- | --- |
| `linux_x86_sdl2_config_defaults.mk` | Local x86_64 development | SDL2 | `./` |
| `linux_x86_cross_cp0_config_defaults.mk` | Linux x86_64 to AArch64 device | Linux framebuffer and evdev | `/usr/share/APPLaunch/` |
| `mac_cross_cp0_config_defaults.mk` | macOS to AArch64 Linux | Linux framebuffer and evdev | `/usr/share/APPLaunch/` |
| `config_defaults.mk` | Legacy/base profile | No display or input driver selected explicitly | `/usr/share/APPLaunch/` |

The cross profiles use an AArch64 GNU/Linux toolchain. The macOS profile expects an `aarch64-linux-gnu-` compatible prefix. Cross builds also derive a sysroot from `ext_components/cp0_lvgl/sdk_version.txt` and the matching SDK static-library package.

All profiles enable LVGL 9.5, POSIX filesystem support, FreeType, image/vector support, cp0_lvgl, Sigslot, and eventpp. The SDL2 and cross profiles additionally enable pthreads; the device cross profiles also enable NEON software drawing.

`config_defaults.mk` is not a complete runnable target by itself unless another
configuration layer selects a display and input backend.

## Kconfig scope

`main/Kconfig` currently exposes three independent compile-target flags:

- `COMPILE_FOR_WEB`
- `COMPILE_FOR_WIN32`
- `COMPILE_FOR_LINUX`

All three default to disabled. The current ZClaw source does not branch on these symbols; the selected LVGL configuration profile determines the active platform backend.

## Dependencies and generated assets

`main/SConstruct` uses the SDK's lhv component with OpenSSL support. Runtime HTTP, HTTPS, and WebSocket communication therefore depends on lhv and the linked `ssl` and `crypto` libraries.

HTTP requests use lhv's `sendAsync` event-loop API. WebSocket messages and
approval decisions are callback-driven; blocking setup and process stages run
on lhv's global asynchronous worker pool rather than a ZClaw-owned thread pool.

The project stages static files into `build/static/APPLaunch` before linking:

- ZClaw images come from `projects/ZClaw/APPLaunch`.
- `AlibabaPuHuiTi-3-55-Regular.ttf` is copied from the main APPLaunch project.
- The staged `APPLaunch` tree is registered as a project static-file payload.

The SDL build initializes resource paths relative to the executable directory. Device profiles resolve assets through the configured `/usr/share/APPLaunch/` POSIX filesystem root.

## Runtime integration

ZClaw is a local UI client and service bootstrapper, not an embedded ZeroClaw implementation. Quickstart performs these operations through the managed CLI at `~/.zeroclaw/bin/zeroclaw`:

1. Download the AArch64 GNU/Linux ZeroClaw `v0.9.1` gnu archive (SHA-256 verified) when the managed executable is absent, older than `0.9.1`, or its `--version` output is unrecognized. An existing executable reporting `0.9.1` is reused; a newer reported version is refused without replacing it or touching the service/configuration.
2. Stop any running ZeroClaw user service with `zeroclaw service stop` before touching configuration, so the CLI does not coordinate with an older daemon or race a live daemon reload.
3. Run `zeroclaw config migrate` to upgrade a schema V3 `config.toml` to schema V4. The command is idempotent; the first upgrade leaves owner-only `config.toml.backup` and `config.toml.v3.backup` copies that may still contain removed configuration or secrets.
4. Set the local gateway host, port, pairing requirement, timeouts, six-digit numeric pairing-code policy, and the selected model provider and API credentials.
5. Ensure the selected agent exists and references that provider.
6. Run `zeroclaw service install` and `zeroclaw service start`; this also refreshes an older systemd user unit with the current template.
7. Generate a new gateway pairing code with `zeroclaw gateway get-paircode --new --json` and exchange it for a bearer token.

The UI assumes the default gateway is reachable at `127.0.0.1:42617`. Pairing posts the `X-Pairing-Code` value to `/pair`; ZClaw's JSON parser accepts any pairing-code length even though it configures six-digit numeric codes. Paired chat uses `/ws/chat` with WebSocket subprotocol `zeroclaw.v1`. The gateway requires a bearer token when `gateway.require_pairing = true`; clearing the local token makes ZClaw require Quickstart or manual pairing before chatting. The `/webhook` transport still requires authentication when pairing is enabled.

## Network behavior

At startup, the UI requires at least one successful HTTPS response from its public connectivity probes. This check happens even when the configured model provider or gateway is local, so an isolated Ollama-only environment does not currently pass startup without public network access.

Important timeouts in the UI client are:

| Operation | Timeout |
| --- | --- |
| Connectivity probe | 2 seconds per endpoint |
| Pairing request | 30-second read timeout |
| Webhook chat | 180-second read timeout |
| WebSocket connect | 15 seconds |
| WebSocket chat/read loop | Up to 900 seconds |
| ZeroClaw download | 300-second read timeout |

## Persistence contract

The UI reads and writes two escaped, tab-separated files in `~/.zeroclaw`:

- `zclaw_ui.tsv` stores `webhook_url`, `agent_alias`, `webhook_secret`, `bearer_token`, and `setup_complete`.
- `zclaw_providers.tsv` stores provider alias, family, model, URI, and API key in that order.

Tabs, newlines, and backslashes are escaped when written. These formats are implementation details rather than a public interchange format; preserve field ordering and escaping if another component needs to edit them.

The first provider record is the active Setup provider. Selecting another provider family moves its existing record to the front instead of recreating it from defaults, so values survive switching away and back. A preset is created only when that family has no saved record. Both TSV files are written through a mode-`0600` temporary file, flushed, and atomically renamed over the previous file.

Because credentials are stored as plain text, packaging and diagnostic tooling must not collect these files by default.

`config.toml.backup` and `config.toml.v3.backup` are mode `0600` and owned by the user. They are created by `config migrate` without automatic cleanup and may retain old secrets or removed settings. To roll back a configuration upgraded to schema V4 for use with an older binary, copy `config.toml.v3.backup` back to `config.toml` (and replace the binary with the matching older version). Keep `~/.zeroclaw/.secret_key` with `config.toml`; without a matching key, ZeroClaw cannot decrypt stored API keys and setup or service startup fails.
