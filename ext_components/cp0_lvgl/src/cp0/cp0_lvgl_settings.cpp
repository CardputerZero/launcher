/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "hal_lvgl_bsp.h"
#include "cp0_lvgl_app.h"

#include "cp0_backlight_sysfs.hpp"
#include "cp0_lvgl_log.h"
#include "../cp0_cpos_config.h"
#include "../cp0_cpos_config.hpp"
#include "../cp0_settings_policy.hpp"
#include "../include/cp0_cpos_defaults.h"
#include "../cp0_signal_registration.hpp"
#include "../cp0_sync_signal.hpp"

#include <cerrno>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <functional>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include <linux/gpio.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

static int gpio_v2_get_value(int line_fd);

static bool all_digits(const std::string &text)
{
    if (text.empty()) return false;
    for (const char ch : text)
        if (std::isdigit(static_cast<unsigned char>(ch)) == 0) return false;
    return true;
}

static std::string resolve_gpiochip_path(const std::string &spec)
{
    if (spec.empty()) return {};
    if (spec.rfind("/dev/", 0) == 0) return spec;
    if (spec.rfind("gpiochip", 0) == 0 && all_digits(spec.substr(8))) return "/dev/" + spec;

    for (int index = 0; index < 32; ++index) {
        char path[32];
        std::snprintf(path, sizeof(path), "/dev/gpiochip%d", index);
        const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        struct gpiochip_info info;
        std::memset(&info, 0, sizeof(info));
        const int result = ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &info);
        ::close(fd);
        if (result != 0) continue;
        if (std::strcmp(info.name, spec.c_str()) == 0 || std::strcmp(info.label, spec.c_str()) == 0)
            return path;
    }
    return {};
}

static int resolve_gpio_line(const std::string &chip_path, const std::string &spec)
{
    if (chip_path.empty() || spec.empty()) return -1;
    if (all_digits(spec)) {
        char *end = nullptr;
        const long value = std::strtol(spec.c_str(), &end, 10);
        if (end && *end == '\0' && value >= 0 && value < 1024) return static_cast<int>(value);
        return -1;
    }

    const int chip_fd = ::open(chip_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (chip_fd < 0) return -1;
    struct gpiochip_info info;
    std::memset(&info, 0, sizeof(info));
    if (ioctl(chip_fd, GPIO_GET_CHIPINFO_IOCTL, &info) != 0) {
        ::close(chip_fd);
        return -1;
    }
    int found = -1;
    for (unsigned int offset = 0; offset < info.lines; ++offset) {
        struct gpio_v2_line_info line_info;
        std::memset(&line_info, 0, sizeof(line_info));
        line_info.offset = offset;
        if (ioctl(chip_fd, GPIO_V2_GET_LINEINFO_IOCTL, &line_info) != 0) continue;
        line_info.name[sizeof(line_info.name) - 1] = '\0';
        if (std::strcmp(line_info.name, spec.c_str()) == 0) {
            found = static_cast<int>(offset);
            break;
        }
    }
    ::close(chip_fd);
    return found;
}

static const char *extport_config_name(cp0::settings::PowerOutput output)
{
    switch (output) {
    case cp0::settings::PowerOutput::Grove5V:
        return "GROVE5V";
    case cp0::settings::PowerOutput::Ext5V:
        return "EXT5V";
    case cp0::settings::PowerOutput::Grove5VIic:
        return "GROVE5V_IIC";
    case cp0::settings::PowerOutput::QwiicOut:
        return "QWIIC_OUT";
    default:
        return nullptr;
    }
}

/* GPIO consumer names use the devicetree LED label of each ExtPort rail. */
static const char *extport_consumer_name(cp0::settings::PowerOutput output)
{
    switch (output) {
    case cp0::settings::PowerOutput::Grove5V:
        return "grove_5v_out_uart";
    case cp0::settings::PowerOutput::Ext5V:
        return "ext_5v_out";
    case cp0::settings::PowerOutput::Grove5VIic:
        return "grove_5v_out_iic";
    case cp0::settings::PowerOutput::QwiicOut:
        return "qwiic_out";
    default:
        return nullptr;
    }
}

static bool extport_power_config(cp0::settings::PowerOutput output, cp0_cpos_power_gpio_t &port)
{
    const char *name = extport_config_name(output);
    return name != nullptr && cp0_cpos_extport_gpio(name, &port) != 0;
}

static int write_led_path(const char *path, int val)
{
    if (path == nullptr || path[0] == '\0') return -ENOENT;
    const char value = cp0::settings::switch_value(val) ? '1' : '0';
    const int fd = ::open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    const ssize_t written = ::write(fd, &value, 1);
    const int err = written == 1 ? 0 : (written < 0 ? errno : EIO);
    ::close(fd);
    return -err;
}

static int read_led_path(const char *path)
{
    if (path == nullptr || path[0] == '\0') return -ENOENT;
    const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    char buf[16] = {};
    const ssize_t size = ::read(fd, buf, sizeof(buf) - 1);
    const int err = size >= 0 ? 0 : errno;
    ::close(fd);
    if (err != 0) return -err;
    if (size == 0) return -EIO;
    int value = 0;
    return cp0::settings::parse_integer_file_line(
               std::string_view(buf, static_cast<std::size_t>(size)), 0,
               std::numeric_limits<int>::max(), value)
               ? cp0::settings::switch_value(value)
               : -EINVAL;
}

static std::string backlight_chip_path()
{
    FILE *file = std::fopen(CP0_CPOS_DEFAULT_GPIO_DEBUG_PATH, "r");
    if (!file) return {};
    char line[512];
    std::string path;
    while (std::fgets(line, sizeof(line), file)) {
        path = cp0::settings::gpiochip_path_from_debug_line(
            line, CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_CONTROLLER);
        if (!path.empty()) break;
    }
    std::fclose(file);
    return path;
}

static int gpio_v2_request_output(const char *chip_path, unsigned int line, const char *consumer, int value)
{
#if defined(GPIO_V2_GET_LINE_IOCTL) && defined(GPIO_V2_LINE_SET_VALUES_IOCTL)
    int chip_fd = open(chip_path, O_RDONLY | O_CLOEXEC);
    if (chip_fd < 0)
        return -errno;

    struct gpio_v2_line_request req;
    std::memset(&req, 0, sizeof(req));
    req.offsets[0] = line;
    req.num_lines = 1;
    std::snprintf(req.consumer, sizeof(req.consumer), "%s", consumer ? consumer : "applaunch");
    req.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;

    if (ioctl(chip_fd, GPIO_V2_GET_LINE_IOCTL, &req) < 0) {
        int err = errno;
        close(chip_fd);
        return -err;
    }
    close(chip_fd);

    struct gpio_v2_line_values vals;
    std::memset(&vals, 0, sizeof(vals));
    vals.mask = 1;
    vals.bits = value ? 1 : 0;
    if (ioctl(req.fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &vals) < 0) {
        int err = errno;
        close(req.fd);
        return -err;
    }
    return req.fd;
#else
    (void)chip_path;
    (void)line;
    (void)consumer;
    (void)value;
    return -ENOSYS;
#endif
}

static int gpio_v2_read_input(const char *chip_path, unsigned int line, const char *consumer)
{
#if defined(GPIO_V2_GET_LINE_IOCTL) && defined(GPIO_V2_LINE_GET_VALUES_IOCTL)
    int chip_fd = open(chip_path, O_RDONLY | O_CLOEXEC);
    if (chip_fd < 0)
        return -errno;

    struct gpio_v2_line_request req;
    std::memset(&req, 0, sizeof(req));
    req.offsets[0] = line;
    req.num_lines = 1;
    std::snprintf(req.consumer, sizeof(req.consumer), "%s", consumer ? consumer : "applaunch");
    /* Power-switch lines may be output-only (m5io-hub-gpio on CardputerQ):
     * requesting GPIO_V2_LINE_FLAG_INPUT makes gpiolib call direction_input(),
     * which the expander rejects with EINVAL.  Request the line as-is
     * (flags == 0) and read its current level instead. */
    req.config.flags = 0;

    if (ioctl(chip_fd, GPIO_V2_GET_LINE_IOCTL, &req) < 0) {
        int err = errno;
        close(chip_fd);
        return -err;
    }
    close(chip_fd);

    int value = gpio_v2_get_value(req.fd);
    close(req.fd);
    return value;
#else
    (void)chip_path;
    (void)line;
    (void)consumer;
    return -ENOSYS;
#endif
}

static int gpio_v2_get_value(int line_fd)
{
#if defined(GPIO_V2_LINE_GET_VALUES_IOCTL)
    if (line_fd < 0)
        return -EBADF;
    struct gpio_v2_line_values vals;
    std::memset(&vals, 0, sizeof(vals));
    vals.mask = 1;
    if (ioctl(line_fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &vals) < 0)
        return -errno;
    return (vals.bits & 1) ? 1 : 0;
#else
    (void)line_fd;
    return -ENOSYS;
#endif
}

class SettingsSystem
{
public:
    using callback_t = std::function<void(int, std::string)>;
    using arg_t = cp0::settings::Arguments;

    void api_call(arg_t arg, callback_t callback)
    {
        try {
        if (!cp0::settings::valid_arguments(arg)) {
            report(callback, -1, "invalid settings api request");
            return;
        }
        switch (cp0::settings::command_from(arg)) {
        case cp0::settings::Command::BacklightRead: {
            int val = backlight_read();
            report(callback, val < 0 ? -1 : 0, std::to_string(val));
            break;
        }
        case cp0::settings::Command::BacklightMax: {
            int val = backlight_max();
            report(callback, val < 0 ? -1 : 0, std::to_string(val));
            break;
        }
        case cp0::settings::Command::BacklightWrite: {
            int requested = 0;
            if (!cp0::settings::integer_argument(
                    arg, 1, 0, std::numeric_limits<int>::max(), requested)) {
                report(callback, -1, "invalid settings api request");
                break;
            }
            int val = backlight_write(requested);
            report(callback, val < 0 ? -1 : 0, std::to_string(val));
            break;
        }
        case cp0::settings::Command::Log: {
            const std::string topic = cp0::settings::argument_at(arg, 1);
            const std::string message = cp0::settings::argument_at(arg, 2);
            settings_log(topic.c_str(), message.c_str());
            report(callback, 0, "");
            break;
        }
        case cp0::settings::Command::TimeStr: {
            char buf[32] = {};
            time_str(buf, sizeof(buf));
            report(callback, 0, buf);
            break;
        }
        case cp0::settings::Command::GpioSet: {
            const auto output = cp0::settings::power_output_from_name(cp0::settings::argument_at(arg, 1));
            int requested = 0;
            if (!cp0::settings::integer_argument(arg, 2, 0, 1, requested)) {
                report(callback, -1, "invalid settings api request");
                break;
            }
            int ret = set_named_gpio(output, requested);
            report(callback, ret, ret == 0 ? "ok" : std::string("gpio set failed: ") + std::to_string(-ret));
            break;
        }
        case cp0::settings::Command::GpioGet: {
            int val = get_named_gpio(cp0::settings::power_output_from_name(cp0::settings::argument_at(arg, 1)));
            if (val < 0)
                report(callback, val, std::string("gpio get failed: ") + std::to_string(-val));
            else
                report(callback, 0, std::to_string(val));
            break;
        }
        case cp0::settings::Command::Unknown:
        default:
            report(callback, -1, "unknown settings api command");
            break;
        }
        } catch (...) {
            report(callback, -1, "settings api failure");
        }
    }

    static int api_int(const arg_t &arg,
                       int default_value,
                       int minimum,
                       int maximum)
    {
        int result = default_value;
        cp0::signal::invoke_noexcept([&] { cp0_signal_settings_api(arg, [&](int code, std::string data) {
            int parsed = 0;
            if (code == 0 &&
                cp0::settings::parse_integer_response(data, minimum, maximum, parsed))
                result = parsed;
        }); });
        return result;
    }

    static void api_time_str(char *buf, int buf_size)
    {
        if (!buf || buf_size <= 0)
            return;
        buf[0] = '\0';
        cp0::signal::invoke_noexcept([&] { cp0_signal_settings_api({"TimeStr"}, [&](int code, std::string data) {
            if (code == 0)
                copy_string(buf, static_cast<size_t>(buf_size), data);
        }); });
        if (buf[0] == '\0')
            fallback_time_str(buf, buf_size);
    }

private:
    std::mutex gpio_mutex_;

    void report(callback_t callback, int code, const std::string &data)
    {
        if (!callback) return;
        try {
            callback(code, data);
        } catch (...) {
        }
    }

    int set_named_gpio(cp0::settings::PowerOutput output, int val)
    {
        std::lock_guard<std::mutex> lock(gpio_mutex_);
        const char *consumer = extport_consumer_name(output);
        if (consumer != nullptr) {
            cp0_cpos_power_gpio_t port {};
            if (!extport_power_config(output, port)) return -EINVAL;
            if (port.led && port.led[0] != '\0') {
                const int ret = write_led_path(port.led, val);
                if (ret != -ENOENT) return ret;
            }
            const std::string chip_path = resolve_gpiochip_path(port.chip ? port.chip : "");
            if (chip_path.empty()) return -ENOENT;
            const int line = resolve_gpio_line(chip_path, port.line ? port.line : "");
            if (line < 0) return -ENOENT;
            return set_gpio_value(chip_path.c_str(), static_cast<unsigned int>(line),
                                  port.active_low != 0, consumer, val);
        }
        if (output == cp0::settings::PowerOutput::Backlight) {
            const std::string chip_path = backlight_chip_path();
            return chip_path.empty()
                ? -ENOENT
                : set_gpio_value(chip_path.c_str(), CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_LINE,
                                 false, "BACKLIGHT", val);
        }
        return -EINVAL;
    }

    int get_named_gpio(cp0::settings::PowerOutput output)
    {
        std::lock_guard<std::mutex> lock(gpio_mutex_);
        const char *consumer = extport_consumer_name(output);
        if (consumer != nullptr) {
            cp0_cpos_power_gpio_t port {};
            if (!extport_power_config(output, port)) return -EINVAL;
            if (port.led && port.led[0] != '\0') {
                const int value = read_led_path(port.led);
                if (value != -ENOENT) return value;
            }
            const std::string chip_path = resolve_gpiochip_path(port.chip ? port.chip : "");
            if (chip_path.empty()) return -ENOENT;
            const int line = resolve_gpio_line(chip_path, port.line ? port.line : "");
            if (line < 0) return -ENOENT;
            return get_gpio_value(chip_path.c_str(), static_cast<unsigned int>(line),
                                  port.active_low != 0, consumer);
        }
        if (output == cp0::settings::PowerOutput::Backlight) {
            const std::string chip_path = backlight_chip_path();
            return chip_path.empty()
                ? -ENOENT
                : get_gpio_value(chip_path.c_str(), CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_LINE,
                                 false, "BACKLIGHT");
        }
        return -EINVAL;
    }

    int set_gpio_value(const char *chip_path, unsigned int line, bool active_low, const char *consumer, int val)
    {
        int bit = cp0::settings::physical_line_value(val, active_low);
        int fd = gpio_v2_request_output(chip_path, line, consumer, bit);
        if (fd < 0)
            return fd;
        close(fd);
        return fd >= 0 ? 0 : fd;
    }

    int get_gpio_value(const char *chip_path, unsigned int line, bool active_low, const char *consumer)
    {
        int value = gpio_v2_read_input(chip_path, line, consumer);
        return value < 0 ? value : cp0::settings::logical_line_value(value, active_low);
    }

    static void copy_string(char *dst, size_t dst_size, const std::string &src)
    {
        if (!dst || dst_size == 0)
            return;
        std::strncpy(dst, src.c_str(), dst_size - 1);
        dst[dst_size - 1] = '\0';
    }

    static void fallback_time_str(char *buf, int buf_size)
    {
        if (!buf || buf_size <= 0)
            return;
        std::time_t now = std::time(nullptr);
        std::tm *t = std::localtime(&now);
        if (!t) {
            buf[0] = '\0';
            return;
        }
        std::snprintf(buf, static_cast<size_t>(buf_size), "%02d:%02d", t->tm_hour, t->tm_min);
    }

    static int read_int_file(const char *path,
                             int default_value,
                             int minimum,
                             int maximum)
    {
        FILE *f = std::fopen(path, "r");
        if (!f)
            return default_value;
        char buffer[64] = {};
        const bool read_succeeded = std::fgets(buffer, sizeof(buffer), f) != nullptr;
        std::fclose(f);
        int value = default_value;
        return read_succeeded && cp0::settings::parse_integer_file_line(
                                     buffer, minimum, maximum, value)
                   ? value
                   : default_value;
    }

    int backlight_read()
    {
        const std::string path = cp0::backlight::brightness_path();
        return path.empty() ? -1
                            : read_int_file(path.c_str(), -1, 0,
                                            std::numeric_limits<int>::max());
    }

    int backlight_max()
    {
        const std::string path = cp0::backlight::max_brightness_path();
        return path.empty() ? 100
                            : read_int_file(path.c_str(), 100, 1,
                                            std::numeric_limits<int>::max());
    }

    int backlight_write(int val)
    {
        const std::string path = cp0::backlight::brightness_path();
        if (path.empty()) return -1;
        if (val < 0)
            val = 0;
        int mx = backlight_max();
        if (val > mx)
            val = mx;
        FILE *f = std::fopen(path.c_str(), "w");
        if (!f)
            return -1;
        const int written = std::fprintf(f, "%d", val);
        const int close_result = std::fclose(f);
        return written > 0 && close_result == 0 ? val : -1;
    }

    void settings_log(const char *topic, const char *message)
    {
        cp0_zmq_log(topic && topic[0] ? topic : "settings", message ? message : "");
    }

    void time_str(char *buf, int buf_size) { fallback_time_str(buf, buf_size); }
};

} // namespace

extern "C" void init_settings(void)
{
    cp0_zmq_log_init();
    cp0_zmq_log("settings", "init_settings");
    auto settings = std::make_shared<SettingsSystem>();
    static cp0::SignalRegistration<decltype(cp0_signal_settings_api)> registration;
    registration.replace(cp0_signal_settings_api,
                         [settings](std::list<std::string> arg,
                                    std::function<void(int, std::string)> callback) {
                             settings->api_call(std::move(arg), std::move(callback));
                         });
}

extern "C" int cp0_backlight_read(void)
{
    return SettingsSystem::api_int(
        {"BacklightRead"}, -1, 0, std::numeric_limits<int>::max());
}

extern "C" int cp0_backlight_max(void)
{
    return SettingsSystem::api_int(
        {"BacklightMax"}, 100, 1, std::numeric_limits<int>::max());
}

extern "C" int cp0_backlight_write(int val)
{
    if (val < 0) return -1;
    return SettingsSystem::api_int(
        {"BacklightWrite", std::to_string(val)}, -1, 0,
        std::numeric_limits<int>::max());
}

extern "C" void cp0_time_str(char *buf, int buf_size)
{
    SettingsSystem::api_time_str(buf, buf_size);
}

namespace {

/* ---- screen-off power staging ------------------------------------------
 * Status LED, cpufreq governor and panel blank helpers used by the launcher's
 * screen-off sequence.  Every one of them degrades to a failure return when
 * the sysfs node is missing or not writable; the tmpfiles.d rule shipped in
 * the package (mirror of the image's cardputerzero-leds.conf) grants the gpio
 * group write access at boot. */

bool g_status_led_suspended = false;
std::string g_status_led_trigger;
int g_status_led_brightness = 0;

bool g_cpufreq_saved_valid = false;
std::string g_cpufreq_saved_governor;

bool write_text_node(const char *path, const std::string &value)
{
    FILE *f = std::fopen(path, "w");
    if (!f) return false;
    const int written = std::fprintf(f, "%s", value.c_str());
    const int close_result = std::fclose(f);
    return written > 0 && close_result == 0;
}

bool read_text_node(const char *path, std::string &value)
{
    FILE *f = std::fopen(path, "r");
    if (!f) return false;
    char buffer[256];
    value.clear();
    while (std::fgets(buffer, sizeof(buffer), f)) value += buffer;
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok;
}

bool read_int_node(const char *path, int &value)
{
    std::string text;
    if (!read_text_node(path, text)) return false;
    char *end = nullptr;
    const long parsed = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str()) return false;
    value = static_cast<int>(parsed);
    return true;
}

/* The trigger node lists every trigger and brackets the active one, e.g.
 * "none default ... [actpwr] mmc0". */
std::string active_trigger_token(const std::string &trigger_list)
{
    const auto open = trigger_list.find_last_of('[');
    const auto close = trigger_list.find_last_of(']');
    if (open == std::string::npos || close == std::string::npos || close < open)
        return {};
    return trigger_list.substr(open + 1, close - open - 1);
}

const char *first_writable_governor_path()
{
    static const std::vector<std::string> paths =
        cp0::cpos::split_lines(CP0_CPOS_DEFAULT_CPUFREQ_GOVERNOR_PATHS);
    for (const std::string &path : paths) {
        /* Open read-write without truncating: this is both the writability
         * probe and the handle check for a node that must keep its content. */
        FILE *f = std::fopen(path.c_str(), "r+");
        if (f) {
            std::fclose(f);
            return path.c_str();
        }
    }
    return nullptr;
}

std::string trim_node_text(std::string text)
{
    while (!text.empty() &&
           (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
        text.pop_back();
    return text;
}

} // namespace

extern "C" int cp0_status_led_suspend(void)
{
    const std::string trigger_path = std::string(CP0_CPOS_DEFAULT_STATUS_LED_DIR) + "/trigger";
    const std::string brightness_path =
        std::string(CP0_CPOS_DEFAULT_STATUS_LED_DIR) + "/brightness";
    const bool was_suspended = g_status_led_suspended;
    if (!was_suspended) {
        std::string trigger_list;
        int brightness = 0;
        if (!read_text_node(trigger_path.c_str(), trigger_list) ||
            !read_int_node(brightness_path.c_str(), brightness))
            return -1;
        g_status_led_trigger = active_trigger_token(trigger_list);
        if (g_status_led_trigger.empty())
            return -1;
        g_status_led_brightness = brightness > 0 ? brightness : 0;
    }
    if (!write_text_node(trigger_path.c_str(), "none")) {
        if (!was_suspended) {
            g_status_led_trigger.clear();
            g_status_led_brightness = 0;
        }
        return -1;
    }
    if (!write_text_node(brightness_path.c_str(), "0")) {
        if (!was_suspended) {
            (void)write_text_node(trigger_path.c_str(), g_status_led_trigger.c_str());
            g_status_led_trigger.clear();
            g_status_led_brightness = 0;
        }
        return -1;
    }
    g_status_led_suspended = true;
    return 0;
}

extern "C" void cp0_status_led_restore(void)
{
    if (!g_status_led_suspended) return;
    g_status_led_suspended = false;
    const std::string trigger_path = std::string(CP0_CPOS_DEFAULT_STATUS_LED_DIR) + "/trigger";
    const std::string brightness_path =
        std::string(CP0_CPOS_DEFAULT_STATUS_LED_DIR) + "/brightness";
    if (!g_status_led_trigger.empty())
        (void)write_text_node(trigger_path.c_str(), g_status_led_trigger);
    if (g_status_led_brightness > 0)
        (void)write_text_node(brightness_path.c_str(),
                              std::to_string(g_status_led_brightness));
    g_status_led_trigger.clear();
    g_status_led_brightness = 0;
}

extern "C" int cp0_cpufreq_powersave_set(int enable)
{
    const char *path = first_writable_governor_path();
    if (!path) return -1;
    if (enable) {
        if (!g_cpufreq_saved_valid) {
            std::string current;
            if (!read_text_node(path, current)) return -1;
            current = trim_node_text(std::move(current));
            if (current.empty()) return -1;
            g_cpufreq_saved_governor = current;
            g_cpufreq_saved_valid = true;
        }
        return write_text_node(path, "powersave") ? 0 : -1;
    }
    if (!g_cpufreq_saved_valid) return 0;
    const std::string restore = std::move(g_cpufreq_saved_governor);
    g_cpufreq_saved_governor.clear();
    g_cpufreq_saved_valid = false;
    return write_text_node(path, restore) ? 0 : -1;
}

extern "C" int cp0_cpufreq_wake_reset(void)
{
    const char *path = first_writable_governor_path();
    if (!path) return 0;
    std::string current;
    if (!read_text_node(path, current)) return 0;
    current = trim_node_text(std::move(current));
    if (current != "powersave") return 0;
    /* A previous process died while the screen-off stage had pinned the
     * governor down; restore the platform default. */
    return write_text_node(path, "ondemand") ? 1 : -1;
}

extern "C" int cp0_panel_fb_blank(int blank)
{
    /* Prefer the framebuffer the launcher actually opened (exported by
     * init_freambuffer_disp) or configured via cpos.conf, then the legacy
     * detection order. */
    std::string paths[8];
    size_t count = 0;
    const char *exported = std::getenv("APPLAUNCH_LINUX_FBDEV_DEVICE");
    if (exported && exported[0] != '\0') paths[count++] = exported;
    const char *configured = cp0_cpos_framebuffer_device();
    if (configured && configured[0] != '\0') paths[count++] = configured;
    for (const std::string &candidate :
         cp0::cpos::split_lines(CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES)) {
        if (count < sizeof(paths) / sizeof(paths[0])) paths[count++] = candidate;
    }

    for (size_t index = 0; index < count; ++index) {
        const int fd = open(paths[index].c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        const int result = ioctl(fd, FBIOBLANK,
                                 blank ? FB_BLANK_POWERDOWN : FB_BLANK_UNBLANK);
        const int saved_errno = errno;
        close(fd);
        if (result == 0) return 0;
        errno = saved_errno;
    }
    return -1;
}
