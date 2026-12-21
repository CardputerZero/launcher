# ZClaw Usage Guide

This document describes the behavior implemented by the current ZClaw UI.

## Startup requirements

ZClaw checks for public internet access before enabling the main interface. It tries several HTTPS endpoints with short timeouts. If none responds, the application shows an offline screen; press `Enter` to exit, restore networking, and launch ZClaw again.

On the first successful start, ZClaw opens the quickstart panel automatically. Quickstart is required when any of the following is true:

- `~/.zeroclaw` does not exist.
- `~/.zeroclaw/config.toml` does not exist.
- The UI has not saved a completed setup state.
- The UI has no saved bearer token.

## Quickstart

Quickstart configures a local ZeroClaw gateway and pairs the UI with it.

1. Choose a model provider.
2. Enter the required credentials or endpoint fields.
3. Select **Confirm / Quickstart**.
4. Wait while ZClaw checks the managed ZeroClaw binary, downloads or replaces it when missing, older than `v0.9.1`, or unrecognized, stops any running service, upgrades `config.toml` with `zeroclaw config migrate`, writes its configuration, installs and starts the service, creates a pairing code, and pairs automatically.

Opening the application with an existing installation does not force an
upgrade: an old binary and its configuration keep working until Quickstart is
rerun from **Settings → Setup**. During that run, a `v0.9.1` binary whose
`--version` output matches is reused; a newer installed binary is left
untouched and reported as unsupported instead of being downgraded.

The first upgrade from a schema V3 configuration leaves two owner-only (`0600`)
copies: `config.toml.backup` and `config.toml.v3.backup`. They are not removed
automatically and may contain old configuration or secrets that were removed by
the migration (or plaintext keys from hand edits); delete them once no longer
needed. A v0.8.2 binary cannot read a schema V4 configuration; restore
`config.toml.v3.backup` over `config.toml` if you need to roll back the
configuration to the old binary.

The available presets are:

| Provider | Default model | Default API URL | Required input |
| --- | --- | --- | --- |
| OpenAI | `gpt-4.1-mini` | `https://api.openai.com/v1` | API key |
| OpenRouter | `openrouter/auto` | `https://openrouter.ai/api/v1` | API key |
| Anthropic | `claude-sonnet-4` | `https://api.anthropic.com` | API key |
| Ollama | `llama3.1` | `http://127.0.0.1:11434` | None |
| DeepSeek | `deepseek-chat` | `https://api.deepseek.com` | API key |
| Custom | Empty | `https://api.example.com/v1` | API URL, API key, and model name |

For a custom provider, the API URL must begin with `http://` or `https://`. Quickstart uses the agent alias `zclaw` unless the saved UI configuration contains another alias.

Model Settings saves the selected provider and each API URL, API key, or model value as soon as the entry is confirmed with `Enter`. Confirmed values are restored the next time ZClaw starts, even if Quickstart has not been run.

Switching provider families preserves each family's saved values. Selecting a family that has been configured before restores that record; defaults are used only for a family with no saved record.

The generated ZeroClaw configuration binds the gateway to `127.0.0.1:42617`, requires pairing, uses a 180-second request timeout, allows 600 seconds for long-running requests, and sets `[gateway.pairing_code]` to six-digit numeric codes for local pairing. The UI endpoint is reset to `http://127.0.0.1:42617/webhook`. If configuration or migration fails after the service was stopped, the service stays stopped until Quickstart is retried successfully.

## Chat

- Press `Enter` from the chat view to open the message editor.
- Press `Enter` in the editor to send.
- Press `Shift+Enter` to insert a newline.
- Press `Esc` to close the editor without sending.
- Use the arrow keys, `Backspace`, and `Delete` for normal text editing.
- Use `Up` and `Down` from the chat view to scroll the conversation.

After quickstart, chat uses a WebSocket connection to the gateway at `/ws/chat`. The saved agent alias, bearer token, session ID `zclaw-ui`, and client name `ZClaw` are included in the connection. Responses may arrive as streamed chunks before the final response.

Clearing the saved bearer token does not revoke the token on the gateway and
does not leave chat usable: ZClaw asks to run Quickstart again (or pair from
Authorization) before chatting. Quickstart uses `--new` pairing codes, so
re-pairing adds another gateway token while previously issued tokens remain
valid until revoked in ZeroClaw.

## Tool approvals

When ZeroClaw requests permission to run a tool, ZClaw shows **Yes**, **Always**, and **No** choices.

- Use `Left` and `Right` to select a choice, then press `Enter`.
- Press `Y` for **Yes**.
- Press `A` for **Always**.
- Press `N`, `Esc`, or `Backspace` for **No**.
- On the built-in keyboard, `Z`, `X`, `C`, and `F` are alternate left, down, right, and up navigation keys; on an external keyboard they remain letters, so use the arrow keys.
- External keyboard input requires enabling `Settings → Keyboard → External` in the launcher first (off by default).

If no decision is made before the request timeout, ZClaw denies the request.

## Settings

Press `Tab` to open or close settings. Inside settings, use `Up` and `Down` to move, `Enter` to select or edit, and `Esc` or `Backspace` to return.

The main settings page shows:

- **Setup**: rerun quickstart.
- **Authorization**: enter a pairing code, inspect pairing state, or clear the saved local token. ZClaw configures six-digit numeric local pairing codes; five wrong attempts lock local pairing for 300 seconds. Clearing the token only removes it from this device.
- **Providers**: add, edit, or delete provider definitions.
- **Agent**: display the active agent alias.
- **Transport**: display `WS` when paired or `Webhook` when no bearer token is saved.

Provider records contain an alias, provider family, model, URI, and API key. Press `Delete` from a provider detail page to remove that record.

## Local files and secrets

ZClaw stores its state under `~/.zeroclaw`:

| Path | Purpose |
| --- | --- |
| `~/.zeroclaw/bin/zeroclaw` | Managed ZeroClaw executable |
| `~/.zeroclaw/config.toml` | ZeroClaw gateway, agent, and provider configuration |
| `~/.zeroclaw/.secret_key` | Key used by ZeroClaw with `config.toml` to encrypt stored API keys; keep it with `config.toml` |
| `~/.zeroclaw/config.toml.backup` | Previous configuration saved by the latest `config migrate` (mode `0600`) |
| `~/.zeroclaw/config.toml.v3.backup` | Schema V3 original kept on first upgrade (mode `0600`, not replaced) |
| `~/.zeroclaw/zclaw_ui.tsv` | UI endpoint, agent alias, webhook secret, bearer token, and setup state |
| `~/.zeroclaw/zclaw_providers.tsv` | Provider aliases, models, endpoints, and API keys |

The TSV files are plain text and the migration backup files can contain old secrets or plaintext keys from hand edits. Protect the home directory, avoid copying these files into logs, bug reports, or source control, and delete migration backups once they are no longer needed for rollback. Restoring or moving `config.toml` without its `.secret_key` makes ZeroClaw fail to decrypt stored API keys during setup and service startup.

The bundled installer downloads the AArch64 GNU/Linux ZeroClaw `v0.9.1` gnu archive and verifies its SHA-256. An executable at `~/.zeroclaw/bin/zeroclaw` is reused only when `zeroclaw --version` reports `0.9.1`; older or unrecognized executables are downloaded and replaced, while a newer installed version is reported as unsupported and not overwritten. The download cache (`zeroclaw.tar.gz`) is kept for reuse and replaced when its checksum no longer matches `v0.9.1`.
