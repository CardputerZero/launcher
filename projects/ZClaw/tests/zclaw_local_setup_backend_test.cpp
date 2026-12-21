/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "zclaw_local_cli_service.h"

#include "zclaw_process_executor.h"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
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

}  // namespace

int main()
{
    char home_template[] = "/tmp/zclaw-local-backend-XXXXXX";
    const char *created_home = ::mkdtemp(home_template);
    assert(created_home);
    const std::filesystem::path home(created_home);
    const std::filesystem::path binary = home / ".zeroclaw/bin/zeroclaw";
    const std::filesystem::path argv_log = home / "argv.log";
    const std::filesystem::path secret_log = home / "secret.log";
    std::filesystem::create_directories(binary.parent_path());
    std::filesystem::create_directories(home / ".zeroclaw");
    std::ofstream(home / ".zeroclaw/config.toml").close();

    std::ofstream script(binary);
    script << "#!/bin/sh\n"
              "printf '%s\\n' \"$*\" >>\"$ZCLAW_TEST_ARGV_LOG\"\n"
              "if [ \"$1 $2\" = 'config migrate' ]; then\n"
              "  if [ -n \"${ZCLAW_TEST_FAIL_MIGRATE:-}\" ]; then\n"
              "    printf 'migrate failed\\n' >&2\n"
              "    exit 1\n"
              "  fi\n"
              "  : >\"$HOME/.zeroclaw/migrated.marker\"\n"
              "  printf 'Config already at current schema version.\\n'\n"
              "elif [ \"$1 $2\" = 'config set' ]; then\n"
              "  if [ ! -f \"$HOME/.zeroclaw/migrated.marker\" ]; then\n"
              "    printf 'config is schema_version 3; run zeroclaw config migrate\\n' >&2\n"
              "    exit 1\n"
              "  fi\n"
              "  case \"$*\" in *.api_key*)\n"
              "    stty -echo\n"
              "    printf 'Enter value for %s\\n' \"$3\"\n"
              "    IFS= read -r secret\n"
              "    printf '%s' \"$secret\" >\"$ZCLAW_TEST_SECRET_LOG\"\n"
              "    ;;\n"
              "  esac\n"
              "elif [ \"$1 $2\" = 'agents list' ]; then\n"
              "  printf 'zclaw\\n'\n"
              "elif [ \"$1 $2 $3 $4\" = 'gateway get-paircode --new --json' ]; then\n"
              "  printf '{\"message\":\"ok 123456\","
              "\"pairing_code\":\"PeZrBQ6xx3NFbv1OLy6udSjbutjOr1pm\"}\\n'\n"
              "fi\n";
    script.close();
    assert(::chmod(binary.c_str(), 0700) == 0);
    assert(::setenv("HOME", home.c_str(), 1) == 0);
    assert(::setenv("ZCLAW_TEST_ARGV_LOG", argv_log.c_str(), 1) == 0);
    assert(::setenv("ZCLAW_TEST_SECRET_LOG", secret_log.c_str(), 1) == 0);

    auto processes = std::make_shared<zclaw::ProcessExecutor>();
    zclaw::CliService service = zclaw::make_local_cli_service(processes);
    zclaw::UiConfig config;
    config.agent_alias = "zclaw";
    zclaw::ProviderConfig provider;
    provider.family = "openai";
    provider.alias = "primary";
    provider.model = "test-model";
    provider.uri = "https://example.invalid/v1";
    provider.api_key = "secret-backend-sentinel";
    provider.wire_api = "responses";
    std::string error;
    if (!service.apply_config(&config, provider, &error)) {
        std::cerr << error << '\n';
        assert(false);
    }

    assert(read_file(secret_log) == provider.api_key);
    const std::string argv = read_file(argv_log);
    assert(argv.rfind("config migrate\n", 0) == 0);
    assert(argv.find(provider.api_key) == std::string::npos);

    std::ofstream(argv_log, std::ios::trunc).close();
    assert(service.generate_pairing_code() ==
           "PeZrBQ6xx3NFbv1OLy6udSjbutjOr1pm");
    assert(read_file(argv_log) == "gateway get-paircode --new --json\n");

    std::ofstream(argv_log, std::ios::trunc).close();
    std::ofstream(secret_log, std::ios::trunc).close();
    assert(::setenv("ZCLAW_TEST_FAIL_MIGRATE", "1", 1) == 0);
    error.clear();
    assert(!service.apply_config(&config, provider, &error));
    assert(error == "config migrate failed:\nmigrate failed");
    assert(read_file(argv_log) == "config migrate\n");
    assert(read_file(secret_log).empty());
    assert(::unsetenv("ZCLAW_TEST_FAIL_MIGRATE") == 0);

    std::filesystem::remove_all(home);
    return 0;
}
