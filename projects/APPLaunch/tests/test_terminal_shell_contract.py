# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "main/ui/page_app/ui_app_st_session.cpp").read_text(encoding="utf-8")
MODEL = (ROOT / "main/ui/model/terminal_shell.cpp").read_text(encoding="utf-8")

start = SOURCE.index("void UISTPage::start_shell(")
end = SOURCE.index("\nvoid UISTPage::stop_pty(", start)
body = SOURCE[start:end]

assert '#include "../model/terminal_shell.hpp"' in SOURCE
assert "hide_help();" in body
assert "terminal_shell_launch()" in body
assert 'start_command(launch.executable, launch.arguments, "CLI"' in body
assert "cli: failed to open PTY" in body
assert '"bash"' not in body
assert "bashrc" not in body
assert "/etc/passwd" in MODEL
assert "cd ~ || exit 1" in MODEL
assert 'if [ -r "$passwd_file" ]' in MODEL
assert 'exec "$shell" -i' in MODEL
assert "shopt -s execfail" in MODEL
assert 'export SHELL="$shell"' in MODEL
assert "export SHELL=/bin/bash" in MODEL
assert ('if [ -n "$shell" ] && { [ ! -f "$shell" ] || [ ! -x "$shell" ]; }; then\n    shell=\nfi') in MODEL
assert "if [ -r ~/.bashrc ]" in MODEL
assert "exec bash --rcfile ~/.bashrc -i" in MODEL
assert "exec bash -i" in MODEL
assert "SHELL:-" not in MODEL


if __name__ == "__main__":
    pass
