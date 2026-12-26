/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_quickstart_backend.h"
#include "zclaw_quickstart_service.h"

#include <string>
#include <utility>
#include <vector>

namespace {

class FakeQuickstartBackend : public zclaw::QuickstartBackend {
public:
    zclaw::PreparedSetup prepared;
    zclaw::OperationResult paired;
    mutable std::vector<std::string> calls;
    mutable std::string received_code;

    zclaw::PreparedSetup prepare(
        zclaw::UiConfig, zclaw::ProviderConfig,
        const ProgressHandler &progress_handler) const override
    {
        calls.push_back("prepare");
        if (progress_handler)
            progress_handler({"Prepared", 94});
        return prepared;
    }

    zclaw::OperationResult pair(zclaw::UiConfig,
                                const std::string &pairing_code) const override
    {
        calls.push_back("pair");
        received_code = pairing_code;
        return paired;
    }
};

}  // namespace

TEST_CASE("QuickstartService prepare and pair flow")
{
    FakeQuickstartBackend backend;
    backend.prepared.ok = true;
    backend.prepared.pairing_code = "123456";
    backend.prepared.config.agent_alias = "prepared-agent";
    backend.paired.ok = true;
    backend.paired.config = backend.prepared.config;
    backend.paired.config.bearer_token = "token";

    std::vector<int> progress;
    const zclaw::OperationResult result = zclaw::QuickstartService(backend).run(
        {}, {}, [&progress](const zclaw::SetupProgress &update) {
            progress.push_back(update.percent);
        });
    CHECK(result.ok);
    CHECK(result.config.setup_complete);
    CHECK(result.config.bearer_token == "token");
    CHECK(result.text == "Quickstart complete.\nChat and approvals use WS.");
    CHECK(backend.received_code == "123456");
    CHECK((backend.calls == std::vector<std::string>{"prepare", "pair"}));
    CHECK((progress == std::vector<int>{94, 100}));

    FakeQuickstartBackend prepare_failure;
    prepare_failure.prepared.error = "prepare failed";
    const zclaw::OperationResult failed_prepare =
        zclaw::QuickstartService(prepare_failure).run({}, {}, {});
    CHECK(!failed_prepare.ok);
    CHECK(failed_prepare.text == "prepare failed");
    CHECK((prepare_failure.calls == std::vector<std::string>{"prepare"}));

    FakeQuickstartBackend failed_pairing;
    failed_pairing.prepared.ok = true;
    failed_pairing.prepared.pairing_code = "654321";
    failed_pairing.paired.ok = false;
    failed_pairing.paired.config.bearer_token = "stale-token";
    failed_pairing.paired.text = "pair rejected";
    const zclaw::OperationResult rejected =
        zclaw::QuickstartService(failed_pairing).run({}, {}, {});
    CHECK(!rejected.ok);
    CHECK(!rejected.config.setup_complete);
    CHECK(rejected.text == "Automatic pairing failed.\npair rejected");

    FakeQuickstartBackend missing_token;
    missing_token.prepared.ok = true;
    missing_token.paired.ok = true;
    const zclaw::OperationResult tokenless =
        zclaw::QuickstartService(missing_token).run({}, {}, {});
    CHECK(!tokenless.ok);
    CHECK(!tokenless.config.setup_complete);
}
