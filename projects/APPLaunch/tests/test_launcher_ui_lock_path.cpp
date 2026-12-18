/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

// C6/C9 page UI lock diagnostics: default runtime lock path resolution and
// ScreenToken unavailable-recovery logging.
//
// The default lock path moves out of /tmp: $XDG_RUNTIME_DIR/<name> when it is
// an absolute writable directory, else /run/user/<euid>/<name> when writable,
// else the legacy /tmp/<name> with a one-time [UI_LOCK] warning. default_lock_path()
// reads the environment on every call (no caching); launcher_ui_lock::instance()
// resolves it once at first use. This test never relies on instance() caching
// across environment changes: it tests default_lock_path() directly and only
// calls instance() once at the end.

#include "../main/ui/launcher_ui_lock.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

using launcher_ui_lock::Acquire;
using launcher_ui_lock::ScreenToken;

namespace {

constexpr const char *kLockName = "M5CardputerZero-APPLaunch_fcntl.lock";

std::string make_temp_dir()
{
    char pattern[] = "/tmp/applaunch-ui-lock-path.XXXXXX";
    const char *dir = mkdtemp(pattern);
    assert(dir);
    return dir;
}

void remove_temp_dir(const std::string &dir)
{
    assert(rmdir(dir.c_str()) == 0);
}

bool writable_dir(const std::string &dir)
{
    struct stat info {};
    if (::stat(dir.c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) return false;
    return ::access(dir.c_str(), W_OK | X_OK) == 0;
}

std::string run_user_dir()
{
    return "/run/user/" + std::to_string(static_cast<unsigned long long>(::geteuid()));
}

std::string expected_runtime_or_legacy()
{
    const std::string runtime = run_user_dir();
    if (writable_dir(runtime)) return runtime + "/" + kLockName;
    return std::string("/tmp/") + kLockName;
}

struct EnvGuard {
    std::string name;
    bool had_value = false;
    std::string value;

    explicit EnvGuard(const char *variable) : name(variable)
    {
        const char *current = std::getenv(variable);
        if (current != nullptr) {
            had_value = true;
            value = current;
        }
    }

    ~EnvGuard()
    {
        if (had_value) {
            setenv(name.c_str(), value.c_str(), 1);
        } else {
            unsetenv(name.c_str());
        }
    }
};

void set_env(const char *name, const std::string &value)
{
    assert(setenv(name, value.c_str(), 1) == 0);
}

// Redirects the process stderr fd to a temporary file and returns its text.
// The lock module writes diagnostics with fprintf(stderr, ...).
class CapturedStderr
{
public:
    CapturedStderr()
    {
        std::fflush(stderr);
        char pattern[] = "/tmp/applaunch-ui-lock-stderr.XXXXXX";
        const int file_fd = mkstemp(pattern);
        assert(file_fd >= 0);
        path_ = pattern;
        saved_fd_ = dup(STDERR_FILENO);
        assert(saved_fd_ >= 0);
        assert(dup2(file_fd, STDERR_FILENO) == STDERR_FILENO);
        assert(close(file_fd) == 0);
    }

    ~CapturedStderr()
    {
        restore();
        if (!path_.empty()) unlink(path_.c_str());
    }

    CapturedStderr(const CapturedStderr &) = delete;
    CapturedStderr &operator=(const CapturedStderr &) = delete;

    std::string finish()
    {
        restore();
        std::ifstream input(path_, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        input.close();
        assert(unlink(path_.c_str()) == 0);
        path_.clear();
        return text;
    }

private:
    void restore()
    {
        if (saved_fd_ < 0) return;
        std::fflush(stderr);
        assert(dup2(saved_fd_, STDERR_FILENO) == STDERR_FILENO);
        assert(close(saved_fd_) == 0);
        saved_fd_ = -1;
    }

    std::string path_;
    int saved_fd_ = -1;
};

std::size_t count_occurrences(const std::string &text, const std::string &needle)
{
    std::size_t count = 0;
    std::size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

void test_xdg_runtime_dir(const std::string &dir)
{
    EnvGuard guard("XDG_RUNTIME_DIR");

    set_env("XDG_RUNTIME_DIR", dir);
    assert(launcher_ui_lock::default_lock_path() == dir + "/" + kLockName);

    // Trailing separators are normalized; the lock name is appended once.
    set_env("XDG_RUNTIME_DIR", dir + "/");
    assert(launcher_ui_lock::default_lock_path() == dir + "/" + kLockName);
    set_env("XDG_RUNTIME_DIR", dir + "///");
    assert(launcher_ui_lock::default_lock_path() == dir + "/" + kLockName);
}

void test_invalid_xdg_falls_back_to_runtime_dir(const std::string &dir)
{
    EnvGuard guard("XDG_RUNTIME_DIR");
    const std::string expected = expected_runtime_or_legacy();
    const std::string not_a_dir = dir + "/plain-file";
    {
        std::ofstream file(not_a_dir);
        assert(file.good());
    }

    // Relative, nonexistent, regular-file and empty XDG values are rejected.
    set_env("XDG_RUNTIME_DIR", "relative/runtime");
    assert(launcher_ui_lock::default_lock_path() == expected);
    set_env("XDG_RUNTIME_DIR", dir + "/missing");
    assert(launcher_ui_lock::default_lock_path() == expected);
    set_env("XDG_RUNTIME_DIR", not_a_dir);
    assert(launcher_ui_lock::default_lock_path() == expected);
    set_env("XDG_RUNTIME_DIR", "");
    assert(launcher_ui_lock::default_lock_path() == expected);

    assert(unsetenv("XDG_RUNTIME_DIR") == 0);
    assert(launcher_ui_lock::default_lock_path() == expected);

    // An existing but non-writable runtime directory is rejected too.
    if (::geteuid() != 0) {
        const std::string read_only_dir = dir + "/readonly";
        assert(mkdir(read_only_dir.c_str(), 0700) == 0);
        assert(chmod(read_only_dir.c_str(), 0555) == 0);
        set_env("XDG_RUNTIME_DIR", read_only_dir);
        assert(launcher_ui_lock::default_lock_path() == expected);
        assert(chmod(read_only_dir.c_str(), 0700) == 0);
        assert(rmdir(read_only_dir.c_str()) == 0);
    }

    assert(unlink(not_a_dir.c_str()) == 0);
}

void test_default_lock_path_is_not_cached(const std::string &first, const std::string &second)
{
    EnvGuard guard("XDG_RUNTIME_DIR");

    set_env("XDG_RUNTIME_DIR", first);
    const std::string first_path = launcher_ui_lock::default_lock_path();
    set_env("XDG_RUNTIME_DIR", second);
    const std::string second_path = launcher_ui_lock::default_lock_path();

    assert(first_path == first + "/" + kLockName);
    assert(second_path == second + "/" + kLockName);
    assert(first_path != second_path);
}

void test_legacy_fallback_warning()
{
    const std::string runtime = run_user_dir();
    if (writable_dir(runtime)) {
        // This host has a systemd user runtime directory, so the legacy /tmp
        // fallback is unreachable without changing the effective uid. The
        // fallback logic is covered by scripts/ui_lock.py's injectable resolver
        // test and by ownership contracts on the C++ warning text.
        std::printf("  runtime dir %s available: legacy fallback warning path not exercised here\n", runtime.c_str());
        return;
    }

    EnvGuard guard("XDG_RUNTIME_DIR");
    assert(unsetenv("XDG_RUNTIME_DIR") == 0);
    const std::string legacy = std::string("/tmp/") + kLockName;
    std::string text;
    {
        CapturedStderr capture;
        // The fallback warning is one-time per process, even across calls.
        assert(launcher_ui_lock::default_lock_path() == legacy);
        assert(launcher_ui_lock::default_lock_path() == legacy);
        text = capture.finish();
    }
    assert(count_occurrences(text, "[UI_LOCK]") == 1);
    assert(text.find("runtime dir unavailable") != std::string::npos);
    assert(text.find(legacy) != std::string::npos);
}

void test_screen_token_unavailable_recovery(const std::string &dir)
{
    const std::string subdir = dir + "/late";
    const std::string path = subdir + "/screen.lock";
    ScreenToken token(path);
    std::string text;
    {
        CapturedStderr capture;
        assert(token.try_acquire() == Acquire::unavailable);
        assert(!token.owns());
        assert(token.unavailable());
        // The warning is logged only once while the token stays unavailable.
        assert(token.try_acquire() == Acquire::unavailable);
        assert(token.unavailable());

        // The runtime directory appears (for example $XDG_RUNTIME_DIR is
        // created or the lock file is restored): recovery is logged once and
        // the warning state is reset.
        assert(mkdir(subdir.c_str(), 0700) == 0);
        assert(token.try_acquire() == Acquire::acquired);
        assert(token.owns());
        assert(!token.unavailable());
        token.release();

        // A later failure warns again because the recovery reset the state.
        assert(unlink(path.c_str()) == 0);
        assert(rmdir(subdir.c_str()) == 0);
        assert(token.try_acquire() == Acquire::unavailable);
        assert(!token.owns());
        assert(token.unavailable());
        text = capture.finish();
    }

    assert(count_occurrences(text, "[UI_LOCK] cannot take") == 2);
    assert(count_occurrences(text, "[UI_LOCK] page UI lock available again (") == 1);
    assert(text.find("[UI_LOCK] page UI lock available again (" + path + ")") != std::string::npos);
}

void test_screen_token_rejects_fifo(const std::string &dir)
{
    const std::string path = dir + "/fifo.lock";
    assert(mkfifo(path.c_str(), 0444) == 0);
    ScreenToken token(path);
    assert(token.try_acquire() == Acquire::unavailable);
    assert(!token.owns());
    assert(token.unavailable());
    assert(unlink(path.c_str()) == 0);
}

void test_instance_resolves_once(const std::string &dir)
{
    EnvGuard guard("XDG_RUNTIME_DIR");
    set_env("XDG_RUNTIME_DIR", dir);
    auto &lock = launcher_ui_lock::instance();
    assert(lock.path() == dir + "/" + kLockName);
    lock.shutdown();
}

} // namespace

int main()
{
    const std::string dir = make_temp_dir();
    const std::string second_dir = make_temp_dir();

    // Run the legacy /tmp fallback check first: its one-time warning is
    // consumed by the first fallback in the process, and the invalid-XDG tests
    // below may also fall back on hosts without /run/user/<euid>.
    test_legacy_fallback_warning();
    test_xdg_runtime_dir(dir);
    test_invalid_xdg_falls_back_to_runtime_dir(dir);
    test_default_lock_path_is_not_cached(dir, second_dir);
    test_screen_token_unavailable_recovery(dir);
    test_screen_token_rejects_fifo(dir);
    test_instance_resolves_once(second_dir);

    remove_temp_dir(dir);
    remove_temp_dir(second_dir);
    std::puts("test_launcher_ui_lock_path: ok");
    return 0;
}
