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

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/launcher_ui_lock.hpp"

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

#if defined(__linux__)
static bool g_block_access;
static std::string g_block_path_a;
static std::string g_block_path_b;

extern "C" int __real_access(const char *path, int mode);
extern "C" int __wrap_access(const char *path, int mode)
{
    if (g_block_access && path != nullptr &&
        (g_block_path_a == path || g_block_path_b == path)) {
        errno = EACCES;
        return -1;
    }
    return __real_access(path, mode);
}
#endif

constexpr const char *kLockName = "M5CardputerZero-APPLaunch_fcntl.lock";

std::string make_temp_dir()
{
    char pattern[] = "/tmp/applaunch-ui-lock-path.XXXXXX";
    const char *dir = mkdtemp(pattern);
    REQUIRE(dir != nullptr);
    return dir;
}

void remove_temp_dir(const std::string &dir)
{
    CHECK(rmdir(dir.c_str()) == 0);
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
    REQUIRE(setenv(name, value.c_str(), 1) == 0);
}

// Redirects the process stdout fd to a temporary file and returns its text.
// The lock module writes SLOG* diagnostics to stdout.
class CapturedLog
{
public:
    CapturedLog()
    {
        std::fflush(stdout);
        char pattern[] = "/tmp/applaunch-ui-lock-stdout.XXXXXX";
        const int file_fd = mkstemp(pattern);
        REQUIRE(file_fd >= 0);
        path_ = pattern;
        saved_fd_ = dup(STDOUT_FILENO);
        REQUIRE(saved_fd_ >= 0);
        REQUIRE(dup2(file_fd, STDOUT_FILENO) == STDOUT_FILENO);
        REQUIRE(close(file_fd) == 0);
    }

    ~CapturedLog()
    {
        restore();
        if (!path_.empty()) unlink(path_.c_str());
    }

    CapturedLog(const CapturedLog &) = delete;
    CapturedLog &operator=(const CapturedLog &) = delete;

    std::string finish()
    {
        restore();
        std::ifstream input(path_, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        input.close();
        CHECK(unlink(path_.c_str()) == 0);
        path_.clear();
        return text;
    }

private:
    void restore()
    {
        if (saved_fd_ < 0) return;
        std::fflush(stdout);
        CHECK(dup2(saved_fd_, STDOUT_FILENO) == STDOUT_FILENO);
        CHECK(close(saved_fd_) == 0);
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
    CHECK(launcher_ui_lock::default_lock_path() == dir + "/" + kLockName);

    // Trailing separators are normalized; the lock name is appended once.
    set_env("XDG_RUNTIME_DIR", dir + "/");
    CHECK(launcher_ui_lock::default_lock_path() == dir + "/" + kLockName);
    set_env("XDG_RUNTIME_DIR", dir + "///");
    CHECK(launcher_ui_lock::default_lock_path() == dir + "/" + kLockName);
}

void test_invalid_xdg_falls_back_to_runtime_dir(const std::string &dir)
{
    EnvGuard guard("XDG_RUNTIME_DIR");
    const std::string expected = expected_runtime_or_legacy();
    const std::string not_a_dir = dir + "/plain-file";
    {
        std::ofstream file(not_a_dir);
        CHECK(file.good());
    }

    // Relative, nonexistent, regular-file and empty XDG values are rejected.
    set_env("XDG_RUNTIME_DIR", "relative/runtime");
    CHECK(launcher_ui_lock::default_lock_path() == expected);
    set_env("XDG_RUNTIME_DIR", dir + "/missing");
    CHECK(launcher_ui_lock::default_lock_path() == expected);
    set_env("XDG_RUNTIME_DIR", not_a_dir);
    CHECK(launcher_ui_lock::default_lock_path() == expected);
    set_env("XDG_RUNTIME_DIR", "");
    CHECK(launcher_ui_lock::default_lock_path() == expected);

    CHECK(unsetenv("XDG_RUNTIME_DIR") == 0);
    CHECK(launcher_ui_lock::default_lock_path() == expected);

    // An existing but non-writable runtime directory is rejected too.
    if (::geteuid() != 0) {
        const std::string read_only_dir = dir + "/readonly";
        CHECK(mkdir(read_only_dir.c_str(), 0700) == 0);
        CHECK(chmod(read_only_dir.c_str(), 0555) == 0);
        set_env("XDG_RUNTIME_DIR", read_only_dir);
        CHECK(launcher_ui_lock::default_lock_path() == expected);
        CHECK(chmod(read_only_dir.c_str(), 0700) == 0);
        CHECK(rmdir(read_only_dir.c_str()) == 0);
    }

    CHECK(unlink(not_a_dir.c_str()) == 0);
}

void test_default_lock_path_is_not_cached(const std::string &first, const std::string &second)
{
    EnvGuard guard("XDG_RUNTIME_DIR");

    set_env("XDG_RUNTIME_DIR", first);
    const std::string first_path = launcher_ui_lock::default_lock_path();
    set_env("XDG_RUNTIME_DIR", second);
    const std::string second_path = launcher_ui_lock::default_lock_path();

    CHECK(first_path == first + "/" + kLockName);
    CHECK(second_path == second + "/" + kLockName);
    CHECK(first_path != second_path);
}

void test_legacy_fallback_warning(const std::string &dir)
{
    const std::string runtime = run_user_dir();
#if defined(__linux__)
    EnvGuard guard("XDG_RUNTIME_DIR");
    set_env("XDG_RUNTIME_DIR", dir);
    g_block_path_a = dir;
    g_block_path_b = runtime;
    g_block_access = true;
#else
    if (writable_dir(runtime)) {
        std::printf("  runtime dir %s available: legacy fallback warning path not exercised here\n", runtime.c_str());
        return;
    }
    EnvGuard guard("XDG_RUNTIME_DIR");
    CHECK(unsetenv("XDG_RUNTIME_DIR") == 0);
#endif
    const std::string legacy = std::string("/tmp/") + kLockName;
    std::string first_path;
    std::string second_path;
    std::string text;
    {
        CapturedLog capture;
        // The fallback warning is one-time per process, even across calls.
        first_path = launcher_ui_lock::default_lock_path();
        second_path = launcher_ui_lock::default_lock_path();
        text = capture.finish();
    }
#if defined(__linux__)
    g_block_access = false;
#endif
    CHECK(first_path == legacy);
    CHECK(second_path == legacy);
    CHECK(count_occurrences(text, "[UI_LOCK]") == 1);
    CHECK(text.find("runtime dir unavailable") != std::string::npos);
    CHECK(text.find(legacy) != std::string::npos);
}

void test_screen_token_unavailable_recovery(const std::string &dir)
{
    const std::string subdir = dir + "/late";
    const std::string path = subdir + "/screen.lock";
    ScreenToken token(path);
    Acquire first_result = Acquire::unavailable;
    bool first_owns = true;
    bool first_unavailable = false;
    Acquire second_result = Acquire::unavailable;
    bool second_unavailable = false;
    bool created_subdir = false;
    Acquire recovered_result = Acquire::unavailable;
    bool recovered_owns = false;
    bool recovered_unavailable = true;
    bool removed_file = false;
    bool removed_subdir = false;
    Acquire later_result = Acquire::acquired;
    bool later_owns = true;
    bool later_unavailable = false;
    std::string text;
    {
        CapturedLog capture;
        first_result = token.try_acquire();
        first_owns = token.owns();
        first_unavailable = token.unavailable();
        // The warning is logged only once while the token stays unavailable.
        second_result = token.try_acquire();
        second_unavailable = token.unavailable();

        // The runtime directory appears (for example $XDG_RUNTIME_DIR is
        // created or the lock file is restored): recovery is logged once and
        // the warning state is reset.
        created_subdir = mkdir(subdir.c_str(), 0700) == 0;
        recovered_result = token.try_acquire();
        recovered_owns = token.owns();
        recovered_unavailable = token.unavailable();
        token.release();

        // A later failure warns again because the recovery reset the state.
        removed_file = unlink(path.c_str()) == 0;
        removed_subdir = rmdir(subdir.c_str()) == 0;
        later_result = token.try_acquire();
        later_owns = token.owns();
        later_unavailable = token.unavailable();
        text = capture.finish();
    }

    CHECK(first_result == Acquire::unavailable);
    CHECK(!first_owns);
    CHECK(first_unavailable);
    CHECK(second_result == Acquire::unavailable);
    CHECK(second_unavailable);
    CHECK(created_subdir);
    CHECK(recovered_result == Acquire::acquired);
    CHECK(recovered_owns);
    CHECK(!recovered_unavailable);
    CHECK(removed_file);
    CHECK(removed_subdir);
    CHECK(later_result == Acquire::unavailable);
    CHECK(!later_owns);
    CHECK(later_unavailable);
    CHECK(count_occurrences(text, "[UI_LOCK] cannot take") == 2);
    CHECK(count_occurrences(text, "[UI_LOCK] page UI lock available again (") == 1);
    CHECK(text.find("[UI_LOCK] page UI lock available again (" + path + ")") != std::string::npos);
}

void test_screen_token_rejects_fifo(const std::string &dir)
{
    const std::string path = dir + "/fifo.lock";
    CHECK(mkfifo(path.c_str(), 0444) == 0);
    ScreenToken token(path);
    CHECK(token.try_acquire() == Acquire::unavailable);
    CHECK(!token.owns());
    CHECK(token.unavailable());
    CHECK(unlink(path.c_str()) == 0);
}

void test_instance_resolves_once(const std::string &dir)
{
    EnvGuard guard("XDG_RUNTIME_DIR");
    set_env("XDG_RUNTIME_DIR", dir);
    auto &lock = launcher_ui_lock::instance();
    CHECK(lock.path() == dir + "/" + kLockName);
    lock.shutdown();
}

} // namespace

TEST_CASE("page UI lock path resolution and diagnostics (C6/C9)")
{
    const std::string dir = make_temp_dir();
    const std::string second_dir = make_temp_dir();

    // Run the legacy /tmp fallback check first: its one-time warning is
    // consumed by the first fallback in the process, and the invalid-XDG tests
    // below may also fall back on hosts without /run/user/<euid>.
    test_legacy_fallback_warning(dir);
    test_xdg_runtime_dir(dir);
    test_invalid_xdg_falls_back_to_runtime_dir(dir);
    test_default_lock_path_is_not_cached(dir, second_dir);
    test_screen_token_unavailable_recovery(dir);
    test_screen_token_rejects_fifo(dir);
    test_instance_resolves_once(second_dir);

    remove_temp_dir(dir);
    remove_temp_dir(second_dir);
}
