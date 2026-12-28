/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_provider_store.h"
#include "zclaw_sound_effects.h"
#include "zclaw_provider_catalog.h"
#include "zclaw_provider_manager.h"
#include "zclaw_ui_config_store.h"
#include "zclaw_ui_config_manager.h"
#include "zclaw_settings_controller.h"
#include "zclaw_settings_presentation.h"
#include "zclaw_task_inbox.h"
#include "zclaw_storage.h"
#include "zclaw_paths.h"
#include "zclaw_process_runner.h"
#include "zclaw_runtime_state.h"
#include "zclaw_risk_profile_store.h"
#include "zclaw_approval_controller.h"
#include "zclaw_callback_lifetime.h"
#include "zclaw_chat_transport.h"
#include "zclaw_cli_service.h"
#include "zclaw_pairing_service.h"
#include "zclaw_lhv_http_client.h"
#include "zclaw_webhook_transport.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

using zclaw::ApprovalRequest;
using zclaw::OperationResult;
using zclaw::ProviderConfig;
using zclaw::UiConfig;

namespace {

bool same_provider(const ProviderConfig &left, const ProviderConfig &right)
{
    return left.alias == right.alias && left.family == right.family &&
           left.model == right.model && left.uri == right.uri &&
           left.api_key == right.api_key && left.wire_api == right.wire_api;
}

}  // namespace

TEST_CASE("zclaw core")
{
    char dir_template[] = "/tmp/zclaw-provider-store-XXXXXX";
    const char *dir = ::mkdtemp(dir_template);
    REQUIRE(dir != nullptr);
    const std::string path = std::string(dir) + "/providers.tsv";

    const std::vector<ProviderConfig> original = {
        {"zclaw", "custom", "model\\name\nnext", "https://example.com/a\tb", "key\\value\nline"},
        {"second", "ollama", "llama3.1", "http://127.0.0.1:11434", ""},
        {"zclaw", "openai", "gpt-4.1-mini", "https://api.openai.com/v1", "openai-key"},
    };
    std::string error;
    REQUIRE(zclaw::save_provider_configs(path, original, &error));
    CHECK(error.empty());

    struct stat st {};
    REQUIRE(::stat(path.c_str(), &st) == 0);
    CHECK((st.st_mode & 0777) == 0600);

    std::vector<ProviderConfig> loaded;
    REQUIRE(zclaw::load_provider_configs(path, &loaded));
    REQUIRE(loaded.size() == original.size());
    for (size_t i = 0; i < original.size(); ++i)
        CHECK(same_provider(loaded[i], original[i]));

    const std::string ui_path = std::string(dir) + "/ui.tsv";
    UiConfig ui_original;
    ui_original.webhook_url = "https://example.com/hook\tpath";
    ui_original.agent_alias = "test\nagent";
    ui_original.webhook_secret = "hook\\secret";
    ui_original.bearer_token = "bearer-token";
    ui_original.setup_complete = true;
    REQUIRE(zclaw::save_ui_config(ui_path, ui_original, &error));
    struct stat ui_st {};
    REQUIRE(::stat(ui_path.c_str(), &ui_st) == 0);
    CHECK((ui_st.st_mode & 0777) == 0600);
    UiConfig ui_loaded;
    REQUIRE(zclaw::load_ui_config(ui_path, &ui_loaded));
    CHECK(ui_loaded.webhook_url == ui_original.webhook_url);
    CHECK(ui_loaded.agent_alias == ui_original.agent_alias);
    CHECK(ui_loaded.webhook_secret == ui_original.webhook_secret);
    CHECK(ui_loaded.bearer_token == ui_original.bearer_token);
    CHECK(ui_loaded.setup_complete == ui_original.setup_complete);

    CHECK(zclaw::provider_preset_count() == 7);
    const std::vector<ProviderConfig> defaults = zclaw::default_provider_configs();
    CHECK(defaults.size() == zclaw::provider_preset_count());
    CHECK(defaults.front().family == "openai");
    CHECK(defaults.back().family == "custom");
    CHECK(std::string(zclaw::provider_display_name("anthropic")) == "Anthropic");
    CHECK(std::string(zclaw::provider_display_name("unknown")) == "Custom");
    CHECK(std::string(zclaw::provider_display_name("trustedrouter")) == "TrustedRouter");
    CHECK(zclaw::provider_preset_index("ollama") == 4);
    CHECK(zclaw::provider_preset_index("unknown") == 6);
    CHECK(zclaw::provider_preset(999).family == "custom");

    ProviderConfig custom = zclaw::provider_preset(6);
    custom.api_key = "key";
    custom.uri = "https://example.com/v1";
    custom.model = "model";

    ProviderConfig ollama = zclaw::provider_preset(4);
    using zclaw::SettingsView;
    using zclaw::SettingsActivationAction;
    using zclaw::SettingsBackAction;

    zclaw::SettingsController settings_controller;
    CHECK(settings_controller.view() == SettingsView::Main);
    settings_controller.reset_view(SettingsView::Providers);
    settings_controller.move_providers(8, 5, 5);
    CHECK(settings_controller.provider_selection().selected_index == 5);
    CHECK(settings_controller.provider_selection().scroll_offset == 1);
    CHECK(settings_controller.selected_row() == 4);
    settings_controller.move_providers(8, 5, 99);
    const zclaw::PagedSelection provider_bottom =
        settings_controller.provider_selection();
    settings_controller.move_providers(8, 5, 1);
    CHECK(settings_controller.provider_selection().selected_index ==
           provider_bottom.selected_index);
    CHECK(settings_controller.provider_selection().scroll_offset ==
           provider_bottom.scroll_offset);
    settings_controller.open_provider_detail(4);
    CHECK(settings_controller.provider_detail_index() == 4);
    CHECK(settings_controller.selected_row() == 0);
    settings_controller.close_provider_detail();
    CHECK(settings_controller.provider_detail_index() == -1);
    settings_controller.set_selected_row(2);
    settings_controller.sync_setup_provider(5, 6, 5);
    CHECK(settings_controller.setup_provider_selection().selected_index == 5);
    CHECK(settings_controller.setup_provider_selection().scroll_offset == 1);
    CHECK(settings_controller.selected_row() == 2);
    settings_controller.normalize_setup_providers(6, 5);
    CHECK(settings_controller.selected_row() == 4);
    settings_controller.move_setup_providers(6, 5, -1);
    CHECK(settings_controller.setup_provider_selection().selected_index == 4);
    settings_controller.move_setup_providers(6, 5, 99);
    const zclaw::PagedSelection setup_provider_bottom =
        settings_controller.setup_provider_selection();
    settings_controller.move_setup_providers(6, 5, 1);
    CHECK(settings_controller.setup_provider_selection().selected_index ==
           setup_provider_bottom.selected_index);
    CHECK(settings_controller.setup_provider_selection().scroll_offset ==
           setup_provider_bottom.scroll_offset);
    settings_controller.reset_view(SettingsView::Main, 5);
    settings_controller.move_rows(6, 1);
    CHECK(settings_controller.selected_row() == 5);
    settings_controller.move_rows(6, 1);
    CHECK(settings_controller.selected_row() == 5);
    settings_controller.reset_view(SettingsView::Setup, 2);
    CHECK(settings_controller.activation(2, 3, false).action ==
           SettingsActivationAction::StartSetup);
    CHECK(settings_controller.back_action(true, false) == SettingsBackAction::None);
    settings_controller.set_provider_edit_field(zclaw::ProviderEditField::Model);
    CHECK(settings_controller.provider_edit_field() == zclaw::ProviderEditField::Model);
    settings_controller.set_setup_edit_field(zclaw::SetupEditField::ApiKey);
    CHECK(settings_controller.setup_edit_field() == zclaw::SetupEditField::ApiKey);

    UiConfig presentation_config;
    presentation_config.agent_alias = "demo-agent";
    zclaw::SettingsPresentation settings_presentation =
        zclaw::present_settings_main(presentation_config);
    CHECK(settings_presentation.title == "ZClaw Settings");
    CHECK(settings_presentation.rows.size() == 6);
    CHECK(settings_presentation.rows[0].value == "Run");
    CHECK(settings_presentation.rows[3].value == "demo-agent");
    CHECK(settings_presentation.rows[4].value == "Webhook");
    CHECK(settings_presentation.rows[5].title == "UI Sounds");
    CHECK(settings_presentation.rows[5].value == "On");
    presentation_config.setup_complete = true;
    presentation_config.bearer_token = "token";
    settings_presentation = zclaw::present_authorization(presentation_config);
    CHECK(settings_presentation.rows[1].value == "Saved");
    CHECK(settings_presentation.rows[3].value == "WS");
    CHECK(zclaw::sound_cue_for_result(true) == zclaw::SoundCue::Receive);
    CHECK(zclaw::sound_cue_for_result(false) == zclaw::SoundCue::Error);

    settings_presentation = zclaw::present_setup(custom);
    CHECK(settings_presentation.rows.size() == 6);
    CHECK(settings_presentation.rows[0].value == "Custom");
    CHECK(settings_presentation.rows[4].title == "API Type");
    CHECK(settings_presentation.rows[4].value == "completions");
    CHECK(settings_presentation.rows[5].title == "Confirm");
    settings_presentation = zclaw::present_setup(ollama);
    CHECK(settings_presentation.rows.size() == 2);

    zclaw::PagedSelection presentation_selection{5, 1, 4};
    settings_presentation =
        zclaw::present_setup_providers(presentation_selection, 5);
    CHECK(settings_presentation.rows.size() == 5);
    CHECK(settings_presentation.rows.back().value == "Selected");
    settings_presentation =
        zclaw::present_providers(original, zclaw::PagedSelection{2, 1, 1}, 2);
    CHECK(settings_presentation.rows.size() == 2);
    CHECK(settings_presentation.rows[0].title == original[0].alias);
    CHECK(settings_presentation.rows[1].title == original[1].alias);
    settings_presentation = zclaw::present_provider_detail(original[0]);
    CHECK(settings_presentation.rows.size() == 6);
    CHECK(settings_presentation.rows[4].value == "set");
    CHECK(settings_presentation.rows[5].title == "API Type");
    CHECK(zclaw::present_setup_progress().rows.empty());

    REQUIRE(::setenv("HOME", dir, 1) == 0);
    CHECK(zclaw::paths::home_dir() == dir);
    CHECK(zclaw::paths::zeroclaw_dir() == std::string(dir) + "/.zeroclaw");
    CHECK(zclaw::paths::providers_config() ==
           std::string(dir) + "/.zeroclaw/zclaw_providers.tsv");
    UiConfig runtime_config;
    CHECK(zclaw::RuntimeState::first_run_needed(runtime_config));
    const std::string runtime_directory = zclaw::paths::zeroclaw_dir();
    const std::string runtime_config_path = zclaw::paths::zeroclaw_config();
    REQUIRE(::mkdir(runtime_directory.c_str(), 0700) == 0);
    CHECK(zclaw::RuntimeState::first_run_needed(runtime_config));
    {
        std::ofstream runtime_file(runtime_config_path);
        CHECK(!!runtime_file);
        runtime_file << "# test config\n";
    }
    CHECK(zclaw::RuntimeState::first_run_needed(runtime_config));
    runtime_config.setup_complete = true;
    CHECK(zclaw::RuntimeState::first_run_needed(runtime_config));
    runtime_config.bearer_token = "token";
    CHECK(!zclaw::RuntimeState::first_run_needed(runtime_config));

    zclaw::ApprovalController approvals;
    ApprovalRequest approval_request;
    approval_request.request_id = "request-1";
    CHECK(approvals.begin(approval_request));
    CHECK(approvals.pending());
    CHECK(approvals.pending_request("request-1"));
    CHECK(!approvals.pending_request("request-2"));
    CHECK(approvals.selected_decision() == "approve");
    approvals.move_selection(-1);
    CHECK(approvals.selected_index() == 2);
    CHECK(approvals.selected_decision() == "deny");
    bool answer_ok = false;
    std::thread answer_thread([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        answer_ok = approvals.answer("always");
    });
    const zclaw::ApprovalWaitResult approval_result =
        approvals.wait_for(approval_request.request_id, std::chrono::seconds(1));
    answer_thread.join();
    CHECK(answer_ok);
    CHECK(!approval_result.timed_out);
    CHECK(approval_result.decision == "always");
    CHECK(!approvals.pending());
    CHECK(!approvals.answer("approve"));

    CHECK(approvals.begin(approval_request));
    const zclaw::ApprovalWaitResult timeout_result =
        approvals.wait_for(approval_request.request_id, std::chrono::milliseconds(1));
    CHECK(timeout_result.timed_out);
    CHECK(timeout_result.decision == "deny");

    ApprovalRequest concurrent_request;
    concurrent_request.request_id = "request-2";
    zclaw::ApprovalController concurrent_approvals;
    std::promise<void> begin_gate;
    std::shared_future<void> begin_ready = begin_gate.get_future().share();
    std::future<bool> first_begin = std::async(std::launch::async, [&] {
        begin_ready.wait();
        return concurrent_approvals.begin(approval_request);
    });
    std::future<bool> second_begin = std::async(std::launch::async, [&] {
        begin_ready.wait();
        return concurrent_approvals.begin(concurrent_request);
    });
    begin_gate.set_value();
    const bool first_accepted = first_begin.get();
    const bool second_accepted = second_begin.get();
    CHECK(first_accepted != second_accepted);
    concurrent_approvals.cancel();

    CHECK(approvals.begin(approval_request));
    CHECK(!approvals.begin(concurrent_request));
    std::promise<zclaw::ApprovalWaitResult> primary_wait;
    std::future<zclaw::ApprovalWaitResult> primary_result = primary_wait.get_future();
    std::thread primary_waiter([&] {
        primary_wait.set_value(
            approvals.wait_for(approval_request.request_id, std::chrono::seconds(1)));
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const zclaw::ApprovalWaitResult duplicate_wait =
        approvals.wait_for(approval_request.request_id, std::chrono::milliseconds(1));
    CHECK(!duplicate_wait.timed_out);
    CHECK(duplicate_wait.decision == "deny");
    const zclaw::ApprovalWaitResult rejected_wait =
        approvals.wait_for(concurrent_request.request_id, std::chrono::milliseconds(1));
    CHECK(!rejected_wait.timed_out);
    CHECK(rejected_wait.decision == "deny");
    CHECK(approvals.answer("approve"));
    primary_waiter.join();
    CHECK(primary_result.get().decision == "approve");
    CHECK(!approvals.pending());

    CHECK(approvals.begin(concurrent_request));
    std::future<zclaw::ApprovalWaitResult> cancelled_result =
        std::async(std::launch::async, [&] {
            return approvals.wait_for(concurrent_request.request_id,
                                      std::chrono::seconds(1));
        });
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    approvals.cancel();
    CHECK(cancelled_result.get().decision == "deny");
    CHECK(!approvals.pending());
    CHECK(approvals.begin(approval_request));
    approvals.cancel();

    CHECK(approvals.begin(approval_request));
    std::future<zclaw::ApprovalWaitResult> shutdown_result =
        std::async(std::launch::async, [&] {
            return approvals.wait_for(approval_request.request_id,
                                      std::chrono::seconds(1));
        });
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    approvals.shutdown();
    CHECK(shutdown_result.get().decision == "deny");
    CHECK(!approvals.begin(approval_request));
    CHECK(!approvals.pending());

    struct CallbackTarget {
        int calls = 0;
    } callback_target;
    auto callback_lifetime =
        std::make_shared<zclaw::CallbackLifetime<CallbackTarget>>(&callback_target);
    std::function<void()> queued_callback = [callback_lifetime] {
        callback_lifetime->invoke([](CallbackTarget &target) { ++target.calls; });
    };
    queued_callback();
    CHECK(callback_target.calls == 1);
    callback_lifetime->invalidate();
    queued_callback();
    CHECK(callback_target.calls == 1);

    CallbackTarget concurrent_target;
    auto concurrent_lifetime =
        std::make_shared<zclaw::CallbackLifetime<CallbackTarget>>(&concurrent_target);
    std::promise<void> callback_entered;
    std::promise<void> release_callback;
    std::shared_future<void> callback_release = release_callback.get_future().share();
    std::future<bool> active_callback = std::async(std::launch::async, [&] {
        return concurrent_lifetime->invoke([&](CallbackTarget &target) {
            callback_entered.set_value();
            callback_release.wait();
            ++target.calls;
        });
    });
    callback_entered.get_future().wait();
    std::future<void> invalidation = std::async(std::launch::async, [&] {
        concurrent_lifetime->invalidate();
    });
    CHECK(invalidation.wait_for(std::chrono::milliseconds(5)) ==
           std::future_status::timeout);
    release_callback.set_value();
    CHECK(active_callback.get());
    invalidation.get();
    CHECK(concurrent_target.calls == 1);
    CHECK(!concurrent_lifetime->invoke(
        [](CallbackTarget &target) { ++target.calls; }));

    zclaw::TaskInbox task_inbox;
    CHECK(!task_inbox.active());
    CHECK(!task_inbox.post([] {}));
    task_inbox.activate();
    std::atomic<int> posted_count{0};
    std::vector<std::thread> task_posters;
    for (int thread_index = 0; thread_index < 4; ++thread_index) {
        task_posters.emplace_back([&task_inbox, &posted_count] {
            for (int task_index = 0; task_index < 25; ++task_index) {
                if (task_inbox.post([] {}))
                    posted_count.fetch_add(1);
            }
        });
    }
    for (std::thread &thread : task_posters)
        thread.join();
    CHECK(posted_count.load() == 100);
    std::vector<zclaw::TaskInbox::Task> pending_tasks = task_inbox.take_pending();
    CHECK(pending_tasks.size() == 100);
    task_inbox.post([] { CHECK(false); });
    task_inbox.shutdown();
    CHECK(!task_inbox.active());
    CHECK(task_inbox.take_pending().empty());
    CHECK(!task_inbox.post([] {}));

    const std::vector<ProviderConfig> replacement = {
        {"zclaw", "openai", "gpt-4.1-mini", "https://api.openai.com/v1", "new-key"},
    };
    CHECK(zclaw::save_provider_configs(path, replacement, &error));
    CHECK(zclaw::load_provider_configs(path, &loaded));
    CHECK((loaded.size() == 1 && same_provider(loaded[0], replacement[0])));

    {
        std::ofstream legacy(path, std::ios::trunc);
        CHECK(!!legacy);
        legacy << "legacy\tcustom\tmodel\\tname\thttps://example.com/v1\tkey\\\\value\n";
    }
    CHECK(zclaw::load_provider_configs(path, &loaded));
    REQUIRE(loaded.size() == 1);
    CHECK(loaded[0].alias == "legacy");
    CHECK(loaded[0].model == "model\tname");
    CHECK(loaded[0].api_key == "key\\value");

    const std::string blocked_parent = std::string(dir) + "/blocked-parent";
    {
        std::ofstream blocking_file(blocked_parent);
        CHECK(!!blocking_file);
    }
    CHECK(!zclaw::save_provider_configs(blocked_parent + "/providers.tsv",
                                         original, &error));
    CHECK(!error.empty());
    CHECK(zclaw::load_provider_configs(path, &loaded));
    CHECK((loaded.size() == 1 && loaded[0].alias == "legacy"));

    const std::string manager_path = std::string(dir) + "/managed.tsv";
    zclaw::ProviderManager provider_manager(manager_path);
    provider_manager.load();
    CHECK(provider_manager.providers().size() == zclaw::provider_preset_count());
    ProviderConfig managed_provider = {
        "managed", "openai-compatible", "managed-model", "https://managed.example/v1", "key"
    };
    std::size_t managed_index = 0;
    REQUIRE(provider_manager.add(managed_provider, &managed_index, &error));
    REQUIRE(managed_index == zclaw::provider_preset_count());
    managed_provider.model = "updated-model";
    CHECK(provider_manager.replace(managed_index, managed_provider, &error));
    CHECK(provider_manager.providers()[managed_index].model == "updated-model");
    ProviderConfig managed_setup = provider_manager.setup_provider();
    managed_setup.api_key = "setup-key";
    CHECK(provider_manager.update_setup_provider(managed_setup, &error));
    CHECK(provider_manager.setup_provider().api_key == "setup-key");
    const ProviderConfig custom_preset = zclaw::provider_preset(6);
    CHECK(provider_manager.activate(custom_preset, &error));
    CHECK(provider_manager.setup_provider().family == "custom");
    CHECK(provider_manager.erase(managed_index, zclaw::provider_preset(0), &error));

    zclaw::ProviderManager failing_manager(
        blocked_parent + "/deeper/providers.tsv");
    failing_manager.load();
    const std::vector<ProviderConfig> before_failed_add = failing_manager.providers();
    CHECK(!failing_manager.add(managed_provider, nullptr, &error));
    CHECK(failing_manager.providers().size() == before_failed_add.size());
    CHECK(failing_manager.setup_provider().family == before_failed_add.front().family);

    const std::string managed_ui_path = std::string(dir) + "/managed-ui.tsv";
    zclaw::UiConfigManager ui_config_manager(managed_ui_path);
    ui_config_manager.load();
    UiConfig managed_ui = ui_config_manager.config();
    managed_ui.agent_alias = "managed-agent";
    managed_ui.bearer_token = "managed-token";
    managed_ui.setup_complete = true;
    CHECK(ui_config_manager.update(managed_ui, &error));
    CHECK(ui_config_manager.config().agent_alias == "managed-agent");
    CHECK(ui_config_manager.clear_token(&error));
    CHECK(ui_config_manager.config().bearer_token.empty());
    zclaw::UiConfigManager reloaded_ui_config(managed_ui_path);
    reloaded_ui_config.load();
    CHECK(reloaded_ui_config.config().agent_alias == "managed-agent");
    CHECK(reloaded_ui_config.config().setup_complete);

    zclaw::UiConfigManager failing_ui_config(
        blocked_parent + "/deeper/ui.tsv");
    UiConfig failed_candidate = failing_ui_config.config();
    failed_candidate.agent_alias = "must-not-commit";
    CHECK(!failing_ui_config.update(failed_candidate, &error));
    CHECK(failing_ui_config.config().agent_alias == "zclaw");

    const std::string non_directory = std::string(dir) + "/not-a-directory";
    {
        std::ofstream file(non_directory);
        CHECK(!!file);
    }
    CHECK(!zclaw::ensure_private_parent_directory(
        non_directory + "/config.tsv", &error));
    CHECK(!error.empty());

    CHECK(zclaw::ProcessRunner::shell_quote("") == "''");
    CHECK(zclaw::ProcessRunner::shell_quote("plain value") == "'plain value'");
    CHECK(zclaw::ProcessRunner::shell_quote("it's") == "'it'\\''s'");
    const zclaw::CommandResult command_result =
        zclaw::ProcessRunner::run_shell("printf '  captured output  \\n'");
    CHECK(command_result.ok());
    CHECK(command_result.output == "captured output");
    CHECK(!zclaw::ProcessRunner::run_shell("false").ok());
    error.clear();
    CHECK(!zclaw::CliService().apply_config(nullptr, ProviderConfig{}, &error));
    CHECK(error == "Missing UI configuration.");

    const std::string risk_path = std::string(dir) + "/zeroclaw.toml";
    const std::string expected_risk =
        "[gateway]\nport = 42617\n\n[risk_profiles.default]\n";
    {
        std::ofstream risk_file(risk_path, std::ios::binary);
        CHECK(!!risk_file);
        risk_file << "[gateway]\nport = 42617";
    }
    CHECK(::chmod(risk_path.c_str(), 0640) == 0);
    CHECK(zclaw::RiskProfileStore().ensure_default(risk_path, &error));
    struct stat risk_state {};
    CHECK(::stat(risk_path.c_str(), &risk_state) == 0);
    CHECK((risk_state.st_mode & 0777) == 0640);
    std::ifstream stored_risk_file(risk_path, std::ios::binary);
    const std::string stored_risk(
        (std::istreambuf_iterator<char>(stored_risk_file)),
        std::istreambuf_iterator<char>());
    CHECK(stored_risk == expected_risk);
    CHECK(zclaw::RiskProfileStore().ensure_default(risk_path, &error));

    UiConfig invalid_transport_config;
    invalid_transport_config.webhook_url = "not-a-url";
    auto invalid_http_client = std::make_shared<zclaw::LhvHttpClient>();
    OperationResult transport_result;
    CHECK(zclaw::WebhookTransport(invalid_http_client).send(
        invalid_transport_config, "hello",
        [&transport_result](OperationResult result) {
            transport_result = std::move(result);
        }));
    CHECK(!transport_result.ok);
    CHECK(transport_result.text == "Webhook request failed.\nInvalid URL.");
    CHECK(zclaw::PairingService(invalid_http_client).pair(
        invalid_transport_config, "1234",
        [&transport_result](OperationResult result) {
            transport_result = std::move(result);
        }));
    CHECK(!transport_result.ok);
    CHECK(transport_result.text == "Pairing request failed.\nInvalid URL.");
    CHECK(zclaw::WebSocketTransport().send(
        invalid_transport_config, "hello", {},
        [&transport_result](OperationResult result) {
            transport_result = std::move(result);
        }));
    CHECK(!transport_result.ok);
    CHECK(transport_result.text == "WS chat failed.\nInvalid WebSocket URL.");

    CHECK(::unlink(path.c_str()) == 0);
    CHECK(::unlink(ui_path.c_str()) == 0);
    CHECK(::unlink(manager_path.c_str()) == 0);
    CHECK(::unlink(managed_ui_path.c_str()) == 0);
    CHECK(::unlink(blocked_parent.c_str()) == 0);
    CHECK(::unlink(non_directory.c_str()) == 0);
    CHECK(::unlink(runtime_config_path.c_str()) == 0);
    CHECK(::unlink(risk_path.c_str()) == 0);
    CHECK(::rmdir(runtime_directory.c_str()) == 0);
    CHECK(::rmdir(dir) == 0);
}
