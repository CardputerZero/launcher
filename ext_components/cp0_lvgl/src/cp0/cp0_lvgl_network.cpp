/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_lvgl_app.h"
#include "keyboard_input.h"  // LVGL_RUN_FLAGE
#include "hal_lvgl_bsp.h"
#include "cp0_status_pause.h"  // screen-off polling hold
#include "cp0_backlight_sysfs.hpp"
#include "../cp0_app_internal_utils.h"
#include "../cp0_network_api_contract.hpp"
#include "../cp0_callback_result.hpp"
#include "../cp0_signal_registration.hpp"
#include "cp0_network_policy.hpp"
#include "cp0_nm_status_client.hpp"
#include "cp0_process_commands.hpp"
#include "cp0_wifi_error_policy.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>

int cp0_network_list(cp0_netif_info_t *entries, int max_entries, int *out_count)
{
    if (!out_count)
        return -1;
    *out_count = 0;

    if (!entries || max_entries <= 0)
        return 0;

    struct ifaddrs *ifap = nullptr;
    if (getifaddrs(&ifap) != 0)
        return -1;

    for (struct ifaddrs *ifa = ifap; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
            continue;
        if (std::strcmp(ifa->ifa_name, "lo") == 0)
            continue;
        if (*out_count >= max_entries)
            break;

        cp0_netif_info_t *e = &entries[*out_count];
        cp0_copy_string(e->iface, sizeof(e->iface), ifa->ifa_name);
        struct sockaddr_in *sa = reinterpret_cast<struct sockaddr_in *>(ifa->ifa_addr);
        inet_ntop(AF_INET, &sa->sin_addr, e->ipv4, sizeof(e->ipv4));
        if (ifa->ifa_netmask) {
            struct sockaddr_in *nm = reinterpret_cast<struct sockaddr_in *>(ifa->ifa_netmask);
            inet_ntop(AF_INET, &nm->sin_addr, e->netmask, sizeof(e->netmask));
        } else {
            cp0_copy_string(e->netmask, sizeof(e->netmask), "N/A");
        }
        e->is_up = (ifa->ifa_flags & IFF_UP) ? 1 : 0;
        (*out_count)++;
    }
    freeifaddrs(ifap);
    return 0;
}

class WifiSystem
{
public:
    using callback_t = std::function<void(int, std::string)>;
    using arg_t = std::list<std::string>;

    WifiSystem()
    {
        update_status_cache();
        nm_client_ = std::make_unique<cp0_nm_status::Client>();
        nm_client_->start();
        worker_ = std::thread([this]() { poll_loop(); });
    }

    ~WifiSystem() { stop(); }

    void stop() noexcept
    {
        {
            // Pair the flag change with the wait mutex, otherwise a wait that is
            // about to block can miss the notification and stall shutdown.
            std::lock_guard<std::mutex> lock(wake_mutex_);
            running_.store(false);
        }
        wake_.notify_all();
        if (worker_.joinable()) worker_.join();
        if (nm_client_) nm_client_->stop();
    }

    void api_call(arg_t arg, callback_t callback)
    {
        cp0::CallbackResult result(std::move(callback));
        try {
        cp0::network::ApiRequest request;
        if (!cp0::network::parse_api_request(arg, request)) {
            result.complete(-1, cp0::network::invalid_api_request_message());
            return;
        }
        switch (request.command) {
        case cp0::network::ApiCommand::Status: {
            cp0_wifi_status_t st = get_status();
            result.complete(0, cp0::network::encode_status_payload(st));
            break;
        }
        case cp0::network::ApiCommand::Scan: {
            std::vector<cp0_wifi_ap_t> aps(static_cast<std::size_t>(request.scan_limit));
            int count = scan(aps.empty() ? nullptr : aps.data(), static_cast<int>(aps.size()));
            result.complete(count, count < 0 ? std::string() :
                cp0::network::encode_scan_payload(aps.data(), count));
            break;
        }
        case cp0::network::ApiCommand::Connect:
            result.complete(
                connect(request.ssid.c_str(), request.password.empty() ? nullptr : request.password.c_str()), "");
            break;
        case cp0::network::ApiCommand::ConnectHidden:
            result.complete(connect(request.ssid.c_str(),
                request.password.empty() ? nullptr : request.password.c_str(), true), "");
            break;
        case cp0::network::ApiCommand::Disconnect:
            result.complete(disconnect(), "");
            break;
        case cp0::network::ApiCommand::ProfileForget:
            result.complete(profile_forget(request.ssid.c_str()), "");
            break;
        case cp0::network::ApiCommand::ProfileExists:
            result.complete(profile_exists(request.ssid.c_str()), "");
            break;
        case cp0::network::ApiCommand::ProfileDisconnectActive:
            result.complete(profile_disconnect_active(), "");
            break;
        case cp0::network::ApiCommand::RadioEnabled:
            result.complete(radio_enabled(), "");
            break;
        case cp0::network::ApiCommand::RadioSetEnabled:
            result.complete(radio_set_enabled(request.radio_enabled), "");
            break;
        }
        } catch (...) {
            result.complete(-1, "network api failure");
        }
    }

    cp0_wifi_status_t get_status()
    {
        if (nm_client_ && nm_client_->available())
            return cp0_nm_status::build_status(nm_client_->snapshot());
        std::lock_guard<std::mutex> lock(mutex_);
        return cache_;
    }

    int scan(cp0_wifi_ap_t *out, int max_aps)
    {
        constexpr int kScanCommandTimeoutMs = 8000;
        std::string command_output;
        int command_result = cp0_process_commands::capture_argv_with_timeout(
            {"nmcli", "dev", "wifi", "rescan"}, command_output,
            kScanCommandTimeoutMs);
        if (command_result == -ETIMEDOUT) return CP0_WIFI_ERROR_TIMEOUT;
        if (command_result != 0) return cp0::wifi::classify_command_failure(command_output);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));

        std::string output;
        command_result = cp0_process_commands::capture_argv_with_timeout(
            {"nmcli", "-t", "-f", "SSID,SIGNAL,SECURITY,IN-USE",
             "dev", "wifi", "list"}, output, kScanCommandTimeoutMs);
        if (command_result == -ETIMEDOUT) return CP0_WIFI_ERROR_TIMEOUT;
        if (command_result != 0) return cp0::wifi::classify_command_failure(output);

        std::unordered_set<std::string> saved_profiles;
        std::string profiles_output;
        if (cp0_process_commands::capture_argv_with_timeout(
                {"nmcli", "-t", "--escape", "no", "-f", "UUID,TYPE,NAME", "con", "show"},
                profiles_output, kScanCommandTimeoutMs) == 0) {
            for (const auto &profile : cp0::network::parse_connection_profiles(profiles_output)) {
                if (profile.type != "802-11-wireless") continue;
                std::string profile_ssid;
                if (read_profile_ssid(profile.uuid, profile_ssid))
                    saved_profiles.insert(profile_ssid);
                else
                    // Older or externally-created profiles may not expose the
                    // SSID property. Keep the old name fallback in that case.
                    saved_profiles.insert(profile.name);
            }
        }

        std::vector<cp0_wifi_ap_t> aps;
        for (const auto &parsed : cp0::network::parse_scan_output(output)) {
            cp0_wifi_ap_t ap{};
            cp0_copy_string(ap.ssid, sizeof(ap.ssid), parsed.ssid);
            ap.signal = parsed.signal;
            cp0_copy_string(ap.security, sizeof(ap.security), parsed.security);
            ap.in_use = parsed.in_use ? 1 : 0;
            ap.saved = saved_profiles.count(parsed.ssid) != 0 ? 1 : 0;
            aps.push_back(ap);
        }

        const int count = static_cast<int>(aps.size());
        if (out && max_aps > 0) {
            const int copy_count = std::min(count, max_aps);
            for (int i = 0; i < copy_count; ++i)
                out[i] = aps[static_cast<size_t>(i)];
            return copy_count;
        }
        return count;
    }

    int connect(const char *ssid, const char *password, bool hidden = false)
    {
        static std::atomic<unsigned long long> next_attempt{0};
        const auto attempt = ++next_attempt;
        const auto started = std::chrono::steady_clock::now();
        const std::string secret = password ? password : "";
        // Redact before escaping so even credentials echoed by nmcli stay private.
        const auto log = [&](const char *stage, int result, std::string detail) {
            if (!secret.empty()) {
                for (std::size_t pos = 0; (pos = detail.find(secret, pos)) != std::string::npos;) {
                    detail.replace(pos, secret.size(), "<redacted>");
                    pos += sizeof("<redacted>") - 1;
                }
            }
            std::string line;
            for (const unsigned char ch : detail) {
                if (ch == '\n') line += "\\n";
                else if (ch == '\r') line += "\\r";
                else if (ch < 0x20 || ch == 0x7f) line += '?';
                else line += static_cast<char>(ch);
            }
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started).count();
            std::fprintf(stderr, "[wifi-connect] id=%llu stage=%s rc=%d elapsed_ms=%lld %s\n",
                         attempt, stage, result, static_cast<long long>(elapsed), line.c_str());
        };
        const auto log_status = [&](const char *stage, const cp0_wifi_status_t &status) {
            log(stage, 0, "connected=" + std::to_string(status.connected) +
                " ssid=\"" + status.ssid + "\" ip=\"" + status.ip + "\"");
        };
        const auto finish = [&](int result) {
            log("complete", result, "");
            return result;
        };
        log("begin", 0, "target=\"" + std::string(ssid ? ssid : "") +
            "\" hidden=" + std::to_string(hidden) + " password_supplied=" +
            std::to_string(!secret.empty()));
        if (!ssid || !ssid[0])
            return finish(-1);

        update_status_cache();
        const cp0_wifi_status_t current_status = get_status();
        log_status("before", current_status);
        if (current_status.connected && std::string(current_status.ssid) == ssid) {
            // A submitted password must be checked by a fresh activation.
            log("disconnect-begin", 0, "same target already active");
            const int disconnect_result = disconnect();
            log("disconnect-end", disconnect_result, "");
            if (disconnect_result != 0)
                return finish(disconnect_result);
            // Remove the active profile so NetworkManager cannot silently
            // reuse its previous credentials during the next activation.
            const int forget_result = profile_forget(ssid);
            log("forget-before-connect", forget_result, "");
            if (forget_result != 0 && forget_result != CP0_WIFI_ERROR_NOT_FOUND)
                return finish(forget_result);
        }

        constexpr const char *kActivationTimeoutSeconds = "20";
        const bool with_password = password && password[0];
        std::string output;
        int command_result = -1;
        auto run_connect = [&](std::vector<std::string> args) {
            log("activate-begin", 0, "mode=" + args[3] + " nmcli_wait_s=20 process_timeout_ms=25000");
            const auto command_started = std::chrono::steady_clock::now();
            const int result = cp0_process_commands::capture_argv_with_timeout(
                args, output, 25000);
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - command_started).count();
            log("activate-end", result, "command_ms=" + std::to_string(elapsed) +
                " output=\"" + output + "\"");
            return result;
        };
        if (with_password) {
            std::vector<std::string> args{"nmcli", "--wait", kActivationTimeoutSeconds,
                "dev", "wifi", "connect", ssid, "password", password};
            if (hidden) args.insert(args.end(), {"hidden", "yes"});
            command_result = run_connect(args);
            if (command_result != 0 && cp0::wifi::is_missing_key_management(output)) {
                // nmcli may fail while updating an existing profile's security settings.
                // Recreate it once, only when this request supplied fresh credentials.
                log("recover-profile-begin", command_result, "missing key-mgmt; recreate target profile");
                const int forget_result = profile_forget(ssid);
                log("recover-profile-end", forget_result, "");
                if (forget_result != 0 && forget_result != CP0_WIFI_ERROR_NOT_FOUND)
                    return finish(forget_result);
                log("retry", 0, "attempt=2 max_attempts=2");
                command_result = run_connect(args);
            }
        } else if (hidden) {
            command_result = run_connect({"nmcli", "--wait", kActivationTimeoutSeconds,
                "dev", "wifi", "connect", ssid, "hidden", "yes"});
        } else {
            command_result = run_connect({"nmcli", "--wait", kActivationTimeoutSeconds,
                "con", "up", "id", ssid});
            if (command_result != 0) {
                command_result = run_connect({"nmcli", "--wait", kActivationTimeoutSeconds,
                    "dev", "wifi", "connect", ssid});
            }
        }

        // nmcli can return once the Wi-Fi link is activated while DHCP is
        // still completing. Keep the IPv4 success requirement, but allow the
        // address a short time to appear before declaring the connection bad.
        if (command_result == 0) {
            log("wait-ip-begin", 0, "timeout_ms=5000");
            const auto deadline = std::chrono::steady_clock::now() +
                                  std::chrono::seconds(5);
            cp0_wifi_status_t previous{};
            bool have_previous = false;
            for (;;) {
                update_status_cache();
                const cp0_wifi_status_t pending = get_status();
                if (!have_previous || pending.connected != previous.connected ||
                    std::strcmp(pending.ssid, previous.ssid) != 0 ||
                    std::strcmp(pending.ip, previous.ip) != 0) {
                    log_status("wait-ip-state", pending);
                    previous = pending;
                    have_previous = true;
                }
                if (pending.connected && std::string(pending.ssid) == ssid &&
                    pending.ip[0] != '\0')
                    break;
                if (std::chrono::steady_clock::now() >= deadline)
                    break;
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
        update_status_cache();
        const cp0_wifi_status_t status = get_status();
        log_status("after-activation", status);
        // NetworkManager may report an activated Wi-Fi link before DHCP has
        // completed. Treat that intermediate state as a failed connection so
        // callers never surface a connected screen without a usable address.
        const bool same_active_network =
            command_result == 0 && status.connected && std::string(status.ssid) == ssid;
        if (same_active_network && status.ip[0] != '\0')
            return finish(0);

        // Failed. When the user just entered a password, nmcli may have saved a
        // profile with that wrong password (named after the SSID). Delete it so the
        // password is never persisted and the next attempt must re-enter it (#69).
        if (with_password) {
            log("cleanup-begin", 0, "forget target profile after failed connection");
            const int cleanup_result = profile_forget(ssid);
            log("cleanup-end", cleanup_result, "");
        }
        if (same_active_network)
            return finish(CP0_WIFI_ERROR_IP_CONFIG);
        if (command_result == -ETIMEDOUT) return finish(CP0_WIFI_ERROR_TIMEOUT);
        return finish(cp0::wifi::classify_command_failure(output));
    }

    int disconnect()
    {
        int ret = profile_disconnect_active();
        update_status_cache();
        return ret;
    }

    int profile_forget(const char *ssid)
    {
        if (!ssid || !ssid[0])
            return -1;
        std::string profiles_output;
        const int list_result = cp0_process_commands::capture_argv_with_timeout(
            {"nmcli", "-t", "--escape", "no", "-f", "UUID,TYPE,NAME", "con", "show"},
            profiles_output, 5000);
        if (list_result != 0) return list_result;

        int deleted = 0;
        std::string output;
        for (const auto &profile : cp0::network::parse_connection_profiles(profiles_output)) {
            if (profile.type != "802-11-wireless") continue;
            std::string profile_ssid;
            const bool has_profile_ssid = read_profile_ssid(profile.uuid, profile_ssid);
            if ((has_profile_ssid && profile_ssid != ssid) ||
                (!has_profile_ssid && profile.name != ssid))
                continue;
            const int delete_result = cp0_process_commands::capture_argv_with_timeout(
                {"nmcli", "con", "delete", "uuid", profile.uuid}, output, 5000);
            if (delete_result != 0) return delete_result;
            ++deleted;
        }
        return deleted > 0 ? 0 : CP0_WIFI_ERROR_NOT_FOUND;
    }

    static bool read_profile_ssid(const std::string &uuid, std::string &ssid)
    {
        ssid.clear();
        std::string output;
        if (uuid.empty() || cp0_process_commands::capture_argv_with_timeout(
                {"nmcli", "-t", "--escape", "no", "-g", "802-11-wireless.ssid",
                 "con", "show", "uuid", uuid},
                output, 5000) != 0)
            return false;
        while (!output.empty() && (output.back() == '\n' || output.back() == '\r'))
            output.pop_back();
        if (output.empty()) return false;
        ssid = std::move(output);
        return true;
    }

    int profile_exists(const char *ssid)
    {
        if (!ssid || !ssid[0])
            return 0;
        std::string output;
        if (cp0_process_commands::capture_argv_with_timeout(
                {"nmcli", "-t", "--escape", "no", "-f", "UUID,TYPE,NAME", "con", "show"},
                output, 5000) != 0)
            return 0;
        for (const auto &profile : cp0::network::parse_connection_profiles(output)) {
            if (profile.type != "802-11-wireless") continue;
            std::string profile_ssid;
            if ((read_profile_ssid(profile.uuid, profile_ssid) && profile_ssid == ssid) ||
                (profile_ssid.empty() && profile.name == ssid))
                return 1;
        }
        return 0;
    }

    int profile_disconnect_active()
    {
        // `con show --active` can list Ethernet before Wi-Fi. Disconnect by
        // the active Wi-Fi device so forgetting a Wi-Fi profile cannot bring
        // down eth0 as a side effect.
        std::string device_output;
        if (cp0_process_commands::capture_argv_with_timeout(
                {"nmcli", "-t", "-f", "DEVICE,TYPE,STATE,CONNECTION",
                 "dev", "status"}, device_output, 5000) != 0)
            return CP0_WIFI_ERROR_SERVICE;

        const std::string wifi_iface = cp0::network::parse_device_status(device_output).wifi_interface;
        if (wifi_iface.empty())
            return CP0_WIFI_ERROR_NOT_FOUND;

        std::string output;
        return cp0_process_commands::capture_argv_with_timeout(
            {"nmcli", "dev", "disconnect", wifi_iface}, output, 5000);
    }

    int radio_enabled()
    {
        std::string output;
        if (cp0_process_commands::capture_argv_with_timeout(
                {"nmcli", "radio", "wifi"}, output, 5000) != 0)
            return 0;
        return cp0::network::parse_radio_enabled(output) ? 1 : 0;
    }

    int radio_set_enabled(bool enabled)
    {
        std::string output;
        int ret = cp0_process_commands::capture_argv_with_timeout(
            {"nmcli", "radio", "wifi", enabled ? "on" : "off"}, output, 5000);
        update_status_cache();
        return ret;
    }

private:
    std::mutex mutex_;
    cp0_wifi_status_t cache_{};
    std::unique_ptr<cp0_nm_status::Client> nm_client_;
    std::thread worker_;
    std::atomic<bool> running_{true};
    std::condition_variable wake_;
    std::mutex wake_mutex_;

    // Each refresh starts two nmcli processes (~0.2 s of CPU on the device, plus work in
    // NetworkManager and the system bus). Refresh every 3 s only while the status can be
    // seen: the launcher in the foreground and the backlight on. Otherwise every 60 s.
    static constexpr auto kVisiblePollInterval = std::chrono::seconds(3);
    static constexpr auto kHiddenPollInterval = std::chrono::seconds(60);

    static bool status_visible()
    {
        if (LVGL_RUN_FLAGE != 1) return false;  // another app owns the screen
        const std::string path = cp0::backlight::brightness_path();
        FILE *fp = path.empty() ? nullptr : std::fopen(path.c_str(), "r");
        if (!fp) return true;
        int level = 1;
        if (std::fscanf(fp, "%d", &level) != 1) level = 1;
        std::fclose(fp);
        return level > 0;
    }

    void poll_loop()
    {
        // The GDBus client pushes updates while NetworkManager is reachable, so
        // the nmcli poll only runs as a fallback when it is not available.
        static constexpr auto kDbusWaitInterval = std::chrono::seconds(5);
        auto last_refresh = std::chrono::steady_clock::time_point{};
        bool dbus_was_available = false;
        while (running_.load()) {
            if (nm_client_ && nm_client_->available()) {
                dbus_was_available = true;
                std::unique_lock<std::mutex> lock(wake_mutex_);
                wake_.wait_for(lock, kDbusWaitInterval,
                               [this] { return !running_.load(); });
                continue;
            }
            if (dbus_was_available) {
                // The cached status froze while D-Bus was authoritative: refresh
                // it once instead of serving stale data until the next interval.
                dbus_was_available = false;
                last_refresh = std::chrono::steady_clock::time_point{};
            }
            const auto now = std::chrono::steady_clock::now();
            if (cp0_status_pause_get()) {
                /* The panel is dark: hold all status polling instead of the
                 * 60 s hidden backstop.  Wi-Fi itself stays connected; the
                 * cache refreshes right after the flag clears (last_refresh
                 * reset below makes the first awake iteration refresh). */
                last_refresh = std::chrono::steady_clock::time_point{};
                std::unique_lock<std::mutex> lock(wake_mutex_);
                wake_.wait_for(lock, kVisiblePollInterval,
                               [this] { return !running_.load(); });
                continue;
            }
            if (last_refresh == std::chrono::steady_clock::time_point{} || status_visible() ||
                now - last_refresh >= kHiddenPollInterval) {
                update_status_cache();
                last_refresh = std::chrono::steady_clock::now();
            }
            std::unique_lock<std::mutex> lock(wake_mutex_);
            wake_.wait_for(lock, kVisiblePollInterval,
                           [this] { return !running_.load(); });
        }
    }

    void update_status_cache()
    {
        // While the D-Bus snapshot is authoritative, user-triggered actions must
        // not spawn nmcli either; the fallback path stays intact when it is not.
        if (nm_client_ && nm_client_->available()) return;
        cp0_wifi_status_t st{};
        read_status(st);
        std::lock_guard<std::mutex> lock(mutex_);
        cache_ = st;
    }

    static void read_status(cp0_wifi_status_t &st)
    {
        std::string output;
        std::string wifi_iface;



        if (cp0_process_commands::capture_argv_with_timeout(
                {"nmcli", "-t", "-f", "DEVICE,TYPE,STATE,CONNECTION", "dev", "status"},
                output, 2000) == 0) {
            const auto parsed = cp0::network::parse_device_status(output);
            st.connected = parsed.connected ? 1 : 0;
            st.ethernet = parsed.ethernet ? 1 : 0;
            wifi_iface = parsed.wifi_interface;
            cp0_copy_string(st.ssid, sizeof(st.ssid), parsed.ssid);
        }

        if (!st.connected)
            return;

        if (wifi_iface.empty())
            wifi_iface = "wlan0";

        output.clear();
        if (cp0_process_commands::capture_argv_with_timeout(
                {"nmcli", "-t", "-f", "IN-USE,SIGNAL,SSID", "dev", "wifi", "list",
                 "--rescan", "no"}, output, 2000) == 0) {
            cp0::network::Status parsed;
            parsed.ssid = st.ssid;
            cp0::network::apply_active_wifi(output, parsed);
            st.signal = parsed.signal;
            cp0_copy_string(st.ssid, sizeof(st.ssid), parsed.ssid);
        }

        output.clear();
        if (cp0_process_commands::capture_argv_with_timeout(
                {"ip", "-4", "-o", "addr", "show", wifi_iface}, output, 2000) == 0) {
            cp0_copy_string(st.ip, sizeof(st.ip), cp0::network::parse_ipv4_address(output));
        }
    }

    static std::string active_connection_name()
    {
        std::string output;
        if (cp0_process_commands::capture_argv_with_timeout(
                {"nmcli", "-t", "-f", "NAME", "con", "show", "--active"},
                output, 5000) != 0)
            return {};
        return cp0::network::first_active_connection(output);
    }
};

using WifiRegistration = cp0::SignalRegistration<decltype(cp0_signal_wifi_api)>;

struct WifiRuntime {
    std::mutex mutex;
    WifiRegistration registration;
    std::shared_ptr<WifiSystem> service;
};

WifiRuntime &wifi_runtime()
{
    static WifiRuntime runtime;
    return runtime;
}

extern "C" void init_wifi(void)
{
    static std::once_flag initialized;
    std::call_once(initialized, []() {
        auto wifi = std::make_shared<WifiSystem>();
        WifiRuntime &runtime = wifi_runtime();
        if (!runtime.registration.replace(
                cp0_signal_wifi_api,
                [wifi](std::list<std::string> arg,
                       std::function<void(int, std::string)> callback) {
                    wifi->api_call(std::move(arg), std::move(callback));
                }))
            return;
        std::lock_guard<std::mutex> lock(runtime.mutex);
        runtime.service = std::move(wifi);
    });
}

extern "C" void deinit_wifi(void)
{
    WifiRuntime &runtime = wifi_runtime();
    runtime.registration.reset();
    std::shared_ptr<WifiSystem> wifi;
    {
        std::lock_guard<std::mutex> lock(runtime.mutex);
        wifi = std::move(runtime.service);
    }
    if (wifi) wifi->stop();
}
