/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_provider_manager.h"
#include "zclaw_provider_store.h"
#include "zclaw_ui_config_manager.h"
#include "zclaw_ui_config_store.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

TEST_CASE("zclaw config manager load")
{
    char directory[] = "/tmp/zclaw-manager-load-test-XXXXXX";
    const char *root = ::mkdtemp(directory);
    REQUIRE(root != nullptr);
    const std::filesystem::path base(root);
    const std::string provider_path = (base / "providers.tsv").string();
    const std::string ui_path = (base / "ui.tsv").string();
    std::string error;

    zclaw::ProviderManager providers(provider_path);
    CHECK(providers.load(&error) == zclaw::ConfigStoreLoadStatus::NotFound);
    CHECK(!providers.providers().empty());
    const std::string default_family = providers.setup_provider().family;

    std::ofstream(provider_path) << "damaged\n";
    CHECK(providers.load(&error) == zclaw::ConfigStoreLoadStatus::Invalid);
    CHECK(error == "Provider settings file is invalid.");
    CHECK(providers.setup_provider().family == default_family);

    const std::vector<zclaw::ProviderConfig> saved = {
        {"active", "custom", "model", "https://example.test", "key"},
    };
    CHECK(zclaw::save_provider_configs(provider_path, saved, &error));
    CHECK(providers.load(&error) == zclaw::ConfigStoreLoadStatus::Loaded);
    CHECK(providers.setup_provider().alias == "active");

    zclaw::UiConfigManager ui(ui_path);
    CHECK(ui.load(&error) == zclaw::ConfigStoreLoadStatus::NotFound);
    CHECK(ui.config().agent_alias == "zclaw");
    std::ofstream(ui_path) << "unknown\tvalue\nmalformed\n";
    CHECK(ui.load(&error) == zclaw::ConfigStoreLoadStatus::Invalid);
    CHECK(error == "UI settings file is invalid.");
    CHECK(ui.config().agent_alias == "zclaw");

    zclaw::UiConfig saved_ui;
    saved_ui.agent_alias = "loaded-agent";
    CHECK(zclaw::save_ui_config(ui_path, saved_ui, &error));
    CHECK(ui.load(&error) == zclaw::ConfigStoreLoadStatus::Loaded);
    CHECK(ui.config().agent_alias == "loaded-agent");

    error.clear();
    zclaw::UiConfigManager directory_as_file(base.string());
    CHECK(directory_as_file.load(&error) == zclaw::ConfigStoreLoadStatus::Error);
    CHECK(!error.empty());

    std::error_code ignored;
    std::filesystem::remove_all(base, ignored);
}
