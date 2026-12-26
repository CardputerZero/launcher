/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
// Child shells are forked and their exit status/output are inspected, so keep
// the default POSIX signal dispositions instead of doctest's handlers.
#define DOCTEST_CONFIG_NO_POSIX_SIGNALS
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/terminal_shell.hpp"

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

struct RunResult {
    int status = -1;
    std::string output;
};

std::string shell_script()
{
    return "#!/bin/sh\n"
           "printf 'shell=%s args=%s envshell=%s term=%s color=%s pwd=%s\\n' "
           "\"$0\" \"$*\" \"$SHELL\" \"$TERM\" \"$COLORTERM\" \"$PWD\"\n";
}

void write_file(const std::string &path, const std::string &content, mode_t mode)
{
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, mode);
    REQUIRE(fd >= 0);
    std::size_t offset = 0;
    while (offset < content.size()) {
        const ssize_t written =
            write(fd, content.data() + offset, content.size() - offset);
        REQUIRE(written > 0);
        offset += static_cast<std::size_t>(written);
    }
    CHECK(close(fd) == 0);
    CHECK(chmod(path.c_str(), mode) == 0);
}

std::string passwd_entry(const std::string &home, const std::string &shell,
                         unsigned long uid)
{
    return "tester:x:" + std::to_string(uid) + ":1000:tester:" + home + ":" + shell +
           "\n";
}

void write_passwd(const std::string &path, const std::string &home,
                  const std::string &shell)
{
    write_file(path, passwd_entry(home, shell,
                                  static_cast<unsigned long>(geteuid())),
               0644);
}

std::string make_temp_root()
{
    const char *tmpdir = std::getenv("TMPDIR");
    std::string pattern = tmpdir && tmpdir[0] ? tmpdir : "/tmp";
    if (pattern.back() != '/') pattern += '/';
    pattern += "terminal-shell-XXXXXX";
    std::vector<char> buffer(pattern.begin(), pattern.end());
    buffer.push_back('\0');
    const char *created = mkdtemp(buffer.data());
    REQUIRE(created != nullptr);
    return created;
}

void write_other_passwd(const std::string &path)
{
    const unsigned long uid = static_cast<unsigned long>(geteuid()) + 1;
    write_file(path, "other:x:" + std::to_string(uid) + ":1000:other:/tmp:/bin/sh\n",
               0644);
}

std::vector<std::string> make_env(const std::string &home, const std::string &bin,
                                  bool include_shell, const std::string &shell)
{
    std::vector<std::string> env = {
        "HOME=" + home,
        "PATH=" + bin + ":/usr/bin:/bin",
    };
    if (include_shell) env.push_back("SHELL=" + shell);
    return env;
}

RunResult run_shell(const std::string &passwd_path, const std::string &home,
                    const std::string &bin, bool include_shell,
                    const std::string &shell)
{
    const TerminalShellLaunch launch = terminal_shell_launch(passwd_path);
    REQUIRE(launch.executable == "bash");
    REQUIRE(launch.arguments.size() >= 2);
    REQUIRE(launch.arguments.front() == "-c");

    std::vector<std::string> argv_storage;
    argv_storage.push_back("/bin/bash");
    for (const std::string &argument : launch.arguments) argv_storage.push_back(argument);
    std::vector<char *> argv;
    for (std::string &argument : argv_storage) argv.push_back(argument.data());
    argv.push_back(nullptr);

    std::vector<std::string> env_storage = make_env(home, bin, include_shell, shell);
    std::vector<char *> envp;
    for (std::string &entry : env_storage) envp.push_back(entry.data());
    envp.push_back(nullptr);

    int pipe_fds[2] = {-1, -1};
    REQUIRE(pipe(pipe_fds) == 0);
    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        close(pipe_fds[0]);
        const int null_fd = open("/dev/null", O_RDONLY);
        if (null_fd >= 0) {
            dup2(null_fd, STDIN_FILENO);
            if (null_fd != STDIN_FILENO) close(null_fd);
        }
        dup2(pipe_fds[1], STDOUT_FILENO);
        dup2(pipe_fds[1], STDERR_FILENO);
        if (pipe_fds[1] != STDOUT_FILENO && pipe_fds[1] != STDERR_FILENO)
            close(pipe_fds[1]);
        execve("/bin/bash", argv.data(), envp.data());
        _exit(127);
    }
    close(pipe_fds[1]);
    RunResult result;
    char buffer[256];
    for (;;) {
        const ssize_t length = read(pipe_fds[0], buffer, sizeof(buffer));
        if (length > 0) {
            result.output.append(buffer, static_cast<std::size_t>(length));
            continue;
        }
        if (length < 0 && errno == EINTR) continue;
        break;
    }
    close(pipe_fds[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) break;
    }
    REQUIRE(WIFEXITED(status));
    result.status = WEXITSTATUS(status);
    return result;
}

std::string expect_line(const std::string &shell, const std::string &args,
                        const std::string &envshell, const std::string &home)
{
    return "shell=" + shell + " args=" + args + " envshell=" + envshell +
           " term=st-256color color=truecolor pwd=" + home;
}

void assert_runs(const RunResult &result, const std::string &shell,
                 const std::string &args, const std::string &envshell,
                 const std::string &home)
{
    CHECK(result.status == 0);
    CHECK(result.output.find(expect_line(shell, args, envshell, home)) !=
          std::string::npos);
}

} // namespace

TEST_CASE("terminal_shell_launch selects a usable shell and falls back to bash")
{
    const TerminalShellLaunch defaults = terminal_shell_launch();
    CHECK(defaults.executable == "bash");
    REQUIRE(defaults.arguments.size() == 4);
    CHECK(defaults.arguments.front() == "-c");
    CHECK(defaults.arguments.back() == "/etc/passwd");

    const std::string root = make_temp_root();
    const std::string bin = root + "/bin";
    const std::string home = root + "/home";
    const std::string passwd_path = root + "/passwd";
    const std::string other_passwd = root + "/other-passwd";
    const std::string missing_passwd = root + "/missing-passwd";
    REQUIRE(mkdir(bin.c_str(), 0755) == 0);
    REQUIRE(mkdir(home.c_str(), 0755) == 0);

    const std::string zsh = bin + "/zsh";
    const std::string bash = bin + "/bash";
    write_file(zsh, shell_script(), 0755);
    write_file(bash, shell_script(), 0755);

    const unsigned long current_uid = static_cast<unsigned long>(geteuid());
    write_file(passwd_path,
               "other:x:" + std::to_string(current_uid + 1) +
                   ":1000:other:/tmp:/bin/bash\n" +
                   passwd_entry(home, zsh, current_uid),
               0644);
    assert_runs(run_shell(passwd_path, home, bin, true, "/bin/other"), zsh, "-i", zsh, home);

    const RunResult missing_result = run_shell(missing_passwd, home, bin, true, zsh);
    assert_runs(missing_result, bash, "-i", "/bin/bash", home);
    CHECK(missing_result.output.find("terminal-shell:") == std::string::npos);
    assert_runs(run_shell(missing_passwd, home, bin, false, ""), bash, "-i", "/bin/bash", home);
    if (geteuid() != 0) {
        const std::string unreadable_passwd = root + "/unreadable-passwd";
        write_passwd(unreadable_passwd, home, zsh);
        CHECK(chmod(unreadable_passwd.c_str(), 0) == 0);
        const RunResult unreadable_result =
            run_shell(unreadable_passwd, home, bin, true, zsh);
        assert_runs(unreadable_result, bash, "-i", "/bin/bash", home);
        CHECK(unreadable_result.output.find("terminal-shell:") ==
              std::string::npos);
    }

    std::string shell_with_spaces = root + "/term shell";
    write_file(shell_with_spaces, shell_script(), 0755);
    write_passwd(passwd_path, home, shell_with_spaces);
    assert_runs(run_shell(passwd_path, home, bin, false, ""), shell_with_spaces, "-i",
                shell_with_spaces, home);

    write_other_passwd(other_passwd);
    assert_runs(run_shell(other_passwd, home, bin, true, zsh), bash, "-i", "/bin/bash", home);
    write_file(other_passwd, "", 0644);
    const RunResult no_shell =
        run_shell(other_passwd, home, bin, false, "");
    assert_runs(no_shell, bash, "-i", "/bin/bash", home);
    CHECK(no_shell.output.find("--rcfile") == std::string::npos);

    const std::string bashrc = home + "/.bashrc";
    write_file(bashrc, "true\n", 0);
    if (geteuid() != 0) {
        const RunResult unreadable_rc =
            run_shell(other_passwd, home, bin, false, "");
        assert_runs(unreadable_rc, bash, "-i", "/bin/bash", home);
        CHECK(unreadable_rc.output.find("--rcfile") == std::string::npos);
    }
    CHECK(chmod(bashrc.c_str(), 0644) == 0);
    write_file(bashrc, "true\n", 0644);
    const RunResult with_rc = run_shell(other_passwd, home, bin, false, "");
    assert_runs(with_rc, bash, "--rcfile " + bashrc + " -i", "/bin/bash", home);
    write_passwd(passwd_path, home, bash);
    assert_runs(run_shell(passwd_path, home, bin, false, ""), bash,
                "--rcfile " + bashrc + " -i", bash, home);
    CHECK(std::filesystem::remove(bashrc));
    assert_runs(run_shell(passwd_path, home, bin, false, ""), bash, "-i", bash, home);

    const std::string nologin = root + "/nologin";
    const std::string false_shell = root + "/false";
    const std::string non_exec = root + "/non-exec";
    write_file(nologin, "#!/bin/sh\nexit 0\n", 0755);
    write_file(false_shell, "#!/bin/sh\nexit 0\n", 0755);
    write_file(non_exec, "#!/bin/sh\nexit 0\n", 0644);
    const std::vector<std::string> invalid_shells = {
        nologin,
        false_shell,
        root + "/missing",
        non_exec,
        "zsh",
        "",
    };
    for (const std::string &invalid : invalid_shells) {
        write_passwd(passwd_path, home, invalid);
        const RunResult invalid_result =
            run_shell(passwd_path, home, bin, false, "");
        assert_runs(invalid_result, bash, "-i", "/bin/bash", home);
        CHECK(invalid_result.output.find("terminal-shell:") ==
              std::string::npos);
    }
    write_passwd(passwd_path, home, nologin);
    assert_runs(run_shell(passwd_path, home, bin, true, zsh), bash, "-i", "/bin/bash", home);
    write_passwd(passwd_path, home, "");
    assert_runs(run_shell(passwd_path, home, bin, true, zsh), bash, "-i", "/bin/bash", home);
    write_file(home + "/local-shell", shell_script(), 0755);
    write_passwd(passwd_path, home, "./local-shell");
    assert_runs(run_shell(passwd_path, home, bin, false, ""), bash, "-i", "/bin/bash", home);
    CHECK(std::filesystem::remove(home + "/local-shell"));

    const std::string broken = root + "/broken";
    write_file(broken, "#!/no/such/interpreter\n", 0755);
    write_passwd(passwd_path, home, broken);
    const RunResult broken_result = run_shell(passwd_path, home, bin, false, "");
    assert_runs(broken_result, bash, "-i", "/bin/bash", home);

    assert_runs(run_shell(passwd_path, home, bin, false, ""), bash, "-i", "/bin/bash", home);

    const RunResult missing_home =
        run_shell(passwd_path, root + "/missing-home", bin, false, "");
    CHECK(missing_home.status == 1);
    CHECK(missing_home.output.find("shell=") == std::string::npos);

    CHECK(std::filesystem::remove_all(root) > 0);
}
