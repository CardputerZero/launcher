/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_provider_form_model.h"
#include "zclaw_panel_lifecycle.h"
#include "zclaw_settings_navigation_model.h"

#include <string>

TEST_CASE("panel lifecycle mount/open/close transitions")
{
    zclaw::PanelLifecycle panel;
    CHECK((!panel.mounted() && !panel.animating()));
    CHECK(panel.mount());
    CHECK((!panel.mount() && panel.mounted()));
    CHECK((panel.begin_open() && panel.animating()));
    CHECK(!panel.begin_close());
    CHECK(!panel.complete_animation());
    CHECK((panel.mounted() && !panel.animating()));
    CHECK((panel.begin_close() && panel.animating()));
    CHECK(panel.complete_animation());
    CHECK((!panel.mounted() && !panel.animating()));
    CHECK(panel.mount());
    CHECK(panel.begin_close());
    panel.release();
    CHECK((!panel.mounted() && !panel.complete_animation()));
}

TEST_CASE("provider form rules and setup validation")
{
    using zclaw::ProviderEditField;
    using zclaw::SetupEditField;
    using zclaw::SetupValidation;

    zclaw::ProviderConfig hosted = {"zclaw", "openai", "gpt", "https://api.example", ""};
    CHECK(zclaw::setup_edit_field_for_row(hosted, 1) == SetupEditField::ApiKey);
    CHECK(zclaw::setup_edit_field_for_row(hosted, 2) == SetupEditField::None);
    SetupValidation validation = zclaw::validate_setup_provider(hosted);
    CHECK((!validation.valid && validation.row == 1));
    hosted.api_key = "key";
    CHECK(zclaw::validate_setup_provider(hosted).valid);

    zclaw::ProviderConfig custom = {"zclaw", "custom", "", "", ""};
    CHECK(zclaw::setup_edit_field_for_row(custom, 1) == SetupEditField::Uri);
    CHECK(zclaw::setup_edit_field_for_row(custom, 2) == SetupEditField::ApiKey);
    CHECK(zclaw::setup_edit_field_for_row(custom, 3) == SetupEditField::Model);
    CHECK(zclaw::setup_edit_field_for_row(custom, 4) == SetupEditField::WireApi);
    CHECK(custom.wire_api == "completions");
    zclaw::toggle_wire_api(&custom);
    CHECK(custom.wire_api == "responses");
    zclaw::toggle_wire_api(&custom);
    CHECK(custom.wire_api == "completions");
    validation = zclaw::validate_setup_provider(custom);
    CHECK((!validation.valid && validation.row == 2));
    custom.api_key = "key";
    custom.uri = "ftp://invalid";
    validation = zclaw::validate_setup_provider(custom);
    CHECK((!validation.valid && validation.row == 1));
    custom.uri = "https://example.com/v1";
    validation = zclaw::validate_setup_provider(custom);
    CHECK((!validation.valid && validation.row == 3));
    custom.model = "model";
    CHECK(zclaw::validate_setup_provider(custom).valid);

    const zclaw::ProviderConfig ollama = {"local", "ollama", "llama", "", ""};
    CHECK(zclaw::setup_edit_field_for_row(ollama, 1) == SetupEditField::None);
    CHECK(zclaw::validate_setup_provider(ollama).valid);

    CHECK(zclaw::provider_edit_field_for_row(3) == ProviderEditField::Uri);
    CHECK(zclaw::provider_edit_field_for_row(5) == ProviderEditField::WireApi);
    std::string *editable_uri =
        zclaw::provider_field_value(&custom, ProviderEditField::Uri);
    REQUIRE(editable_uri);
    *editable_uri = "https://changed.example/v1";
    CHECK(custom.uri == "https://changed.example/v1");
    CHECK(zclaw::provider_field_value(nullptr, ProviderEditField::Uri) == nullptr);
    CHECK(zclaw::provider_field_value(&custom, ProviderEditField::None) == nullptr);
}

TEST_CASE("settings back and activation rules")
{
    using zclaw::SettingsActivationAction;
    using zclaw::SettingsBackAction;
    using zclaw::SettingsView;

    CHECK(zclaw::settings_back_action(SettingsView::Setup, true, false) ==
          SettingsBackAction::None);
    CHECK(zclaw::settings_back_action(SettingsView::Setup, false, true) ==
          SettingsBackAction::ShowSetupProviders);
    CHECK(zclaw::settings_back_action(SettingsView::Setup, false, false) ==
          SettingsBackAction::Close);
    CHECK(zclaw::settings_back_action(SettingsView::SetupProviders, false, true) ==
          SettingsBackAction::Quit);
    CHECK(zclaw::settings_back_action(SettingsView::SetupProviders, false, false) ==
          SettingsBackAction::ShowSetup);
    CHECK(zclaw::settings_back_action(SettingsView::Authorization, false, false) ==
          SettingsBackAction::Close);
    CHECK(zclaw::settings_back_action(SettingsView::Main, false, false) ==
          SettingsBackAction::Close);
    CHECK(zclaw::settings_back_action(SettingsView::ProviderDetail, false, false) ==
          SettingsBackAction::ShowProviders);
    CHECK(zclaw::settings_back_action(SettingsView::Providers, false, false) ==
          SettingsBackAction::ShowMain);

    zclaw::SettingsActivationContext context;
    context.view = SettingsView::Setup;
    context.setup_initialize_row = 2;
    CHECK(zclaw::settings_activation(context).action ==
          SettingsActivationAction::ShowSetupProviders);
    context.selected_row = 1;
    CHECK(zclaw::settings_activation(context).action ==
          SettingsActivationAction::EditSetupField);
    context.selected_row = 2;
    CHECK(zclaw::settings_activation(context).action == SettingsActivationAction::StartSetup);
    context.setup_in_flight = true;
    CHECK(zclaw::settings_activation(context).action == SettingsActivationAction::None);

    context = {};
    context.view = SettingsView::SetupProviders;
    CHECK(zclaw::settings_activation(context).action ==
          SettingsActivationAction::SelectSetupProvider);
    context.view = SettingsView::Authorization;
    CHECK(zclaw::settings_activation(context).action ==
          SettingsActivationAction::EnterPairingCode);
    context.selected_row = 4;
    CHECK(zclaw::settings_activation(context).action == SettingsActivationAction::ClearToken);
    context.selected_row = 2;
    CHECK(zclaw::settings_activation(context).action == SettingsActivationAction::None);

    context.view = SettingsView::Main;
    context.selected_row = 0;
    CHECK(zclaw::settings_activation(context).action == SettingsActivationAction::ShowSetup);
    context.selected_row = 1;
    CHECK(zclaw::settings_activation(context).action ==
          SettingsActivationAction::ShowAuthorization);
    context.selected_row = 2;
    CHECK(zclaw::settings_activation(context).action == SettingsActivationAction::ShowProviders);
    context.selected_row = 5;
    CHECK(zclaw::settings_activation(context).action ==
          SettingsActivationAction::ToggleUiSounds);

    context.view = SettingsView::Providers;
    context.provider_count = 3;
    context.provider_scroll = 0;
    context.selected_row = 0;
    CHECK(zclaw::settings_activation(context).action == SettingsActivationAction::AddProvider);
    context.provider_scroll = 1;
    context.selected_row = 1;
    const zclaw::SettingsActivation provider_activation = zclaw::settings_activation(context);
    CHECK(provider_activation.action == SettingsActivationAction::ShowProviderDetail);
    CHECK(provider_activation.provider_index == 1);
    context.provider_scroll = 3;
    context.selected_row = 1;
    CHECK(zclaw::settings_activation(context).action == SettingsActivationAction::None);
    context.view = SettingsView::ProviderDetail;
    CHECK(zclaw::settings_activation(context).action ==
          SettingsActivationAction::EditProviderField);
}
