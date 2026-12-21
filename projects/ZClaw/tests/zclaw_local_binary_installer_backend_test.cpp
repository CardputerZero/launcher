/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "zclaw_local_binary_installer_backend.h"
#include "zclaw_local_setup_backend.h"

#include "zclaw_process_executor.h"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

std::string read_file(const std::filesystem::path &path)
{
    std::ifstream input(path);
    return {std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>()};
}

void write_file(const std::filesystem::path &path, const std::string &content)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    assert(output);
    output << content;
}

}  // namespace

int main()
{
    const zclaw::ZeroClawReleaseInfo release = zclaw::zero_claw_release_info();
    assert(release.version == "0.9.1");
    assert(release.archive_url ==
           "https://github.com/zeroclaw-labs/zeroclaw/releases/download/v0.9.1/"
           "zeroclaw-aarch64-unknown-linux-gnu.tar.gz");
    assert(release.archive_sha256 ==
           "fa5803aacaf0ff65ff68fe1a1940ffaedd5e9065fae0a38b99e90a2ab46a0e26");

    char home_template[] = "/tmp/zclaw-binary-ready-XXXXXX";
    const char *created_home = ::mkdtemp(home_template);
    assert(created_home);
    const std::filesystem::path home(created_home);
    const std::filesystem::path zeroclaw = home / ".zeroclaw";
    const std::filesystem::path binary = zeroclaw / "bin/zeroclaw";
    const std::filesystem::path version_path = zeroclaw / "version.txt";
    const std::filesystem::path exit_path = zeroclaw / "exit.txt";
    const std::filesystem::path args_log = zeroclaw / "args.log";
    std::filesystem::create_directories(binary.parent_path());

    write_file(binary,
               "#!/bin/sh\n"
               "printf '%s\\n' \"$*\" >> \"$HOME/.zeroclaw/args.log\"\n"
               "cat \"$HOME/.zeroclaw/version.txt\"\n"
               "if [ -f \"$HOME/.zeroclaw/exit.txt\" ]; then\n"
               "  exit \"$(cat \"$HOME/.zeroclaw/exit.txt\")\"\n"
               "fi\n");
    assert(::chmod(binary.c_str(), 0700) == 0);
    assert(::setenv("HOME", home.c_str(), 1) == 0);

    auto processes = std::make_shared<zclaw::ProcessExecutor>();
    zclaw::LocalBinaryInstallerBackend backend(nullptr, processes, nullptr);
    std::string error;

    write_file(version_path, "zeroclaw 0.9.1 (3dfe4a2)\n");
    assert(backend.check_readiness(&error) == zclaw::BinaryReadiness::Ready);
    assert(read_file(args_log) == "--version\n");

    write_file(args_log, "");
    write_file(version_path, "zeroclaw 0.8.2\n");
    assert(backend.check_readiness(&error) == zclaw::BinaryReadiness::InstallRequired);
    assert(read_file(args_log) == "--version\n");

    write_file(args_log, "");
    write_file(version_path, "zeroclaw 0.9.10 (abc)\n");
    error.clear();
    assert(backend.check_readiness(&error) ==
           zclaw::BinaryReadiness::UnsupportedNewer);
    assert(error.find("newer than the supported v0.9.1") != std::string::npos);
    assert(read_file(args_log) == "--version\n");

    write_file(version_path, "zeroclaw 0.10.0 (xyz)\n");
    assert(backend.check_readiness(&error) ==
           zclaw::BinaryReadiness::UnsupportedNewer);

    write_file(version_path, "garbage\n");
    assert(backend.check_readiness(&error) == zclaw::BinaryReadiness::InstallRequired);

    write_file(version_path, "zeroclaw 0.9.1 (3dfe4a2)\n");
    write_file(exit_path, "1\n");
    assert(backend.check_readiness(&error) == zclaw::BinaryReadiness::InstallRequired);
    std::filesystem::remove(exit_path);

    write_file(version_path, "");
    assert(backend.check_readiness(&error) == zclaw::BinaryReadiness::InstallRequired);

    write_file(args_log, "");
    std::filesystem::remove(binary);
    assert(backend.check_readiness(&error) == zclaw::BinaryReadiness::InstallRequired);
    assert(read_file(args_log).empty());

    write_file(binary,
               "#!/bin/sh\n"
               "printf '%s\\n' \"$*\" >> \"$HOME/.zeroclaw/args.log\"\n"
               "cat \"$HOME/.zeroclaw/version.txt\"\n");
    assert(::chmod(binary.c_str(), 0600) == 0);
    write_file(version_path, "zeroclaw 0.9.1 (3dfe4a2)\n");
    assert(backend.check_readiness(&error) == zclaw::BinaryReadiness::InstallRequired);
    assert(::chmod(binary.c_str(), 0700) == 0);

    zclaw::LocalBinaryInstallerBackend local_backend;
    assert(local_backend.check_readiness(&error) == zclaw::BinaryReadiness::Ready);

    write_file(args_log, "");
    zclaw::LocalSetupBackend setup_backend(nullptr, processes, nullptr);
    assert(setup_backend.stop_service(&error));
    assert(read_file(args_log) == "service stop\n");

    std::filesystem::remove_all(home);
    return 0;
}
