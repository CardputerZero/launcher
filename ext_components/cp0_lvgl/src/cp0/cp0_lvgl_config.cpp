/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_lvgl_app.h"
#include "hal_lvgl_bsp.h"

#include "../cp0_device_config_file.hpp"

#include "cp0_config_json.h"
#include "../cp0_config_service.hpp"
#include "../cp0_integer_codec.hpp"
#include "../cp0_signal_registration.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <pwd.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

std::string config_file_for_home(const std::string &home)
{
    return home + "/.config/cardputerzero/config.json";
}

std::string current_home()
{
    const char *home = std::getenv("HOME");
    return home && home[0] ? home : "/root";
}

std::string config_dir()
{
    return current_home() + "/.config/cardputerzero";
}

std::string config_file()
{
    return config_file_for_home(current_home());
}

std::string desktop_user_home()
{
    long size = sysconf(_SC_GETPW_R_SIZE_MAX);
    if (size <= 0) size = 16384;
    std::string buffer(static_cast<size_t>(size), '\0');
    while (buffer.size() <= 1024u * 1024u) {
        struct passwd pwd { };
        struct passwd *result = nullptr;
        const int rc = getpwuid_r(1000, &pwd, buffer.data(), buffer.size(), &result);
        if (rc == ERANGE) {
            buffer.resize(buffer.size() * 2u);
            continue;
        }
        if (rc != 0 || !result || !pwd.pw_dir || !pwd.pw_dir[0])
            return {};
        return pwd.pw_dir;
    }
    return {};
}

bool ensure_dir(const std::string &path)
{
    return mkdir(path.c_str(), 0755) == 0 || errno == EEXIST;
}

void fsync_dir(const std::string &path)
{
#ifdef O_DIRECTORY
    const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY);
#else
    const int fd = open(path.c_str(), O_RDONLY);
#endif
    if (fd >= 0) {
        fsync(fd);
        close(fd);
    }
}

bool load_config_from(const std::string &path, cp0cfg::Entries &entries)
{
    constexpr size_t kMaxConfigFileBytes = 1024u * 1024u;
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0)
        return false;
    struct stat info { };
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_size < 0 ||
        static_cast<uint64_t>(info.st_size) > kMaxConfigFileBytes) {
        close(fd);
        return false;
    }
    FILE *fp = fdopen(fd, "r");
    if (!fp) {
        close(fd);
        return false;
    }
    std::string text;
    char buffer[512];
    size_t count = 0;
    bool read_ok = true;
    while ((count = std::fread(buffer, 1, sizeof(buffer), fp)) > 0) {
        if (text.size() + count > kMaxConfigFileBytes) {
            read_ok = false;
            break;
        }
        text.append(buffer, count);
    }
    if (std::ferror(fp) != 0) read_ok = false;
    std::fclose(fp);
    return read_ok && cp0cfg::from_json(text, entries);
}

bool load_config(cp0cfg::Entries &entries)
{
    return load_config_from(config_file(), entries);
}

int save_config(const cp0cfg::Entries &entries)
{
    const std::string base = current_home();
    const std::string dir = config_dir();
    if (!ensure_dir(base + "/.config") || !ensure_dir(dir))
        return -1;

    const std::string path = config_file();
    const std::string temporary = path + ".tmp";
    const std::string json = cp0cfg::to_json(entries);
    FILE *fp = std::fopen(temporary.c_str(), "w");
    if (!fp)
        return -1;
    const bool written = std::fwrite(json.data(), 1, json.size(), fp) == json.size();
    const bool flushed = written && std::fflush(fp) == 0 && fsync(fileno(fp)) == 0;
    const bool closed = std::fclose(fp) == 0;
    if (!flushed || !closed || std::rename(temporary.c_str(), path.c_str()) != 0) {
        std::remove(temporary.c_str());
        return -1;
    }
    fsync_dir(dir);
    sync();
    return 0;
}

} // namespace

bool cp0_device_config_file_read_int(const std::string &path, const char *key,
                                     int default_value, int &value)
{
    cp0cfg::Entries entries;
    if (!load_config_from(path, entries)) return false;
    for (const auto &entry : entries) {
        if (entry.first != key) continue;
        int parsed = 0;
        value = cp0_integer_codec::parse_int(entry.second, parsed) &&
                        std::to_string(parsed) == entry.second
                    ? parsed
                    : default_value;
        return true;
    }
    return false;
}

extern "C" void init_config(void)
{
    static cp0::SignalRegistration<decltype(cp0_signal_config_api)> registration;
    auto config = std::make_shared<cp0cfg::ConfigService>(load_config, save_config, "\n");
    registration.replace(cp0_signal_config_api, [config](std::list<std::string> arguments,
                                                         std::function<void(int, std::string)> callback) {
        config->api_call(std::move(arguments), std::move(callback));
    });
}

extern "C" int cp0_device_config_file_get_int(const char *key, int default_value)
{
    if (!key || key[0] == '\0') return default_value;
    try {
        int value = default_value;
        if (geteuid() == 0) {
            const std::string home = desktop_user_home();
            if (home.empty()) return default_value;
            if (cp0_device_config_file_read_int(config_file_for_home(home), key,
                                                default_value, value))
                return value;
            return default_value;
        }
        if (cp0_device_config_file_read_int(config_file(), key, default_value, value))
            return value;
        return default_value;
    } catch (...) {
        return default_value;
    }
}
