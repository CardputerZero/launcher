/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../../../SDK/components/utilities/include/doctest.h"

#include "wizard_model.h"
#include "wizard_input_context.hpp"

#include <set>
#include <string>

TEST_CASE("wizard model input contexts, timezones, validation and retry policy")
{
    using namespace launch_wizard;

    WizardModel model;
    CHECK_MESSAGE((wizard_input_context(model) == KBD_INPUT_CONTEXT_NAVIGATION),
                  "welcome must use navigation input context");
    model.screen = Screen::Hostname;
    CHECK_MESSAGE((wizard_input_context(model) == KBD_INPUT_CONTEXT_TEXT),
                  "hostname must use text input context");
    model.screen = Screen::EthernetConfig;
    model.ethernet_dhcp = true;
    CHECK_MESSAGE((wizard_input_context(model) == KBD_INPUT_CONTEXT_NAVIGATION),
                  "DHCP selector must use navigation input context");
    model.ethernet_dhcp = false;
    model.ethernet_focus = 1;
    CHECK_MESSAGE((wizard_input_context(model) == KBD_INPUT_CONTEXT_TEXT),
                  "static address must use text input context");
    model.screen = Screen::Welcome;
    CHECK_MESSAGE((model.screen == Screen::Welcome), "model must start at welcome");
    CHECK_MESSAGE((model.password == "pi" && model.confirm == "pi"),
                  "default account credentials must be pi/pi");
    CHECK_MESSAGE((model.current_timezone().name == std::string("Asia/Shanghai")),
                  "default timezone must be Shanghai");
    CHECK_MESSAGE((model.timezone_mode == TimezoneMode::Standard),
                  "time mode must default to winter");
    CHECK_MESSAGE((timezone_mode_count(kTimezones[6]) == 2 &&
                   timezone_mode_count(kTimezones[25]) == 1 &&
                   timezone_supports_daylight(kTimezones[30])),
                  "time mode count did not follow the DST mapping");
    CHECK_MESSAGE((model.current_timezone().label == std::string("UTC+08:00")),
                  "default timezone label must be UTC+08:00");
    std::set<std::string> timezone_labels;
    std::set<std::string> timezone_names;
    for (const Timezone &timezone : kTimezones) {
        CHECK_MESSAGE((timezone.name != nullptr &&
                       std::string(timezone.name).find('/') != std::string::npos),
                      "every UTC option must map to a zoneinfo name");
        CHECK_MESSAGE((timezone_names.insert(timezone.name).second),
                      "timezone mappings must be unique");
        const std::string label = timezone.label;
        CHECK_MESSAGE((label.size() == 9 && label.compare(0, 3, "UTC") == 0 &&
                       (label[3] == '+' || label[3] == '-') && label[6] == ':'),
                      "timezone label must use UTC+HH:MM or UTC-HH:MM");
        CHECK_MESSAGE((timezone_labels.insert(label).second),
                      "timezone labels must be unique");
    }
    CHECK_MESSAGE((std::string(kTimezones[3].name) == "America/Los_Angeles" &&
                   std::string(kTimezones[3].label) == "UTC-08:00"),
                  "UTC-08:00 must support Los Angeles seasonal time");
    CHECK_MESSAGE((std::string(kTimezones[6].name) == "America/New_York" &&
                   std::string(kTimezones[6].label) == "UTC-05:00"),
                  "UTC-05:00 must support New York seasonal time");
    CHECK_MESSAGE((std::string(kTimezones[12].name) == "Europe/London" &&
                   std::string(kTimezones[12].label) == "UTC+00:00"),
                  "UTC+00:00 must support London seasonal time");
    CHECK_MESSAGE((kTimezoneCount == 36),
                  "timezone list must retain all 36 UTC offsets");
    CHECK_MESSAGE((std::string(kTimezones[25].name) == "Asia/Shanghai" &&
                   std::string(kTimezones[25].label) == "UTC+08:00"),
                  "UTC+08:00 must map to Shanghai");
    CHECK_MESSAGE((timezone_offset_minutes(kTimezones[6], TimezoneMode::Standard) == -300 &&
                   timezone_offset_minutes(kTimezones[6], TimezoneMode::Daylight) == -240),
                  "New York winter/summer offsets must be UTC-5/UTC-4");
    CHECK_MESSAGE((timezone_offset_minutes(kTimezones[30], TimezoneMode::Daylight) == 660),
                  "Lord Howe daylight adjustment must be 30 minutes");
    std::string error;
    CHECK_MESSAGE((validate_username("cardputer", error)), "ordinary username rejected");
    CHECK_MESSAGE((!validate_username("root", error)), "root username accepted");
    CHECK_MESSAGE((validate_hostname("CardputerZero", error)), "default hostname rejected");
    CHECK_MESSAGE((!validate_hostname("bad host", error)), "hostname with spaces accepted");
    CHECK_MESSAGE((validate_wifi_ssid("Hidden Wi-Fi", error)), "valid Wi-Fi SSID rejected");
    CHECK_MESSAGE((!validate_wifi_ssid("", error)), "empty Wi-Fi SSID accepted");
    CHECK_MESSAGE((!validate_wifi_ssid(std::string(33, 'x'), error)), "oversized Wi-Fi SSID accepted");
    CHECK_MESSAGE((classify_wifi_security("") == WifiSecurity::Open),
                  "empty security must mean open Wi-Fi");
    CHECK_MESSAGE((classify_wifi_security("WPA2 WPA3") == WifiSecurity::Personal),
                  "WPA personal security not recognized");
    CHECK_MESSAGE((classify_wifi_security("WPA2 802.1X") == WifiSecurity::Enterprise),
                  "enterprise security not recognized");
    CHECK_MESSAGE((validate_wifi_credentials("Open", "", "", false, error)),
                  "open network rejected");
    CHECK_MESSAGE((!validate_wifi_credentials("Open", "", "unexpected", false, error)),
                  "open network accepted a password");
    CHECK_MESSAGE((!validate_wifi_credentials("Home", "WPA2", "1234567", false, error)),
                  "7-byte WPA password accepted");
    CHECK_MESSAGE((validate_wifi_credentials("Home", "WPA2", "12345678", false, error)),
                  "8-byte WPA password rejected");
    CHECK_MESSAGE((validate_wifi_credentials("Home", "WPA3", std::string(63, 'p'), false, error)),
                  "63-byte WPA password rejected");
    CHECK_MESSAGE((validate_wifi_credentials("Home", "WPA2", std::string(64, 'a'), false, error)),
                  "64-hex WPA key rejected");
    CHECK_MESSAGE((!validate_wifi_credentials("Home", "WPA2", std::string(64, 'z'), false, error)),
                  "64-byte non-hex WPA password accepted");
    CHECK_MESSAGE((validate_wifi_credentials("Home", "WPA2",
                                             std::string("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9"),
                                             false, error)),
                  "8-byte UTF-8 WPA password rejected");
    CHECK_MESSAGE((!validate_wifi_credentials("Home", "WPA2",
                                              std::string("\xC3\xA9\xC3\xA9\xC3\xA9"),
                                              false, error)),
                  "6-byte UTF-8 WPA password accepted");
    CHECK_MESSAGE((validate_wifi_credentials("Home", "WPA2", std::string(63, '\x7f'), false, error)),
                  "63-byte WPA boundary rejected");
    CHECK_MESSAGE((!validate_wifi_credentials("Corp", "WPA2 802.1X", "12345678", false, error)),
                  "enterprise Wi-Fi accepted");
    CHECK_MESSAGE((validate_wifi_credentials("HiddenOpen", "", "", true, error)),
                  "hidden open network rejected");
    CHECK_MESSAGE((validate_wifi_credentials("HiddenWpa", "", "12345678", true, error)),
                  "hidden WPA network rejected");
    WifiScanRetryPolicy retry_policy;
    for (int attempt = 1; attempt < kWifiMaxAutomaticScans; ++attempt)
        CHECK_MESSAGE((retry_policy.observe(0, 0) == WifiScanDecision::Retry),
                      "empty scan stopped before retry limit");
    CHECK_MESSAGE((retry_policy.observe(0, 1) == WifiScanDecision::Results),
                  "fourth scan results did not stop retries");
    retry_policy.reset();
    for (int attempt = 1; attempt < kWifiMaxAutomaticScans; ++attempt)
        CHECK_MESSAGE((retry_policy.observe(0, 0) == WifiScanDecision::Retry),
                      "persistent empty scan stopped too early");
    CHECK_MESSAGE((retry_policy.observe(0, 0) == WifiScanDecision::Empty),
                  "persistent empty scan did not converge to Empty");
    retry_policy.reset();
    for (int attempt = 1; attempt < kWifiMaxAutomaticScans; ++attempt)
        CHECK_MESSAGE((retry_policy.observe(-1, 0) == WifiScanDecision::Retry),
                      "transient scan error stopped before retry limit");
    CHECK_MESSAGE((retry_policy.observe(-1, 0) == WifiScanDecision::Error),
                  "persistent scan error did not converge to Error");
    retry_policy.reset();
    CHECK_MESSAGE((retry_policy.attempts() == 0 &&
                   retry_policy.observe(0, 0) == WifiScanDecision::Retry),
                  "manual rescan did not reset retry policy");
    CHECK_MESSAGE((valid_ipv4_cidr("192.168.1.4/24")), "valid CIDR rejected");
    CHECK_MESSAGE((!valid_ipv4_cidr("192.168.1.4/33")), "invalid CIDR accepted");

    model.ethernet_dhcp = false;
    CHECK_MESSAGE((validate_ethernet_config(model).empty()), "default static network rejected");
    model.ethernet_gateway = "999.1.1.1";
    CHECK_MESSAGE((validate_ethernet_config(model) == "Invalid gateway"),
                  "invalid gateway not diagnosed");
}
