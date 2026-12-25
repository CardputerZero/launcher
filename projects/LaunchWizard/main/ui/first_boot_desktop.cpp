/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "first_boot_desktop.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>

namespace launch_wizard {
namespace {

constexpr const char *kLegacyFirstBootUser = "rpi-first-boot-wizard";
constexpr const char *kFirstBootConfName = "99-cardputerzero-firstboot.conf";
constexpr const char *kLegacyAutologinConfName = "50-launchwizard-autologin.conf";
constexpr const char *kAutologinConfDefaultName = "zz-launchwizard-autologin.conf";
constexpr const char *kAutologinConfSuffix = "-launchwizard-autologin.conf";
constexpr const char *kPiwizHiddenEntry =
    "[Desktop Entry]\n"
    "Type=Application\n"
    "Name=piwiz\n"
    "Hidden=true\n";

std::string trim_copy(const std::string &value)
{
    std::size_t start = 0;
    while (start < value.size() &&
           (value[start] == ' ' || value[start] == '\t' ||
            value[start] == '\r' || value[start] == '\n'))
        ++start;
    std::size_t end = value.size();
    while (end > start &&
           (value[end - 1] == ' ' || value[end - 1] == '\t' ||
            value[end - 1] == '\r' || value[end - 1] == '\n'))
        --end;
    return value.substr(start, end - start);
}

bool starts_with(const std::string &value, const char *prefix)
{
    return value.rfind(prefix, 0) == 0;
}

bool ends_with(const std::string &value, const char *suffix)
{
    const std::size_t size = strlen(suffix);
    return value.size() >= size && value.compare(value.size() - size, size, suffix) == 0;
}

std::string join_root(const std::string &root, const std::string &path)
{
    if (root.empty() || root == "/")
        return path.empty() || path[0] == '/' ? path : "/" + path;
    std::string base = root;
    while (base.size() > 1 && base.back() == '/')
        base.pop_back();
    if (path.empty())
        return base;
    return path[0] == '/' ? base + path : base + "/" + path;
}

bool path_exists(const std::string &path)
{
    struct stat info {};
    return lstat(path.c_str(), &info) == 0;
}

bool is_directory(const std::string &path)
{
    struct stat info {};
    return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

bool is_executable(const std::string &path)
{
    struct stat info {};
    return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
           access(path.c_str(), X_OK) == 0;
}

bool read_file_text(const std::string &path, std::string &content)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return false;
    std::ostringstream buffer;
    buffer << input.rdbuf();
    content = buffer.str();
    return true;
}

std::string ensure_directory(const std::string &path, mode_t mode = 0755)
{
    if (path.empty())
        return "empty directory path";
    std::string normalized = path;
    while (normalized.size() > 1 && normalized.back() == '/')
        normalized.pop_back();

    struct stat info {};
    if (stat(normalized.c_str(), &info) == 0)
        return S_ISDIR(info.st_mode)
            ? std::string()
            : "cannot use " + normalized + " as a directory: not a directory";
    if (errno != ENOENT)
        return "cannot inspect directory " + normalized + ": " + strerror(errno);

    const std::string::size_type slash = normalized.find_last_of('/');
    if (slash != std::string::npos && slash != 0) {
        const std::string parent = normalized.substr(0, slash);
        if (!parent.empty() && parent != normalized) {
            const std::string parent_error = ensure_directory(parent, mode);
            if (!parent_error.empty())
                return parent_error;
        }
    }
    if (mkdir(normalized.c_str(), mode) == 0) {
        if (chmod(normalized.c_str(), mode) != 0)
            return "cannot set permissions on directory " + normalized + ": " +
                   strerror(errno);
        return {};
    }
    if (errno == EEXIST && is_directory(normalized))
        return {};
    return "cannot create directory " + normalized + ": " + strerror(errno);
}

std::string write_file_atomic(const std::string &path, const std::string &content,
                              mode_t mode)
{
    const std::string temporary =
        path + ".tmp." + std::to_string(static_cast<long long>(getpid()));
    const int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return "cannot create " + path + ": " + strerror(errno);

    std::size_t offset = 0;
    while (offset < content.size()) {
        const ssize_t written =
            write(fd, content.data() + offset, content.size() - offset);
        if (written > 0) {
            offset += static_cast<std::size_t>(written);
            continue;
        }
        if (written < 0 && errno == EINTR)
            continue;
        const int saved_errno = errno;
        close(fd);
        unlink(temporary.c_str());
        return "cannot write " + path + ": " + strerror(saved_errno);
    }
    if (fchmod(fd, mode) != 0) {
        const int saved_errno = errno;
        close(fd);
        unlink(temporary.c_str());
        return "cannot set permissions on " + path + ": " + strerror(saved_errno);
    }
    if (fsync(fd) != 0) {
        const int saved_errno = errno;
        close(fd);
        unlink(temporary.c_str());
        return "cannot sync " + path + ": " + strerror(saved_errno);
    }
    if (close(fd) != 0) {
        const int saved_errno = errno;
        unlink(temporary.c_str());
        return "cannot close " + path + ": " + strerror(saved_errno);
    }
    if (rename(temporary.c_str(), path.c_str()) != 0) {
        const int saved_errno = errno;
        unlink(temporary.c_str());
        return "cannot replace " + path + ": " + strerror(saved_errno);
    }
    return {};
}

std::string remove_file_if_exists(const std::string &path)
{
    if (unlink(path.c_str()) == 0 || errno == ENOENT)
        return {};
    return "cannot remove " + path + ": " + strerror(errno);
}

std::string remove_empty_dir_if_exists(const std::string &path)
{
    if (rmdir(path.c_str()) == 0 || errno == ENOENT || errno == ENOTEMPTY ||
        errno == EEXIST)
        return {};
    return "cannot remove directory " + path + ": " + strerror(errno);
}

std::vector<std::string> list_directory(const std::string &path)
{
    std::vector<std::string> names;
    DIR *directory = opendir(path.c_str());
    if (!directory)
        return names;
    while (struct dirent *entry = readdir(directory)) {
        const std::string name = entry->d_name;
        if (name == "." || name == "..")
            continue;
        names.push_back(name);
    }
    closedir(directory);
    std::sort(names.begin(), names.end());
    return names;
}

bool directory_has_entries(const std::string &path)
{
    DIR *directory = opendir(path.c_str());
    if (!directory)
        return false;
    bool has_entries = false;
    while (struct dirent *entry = readdir(directory)) {
        const std::string name = entry->d_name;
        if (name == "." || name == "..")
            continue;
        has_entries = true;
        break;
    }
    closedir(directory);
    return has_entries;
}

std::string command_failure(const std::string &step, const DesktopCommandResult &result)
{
    std::string error = step;
    if (!result.output.empty())
        error += ": " + result.output;
    return error;
}

std::string normalize_section(const std::string &section)
{
    return section == "SeatDefaults" ? std::string("Seat:*") : section;
}

using KeyfileGroups = std::map<std::string, std::map<std::string, std::string>>;

void parse_keyfile(const std::string &text, KeyfileGroups &groups)
{
    std::istringstream input(text);
    std::string line;
    std::string section;
    while (std::getline(input, line)) {
        const std::string trimmed = trim_copy(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';')
            continue;
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            section = normalize_section(trim_copy(trimmed.substr(1, trimmed.size() - 2)));
            continue;
        }
        if (section.empty())
            continue;
        const std::string::size_type equals = trimmed.find('=');
        if (equals == std::string::npos)
            continue;
        const std::string key = trim_copy(trimmed.substr(0, equals));
        if (key.empty())
            continue;
        groups[section][key] = trim_copy(trimmed.substr(equals + 1));
    }
}

LightdmAutologinConfig derive_autologin_config(const KeyfileGroups &groups)
{
    LightdmAutologinConfig result;
    std::vector<std::string> values;
    const auto wildcard = groups.find("Seat:*");
    if (wildcard != groups.end()) {
        const auto value = wildcard->second.find("autologin-user");
        if (value != wildcard->second.end())
            values.push_back(value->second);
    }
    for (const auto &group : groups) {
        if (group.first == "Seat:*" || !starts_with(group.first, "Seat:"))
            continue;
        const auto value = group.second.find("autologin-user");
        if (value != group.second.end())
            values.push_back(value->second);
    }
    if (values.empty())
        return result;
    result.found = true;
    result.user = values.front();
    for (const std::string &value : values) {
        if (value != result.user)
            result.ambiguous = true;
    }
    return result;
}

bool valid_desktop_user(const std::string &user)
{
    if (user.empty() || user == "root")
        return false;
    for (const char raw : user) {
        const unsigned char ch = static_cast<unsigned char>(raw);
        if (ch <= 0x20 || ch == 0x7f || ch == '/' || ch == '\\' || ch == '=')
            return false;
    }
    return true;
}

std::string disable_userconfig(const std::string &root,
                               const DesktopCommandRunner &run,
                               const std::function<void(const std::string &)> &log)
{
    static const char *const unit_paths[] = {
        "/etc/systemd/system/userconfig.service",
        "/lib/systemd/system/userconfig.service",
        "/usr/lib/systemd/system/userconfig.service",
        "/etc/systemd/system/multi-user.target.wants/userconfig.service",
    };
    bool present = false;
    for (const char *unit_path : unit_paths) {
        if (path_exists(join_root(root, unit_path))) {
            present = true;
            break;
        }
    }
    if (present) {
        const DesktopCommandResult result =
            run({"systemctl", "disable", "--now", "userconfig.service"});
        if (result.code != 0)
            return command_failure(
                "Failed to stop and disable userconfig.service", result);
        log("stopped and disabled userconfig.service");
    } else {
        log("userconfig.service not present");
    }

    const std::string autologin_path = join_root(root, "/var/lib/userconf-pi/autologin");
    if (path_exists(autologin_path)) {
        const std::string error = remove_file_if_exists(autologin_path);
        if (!error.empty())
            return error;
        log("removed " + autologin_path);
    }
    const std::string userconf_dir = join_root(root, "/var/lib/userconf-pi");
    const std::string dir_error = remove_empty_dir_if_exists(userconf_dir);
    if (!dir_error.empty())
        return dir_error;
    return {};
}

std::string disable_piwiz(const std::string &root, const std::string &user,
                          const DesktopCommandRunner &run,
                          const DesktopFinalizeOptions &options,
                          const std::function<void(const std::string &)> &log)
{
    const DesktopCommandResult killed = run({"pkill", "-x", "piwiz"});
    if (killed.code != 0 && killed.code != 1)
        return command_failure("Failed to stop piwiz", killed);

    const std::string autostart_dir = join_root(root, "/etc/xdg/autostart");
    for (const char *suffix : {".dpkg-new", ".dpkg-dist", ".dpkg-old"}) {
        const std::string stale = autostart_dir + "/piwiz.desktop" + suffix;
        const std::string error = remove_file_if_exists(stale);
        if (!error.empty())
            return error;
    }
    const std::string system_entry = autostart_dir + "/piwiz.desktop";
    const std::string user_home = join_root(root, "/home/" + user);
    const std::string user_config = user_home + "/.config";
    const std::string user_autostart = user_config + "/autostart";
    const std::string user_entry = user_autostart + "/piwiz.desktop";
    // Do not create piwiz autostart state on an image that never shipped it
    // (for example a stripped lite image); only mask what exists or was running.
    if (!path_exists(system_entry) && !path_exists(user_entry) && killed.code != 0) {
        log("piwiz not present; no autostart entries to hide");
        return {};
    }

    std::string error = ensure_directory(autostart_dir, 0755);
    if (!error.empty())
        return error;
    error = write_file_atomic(system_entry, kPiwizHiddenEntry, 0644);
    if (!error.empty())
        return error;
    log("hidden piwiz autostart " + system_entry);

    const bool home_existed = is_directory(user_home);
    const bool config_existed = is_directory(user_config);
    const bool autostart_existed = is_directory(user_autostart);
    error = ensure_directory(user_autostart, 0755);
    if (!error.empty())
        return error;
    error = write_file_atomic(user_entry, kPiwizHiddenEntry, 0644);
    if (!error.empty())
        return error;

    if (options.apply_user_ownership && geteuid() == 0) {
        struct passwd *pw = getpwnam(user.c_str());
        if (!pw)
            return "UID 1000 user " + user + " not found while hiding piwiz";
        const auto chown_path = [pw](const std::string &path) -> std::string {
            if (chown(path.c_str(), pw->pw_uid, pw->pw_gid) != 0)
                return "cannot change owner of " + path + ": " + strerror(errno);
            return {};
        };
        if (!home_existed) {
            error = chown_path(user_home);
            if (!error.empty())
                return error;
        }
        if (!config_existed) {
            error = chown_path(user_config);
            if (!error.empty())
                return error;
        }
        if (!autostart_existed) {
            error = chown_path(user_autostart);
            if (!error.empty())
                return error;
        }
        error = chown_path(user_entry);
        if (!error.empty())
            return error;
    }
    log("hidden piwiz autostart " + user_entry);
    return {};
}

std::string read_seat_autologin_session(const std::string &text)
{
    KeyfileGroups groups;
    parse_keyfile(text, groups);
    const auto wildcard = groups.find("Seat:*");
    if (wildcard != groups.end()) {
        const auto value = wildcard->second.find("autologin-session");
        if (value != wildcard->second.end())
            return value->second;
    }
    for (const auto &group : groups) {
        if (group.first == "Seat:*" || !starts_with(group.first, "Seat:"))
            continue;
        const auto value = group.second.find("autologin-session");
        if (value != group.second.end())
            return value->second;
    }
    return {};
}

bool is_product_autologin_name(const std::string &name)
{
    return name == kLegacyAutologinConfName || ends_with(name, kAutologinConfSuffix);
}

// Preserve the desktop session when the LaunchWizard autologin fragment is
// renamed (for example when another LightDM file starts sorting later) or when
// the factory 99-cardputerzero-firstboot.conf has already been consumed.
std::string find_session_in_product_configs(const std::string &conf_dir,
                                            const std::string &preferred_name)
{
    const auto read_session = [&conf_dir](const std::string &name) {
        std::string content;
        if (!read_file_text(conf_dir + "/" + name, content))
            return std::string();
        return read_seat_autologin_session(content);
    };
    if (!preferred_name.empty()) {
        const std::string session = read_session(preferred_name);
        if (!session.empty())
            return session;
    }
    for (const std::string &name : list_directory(conf_dir)) {
        if (name == preferred_name || !is_product_autologin_name(name))
            continue;
        const std::string session = read_session(name);
        if (!session.empty())
            return session;
    }
    return {};
}

std::string remove_stale_product_autologin_configs(
    const std::string &conf_dir, const std::string &keep_name,
    const std::function<void(const std::string &)> &log)
{
    for (const std::string &name : list_directory(conf_dir)) {
        if (!is_product_autologin_name(name) || name == keep_name)
            continue;
        const std::string path = conf_dir + "/" + name;
        if (is_directory(path))
            continue;
        const std::string error = remove_file_if_exists(path);
        if (!error.empty())
            return error;
        log("removed obsolete LaunchWizard autologin config " + path);
    }
    return {};
}

std::string choose_last_autologin_conf_name(const std::vector<std::string> &names,
                                            std::string &error)
{
    std::string candidate = kAutologinConfDefaultName;
    for (int attempt = 0; attempt < 32; ++attempt) {
        bool sorts_last = true;
        for (const std::string &name : names) {
            if (name > candidate) {
                sorts_last = false;
                break;
            }
        }
        if (sorts_last)
            return candidate;
        candidate = "z" + candidate;
        if (candidate.size() > 240)
            break;
    }
    error = "cannot choose a LightDM autologin file name that sorts last";
    return {};
}

bool is_seat_section(const std::string &section)
{
    return section == "Seat:*" || section == "SeatDefaults" ||
           starts_with(section, "Seat:");
}

std::string repair_main_lightdm_conf(
    const std::string &root, const std::string &user,
    const std::function<void(const std::string &)> &log)
{
    const std::string path = join_root(root, "/etc/lightdm/lightdm.conf");
    if (!path_exists(path))
        return {};
    std::string content;
    if (!read_file_text(path, content))
        return "cannot read " + path + ": " + strerror(errno);

    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    std::string section;
    bool changed = false;
    while (std::getline(input, line)) {
        const std::string trimmed = trim_copy(line);
        if (!trimmed.empty() && trimmed.front() == '[' && trimmed.back() == ']') {
            section = trim_copy(trimmed.substr(1, trimmed.size() - 2));
            output << line << '\n';
            continue;
        }
        if (!trimmed.empty() && trimmed[0] != '#' && trimmed[0] != ';' &&
            is_seat_section(section)) {
            const std::string::size_type equals = trimmed.find('=');
            if (equals != std::string::npos) {
                const std::string key = trim_copy(trimmed.substr(0, equals));
                if (key == "autologin-user") {
                    const std::string value = trim_copy(trimmed.substr(equals + 1));
                    if (value != user) {
                        output << "autologin-user=" << user << '\n';
                        changed = true;
                        continue;
                    }
                }
            }
        }
        output << line << '\n';
    }
    if (!changed)
        return {};

    mode_t mode = 0644;
    struct stat info {};
    if (stat(path.c_str(), &info) == 0)
        mode = info.st_mode & 0777;
    const std::string error = write_file_atomic(path, output.str(), mode);
    if (!error.empty())
        return error;
    log("updated conflicting autologin-user in " + path + " to " + user);
    return {};
}

enum class TtyAutologinKind {
    None,
    Target,
    Legacy,
    OtherUser,
};

TtyAutologinKind classify_agetty_autologin_value(const std::string &value,
                                                 const std::string &user)
{
    std::string command = trim_copy(value);
    while (!command.empty() &&
           (command[0] == '-' || command[0] == '@' || command[0] == '+' ||
            command[0] == '!' || command[0] == ':'))
        command.erase(0, 1);

    std::vector<std::string> arguments;
    std::istringstream tokens(command);
    std::string token;
    while (tokens >> token)
        arguments.push_back(token);
    if (arguments.empty())
        return TtyAutologinKind::None;

    const std::string &program = arguments.front();
    const std::string::size_type slash = program.find_last_of('/');
    const std::string program_name =
        slash == std::string::npos ? program : program.substr(slash + 1);
    if (program_name != "agetty")
        return TtyAutologinKind::None;

    bool saw_autologin = false;
    TtyAutologinKind kind = TtyAutologinKind::None;
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        std::string candidate;
        if (arguments[index] == "--autologin") {
            if (index + 1 >= arguments.size())
                return TtyAutologinKind::None;
            candidate = arguments[++index];
        } else if (starts_with(arguments[index], "--autologin=")) {
            candidate = arguments[index].substr(strlen("--autologin="));
        } else {
            continue;
        }
        if (saw_autologin)
            return TtyAutologinKind::None;
        saw_autologin = true;
        if (candidate == user)
            kind = TtyAutologinKind::Target;
        else if (candidate == kLegacyFirstBootUser)
            kind = TtyAutologinKind::Legacy;
        else
            kind = TtyAutologinKind::OtherUser;
    }
    return kind;
}

struct TtyDropinAnalysis {
    bool mixed = false;
    bool product_autologin = false;
    int autologin_execs = 0;
};

TtyDropinAnalysis analyze_tty1_autologin_dropin(const std::string &content,
                                                const std::string &user)
{
    TtyDropinAnalysis analysis;
    std::istringstream input(content);
    std::string line;
    std::string section;
    bool saw_service_section = false;
    while (std::getline(input, line)) {
        const std::string trimmed = trim_copy(line);
        if (trimmed.empty())
            continue;
        if (trimmed[0] == '#' || trimmed[0] == ';') {
            // User annotations/backup notes: never delete such a file.
            analysis.mixed = true;
            continue;
        }
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            section = trim_copy(trimmed.substr(1, trimmed.size() - 2));
            if (section == "Service")
                saw_service_section = true;
            else
                analysis.mixed = true;
            continue;
        }
        if (section != "Service") {
            analysis.mixed = true;
            continue;
        }
        const std::string::size_type equals = trimmed.find('=');
        if (equals == std::string::npos) {
            analysis.mixed = true;
            continue;
        }
        const std::string key = trim_copy(trimmed.substr(0, equals));
        if (key != "ExecStart") {
            // Any other [Service] setting belongs to the user; leave the file.
            analysis.mixed = true;
            continue;
        }
        const std::string value = trim_copy(trimmed.substr(equals + 1));
        if (value.empty())
            continue;  // explicit ExecStart= reset emitted by raspi-config B4
        const TtyAutologinKind kind =
            classify_agetty_autologin_value(value, user);
        if (kind == TtyAutologinKind::Target || kind == TtyAutologinKind::Legacy) {
            analysis.product_autologin = true;
            ++analysis.autologin_execs;
        } else {
            analysis.mixed = true;
        }
    }
    if (!saw_service_section)
        analysis.mixed = true;
    return analysis;
}

std::string remove_tty1_autologin_artifact(
    const std::string &root, const std::string &user,
    const std::function<void(const std::string &)> &log, bool &removed)
{
    removed = false;
    const std::string directory =
        join_root(root, "/etc/systemd/system/getty@tty1.service.d");
    const std::string path = directory + "/autologin.conf";
    if (!path_exists(path) || is_directory(path))
        return {};
    std::string content;
    if (!read_file_text(path, content))
        return "cannot read " + path + ": " + strerror(errno);

    const TtyDropinAnalysis analysis = analyze_tty1_autologin_dropin(content, user);
    if (!analysis.product_autologin)
        return {};
    if (analysis.mixed || analysis.autologin_execs != 1) {
        log("left TTY1 autologin drop-in with additional configuration unchanged: " +
            path);
        return {};
    }

    const std::string error = remove_file_if_exists(path);
    if (!error.empty())
        return error;
    remove_empty_dir_if_exists(directory);
    log("removed stale TTY1 autologin drop-in " + path);
    removed = true;
    return {};
}

struct VerifyResult {
    bool verified = false;
    bool via_tool = false;
    std::string error;
};

VerifyResult verify_lightdm_autologin(
    const std::string &root, const std::string &user,
    const DesktopCommandRunner &run,
    const std::function<void(const std::string &)> &log)
{
    VerifyResult result;
    std::string tool;
    const std::string sbin = join_root(root, "/usr/sbin/lightdm");
    const std::string bin = join_root(root, "/usr/bin/lightdm");
    if (is_executable(sbin))
        tool = sbin;
    else if (is_executable(bin))
        tool = bin;

    if (!tool.empty()) {
        const DesktopCommandResult shown = run({tool, "--show-config"});
        if (shown.code == 0 && !shown.output.empty()) {
            const LightdmAutologinConfig parsed = parse_lightdm_show_config(shown.output);
            if (parsed.found) {
                std::string reason;
                if (!parsed.ambiguous && parsed.user == user) {
                    result.verified = true;
                    result.via_tool = true;
                    return result;
                }
                if (parsed.ambiguous)
                    reason = "LightDM seat configurations disagree on autologin-user";
                else
                    reason = "LightDM autologin-user is '" + parsed.user +
                             "', expected '" + user + "'";
                result.error = "LightDM effective configuration is invalid: " + reason;
                return result;
            }
            log("lightdm --show-config did not report autologin-user; checking LightDM configuration files");
        } else {
            log("lightdm --show-config unavailable or failed; checking LightDM configuration files");
        }
    }

    const LightdmAutologinConfig files = read_lightdm_autologin_config(root);
    if (!files.found) {
        result.error = "LightDM autologin verification failed: no autologin-user configured";
        return result;
    }
    if (files.ambiguous) {
        result.error = "LightDM autologin verification failed: seat configurations disagree on autologin-user";
        return result;
    }
    if (files.user != user) {
        result.error = "LightDM autologin verification failed: autologin-user is '" +
                       files.user + "', expected '" + user + "'";
        return result;
    }
    result.verified = true;
    return result;
}

}  // namespace

std::string resolve_desktop_finalize_root(bool allow_override,
                                          const char *override_root)
{
    if (!allow_override)
        return "/";
    if (override_root && override_root[0] != '\0')
        return override_root;
    return "/tmp/LaunchWizard-dry-run/desktop-root";
}

LightdmAutologinConfig read_lightdm_autologin_config(const std::string &root)
{
    KeyfileGroups groups;
    static const char *const directories[] = {
        "/usr/share/lightdm/lightdm.conf.d",
        "/usr/local/share/lightdm/lightdm.conf.d",
        "/etc/xdg/lightdm/lightdm.conf.d",
        "/etc/lightdm/lightdm.conf.d",
    };
    for (const char *directory : directories) {
        const std::string full_directory = join_root(root, directory);
        for (const std::string &name : list_directory(full_directory)) {
            if (!ends_with(name, ".conf"))
                continue;
            std::string text;
            if (!read_file_text(full_directory + "/" + name, text))
                continue;
            parse_keyfile(text, groups);
        }
    }
    const std::string main_config = join_root(root, "/etc/lightdm/lightdm.conf");
    std::string text;
    if (read_file_text(main_config, text))
        parse_keyfile(text, groups);
    return derive_autologin_config(groups);
}

LightdmAutologinConfig parse_lightdm_show_config(const std::string &output)
{
    KeyfileGroups groups;
    std::istringstream input(output);
    std::string line;
    std::string section;
    while (std::getline(input, line)) {
        const std::string trimmed = trim_copy(line);
        if (trimmed.empty())
            continue;
        if (starts_with(trimmed, "Sources:"))
            break;
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            section = normalize_section(trim_copy(trimmed.substr(1, trimmed.size() - 2)));
            continue;
        }
        if (section.empty())
            continue;
        const std::string::size_type equals = trimmed.find('=');
        if (equals == std::string::npos)
            continue;
        std::string left = trimmed.substr(0, equals);
        const std::string::size_type source_separator = left.rfind("  ");
        if (source_separator != std::string::npos)
            left = left.substr(source_separator + 2);
        const std::string key = trim_copy(left);
        if (key.empty())
            continue;
        groups[section][key] = trim_copy(trimmed.substr(equals + 1));
    }
    return derive_autologin_config(groups);
}

DesktopFinalizeResult finalize_first_boot_desktop(
    const std::string &user, const DesktopCommandRunner &run,
    const DesktopFinalizeOptions &options)
{
    DesktopFinalizeResult result;
    const auto log = [&options](const std::string &message) {
        if (options.log)
            options.log(message);
    };
    const std::string root = options.root.empty() ? std::string("/") : options.root;

    if (!valid_desktop_user(user)) {
        result.error = "Invalid desktop login user for first-boot finalization";
        return result;
    }
    if (!run) {
        result.error = "Desktop first-boot finalization requires a command runner";
        return result;
    }

    const std::string lightdm_init = join_root(root, "/etc/init.d/lightdm");
    const bool lightdm_init_present = path_exists(lightdm_init);
    const bool lightdm_present =
        lightdm_init_present ||
        path_exists(join_root(root, "/usr/sbin/lightdm")) ||
        path_exists(join_root(root, "/usr/bin/lightdm")) ||
        path_exists(join_root(root, "/lib/systemd/system/lightdm.service")) ||
        path_exists(join_root(root, "/usr/lib/systemd/system/lightdm.service")) ||
        path_exists(join_root(root, "/etc/systemd/system/lightdm.service"));
    result.raspi_config_present =
        is_executable(join_root(root, "/usr/bin/raspi-config"));
    const bool desktop_sessions =
        directory_has_entries(join_root(root, "/usr/share/xsessions")) ||
        directory_has_entries(join_root(root, "/usr/share/wayland-sessions"));
    result.lightdm_present = lightdm_present;
    result.desktop_present = lightdm_present || desktop_sessions;
    log(std::string("desktop first-boot finalization: lightdm=") +
        (result.lightdm_present ? "present" : "absent") + ", raspi-config=" +
        (result.raspi_config_present ? "present" : "absent") + ", desktop=" +
        (result.desktop_present ? "present" : "absent"));

    std::string error = disable_userconfig(root, run, log);
    if (!error.empty()) {
        result.error = error;
        return result;
    }

    error = disable_piwiz(root, user, run, options, log);
    if (!error.empty()) {
        result.error = error;
        return result;
    }

    const std::string first_boot_conf =
        join_root(root, std::string("/etc/lightdm/lightdm.conf.d/") + kFirstBootConfName);
    std::string preserved_session;
    if (path_exists(first_boot_conf)) {
        if (is_directory(first_boot_conf)) {
            result.error = "cannot remove product LightDM config " + first_boot_conf +
                           ": is a directory";
            return result;
        }
        std::string content;
        if (read_file_text(first_boot_conf, content))
            preserved_session = read_seat_autologin_session(content);
        error = remove_file_if_exists(first_boot_conf);
        if (!error.empty()) {
            result.error = error;
            return result;
        }
        log("removed product first-boot LightDM config " + first_boot_conf);
    }

    const std::string conf_dir = join_root(root, "/etc/lightdm/lightdm.conf.d");

    if (!result.desktop_present) {
        error = remove_stale_product_autologin_configs(conf_dir, {}, log);
        if (!error.empty()) {
            result.error = error;
            return result;
        }
        log("no LightDM desktop present (lite image); skipped graphical target and LightDM autologin configuration");
        return result;
    }
    result.ran_desktop_setup = true;

    DesktopCommandResult command =
        run({"systemctl", "set-default", "graphical.target"});
    if (command.code != 0) {
        result.error =
            command_failure("Failed to set graphical.target as the default boot target", command);
        return result;
    }
    log("set default boot target to graphical.target");

    if (lightdm_init_present && result.raspi_config_present) {
        command = run({"env", "SUDO_USER=" + user, "raspi-config", "nonint",
                       "do_boot_behaviour", "B4"});
        if (command.code != 0) {
            result.error = command_failure(
                "Failed to configure desktop autologin with raspi-config", command);
            return result;
        }
        log("configured desktop autologin with raspi-config B4 for " + user);
    } else if (!result.raspi_config_present) {
        log("raspi-config not found; configuring LightDM autologin directly");
    } else {
        log("LightDM init script not found; skipping raspi-config B4 and configuring LightDM directly");
    }

    if (!result.lightdm_present) {
        error = remove_stale_product_autologin_configs(conf_dir, {}, log);
        if (!error.empty()) {
            result.error = error;
            return result;
        }
        log("LightDM is not installed; skipped LightDM autologin configuration and verification");
        return result;
    }

    error = ensure_directory(conf_dir, 0755);
    if (!error.empty()) {
        result.error = error;
        return result;
    }
    std::vector<std::string> non_product_conf_names;
    for (const std::string &name : list_directory(conf_dir)) {
        if (!ends_with(name, ".conf"))
            continue;
        if (!is_product_autologin_name(name))
            non_product_conf_names.push_back(name);
    }
    std::string choose_error;
    const std::string conf_name =
        choose_last_autologin_conf_name(non_product_conf_names, choose_error);
    if (conf_name.empty()) {
        result.error = choose_error;
        return result;
    }
    const std::string conf_path = conf_dir + "/" + conf_name;
    if (preserved_session.empty())
        preserved_session = find_session_in_product_configs(conf_dir, conf_name);
    error = remove_stale_product_autologin_configs(conf_dir, conf_name, log);
    if (!error.empty()) {
        result.error = error;
        return result;
    }
    std::string content = "[Seat:*]\nautologin-user=" + user +
                          "\nautologin-user-timeout=0\n";
    if (!preserved_session.empty())
        content += "autologin-session=" + preserved_session + "\n";
    error = write_file_atomic(conf_path, content, 0644);
    if (!error.empty()) {
        result.error = "Failed to write LightDM autologin config: " + error;
        return result;
    }
    result.autologin_conf_path = conf_path;
    log("wrote LightDM autologin config " + conf_path + " for " + user);

    error = repair_main_lightdm_conf(root, user, log);
    if (!error.empty()) {
        result.error = error;
        return result;
    }
    bool tty_autologin_removed = false;
    error = remove_tty1_autologin_artifact(root, user, log, tty_autologin_removed);
    if (!error.empty()) {
        result.error = error;
        return result;
    }
    if (tty_autologin_removed) {
        // raspi-config B4 already reloaded systemd with its TTY1 drop-in; reload
        // again so this boot's manager also forgets the removed autologin unit.
        command = run({"systemctl", "daemon-reload"});
        if (command.code != 0) {
            result.error = command_failure(
                "Failed to reload systemd after removing the TTY1 autologin drop-in",
                command);
            return result;
        }
        log("reloaded systemd after removing the TTY1 autologin drop-in");
    }

    const VerifyResult verified = verify_lightdm_autologin(root, user, run, log);
    if (!verified.verified) {
        result.error = verified.error;
        return result;
    }
    result.verified = true;
    result.verified_via_tool = verified.via_tool;
    log(std::string("verified LightDM autologin for ") + user +
        (verified.via_tool ? " via lightdm --show-config"
                           : " via LightDM configuration files"));
    return result;
}

}  // namespace launch_wizard
