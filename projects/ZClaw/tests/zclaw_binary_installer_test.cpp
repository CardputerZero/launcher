/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_binary_installer.h"
#include "zclaw_binary_installer_backend.h"

#include <memory>
#include <string>
#include <vector>

namespace {

class FakeBackend final : public zclaw::BinaryInstallerBackend {
public:
    bool prepare_ok = true;
    bool ready = false;
    bool install_ok = true;
    mutable int prepare_calls = 0;
    mutable int ready_calls = 0;
    mutable int install_calls = 0;

    bool prepare_destination(std::string *error) const override
    {
        ++prepare_calls;
        if (!prepare_ok && error)
            *error = "prepare failed";
        return prepare_ok;
    }

    bool binary_ready() const override
    {
        ++ready_calls;
        return ready;
    }

    bool install(std::string *error,
                 const ProgressHandler &progress_handler) const override
    {
        ++install_calls;
        if (progress_handler) {
            progress_handler({zclaw::BinaryInstallPhase::Downloading,
                              25, 100, 2048.0,
                              "https://example.test/zeroclaw.tar.gz",
                              "/tmp/install/zeroclaw.tar.gz"});
            progress_handler({zclaw::BinaryInstallPhase::Downloading,
                              40, 0, 1024.0,
                              "https://example.test/zeroclaw.tar.gz",
                              "/tmp/install/zeroclaw.tar.gz"});
            progress_handler(
                {zclaw::BinaryInstallPhase::Installing, 0, 0, 0.0});
        }
        if (!install_ok && error)
            *error = "install failed";
        return install_ok;
    }
};

}  // namespace

TEST_CASE("BinaryInstaller::ensure_installed reports destination prepare failure")
{
    std::string error;
    std::vector<zclaw::SetupProgress> progress;

    auto backend = std::make_shared<FakeBackend>();
    backend->prepare_ok = false;
    CHECK(!zclaw::BinaryInstaller(backend).ensure_installed(
        &error, [&](const zclaw::SetupProgress &item) { progress.push_back(item); }));
    CHECK(error == "prepare failed");
    CHECK(backend->prepare_calls == 1);
    CHECK(backend->ready_calls == 0);
    CHECK(backend->install_calls == 0);
    CHECK((progress.size() == 1 && progress[0].percent == 3));
}

TEST_CASE("BinaryInstaller::ensure_installed skips install when binary is ready")
{
    std::string error;
    std::vector<zclaw::SetupProgress> progress;

    auto backend = std::make_shared<FakeBackend>();
    backend->ready = true;
    progress.clear();
    CHECK(zclaw::BinaryInstaller(backend).ensure_installed(
        &error, [&](const zclaw::SetupProgress &item) { progress.push_back(item); }));
    CHECK(backend->install_calls == 0);
    CHECK(progress.size() == 2);
    CHECK(progress[1].status == "ZeroClaw is ready");
    CHECK(progress[1].percent == 65);
}

TEST_CASE("BinaryInstaller::ensure_installed reports download and install progress")
{
    std::string error;
    std::vector<zclaw::SetupProgress> progress;

    auto backend = std::make_shared<FakeBackend>();
    backend->install_ok = false;
    progress.clear();
    CHECK(!zclaw::BinaryInstaller(backend).ensure_installed(
        &error, [&](const zclaw::SetupProgress &item) { progress.push_back(item); }));
    CHECK(error == "install failed");
    CHECK(progress.size() == 4);
    CHECK(progress[1].status == "Downloading ZeroClaw");
    CHECK(progress[1].percent == 20);
    CHECK(progress[1].downloaded_bytes == 25);
    CHECK(progress[1].total_bytes == 100);
    CHECK(progress[1].bytes_per_second == 2048.0);
    CHECK(progress[1].source_url ==
          "https://example.test/zeroclaw.tar.gz");
    CHECK(progress[1].destination_path ==
          "/tmp/install/zeroclaw.tar.gz");
    CHECK(progress[2].percent == 5);
    CHECK(progress[2].source_url == progress[1].source_url);
    CHECK(progress[2].destination_path == progress[1].destination_path);
    CHECK(progress[3].status == "Installing ZeroClaw");
    CHECK(progress[3].percent == 67);
}

TEST_CASE("BinaryInstaller::ensure_installed rejects a missing backend")
{
    std::string error;
    error.clear();
    CHECK(!zclaw::BinaryInstaller(nullptr).ensure_installed(&error, {}));
    CHECK(error == "Missing binary installer backend.");
}
