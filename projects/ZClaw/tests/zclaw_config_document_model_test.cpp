/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_config_document_model.h"

#include <vector>

namespace {

bool same_provider(const zclaw::ProviderConfig &left,
                   const zclaw::ProviderConfig &right)
{
    return left.alias == right.alias && left.family == right.family &&
           left.model == right.model && left.uri == right.uri &&
           left.api_key == right.api_key && left.wire_api == right.wire_api;
}

}  // namespace

TEST_CASE("zclaw config document model")
{
    std::vector<zclaw::ProviderConfig> checked_providers;
    const std::vector<zclaw::ProviderConfig> providers = {
        {"primary", "custom", "model\\name\nnext",
         "https://example.com/a\tb", "key\\value"},
        {"local", "ollama", "llama", "http://127.0.0.1:11434", ""},
    };
    const std::string provider_document =
        zclaw::make_provider_config_document(providers);
    const std::vector<zclaw::ProviderConfig> parsed_providers =
        zclaw::parse_provider_config_document(
            "malformed\n\n" + provider_document + "too\tfew\tfields\n");
    REQUIRE(parsed_providers.size() == providers.size());
    CHECK(same_provider(parsed_providers[0], providers[0]));
    CHECK(same_provider(parsed_providers[1], providers[1]));
    CHECK(zclaw::make_provider_config_document({}).empty());
    const std::vector<zclaw::ProviderConfig> legacy =
        zclaw::parse_provider_config_document("old\tcustom\tmodel\thttps://api\tkey\n");
    REQUIRE(legacy.size() == 1);
    CHECK(legacy[0].wire_api == "completions");
    CHECK(!zclaw::parse_provider_config_document_checked(
        "alias\tcustom\tmodel\turi\tkey\tbad\\q\n", &checked_providers));

    zclaw::UiConfig config;
    config.webhook_url = "https://example.com/hook\tpath";
    config.agent_alias = "test\nagent";
    config.webhook_secret = "hook\\secret";
    config.bearer_token = "token";
    config.setup_complete = true;
    config.ui_sounds_enabled = false;
    const zclaw::UiConfig parsed_config = zclaw::parse_ui_config_document(
        "ignored\nunknown\tvalue\n" + zclaw::make_ui_config_document(config));
    CHECK(parsed_config.webhook_url == config.webhook_url);
    CHECK(parsed_config.agent_alias == config.agent_alias);
    CHECK(parsed_config.webhook_secret == config.webhook_secret);
    CHECK(parsed_config.bearer_token == config.bearer_token);
    CHECK(parsed_config.setup_complete);
    CHECK(!parsed_config.ui_sounds_enabled);

    const zclaw::UiConfig defaults =
        zclaw::parse_ui_config_document("agent_alias\t\nsetup_complete\ttrue\n");
    CHECK(defaults.agent_alias == "zclaw");
    CHECK(!defaults.setup_complete);
    CHECK(defaults.ui_sounds_enabled);

    CHECK(!zclaw::parse_provider_config_document_checked(
        "alias\\q\tfamily\tmodel\turi\tkey\n", &checked_providers));
    CHECK(zclaw::parse_provider_config_document_checked(
        "bad\\q\tfamily\tmodel\turi\tkey\n" + provider_document,
        &checked_providers));
    CHECK(checked_providers.size() == providers.size());
    const std::vector<zclaw::ProviderConfig> lenient_providers =
        zclaw::parse_provider_config_document(
            "alias\\q\tfamily\tmodel\turi\tkey\n");
    REQUIRE(lenient_providers.size() == 1);
    CHECK(lenient_providers[0].alias == "aliasq");

    zclaw::UiConfig checked_config;
    CHECK(!zclaw::parse_ui_config_document_checked(
        "setup_complete\ttrue\n", &checked_config));
    CHECK(!zclaw::parse_ui_config_document_checked(
        "agent_alias\tfirst\nagent_alias\tsecond\n", &checked_config));
    CHECK(!zclaw::parse_ui_config_document_checked(
        "agent_alias\tbad\\qvalue\n", &checked_config));
    CHECK(!zclaw::parse_ui_config_document_checked(
        "agent_alias\tvalid\nui_sounds_enabled\tyes\n", &checked_config));
    const zclaw::UiConfig lenient_config = zclaw::parse_ui_config_document(
        "agent_alias\tbad\\qvalue\nagent_alias\tsecond\n");
    CHECK(lenient_config.agent_alias == "second");
    CHECK(zclaw::parse_ui_config_document_checked(
        "unknown\tvalue\\qfuture\nagent_alias\tvalid\nsetup_complete\t0\n",
        &checked_config));
    CHECK(checked_config.agent_alias == "valid");
    CHECK(!checked_config.setup_complete);
}
