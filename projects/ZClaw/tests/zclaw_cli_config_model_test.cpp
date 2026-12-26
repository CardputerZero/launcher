/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_cli_config_model.h"

TEST_CASE("zclaw cli config plan maps settings")
{
    zclaw::UiConfig config;
    config.agent_alias.clear();
    const zclaw::ProviderConfig provider = {
        "primary", "openai", "gpt-test", "https://api.example/v1", "secret"
    };
    const zclaw::CliConfigPlan plan = zclaw::make_cli_config_plan(config, provider);

    CHECK(plan.agent_alias == "zclaw");
    CHECK(plan.webhook_url == "http://127.0.0.1:42617/webhook");
    CHECK(plan.initial_settings.size() == 9);
    CHECK(plan.initial_settings[0].path == "gateway.host");
    CHECK(plan.initial_settings[0].value == "127.0.0.1");
    CHECK(plan.initial_settings[4].path ==
          "gateway.long_running_request_timeout_secs");
    CHECK(plan.initial_settings[4].value == "600");
    CHECK(plan.initial_settings[5].path ==
          "providers.models.openai.primary.model");
    CHECK(plan.initial_settings[5].value == "gpt-test");
    CHECK(plan.initial_settings[6].path ==
          "providers.models.openai.primary.uri");
    CHECK(plan.initial_settings[6].value == "https://api.example/v1");
    CHECK(plan.initial_settings[7].path ==
          "providers.models.openai.primary.api_key");
    CHECK(plan.initial_settings[7].value == "secret");
    CHECK(plan.initial_settings[8].path ==
          "providers.models.openai.primary.wire_api");
    CHECK(plan.initial_settings[8].value == "chat_completions");

    zclaw::ProviderConfig responses_provider = provider;
    responses_provider.wire_api = "responses";
    const zclaw::CliConfigPlan responses_plan =
        zclaw::make_cli_config_plan(config, responses_provider);
    CHECK(responses_plan.initial_settings[8].value == "responses");

    CHECK(plan.agent_settings.size() == 4);
    CHECK(plan.agent_settings[0].path == "agents.zclaw.enabled");
    CHECK(plan.agent_settings[1].path == "agents.zclaw.model_provider");
    CHECK(plan.agent_settings[1].value == "openai.primary");
    CHECK(plan.agent_settings[2].path == "agents.zclaw.risk_profile");
    CHECK(plan.agent_settings[3].path == "onboard_state.quickstart_completed");

    config.agent_alias = "custom-agent";
    const zclaw::CliConfigPlan custom_agent_plan =
        zclaw::make_cli_config_plan(config, provider);
    CHECK(custom_agent_plan.agent_alias == "custom-agent");
    CHECK(custom_agent_plan.agent_settings[0].path ==
          "agents.custom-agent.enabled");
}
