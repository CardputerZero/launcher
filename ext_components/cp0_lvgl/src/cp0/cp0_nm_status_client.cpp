/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_nm_status_client.hpp"

#include "cp0_lvgl_log.h"

#include <gio/gio.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>

namespace cp0_nm_status {

namespace {

constexpr const char *kNmName = "org.freedesktop.NetworkManager";
constexpr const char *kNmPath = "/org/freedesktop/NetworkManager";
constexpr const char *kNmInterface = "org.freedesktop.NetworkManager";
constexpr const char *kDeviceInterface = "org.freedesktop.NetworkManager.Device";
constexpr const char *kWirelessInterface = "org.freedesktop.NetworkManager.Device.Wireless";
constexpr const char *kAccessPointInterface = "org.freedesktop.NetworkManager.AccessPoint";

/* One debounce for every property burst; the source is never stacked. */
constexpr guint kDebounceIntervalMs = 200;
/*
 * NetworkManager marks a Wi-Fi device as activated (100) before DHCP hands out
 * the address and getifaddrs() can see it. Rebuild is event driven, so wait for
 * the address with a bounded one-shot retry instead of polling forever: 6 s
 * covers WifiSystem::connect()'s 5 s DHCP wait.
 */
constexpr guint kIpRetryIntervalMs = 300;
constexpr guint kIpRetryMaxAttempts = 20;

bool same_device(const Device &left, const Device &right)
{
    return left.type == right.type && left.state == right.state &&
           left.interface_name == right.interface_name &&
           left.active_access_point == right.active_access_point &&
           left.strength == right.strength && left.ssid == right.ssid && left.ipv4 == right.ipv4;
}

bool same_snapshot(const Snapshot &left, const Snapshot &right)
{
    if (left.manager_state != right.manager_state ||
        left.primary_connection_type != right.primary_connection_type ||
        left.devices.size() != right.devices.size())
        return false;
    for (std::size_t i = 0; i < left.devices.size(); ++i)
        if (!same_device(left.devices[i], right.devices[i])) return false;
    return true;
}

std::string ipv4_for_interface(const std::string &interface_name)
{
    if (interface_name.empty()) return {};
    struct ifaddrs *addresses = nullptr;
    if (getifaddrs(&addresses) != 0) return {};

    std::string result;
    for (const struct ifaddrs *item = addresses; item; item = item->ifa_next) {
        if (!item->ifa_addr || item->ifa_addr->sa_family != AF_INET) continue;
        if (!item->ifa_name || interface_name != item->ifa_name) continue;
        const auto *address = reinterpret_cast<const struct sockaddr_in *>(item->ifa_addr);
        if (address->sin_addr.s_addr == INADDR_ANY) continue;
        char text[INET_ADDRSTRLEN] = {};
        if (inet_ntop(AF_INET, &address->sin_addr, text, sizeof(text))) {
            result = text;
            break;
        }
    }
    freeifaddrs(addresses);
    return result;
}

} // namespace

class Client::Impl
{
public:
    Impl() = default;
    ~Impl() { stop(); }

    Impl(const Impl &) = delete;
    Impl &operator=(const Impl &) = delete;

    void start()
    {
        std::call_once(start_once_, [this] {
            thread_ = std::thread([this] { run(); });
        });
    }

    void stop()
    {
        available_.store(false);
        if (!thread_.joinable()) return;
        stopping_.store(true);

        GMainContext *context = nullptr;
        {
            std::lock_guard<std::mutex> lock(context_mutex_);
            if (context_) context = g_main_context_ref(context_);
        }
        if (context) {
            g_main_context_invoke(context, quit_loop, this);
            g_main_context_unref(context);
        }
        thread_.join();
    }

    bool available() const { return available_.load(); }

    Snapshot snapshot()
    {
        std::lock_guard<std::mutex> lock(snapshot_mutex_);
        return snapshot_;
    }

private:
    enum class ProxyKind { kManager, kDevice, kWireless, kAccessPoint };

    struct PendingProxy {
        Impl *self = nullptr;
        std::string path;
        ProxyKind kind = ProxyKind::kManager;
    };

    struct DeviceEntry {
        std::string path;
        GDBusProxy *device = nullptr;
        GDBusProxy *wireless = nullptr;
        guint32 type = 0;
        guint32 state = 0;
        std::string interface_name;
        std::string access_point_path;
    };

    struct ApEntry {
        GDBusProxy *proxy = nullptr;
        std::string ssid;
        guint8 strength = 0;
    };

    struct ManagerEntry {
        GDBusProxy *proxy = nullptr;
        guint32 state = 0;
        std::string primary_connection_type;
        std::vector<std::string> devices;
    };

    /* ------------------------------------------------------------- lifecycle */

    void run()
    {
        GMainContext *context = nullptr;
        GMainLoop *loop = nullptr;
        bool pushed = false;
        try {
            context = g_main_context_new();
            loop = g_main_loop_new(context, FALSE);
            {
                std::lock_guard<std::mutex> lock(context_mutex_);
                context_ = context;
                loop_ = loop;
            }
            g_main_context_push_thread_default(context);
            pushed = true;
            if (!stopping_.load()) init_bus();
            if (!stopping_.load()) g_main_loop_run(loop);
        } catch (...) {
            cp0_zmq_logf("wifi", "nm worker aborted by exception");
        }
        try {
            teardown();
        } catch (...) {
            available_.store(false);
        }
        if (pushed) g_main_context_pop_thread_default(context);
        if (loop) g_main_loop_unref(loop);
        if (context) g_main_context_unref(context);
        {
            std::lock_guard<std::mutex> lock(context_mutex_);
            context_ = nullptr;
            loop_ = nullptr;
        }
        available_.store(false);
        cp0_zmq_logf("wifi", "nm worker stopped");
    }

    /*
     * g_timeout_add() attaches to the default main context, which this worker
     * never iterates; timeout sources are attached to the private context
     * instead, and the GSource reference is kept so they can be destroyed.
     */
    GSource *arm_timeout(guint interval_ms, GSourceFunc function)
    {
        if (!context_) return nullptr;
        GSource *source = g_timeout_source_new(interval_ms);
        g_source_set_callback(source, function, this, nullptr);
        g_source_attach(source, context_);
        return source;
    }

    static void destroy_source(GSource *&slot)
    {
        GSource *source = slot;
        slot = nullptr;
        if (!source) return;
        g_source_destroy(source);
        g_source_unref(source);
    }

    /* Called from a source callback: drop our reference, the loop owns the rest. */
    static void release_source(GSource *&slot)
    {
        GSource *source = slot;
        slot = nullptr;
        if (source) g_source_unref(source);
    }

    static gboolean quit_loop(gpointer data)
    {
        auto *self = static_cast<Impl *>(data);
        destroy_source(self->debounce_source_);
        destroy_source(self->ip_retry_source_);
        if (self->loop_) g_main_loop_quit(self->loop_);
        return G_SOURCE_REMOVE;
    }

    /* GLib dispatches these from C; an exception must never unwind through it. */
    template <typename Function>
    static void run_guarded(const char *what, Function &&function)
    {
        try {
            function();
        } catch (...) {
            cp0_zmq_logf("wifi", "nm %s failed", what);
        }
    }

    /* ------------------------------------------------------ bus / manager */

    void init_bus()
    {
        if (bus_) return;
        GError *error = nullptr;
        GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
        if (!bus) {
            cp0_zmq_logf("wifi", "nm system bus unavailable: %s", error ? error->message : "unknown");
            g_clear_error(&error);
            return;
        }
        bus_ = bus;
        g_dbus_connection_set_exit_on_close(bus_, FALSE);
        g_signal_connect(bus_, "closed", G_CALLBACK(on_bus_closed), this);
        name_owner_sub_ = g_dbus_connection_signal_subscribe(
            bus_, "org.freedesktop.DBus", "org.freedesktop.DBus", "NameOwnerChanged",
            "/org/freedesktop/DBus", kNmName, G_DBUS_SIGNAL_FLAGS_NONE, on_name_owner_changed, this, nullptr);
        create_manager_proxy();
    }

    void create_manager_proxy()
    {
        if (!bus_ || manager_.proxy || manager_request_) return;
        manager_request_ = true;
        start_proxy(ProxyKind::kManager, kNmPath, kNmInterface);
    }

    void start_proxy(ProxyKind kind, const std::string &path, const char *interface_name)
    {
        if (!bus_ || path.empty()) return;
        auto *request = new PendingProxy{this, path, kind};
        g_dbus_proxy_new(bus_, G_DBUS_PROXY_FLAGS_NONE, nullptr, kNmName, path.c_str(), interface_name,
                         nullptr, on_proxy_ready, request);
    }

    static void on_proxy_ready(GObject *, GAsyncResult *result, gpointer data)
    {
        std::unique_ptr<PendingProxy> request(static_cast<PendingProxy *>(data));
        GError *error = nullptr;
        GDBusProxy *proxy = g_dbus_proxy_new_finish(result, &error);
        if (!proxy) {
            cp0_zmq_logf("wifi", "nm proxy %s failed: %s", request->path.c_str(),
                         error ? error->message : "unknown");
            g_clear_error(&error);
        }
        Impl *self = request->self;
        run_guarded("proxy", [self, &request, proxy] { self->attach_proxy(request->kind, request->path, proxy); });
    }

    void attach_proxy(ProxyKind kind, const std::string &path, GDBusProxy *proxy)
    {
        if (kind == ProxyKind::kManager) {
            manager_request_ = false;
            if (!proxy) return;
            gchar *owner = g_dbus_proxy_get_name_owner(proxy);
            const bool owned = owner != nullptr && owner[0] != '\0';
            g_free(owner);
            if (!owned) {
                /* NetworkManager is not running yet; NameOwnerChanged will tell us. */
                if (!nm_missing_logged_) {
                    cp0_zmq_logf("wifi", "nm is not running, waiting for its name owner");
                    nm_missing_logged_ = true;
                }
                g_object_unref(proxy);
                return;
            }
            if (!bus_ || manager_.proxy) {
                g_object_unref(proxy);
                return;
            }
            nm_missing_logged_ = false;
            manager_.proxy = proxy;
            g_signal_connect(proxy, "g-properties-changed", G_CALLBACK(on_properties_changed), this);
            device_added_sub_ = g_dbus_connection_signal_subscribe(
                bus_, kNmName, kNmInterface, "DeviceAdded", kNmPath, nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
                on_device_added, this, nullptr);
            device_removed_sub_ = g_dbus_connection_signal_subscribe(
                bus_, kNmName, kNmInterface, "DeviceRemoved", kNmPath, nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
                on_device_removed, this, nullptr);
            read_manager_properties();
            reconcile_devices();
            // available_ turns true at the end of the first rebuild that has all
            // device proxies, so get_status() never sees a half-built snapshot.
            cp0_zmq_logf("wifi", "nm manager ready state=%u devices=%zu",
                         static_cast<unsigned>(manager_.state), manager_.devices.size());
            schedule_rebuild();
            return;
        }
        if (kind == ProxyKind::kDevice) {
            device_requests_.erase(path);
            auto found = devices_.find(path);
            if (!proxy) {
                if (found != devices_.end()) devices_.erase(found);
                return;
            }
            if (found == devices_.end() || !bus_) {
                g_object_unref(proxy);
                return;
            }
            DeviceEntry &entry = found->second;
            if (entry.device) g_object_unref(entry.device);
            entry.device = proxy;
            g_signal_connect(proxy, "g-properties-changed", G_CALLBACK(on_properties_changed), this);
            read_device_properties(entry);
            if (entry.type == cp0_nm_status::kDeviceTypeWifi) start_wireless_proxy(entry);
            schedule_rebuild();
            return;
        }
        if (kind == ProxyKind::kWireless) {
            wireless_requests_.erase(path);
            auto found = devices_.find(path);
            if (!proxy) return;
            if (found == devices_.end() || !bus_ || found->second.wireless) {
                g_object_unref(proxy);
                return;
            }
            found->second.wireless = proxy;
            g_signal_connect(proxy, "g-properties-changed", G_CALLBACK(on_properties_changed), this);
            read_wireless_properties(found->second);
            schedule_rebuild();
            return;
        }
        ap_requests_.erase(path);
        if (!proxy) return;
        bool referenced = false;
        for (const auto &item : devices_) {
            if (item.second.access_point_path == path) {
                referenced = true;
                break;
            }
        }
        if (!referenced || !bus_) {
            g_object_unref(proxy);
            return;
        }
        ApEntry entry;
        entry.proxy = proxy;
        aps_[path] = entry;
        g_signal_connect(proxy, "g-properties-changed", G_CALLBACK(on_properties_changed), this);
        read_ap_properties(aps_[path]);
        schedule_rebuild();
    }

    static void on_bus_closed(GDBusConnection *, gboolean, GError *, gpointer data)
    {
        auto *self = static_cast<Impl *>(data);
        run_guarded("bus closed", [self] {
            cp0_zmq_logf("wifi", "nm system bus closed, falling back to nmcli");
            self->drop_objects();
            self->publish_empty();
        });
    }

    static void on_name_owner_changed(GDBusConnection *, const gchar *, const gchar *, const gchar *,
                                      const gchar *, GVariant *parameters, gpointer data)
    {
        auto *self = static_cast<Impl *>(data);
        const gchar *name = nullptr;
        const gchar *old_owner = nullptr;
        const gchar *new_owner = nullptr;
        g_variant_get(parameters, "(&s&s&s)", &name, &old_owner, &new_owner);
        (void)old_owner;
        if (!name || std::strcmp(name, kNmName) != 0) return;
        const bool appeared = new_owner && new_owner[0] != '\0';
        run_guarded("name owner", [self, appeared] {
            if (appeared) {
                cp0_zmq_logf("wifi", "nm name owner appeared");
                if (self->bus_) self->create_manager_proxy();
                return;
            }
            if (self->available_.load()) cp0_zmq_logf("wifi", "nm name owner vanished");
            self->drop_objects();
            self->publish_empty();
        });
    }

    /* --------------------------------------------------------- devices */

    void ensure_device_proxy(const std::string &path)
    {
        if (!bus_ || path.empty() || devices_.count(path) || device_requests_.count(path)) return;
        DeviceEntry entry;
        entry.path = path;
        devices_[path] = std::move(entry);
        device_requests_.insert(path);
        start_proxy(ProxyKind::kDevice, path, kDeviceInterface);
    }

    void start_wireless_proxy(DeviceEntry &entry)
    {
        if (!bus_ || entry.wireless || wireless_requests_.count(entry.path)) return;
        wireless_requests_.insert(entry.path);
        start_proxy(ProxyKind::kWireless, entry.path, kWirelessInterface);
    }

    void ensure_access_point_proxy(const std::string &path)
    {
        if (!bus_ || path.empty() || aps_.count(path) || ap_requests_.count(path)) return;
        ap_requests_.insert(path);
        start_proxy(ProxyKind::kAccessPoint, path, kAccessPointInterface);
    }

    static void on_device_added(GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *,
                                GVariant *parameters, gpointer data)
    {
        auto *self = static_cast<Impl *>(data);
        const gchar *path = nullptr;
        g_variant_get(parameters, "(&o)", &path);
        if (!path) return;
        run_guarded("device added", [self, path] {
            const std::string device_path = path;
            if (std::find(self->manager_.devices.begin(), self->manager_.devices.end(), device_path) ==
                self->manager_.devices.end())
                self->manager_.devices.push_back(device_path);
            self->ensure_device_proxy(device_path);
            self->schedule_rebuild();
        });
    }

    static void on_device_removed(GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *,
                                  GVariant *parameters, gpointer data)
    {
        auto *self = static_cast<Impl *>(data);
        const gchar *path = nullptr;
        g_variant_get(parameters, "(&o)", &path);
        if (!path) return;
        run_guarded("device removed", [self, path] {
            const std::string device_path = path;
            auto &devices = self->manager_.devices;
            devices.erase(std::remove(devices.begin(), devices.end(), device_path), devices.end());
            auto found = self->devices_.find(device_path);
            if (found != self->devices_.end()) {
                self->drop_device(found->second);
                self->devices_.erase(found);
            }
            self->schedule_rebuild();
        });
    }

    /* One handler for manager, device, wireless and access-point proxies. */
    static void on_properties_changed(GDBusProxy *proxy, GVariant *, const gchar * const *, gpointer data)
    {
        auto *self = static_cast<Impl *>(data);
        run_guarded("properties", [self, proxy] {
            const char *path = g_dbus_proxy_get_object_path(proxy);
            if (!path) return;
            if (proxy == self->manager_.proxy) {
                self->read_manager_properties();
                self->reconcile_devices();
            } else {
                auto device = self->devices_.find(path);
                if (device != self->devices_.end()) {
                    if (device->second.device == proxy)
                        self->read_device_properties(device->second);
                    else if (device->second.wireless == proxy)
                        self->read_wireless_properties(device->second);
                } else {
                    auto ap = self->aps_.find(path);
                    if (ap != self->aps_.end() && ap->second.proxy == proxy)
                        self->read_ap_properties(ap->second);
                }
            }
            self->schedule_rebuild();
        });
    }

    /* --------------------------------------------------- property readers */

    static guint32 uint32_property(GDBusProxy *proxy, const char *name)
    {
        if (!proxy) return 0;
        GVariant *value = g_dbus_proxy_get_cached_property(proxy, name);
        if (!value) return 0;
        guint32 result = 0;
        if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) result = g_variant_get_uint32(value);
        g_variant_unref(value);
        return result;
    }

    static guint8 byte_property(GDBusProxy *proxy, const char *name)
    {
        if (!proxy) return 0;
        GVariant *value = g_dbus_proxy_get_cached_property(proxy, name);
        if (!value) return 0;
        guint8 result = 0;
        if (g_variant_is_of_type(value, G_VARIANT_TYPE_BYTE)) result = g_variant_get_byte(value);
        g_variant_unref(value);
        return result;
    }

    /* Serves both "s" and "o" properties. */
    static std::string string_property(GDBusProxy *proxy, const char *name)
    {
        if (!proxy) return {};
        GVariant *value = g_dbus_proxy_get_cached_property(proxy, name);
        if (!value) return {};
        std::string result;
        if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) ||
            g_variant_is_of_type(value, G_VARIANT_TYPE_OBJECT_PATH))
            result = g_variant_get_string(value, nullptr);
        g_variant_unref(value);
        return result;
    }

    static std::string ssid_property(GDBusProxy *proxy)
    {
        if (!proxy) return {};
        GVariant *value = g_dbus_proxy_get_cached_property(proxy, "Ssid");
        if (!value) return {};
        std::string result;
        if (g_variant_is_of_type(value, G_VARIANT_TYPE_BYTESTRING)) {
            gsize count = 0;
            const guint8 *data = static_cast<const guint8 *>(g_variant_get_fixed_array(value, &count, 1));
            // Keep the raw bytes: cp0_wifi_status_t.ssid is compared byte for
            // byte against scan results, which are raw nmcli output.
            if (data && count > 0) result.assign(reinterpret_cast<const char *>(data), count);
        }
        g_variant_unref(value);
        return result;
    }

    static std::vector<std::string> object_path_array_property(GDBusProxy *proxy, const char *name)
    {
        std::vector<std::string> result;
        if (!proxy) return result;
        GVariant *value = g_dbus_proxy_get_cached_property(proxy, name);
        if (!value) return result;
        if (g_variant_is_of_type(value, G_VARIANT_TYPE("ao"))) {
            const gsize count = g_variant_n_children(value);
            result.reserve(count);
            for (gsize i = 0; i < count; ++i) {
                const gchar *path = nullptr;
                g_variant_get_child(value, i, "&o", &path);
                if (path && path[0]) result.emplace_back(path);
            }
        }
        g_variant_unref(value);
        return result;
    }

    void read_manager_properties()
    {
        if (!manager_.proxy) return;
        manager_.state = uint32_property(manager_.proxy, "State");
        manager_.primary_connection_type = string_property(manager_.proxy, "PrimaryConnectionType");
        manager_.devices = object_path_array_property(manager_.proxy, "Devices");
    }

    void read_device_properties(DeviceEntry &entry)
    {
        entry.type = uint32_property(entry.device, "DeviceType");
        entry.state = uint32_property(entry.device, "State");
        entry.interface_name = string_property(entry.device, "Interface");
    }

    void read_wireless_properties(DeviceEntry &entry)
    {
        entry.access_point_path = string_property(entry.wireless, "ActiveAccessPoint");
        if (entry.access_point_path == "/") entry.access_point_path.clear();
        if (!entry.access_point_path.empty()) ensure_access_point_proxy(entry.access_point_path);
    }

    void read_ap_properties(ApEntry &entry)
    {
        entry.ssid = ssid_property(entry.proxy);
        entry.strength = byte_property(entry.proxy, "Strength");
    }

    /* ------------------------------------------------------------- rebuild */

    void reconcile_devices()
    {
        for (auto it = devices_.begin(); it != devices_.end();) {
            if (std::find(manager_.devices.begin(), manager_.devices.end(), it->first) == manager_.devices.end()) {
                drop_device(it->second);
                it = devices_.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto &path : manager_.devices) ensure_device_proxy(path);
    }

    /*
     * True once every device NetworkManager lists has its proxies attached, so
     * the first published snapshot is complete and get_status() can stop
     * falling back to the nmcli cache.
     */
    bool snapshot_ready() const
    {
        if (!manager_.proxy) return false;
        for (const auto &path : manager_.devices) {
            auto found = devices_.find(path);
            if (found == devices_.end() || !found->second.device) return false;
            if (found->second.type == cp0_nm_status::kDeviceTypeWifi && !found->second.wireless) return false;
        }
        return true;
    }

    void prune_access_points()
    {
        for (auto it = aps_.begin(); it != aps_.end();) {
            bool referenced = false;
            for (const auto &item : devices_) {
                if (item.second.access_point_path == it->first) {
                    referenced = true;
                    break;
                }
            }
            if (referenced) {
                ++it;
                continue;
            }
            if (it->second.proxy) {
                g_signal_handlers_disconnect_by_data(it->second.proxy, this);
                g_object_unref(it->second.proxy);
            }
            it = aps_.erase(it);
        }
    }

    void schedule_rebuild()
    {
        if (debounce_source_ || stopping_.load()) return;
        debounce_source_ = arm_timeout(kDebounceIntervalMs, on_debounce);
    }

    static gboolean on_debounce(gpointer data)
    {
        auto *self = static_cast<Impl *>(data);
        release_source(self->debounce_source_);
        run_guarded("rebuild", [self] { self->rebuild(); });
        return G_SOURCE_REMOVE;
    }

    static gboolean on_ip_retry(gpointer data)
    {
        auto *self = static_cast<Impl *>(data);
        release_source(self->ip_retry_source_);
        ++self->ip_retry_attempts_;
        run_guarded("ip retry", [self] { self->rebuild(); });
        return G_SOURCE_REMOVE;
    }

    void rebuild()
    {
        reconcile_devices();
        prune_access_points();
        Snapshot next;
        next.manager_state = manager_.state;
        next.primary_connection_type = manager_.primary_connection_type;
        if (manager_.proxy) {
            next.devices.reserve(manager_.devices.size());
            for (const auto &path : manager_.devices) {
                auto found = devices_.find(path);
                if (found == devices_.end() || !found->second.device) continue;
                const DeviceEntry &entry = found->second;
                Device device;
                device.type = entry.type;
                device.state = entry.state;
                device.interface_name = entry.interface_name;
                if (entry.type == cp0_nm_status::kDeviceTypeWifi && !entry.access_point_path.empty()) {
                    device.active_access_point = entry.access_point_path;
                    auto ap = aps_.find(entry.access_point_path);
                    if (ap != aps_.end()) {
                        device.ssid = ap->second.ssid;
                        device.strength = ap->second.strength;
                    }
                }
                if (!device.interface_name.empty()) device.ipv4 = ipv4_for_interface(device.interface_name);
                next.devices.push_back(std::move(device));
            }
        }

        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(snapshot_mutex_);
            changed = !same_snapshot(snapshot_, next);
            if (changed) snapshot_ = next;
        }
        if (changed) {
            const cp0_wifi_status_t status = cp0_nm_status::build_status(next);
            const std::string ssid_text = cp0_nm_status::decode_ssid(
                reinterpret_cast<const std::uint8_t *>(status.ssid), std::strlen(status.ssid));
            cp0_zmq_logf("wifi", "nm snapshot connected=%d ssid=%s signal=%d eth=%d",
                         status.connected, ssid_text.c_str(), status.signal, status.ethernet);
        }
        if (!available_.load() && snapshot_ready()) {
            available_.store(true);
            cp0_zmq_logf("wifi", "nm status source ready (devices=%zu)", next.devices.size());
        }
        schedule_ip_retry(next);
    }

    void schedule_ip_retry(const Snapshot &snapshot)
    {
        bool pending = false;
        if (available_.load()) {
            for (const Device &device : snapshot.devices) {
                if (device.type == cp0_nm_status::kDeviceTypeWifi &&
                    device.state == cp0_nm_status::kDeviceStateActivated && device.ipv4.empty()) {
                    pending = true;
                    break;
                }
            }
        }
        if (!pending) {
            ip_pending_ = false;
            ip_retry_attempts_ = 0;
            destroy_source(ip_retry_source_);
            return;
        }
        if (!ip_pending_) {
            ip_pending_ = true;
            ip_retry_attempts_ = 0;
        }
        if (!ip_retry_source_ && ip_retry_attempts_ < kIpRetryMaxAttempts && !stopping_.load())
            ip_retry_source_ = arm_timeout(kIpRetryIntervalMs, on_ip_retry);
    }

    /* ------------------------------------------------------------ teardown */

    void drop_device(DeviceEntry &entry)
    {
        if (entry.device) {
            g_signal_handlers_disconnect_by_data(entry.device, this);
            g_object_unref(entry.device);
            entry.device = nullptr;
        }
        if (entry.wireless) {
            g_signal_handlers_disconnect_by_data(entry.wireless, this);
            g_object_unref(entry.wireless);
            entry.wireless = nullptr;
        }
    }

    void drop_objects()
    {
        available_.store(false);
        // The owner vanished: in-flight proxy creations are stale, so clear the
        // manager guard to let a reappeared NetworkManager start over.
        manager_request_ = false;
        nm_missing_logged_ = false;
        if (bus_) {
            if (device_added_sub_) {
                g_dbus_connection_signal_unsubscribe(bus_, device_added_sub_);
                device_added_sub_ = 0;
            }
            if (device_removed_sub_) {
                g_dbus_connection_signal_unsubscribe(bus_, device_removed_sub_);
                device_removed_sub_ = 0;
            }
        }
        if (manager_.proxy) {
            g_signal_handlers_disconnect_by_data(manager_.proxy, this);
            g_object_unref(manager_.proxy);
        }
        manager_ = ManagerEntry{};
        for (auto &item : devices_) drop_device(item.second);
        devices_.clear();
        device_requests_.clear();
        wireless_requests_.clear();
        for (auto &item : aps_) {
            if (!item.second.proxy) continue;
            g_signal_handlers_disconnect_by_data(item.second.proxy, this);
            g_object_unref(item.second.proxy);
        }
        aps_.clear();
        ap_requests_.clear();
        ip_pending_ = false;
        ip_retry_attempts_ = 0;
    }

    void publish_empty()
    {
        std::lock_guard<std::mutex> lock(snapshot_mutex_);
        snapshot_ = Snapshot{};
    }

    void teardown()
    {
        destroy_source(debounce_source_);
        destroy_source(ip_retry_source_);
        drop_objects();
        if (bus_) {
            if (name_owner_sub_) {
                g_dbus_connection_signal_unsubscribe(bus_, name_owner_sub_);
                name_owner_sub_ = 0;
            }
            g_signal_handlers_disconnect_by_data(bus_, this);
            g_object_unref(bus_);
            bus_ = nullptr;
        }
        publish_empty();
        available_.store(false);
    }

    /* --------------------------------------------------------------- state */

    std::once_flag start_once_;
    std::thread thread_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> available_{false};

    std::mutex context_mutex_;
    GMainContext *context_ = nullptr;
    GMainLoop *loop_ = nullptr;

    std::mutex snapshot_mutex_;
    Snapshot snapshot_;

    /* Owned by the worker thread from here on. */
    GDBusConnection *bus_ = nullptr;
    guint name_owner_sub_ = 0;
    guint device_added_sub_ = 0;
    guint device_removed_sub_ = 0;
    ManagerEntry manager_;
    std::map<std::string, DeviceEntry> devices_;
    std::map<std::string, ApEntry> aps_;
    std::set<std::string> device_requests_;
    std::set<std::string> wireless_requests_;
    std::set<std::string> ap_requests_;
    bool manager_request_ = false;
    GSource *debounce_source_ = nullptr;
    GSource *ip_retry_source_ = nullptr;
    guint ip_retry_attempts_ = 0;
    bool ip_pending_ = false;
    bool nm_missing_logged_ = false;
};

Client::Client() : impl_(std::make_unique<Impl>()) {}

Client::~Client() = default;

void Client::start()
{
    if (impl_) impl_->start();
}

void Client::stop()
{
    if (impl_) impl_->stop();
}

bool Client::available() const
{
    return impl_ && impl_->available();
}

Snapshot Client::snapshot() const
{
    return impl_ ? impl_->snapshot() : Snapshot{};
}

} // namespace cp0_nm_status
