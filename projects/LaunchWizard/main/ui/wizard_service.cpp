/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "wizard_service.h"
#include "account_migration.h"
#include "apply_checkpoint.h"
#include "command_runner.h"
#include "first_boot_desktop.h"
#include "first_boot_policy.h"
#include "service_handoff.h"
#include "timezone_setup.h"
#include "wizard_platform.h"

#if __has_include("global_config.h")
#include "global_config.h"
#endif
#include "cp0_lvgl_app.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <grp.h>
#include <fcntl.h>
#include <pwd.h>
#include <shadow.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

extern char **environ;

#include <chrono>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#ifndef LAUNCH_WIZARD_DRY_RUN
#if defined(CONFIG_V9_5_LV_USE_SDL)
#define LAUNCH_WIZARD_DRY_RUN 1
#else
#define LAUNCH_WIZARD_DRY_RUN 0
#endif
#endif

#if !LAUNCH_WIZARD_DRY_RUN
#include <crypt.h>
#endif

namespace launch_wizard {
namespace {

#if defined(CONFIG_V9_5_LV_USE_SDL) || \
    (defined(LAUNCH_WIZARD_DRY_RUN) && LAUNCH_WIZARD_DRY_RUN)
// Dry-run tests and the SDL preview may select the product platform with
// LAUNCH_WIZARD_PLATFORM. Production builds never install this provider, so
// the environment is ignored on a real device.
const char *dry_run_platform_environment()
{
    return getenv("LAUNCH_WIZARD_PLATFORM");
}

struct PlatformEnvironmentRegistrar {
    PlatformEnvironmentRegistrar()
    {
        set_platform_environment_provider(&dry_run_platform_environment);
    }
};

const PlatformEnvironmentRegistrar g_platform_environment_registrar;
#endif

}  // namespace

constexpr uid_t kDefaultUserUid = 1000;
constexpr const char *kFirstBootWizardUser = "rpi-first-boot-wizard";
// Factory accounts are platform-specific (see wizard_platform.cpp): pi-gen
// bakes pi/raspberry into CardputerZero images (build.yml FIRST_USER_NAME /
// FIRST_USER_PASS); CardputerQ images carry the fixed arduino/arduino account.
#if LAUNCH_WIZARD_DRY_RUN
constexpr const char *kAccountJournalDir = "/tmp/LaunchWizard-dry-run";
constexpr const char *kAccountJournalPath =
    "/tmp/LaunchWizard-dry-run/account-migration.state";
#else
constexpr const char *kAccountJournalDir = "/var/lib/LaunchWizard";
constexpr const char *kAccountJournalPath =
    "/var/lib/LaunchWizard/account-migration.state";
#endif

// The SDL preview and the dry-run tests must never read or write the host's
// real first-boot state, so the OOBE markers live under the dry-run directory.
#if LAUNCH_WIZARD_DRY_RUN
constexpr const char *kRearmOobeMarker = "/tmp/LaunchWizard-dry-run/rearm-run-oobe";
constexpr const char *kFactoryOobeMarker = "/tmp/LaunchWizard-dry-run/run-oobe";
#else
// Dropped by APPLaunch's "Run Setup Wizard" settings entry (re-run on demand).
constexpr const char *kRearmOobeMarker = "/var/lib/applaunch/run-oobe";
// Baked into every factory image by pi-gen; removed once first boot finishes.
constexpr const char *kFactoryOobeMarker = "/var/lib/LaunchWizard/run-oobe";
#endif
// One-shot keyboard tutorial marker baked into the image by pi-gen.
constexpr const char *kKeyboardGuideMarker =
    "/var/lib/LaunchWizard/run-keyboard-guide";
constexpr const char *kKeyboardGuideBinary =
    "/usr/share/APPLaunch/bin/M5CardputerZero-Keyboard-Guide";
// The lesson only repaints the screen with APPLaunch's logo when asked to. The
// wizard keeps the display after the first-boot lesson ends, so it opts in; the
// launcher's own keyboard-guide.desktop entry intentionally does not.
constexpr const char *kKeyboardGuideExitLogoArgument = "--exit-logo";
// Packaged raspi-config entry point on the device image. Root expansion is a
// first-boot only step; see should_expand_rootfs() in first_boot_policy.h.
constexpr const char *kRaspiConfigPath = "/usr/bin/raspi-config";
// Installed by `raspi-config --expand-rootfs`; grows the filesystem on the next
// boot. Its presence is the only reliable success signal, because raspi-config
// exits 0 even when it refuses to repartition.
constexpr const char *kResizeOnceInitScript = "/etc/init.d/resize2fs_once";

void print_command(const std::vector<std::string> &args, const std::string *stdin_text);

void remove_oobe_markers(std::string *first_error = nullptr)
{
    // The re-arm marker is dropped first. Stop on the first failure so a
    // partial cleanup is reported instead of being masked; when the re-arm
    // marker is absent (the normal first boot), a factory-marker failure leaves
    // the next boot on the skip path.
    static const char *marker_paths[] = {kRearmOobeMarker, kFactoryOobeMarker};
    for (const char *path : marker_paths) {
#if LAUNCH_WIZARD_DRY_RUN
        // The SDL preview must never modify the host; announce the removal a
        // real run would perform instead of unlinking the markers.
        (void)first_error;
        print_command({"rm", "-f", path}, nullptr);
#else
        if (remove(path) != 0 && errno != ENOENT) {
            if (first_error && first_error->empty())
                *first_error = std::string("Failed to remove OOBE marker ") + path +
                               ": " + strerror(errno);
            break;
        }
#endif
    }
}

std::string clear_oobe_markers_durably()
{
    std::string error;
    remove_oobe_markers(&error);
    if (!error.empty())
        return error;
#if !LAUNCH_WIZARD_DRY_RUN
    // Persist the marker removals before the caller disables LaunchWizard or
    // exits, so a power loss cannot leave a stale first-boot marker behind.
    sync();
#endif
    return {};
}

void print_command(const std::vector<std::string> &args, const std::string *stdin_text)
{
    printf("LaunchWizard dry-run:");
    for (const std::string &arg : args) {
        bool needs_quotes = arg.empty();
        for (char ch : arg) {
            if (isspace(static_cast<unsigned char>(ch)) || ch == '\'' || ch == '"' || ch == '\\') {
                needs_quotes = true;
                break;
            }
        }
        if (!needs_quotes) {
            printf(" %s", arg.c_str());
            continue;
        }
        printf(" '");
        for (char ch : arg) {
            if (ch == '\'')
                printf("'\\''");
            else
                putchar(ch);
        }
        putchar('\'');
    }
    if (stdin_text)
        printf(" <stdin:%zu bytes>", stdin_text->size());
    putchar('\n');
    fflush(stdout);
}

thread_local std::function<bool()> command_cancelled;

CommandResult run_command(const std::vector<std::string> &args,
                          const std::string *stdin_text = nullptr)
{
#if LAUNCH_WIZARD_DRY_RUN
    print_command(args, stdin_text);
    // Dry-run-only test seam: let entry/handoff regression tests inject an
    // early command failure without touching the host. Production builds do
    // not compile this branch.
    const char *fail_match = getenv("LAUNCH_WIZARD_DRY_RUN_FAIL_COMMAND");
    if (fail_match && fail_match[0]) {
        std::string joined;
        for (const std::string &arg : args) {
            if (!joined.empty())
                joined += " ";
            joined += arg;
        }
        if (joined.find(fail_match) != std::string::npos) {
            const char *fail_code = getenv("LAUNCH_WIZARD_DRY_RUN_FAIL_CODE");
            const int code = fail_code && atoi(fail_code) != 0 ? atoi(fail_code) : 1;
            return CommandResult{code, std::string("dry-run injected failure: ") +
                                           fail_match};
        }
    }
    return {};
#else
    CommandOptions options;
    options.cancelled = command_cancelled;
    return run_command_process(args, stdin_text, options);
#endif
}

std::string desktop_finalize_root()
{
#if LAUNCH_WIZARD_DRY_RUN
    // Tests and dry-run diagnostics can redirect the desktop finalization to a
    // temporary root so they never inspect or modify the host's /etc.
    return resolve_desktop_finalize_root(true, getenv("LAUNCH_WIZARD_DESKTOP_ROOT"));
#else
    // The test/dry-run override is compiled out of production builds; the
    // environment variable is never consulted there.
    return resolve_desktop_finalize_root(false, nullptr);
#endif
}

DesktopCommandResult run_desktop_command(const std::vector<std::string> &args)
{
    const CommandResult result = run_command(args);
    return DesktopCommandResult{result.code, result.output};
}

std::string trim_copy(const std::string &value)
{
    size_t start = 0;
    while (start < value.size() && isspace(static_cast<unsigned char>(value[start])))
        ++start;
    size_t end = value.size();
    while (end > start && isspace(static_cast<unsigned char>(value[end - 1])))
        --end;
    return value.substr(start, end - start);
}

std::string lightdm_autologin_user()
{
#if LAUNCH_WIZARD_DRY_RUN
    return kFirstBootWizardUser;
#else
    // Use LightDM's real precedence (conf.d directories in load order, then
    // /etc/lightdm/lightdm.conf last) instead of the old main-then-conf.d
    // order, which could hide an active override in the main file.
    const LightdmAutologinConfig config = read_lightdm_autologin_config("/");
    return config.found ? config.user : std::string();
#endif
}

bool piwiz_autostart_enabled()
{
#if LAUNCH_WIZARD_DRY_RUN
    return true;
#else
    FILE *fp = fopen("/etc/xdg/autostart/piwiz.desktop", "r");
    if (!fp)
        return false;

    bool hidden = false;
    char buffer[512];
    while (fgets(buffer, sizeof(buffer), fp)) {
        std::string line = trim_copy(buffer);
        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;
        size_t comment = line.find_first_of("#;");
        if (comment != std::string::npos)
            line = trim_copy(line.substr(0, comment));
        size_t sep = line.find('=');
        if (sep == std::string::npos)
            continue;
        std::string key = trim_copy(line.substr(0, sep));
        std::string value = trim_copy(line.substr(sep + 1));
        if (key == "Hidden" && value == "true")
            hidden = true;
    }
    fclose(fp);
    return !hidden;
#endif
}

bool command_ok(const std::vector<std::string> &args, std::string &error)
{
    CommandResult result = run_command(args);
    if (result.code == 0)
        return true;
    error = args.empty() ? "command failed" : args[0] + " failed";
    if (!result.output.empty())
        error += ": " + result.output;
    return false;
}

bool uid_has_processes(uid_t uid, bool &has_processes, std::string &error)
{
    CommandResult result = run_command(
        {"pgrep", "-u", std::to_string(static_cast<unsigned int>(uid))});
    if (result.code == 0) {
        has_processes = true;
        return true;
    }
    if (result.code == 1) {
        has_processes = false;
        return true;
    }
    error = result.output.empty() ? "Failed to inspect user processes"
                                  : result.output;
    return false;
}

bool stop_user_sessions_for_rename(uid_t uid, std::string &error)
{
    // pi-gen autologs UID 1000 into tty1 while LaunchWizard runs as root.
    // Stopping only user@1000.service leaves that login shell alive, and
    // usermod correctly refuses to rename a user that still owns processes.
    if (!command_ok({"systemctl", "stop", "getty@tty1.service"}, error))
        return false;

    CommandResult terminated = run_command(
        {"loginctl", "terminate-user",
         std::to_string(static_cast<unsigned int>(uid))});

    for (int attempt = 0; attempt < 50; ++attempt) {
        bool has_processes = false;
        if (!uid_has_processes(uid, has_processes, error))
            return false;
        if (!has_processes)
            return true;
        usleep(100 * 1000);
    }

    error = terminated.output.empty()
        ? "UID 1000 still owns processes after terminating login sessions"
        : "Failed to terminate UID 1000 login sessions: " + terminated.output;
    return false;
}

// ---------------------------------------------------------------------------
// Validation helpers (preserved).
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
bool user_exists(const std::string &name)
{
#if LAUNCH_WIZARD_DRY_RUN
    (void)name;
    return false;
#else
    return getpwnam(name.c_str()) != nullptr;
#endif
}

bool uid_exists(uid_t uid)
{
#if LAUNCH_WIZARD_DRY_RUN
    (void)uid;
    return false;
#else
    return getpwuid(uid) != nullptr;
#endif
}

// Name of the existing UID 1000 user. Dry-run builds return the platform's
// factory user ("arduino" on CardputerQ, "pi" on CardputerZero) so handoff and
// skip-path tests exercise the right account without touching the host.
std::string current_first_user()
{
#if LAUNCH_WIZARD_DRY_RUN
    return platform_profile().factory_username;
#else
    struct passwd *pw = getpwuid(kDefaultUserUid);
    return (pw && pw->pw_name) ? std::string(pw->pw_name) : std::string();
#endif
}

std::string current_first_group()
{
#if LAUNCH_WIZARD_DRY_RUN
    return platform_profile().factory_username;
#else
    struct group *gr = getgrgid(kDefaultUserUid);
    return (gr && gr->gr_name) ? std::string(gr->gr_name) : std::string();
#endif
}

// True if the UID 1000 user has a real (unlocked) password set. This mirrors
// pi-gen's own rule ("FIRST_USER_NAME=pi with no FIRST_USER_PASS launches the
// wizard"): a factory image leaves the user --disabled-login (shadow "!"/"*"),
// whereas a configured one (Imager / a baked password / a finished OOBE) stores
// a real "$..." hash.
bool first_user_has_password()
{
#if LAUNCH_WIZARD_DRY_RUN
    return false;
#else
    struct passwd *pw = getpwuid(kDefaultUserUid);
    if (!pw || !pw->pw_name)
        return false;
    struct spwd *sp = getspnam(pw->pw_name);
    if (!sp || !sp->sp_pwdp)
        return false;
    return sp->sp_pwdp[0] == '$';
#endif
}

// True while the UID 1000 user is still named after the platform's factory
// default ("pi" on CardputerZero, "arduino" on CardputerQ). userconf/Imager
// renames the user in passwd, so a different name alone proves the device was
// provisioned.
bool first_user_has_factory_name()
{
#if LAUNCH_WIZARD_DRY_RUN
    return true;
#else
    const char *factory_user = platform_profile().factory_username;
    struct passwd *pw = getpwuid(kDefaultUserUid);
    return pw && pw->pw_name && strcmp(pw->pw_name, factory_user) == 0;
#endif
}

// True while the UID 1000 account still carries the platform factory
// credentials: pi/raspberry on CardputerZero, arduino/arduino on CardputerQ.
// Verification follows crypt(5): hash the candidate with the stored hash as
// the setting string; a byte-identical result means the password matches. Any
// crypt failure yields NULL or a "*" failure token that never compares equal,
// so errors safely count as "not factory".
bool first_user_has_factory_credentials()
{
#if LAUNCH_WIZARD_DRY_RUN
    return false;
#else
    const WizardPlatform &platform = platform_profile();
    struct passwd *pw = getpwuid(kDefaultUserUid);
    if (!pw || !pw->pw_name ||
        strcmp(pw->pw_name, platform.factory_username) != 0)
        return false;
    struct spwd *sp = getspnam(pw->pw_name);
    if (!sp || !sp->sp_pwdp || sp->sp_pwdp[0] != '$')
        return false;
    // struct crypt_data is ~32 KiB; keep it off the stack. should_run() is
    // called once from the single-threaded startup path.
    static struct crypt_data data;
    memset(&data, 0, sizeof(data));
    const char *hash = crypt_r(platform.factory_password, sp->sp_pwdp, &data);
    return hash && hash[0] == '$' && strcmp(hash, sp->sp_pwdp) == 0;
#endif
}

std::vector<std::string> initial_user_groups()
{
#if LAUNCH_WIZARD_DRY_RUN
    return {"adm", "dialout", "cdrom", "sudo", "audio", "video", "plugdev",
            "games", "users", "input", "render", "netdev", "gpio", "i2c", "spi"};
#else
    static const char *candidates[] = {
        "adm", "dialout", "cdrom", "sudo", "audio", "video", "plugdev",
        "games", "users", "input", "render", "netdev", "gpio", "i2c", "spi",
    };
    std::vector<std::string> groups;
    for (const char *group : candidates) {
        if (getgrnam(group))
            groups.emplace_back(group);
    }
    return groups;
#endif
}

std::string join_groups(const std::vector<std::string> &groups)
{
    std::string joined;
    for (const std::string &group : groups) {
        if (!joined.empty())
            joined += ",";
        joined += group;
    }
    return joined;
}

bool create_user(const std::string &user, std::string &error)
{
    if (user_exists(user)) {
        error = "Target user already exists";
        return false;
    }
    if (uid_exists(kDefaultUserUid)) {
        error = "UID 1000 already exists";
        return false;
    }

    std::vector<std::string> args = {
        "useradd",
        "--create-home",
        "--user-group",
        "--uid", std::to_string(kDefaultUserUid),
        "--shell", "/bin/bash",
    };
    std::vector<std::string> groups = initial_user_groups();
    if (!groups.empty()) {
        args.push_back("--groups");
        args.push_back(join_groups(groups));
    }
    args.push_back(user);
    return command_ok(args, error);
}

bool set_user_password(const std::string &user, const std::string &password, std::string &error)
{
    std::string chpasswd_input = user + ":" + password + "\n";
    CommandResult pass_result = run_command({"chpasswd"}, &chpasswd_input);
    if (pass_result.code == 0)
        return true;

    error = "chpasswd failed";
    if (!pass_result.output.empty())
        error += ": " + pass_result.output;
    return false;
}

bool file_has_identity(const char *path, const std::string &user, char separator = ':')
{
    std::ifstream input(path);
    std::string line;
    const std::string prefix = user + separator;
    while (std::getline(input, line))
        if (line.rfind(prefix, 0) == 0)
            return true;
    return false;
}

bool account_user_is(const std::string &user)
{
    const passwd *entry = getpwnam(user.c_str());
    return entry && entry->pw_uid == kDefaultUserUid;
}

bool account_home_is(const AccountMigrationRecord &state)
{
    const passwd *entry = getpwnam(state.target_user.c_str());
    struct stat info {};
    const std::string home = "/home/" + state.target_user;
    if (!entry || entry->pw_uid != kDefaultUserUid ||
        std::string(entry->pw_dir ? entry->pw_dir : "") != home ||
        stat(home.c_str(), &info) != 0 || !S_ISDIR(info.st_mode))
        return false;
    if (state.source_user == state.target_user) return true;
    struct stat old_info {};
    return stat(("/home/" + state.source_user).c_str(), &old_info) != 0 && errno == ENOENT;
}

bool account_group_is(const std::string &group)
{
    const passwd *user = getpwnam(group.c_str());
    const ::group *entry = getgrnam(group.c_str());
    return user && entry && user->pw_gid == entry->gr_gid;
}

bool identity_migrated(const char *path, const AccountMigrationRecord &state,
                       char separator = ':')
{
    return file_has_identity(path, state.target_user, separator) &&
           (state.source_user == state.target_user ||
            !file_has_identity(path, state.source_user, separator));
}

std::string serialize_account_record(const AccountMigrationRecord &record)
{
    return "version=1\nsource=" + record.source_user +
           "\ntarget=" + record.target_user +
           "\nstage=" + std::to_string(static_cast<int>(record.stage)) +
           "\nrename_group=" + (record.rename_group ? "1" : "0") +
           "\nupdate_subuid=" + (record.update_subuid ? "1" : "0") +
           "\nupdate_subgid=" + (record.update_subgid ? "1" : "0") +
           "\nupdate_sudoers=" + (record.update_sudoers ? "1" : "0") + "\n";
}

bool parse_account_record(AccountMigrationRecord &record)
{
    std::ifstream input(kAccountJournalPath);
    if (!input) return false;
    std::string version, source, target, stage, rename_group;
    std::string update_subuid, update_subgid, update_sudoers;
    if (!std::getline(input, version) || !std::getline(input, source) ||
        !std::getline(input, target) || !std::getline(input, stage) ||
        !std::getline(input, rename_group) || !std::getline(input, update_subuid) ||
        !std::getline(input, update_subgid) || !std::getline(input, update_sudoers))
        return false;
    if (version != "version=1" || source.rfind("source=", 0) != 0 ||
        target.rfind("target=", 0) != 0 || stage.rfind("stage=", 0) != 0 ||
        rename_group.rfind("rename_group=", 0) != 0 ||
        update_subuid.rfind("update_subuid=", 0) != 0 ||
        update_subgid.rfind("update_subgid=", 0) != 0 ||
        update_sudoers.rfind("update_sudoers=", 0) != 0)
        return false;
    char *end = nullptr;
    const long stage_value = strtol(stage.c_str() + 6, &end, 10);
    if (!end || *end || stage_value < 0 ||
        stage_value > static_cast<long>(AccountMigrationStage::Complete))
        return false;
    record.source_user = source.substr(7);
    record.target_user = target.substr(7);
    record.stage = static_cast<AccountMigrationStage>(stage_value);
    record.rename_group = rename_group == "rename_group=1";
    record.update_subuid = update_subuid == "update_subuid=1";
    record.update_subgid = update_subgid == "update_subgid=1";
    record.update_sudoers = update_sudoers == "update_sudoers=1";
    return !record.source_user.empty() && !record.target_user.empty();
}

bool save_account_record(const AccountMigrationRecord &record, std::string &error)
{
    if (!command_ok({"install", "-d", "-m", "0700", kAccountJournalDir}, error))
        return false;
    const std::string temporary = std::string(kAccountJournalPath) + ".tmp." +
                                  std::to_string(static_cast<long long>(getpid()));
    const int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        error = std::string("cannot create account checkpoint: ") + strerror(errno);
        return false;
    }
    const std::string data = serialize_account_record(record);
    size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t count = write(fd, data.data() + offset, data.size() - offset);
        if (count > 0) { offset += static_cast<size_t>(count); continue; }
        if (count < 0 && errno == EINTR) continue;
        error = std::string("cannot write account checkpoint: ") + strerror(errno);
        close(fd);
        unlink(temporary.c_str());
        return false;
    }
    if (fsync(fd) != 0 || close(fd) != 0 ||
        rename(temporary.c_str(), kAccountJournalPath) != 0) {
        error = std::string("cannot commit account checkpoint: ") + strerror(errno);
        unlink(temporary.c_str());
        return false;
    }
    const int dir_fd = open(kAccountJournalDir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir_fd >= 0) { (void)fsync(dir_fd); close(dir_fd); }
    return true;
}

bool clear_account_record(std::string &error)
{
    if (unlink(kAccountJournalPath) != 0 && errno != ENOENT) {
        error = std::string("cannot remove account checkpoint: ") + strerror(errno);
        return false;
    }
    const int dir_fd = open(kAccountJournalDir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir_fd >= 0) { (void)fsync(dir_fd); close(dir_fd); }
    return true;
}

// Provision the owner account. CardputerZero's pi-gen image always pre-creates
// the UID 1000 user (default "pi", --disabled-login); mirroring the official
// userconf tool we rename that existing user to the chosen name and set its
// password instead of running useradd (which would collide on UID 1000).
// CardputerQ's UNO Q image already ships the fixed UID 1000 "arduino" account,
// so only its password and aging metadata are updated. Returns the account UID,
// or 0 on failure with `error` populated.
uid_t configure_account(const std::string &new_user, const std::string &password,
                        std::string &error)
{
    const WizardPlatform &platform = platform_profile();
    if (platform.device == DevicePlatform::CardputerQ) {
        if (new_user != platform.default_username) {
            error = std::string(platform.brand) + " account name is fixed to " +
                    platform.default_username;
            return 0;
        }
        // The Q account already exists at UID 1000: never rename it, move its
        // home, create a migration journal, or touch the Zero pi sudoers file.
        if (!set_user_password(new_user, password, error))
            return 0;
        // CardputerQ's RTC/boot clock can be earlier than the image build date,
        // which would make a freshly set password look expired or force a
        // change at login. Pin the aging metadata to a fixed early day and
        // disable expiry/inactivity checks so root-driven setup works on any
        // boot clock.
        if (!command_ok({"chage", "-d", "1", "-M", "99999", "-I", "-1",
                         "-E", "-1", new_user},
                        error))
            return 0;
        return kDefaultUserUid;
    }
#if LAUNCH_WIZARD_DRY_RUN
    std::string input = new_user + ":" + password + "\n";
    run_command({"chpasswd"}, &input);
    error.clear();
    return kDefaultUserUid;
#else
    AccountMigrationRecord record;
    const bool journal_exists = access(kAccountJournalPath, F_OK) == 0;
    if (journal_exists && !parse_account_record(record)) {
        error = "Account migration checkpoint is damaged; recovery is required";
        return 0;
    }
    if (journal_exists && record.target_user != new_user) {
        error = "Finish account migration for " + record.target_user + " before changing username";
        return 0;
    }

    std::string old_user = current_first_user();
    if (!journal_exists && old_user.empty()) {
        // No pre-created first user (unusual image): create one at UID 1000.
        if (!create_user(new_user, error))
            return 0;
        old_user = new_user;
    }
    if (!journal_exists) {
        if (old_user != new_user && user_exists(new_user)) {
            error = "Target username already in use";
            return 0;
        }
        record.source_user = old_user;
        record.target_user = new_user;
        record.rename_group = current_first_group() == old_user;
        record.update_subuid = file_has_identity("/etc/subuid", old_user);
        record.update_subgid = file_has_identity("/etc/subgid", old_user);
        record.update_sudoers = file_has_identity(
            "/etc/sudoers.d/010_pi-nopasswd", old_user, ' ');
    }

    if (record.source_user != record.target_user &&
        !stop_user_sessions_for_rename(kDefaultUserUid, error))
        return 0;

    bool password_applied = false;
    AccountMigrationOps ops;
    ops.save = save_account_record;
    ops.clear = clear_account_record;
    ops.complete = [&](const AccountMigrationRecord &state, AccountMigrationStage stage) {
        switch (stage) {
        case AccountMigrationStage::RenameLogin:
            return account_user_is(state.target_user);
        case AccountMigrationStage::MoveHome:
            return account_home_is(state);
        case AccountMigrationStage::RenameGroup:
            return !state.rename_group || account_group_is(state.target_user);
        case AccountMigrationStage::UpdateSubuid:
            return !state.update_subuid || identity_migrated("/etc/subuid", state);
        case AccountMigrationStage::UpdateSubgid:
            return !state.update_subgid || identity_migrated("/etc/subgid", state);
        case AccountMigrationStage::UpdateSudoers:
            if (!state.update_sudoers) return true;
            if (!identity_migrated(
                    "/etc/sudoers.d/010_pi-nopasswd", state, ' '))
                return false;
            return run_command(
                {"visudo", "-cf", "/etc/sudoers.d/010_pi-nopasswd"}).code == 0;
        case AccountMigrationStage::SetPassword:
            return password_applied;
        case AccountMigrationStage::Complete:
            return true;
        }
        return false;
    };
    ops.execute = [&](const AccountMigrationRecord &state, AccountMigrationStage stage,
                      std::string &step_error) {
        switch (stage) {
        case AccountMigrationStage::RenameLogin:
            return command_ok({"usermod", "-l", state.target_user, state.source_user}, step_error);
        case AccountMigrationStage::MoveHome:
            return command_ok({"usermod", "-m", "-d", "/home/" + state.target_user,
                               state.target_user}, step_error);
        case AccountMigrationStage::RenameGroup:
            return !state.rename_group || command_ok(
                {"groupmod", "-n", state.target_user, state.source_user}, step_error);
        case AccountMigrationStage::UpdateSubuid:
            return !state.update_subuid || command_ok(
                {"sed", "-i", "s/^" + state.source_user + ":/" + state.target_user + ":/",
                 "/etc/subuid"}, step_error);
        case AccountMigrationStage::UpdateSubgid:
            return !state.update_subgid || command_ok(
                {"sed", "-i", "s/^" + state.source_user + ":/" + state.target_user + ":/",
                 "/etc/subgid"}, step_error);
        case AccountMigrationStage::UpdateSudoers:
            return !state.update_sudoers || command_ok(
                {"sed", "-i", "s/^" + state.source_user + " /" + state.target_user + " /",
                 "/etc/sudoers.d/010_pi-nopasswd"}, step_error);
        case AccountMigrationStage::SetPassword:
            password_applied = set_user_password(state.target_user, password, step_error);
            return password_applied;
        case AccountMigrationStage::Complete:
            return true;
        }
        return false;
    };
    error = run_account_migration(record, ops);
    if (!error.empty())
        return 0;
    return kDefaultUserUid;
#endif
}

// Shared Zero desktop first-boot finalization for apply step 6 and the Imager
// skip path. See first_boot_desktop.h for the cleanup and verification rules.
std::string configure_desktop_startup(const std::string &user)
{
    // CardputerQ has no LightDM/raspi-config desktop first-boot stack (and no
    // piwiz/userconfig/99-cardputerzero files), so the Zero finalization is
    // intentionally skipped there. The apply step and skip path still report
    // their normal progress and handoff.
    if (platform_is_cardputerq())
        return {};

    std::string target_user = user;
#if !LAUNCH_WIZARD_DRY_RUN
    // Always configure the real UID 1000 account, not a stale model value.
    const std::string actual_user = current_first_user();
    if (actual_user.empty() || actual_user == "root")
        return "UID 1000 account not found for desktop login";
    if (!target_user.empty() && actual_user != target_user)
        return "UID 1000 account is " + actual_user + ", not " + target_user;
    target_user = actual_user;
#endif

    DesktopFinalizeOptions options;
    options.root = desktop_finalize_root();
    options.apply_user_ownership = !LAUNCH_WIZARD_DRY_RUN;
    options.log = [](const std::string &message) {
        printf("LaunchWizard: %s\n", message.c_str());
        fflush(stdout);
    };
    const DesktopFinalizeResult result =
        finalize_first_boot_desktop(target_user, run_desktop_command, options);
    return result.error;
}

HandoffCommandResult run_handoff_command(const std::vector<std::string> &args)
{
    CommandResult result = run_command(args);
    return HandoffCommandResult{result.code, result.output};
}

void install_sample_files_best_effort(const std::string &user)
{
    const std::string warning = install_sample_files(user, run_handoff_command);
    if (!warning.empty())
        fprintf(stderr, "LaunchWizard: %s\n", warning.c_str());
}

std::string enable_applaunch_service(const std::string &user, unsigned int uid)
{
    install_sample_files_best_effort(user);
    return enable_applaunch_after_reboot(user, uid, run_handoff_command);
}

// ---------------------------------------------------------------------------
// System integration -- OOBE steps (timezone / hostname / wifi / ssh).
// ---------------------------------------------------------------------------
std::string apply_hostname(const std::string &hostname)
{
    if (hostname.empty())
        return "Hostname is required";
    CommandResult result = run_command({"hostnamectl", "set-hostname", hostname});
    if (result.code != 0)
        return result.output.empty() ? "Failed to set hostname" : result.output;

    // hostnamectl updates /etc/hostname but not /etc/hosts; without the
    // 127.0.1.1 mapping every sudo call warns "unable to resolve host".
    // $1 is a validated argv element, so it needs no shell escaping.
    const std::string sync_hosts =
        R"(if grep -q '^[[:space:]]*127\.0\.1\.1[[:space:]]' /etc/hosts; then )"
        R"(sed -i "s|^[[:space:]]*127\.0\.1\.1[[:space:]].*|127.0.1.1\t$1|" /etc/hosts; )"
        R"(else printf '127.0.1.1\t%s\n' "$1" >> /etc/hosts; fi)";
    result = run_command({"sh", "-c", sync_hosts, "sh", hostname});
    if (result.code != 0)
        return result.output.empty() ? "Failed to update /etc/hosts" : result.output;
    return {};
}

std::string WizardService::set_manual_time(const std::string &date,
                                           const std::string &time)
{
    if (date.empty() || time.empty())
        return "Date and time are required";
    CommandResult result = run_command({"date", "-s", date + " " + time + ":00"});
    if (result.code != 0)
        return result.output.empty() ? "Failed to set system time" : result.output;
    return "";
}

std::string apply_ssh(bool enabled)
{
    if (platform_is_cardputerq()) {
        // CardputerQ images have no raspi-config. Manage ssh.service directly
        // with systemd and verify both the enabled and active states.
        std::string error;
        if (enabled) {
            if (!command_ok({"systemctl", "enable", "ssh.service"}, error) ||
                !command_ok({"systemctl", "start", "ssh.service"}, error))
                return "Failed to configure SSH: " + error;
            const CommandResult state = run_command(
                {"systemctl", "is-active", "--quiet", "ssh.service"});
            if (state.code != 0)
                return state.output.empty()
                    ? std::string("SSH was enabled but did not become active")
                    : std::string("SSH was enabled but did not become active: ") +
                          state.output;
            return {};
        }
        if (!command_ok({"systemctl", "disable", "--now", "ssh.service"}, error))
            return "Failed to configure SSH: " + error;
        const CommandResult enabled_state = run_command(
            {"systemctl", "is-enabled", "--quiet", "ssh.service"});
        if (enabled_state.code == 0)
            return "SSH remained enabled after it was disabled";
        const CommandResult active_state = run_command(
            {"systemctl", "is-active", "--quiet", "ssh.service"});
        if (active_state.code == 0)
            return "SSH remained active after it was disabled";
        return {};
    }

    CommandResult configured = run_command(
        {"raspi-config", "nonint", "do_ssh", enabled ? "0" : "1"});
    if (configured.code != 0)
        return configured.output.empty()
            ? std::string("Failed to configure SSH")
            : std::string("Failed to configure SSH: ") + configured.output;

    CommandResult state = run_command({
        "systemctl", enabled ? "is-active" : "is-enabled", "--quiet", "ssh.service",
    });
    if (enabled && state.code != 0)
        return state.output.empty()
            ? std::string("SSH was enabled but did not become active")
            : std::string("SSH was enabled but did not become active: ") + state.output;
    if (!enabled && state.code == 0)
        return "SSH remained enabled after it was disabled";
    return {};
}

// ---------------------------------------------------------------------------
// Root filesystem expansion (first boot only, runs just before the restart).
// ---------------------------------------------------------------------------
bool root_expansion_enabled()
{
    // CardputerQ images do not use raspi-config's first-boot root expansion,
    // so the apply pipeline skips the expansion step on Q (the step label and
    // count stay stable).
    if (platform_is_cardputerq())
        return false;
#if LAUNCH_WIZARD_DRY_RUN
    // The SDL preview has no card to repartition, but the step still prints the
    // command it would run so the dry-run log stays representative.
    return true;
#else
    // A settings-driven re-run replays the OOBE on an already-expanded card, so
    // its partition table must not be rewritten again. A factory marker still
    // being present means the first boot never completed and always wins.
    return should_expand_rootfs(access(kFactoryOobeMarker, F_OK) == 0,
                                access(kRearmOobeMarker, F_OK) == 0);
#endif
}

// `raspi-config --expand-rootfs` recreates the root partition with the same
// start offset but the card's full length, then installs resize2fs_once to grow
// the filesystem at the next boot. It prints "Please reboot" and exits 0 even
// when it bails out (for example when the root partition is not the last one),
// so the installed init script is the only observable proof that the expansion
// was actually scheduled; the exit code alone proves nothing.
std::string run_root_expansion()
{
    const CommandResult result = run_command({kRaspiConfigPath, "--expand-rootfs"});
    if (result.code != 0)
        return result.output.empty() ? std::string("root expansion failed")
                                     : result.output;
#if !LAUNCH_WIZARD_DRY_RUN
    if (access(kResizeOnceInitScript, F_OK) != 0)
        return "root expansion was not scheduled";
#endif
    return {};
}

// The image gets exactly one root expansion attempt for its whole lifetime:
// success, failure, and interruption all consume it. The marker is recorded
// before raspi-config runs so nothing (a failed apply, a settings re-run, a
// power loss during the repartition) can ever retry it.
std::string root_expansion_attempt_path()
{
    // Tests and diagnostics can redirect the one-shot marker, like the apply
    // checkpoint, without touching the image's real first-boot state.
    const char *override_path = getenv("LAUNCH_WIZARD_EXPANSION_ATTEMPT");
    if (override_path && override_path[0] != '\0') return override_path;
#if LAUNCH_WIZARD_DRY_RUN
    return "/tmp/LaunchWizard-dry-run/rootfs-expansion-attempted";
#else
    return "/var/lib/LaunchWizard/rootfs-expansion-attempted";
#endif
}

enum class ExpansionAttemptClaim {
    Claimed,
    AlreadyAttempted,
    Failed,
};

ExpansionAttemptClaim claim_rootfs_expansion_attempt(std::string *error)
{
    const std::string path = root_expansion_attempt_path();
    if (access(path.c_str(), F_OK) == 0)
        return ExpansionAttemptClaim::AlreadyAttempted;

    const std::string::size_type slash = path.find_last_of('/');
    if (slash != std::string::npos && slash != 0) {
        const std::string directory = path.substr(0, slash);
        if (mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST) {
            if (error)
                *error = "cannot create " + directory + ": " + strerror(errno);
            return ExpansionAttemptClaim::Failed;
        }
    }

    const int fd = open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0644);
    if (fd >= 0) {
#if !LAUNCH_WIZARD_DRY_RUN
        // Make the record durable before the partition table changes, so a power
        // loss during raspi-config still counts as the one and only attempt.
        if (fsync(fd) != 0) {
            const int saved_errno = errno;
            close(fd);
            if (error)
                *error = "cannot persist the root expansion attempt: " +
                         std::string(strerror(saved_errno));
            return ExpansionAttemptClaim::Failed;
        }
#endif
        close(fd);
#if !LAUNCH_WIZARD_DRY_RUN
        sync();
#endif
        return ExpansionAttemptClaim::Claimed;
    }
    if (errno == EEXIST)
        return ExpansionAttemptClaim::AlreadyAttempted;
    if (error)
        *error = "cannot record the root expansion attempt: " + std::string(strerror(errno));
    return ExpansionAttemptClaim::Failed;
}

// Runs the one-shot first-boot expansion. A previously recorded attempt is a
// no-op, so the apply pipeline can run again without touching the partition
// table twice.
std::string apply_root_expansion()
{
    if (!root_expansion_enabled())
        return {};

    std::string claim_error;
    switch (claim_rootfs_expansion_attempt(&claim_error)) {
    case ExpansionAttemptClaim::AlreadyAttempted:
        return {};
    case ExpansionAttemptClaim::Failed:
        return claim_error;
    case ExpansionAttemptClaim::Claimed:
        break;
    }
    return run_root_expansion();
}

// ---------------------------------------------------------------------------
// Skip-path root filesystem expansion (device provisioned before first boot).
// ---------------------------------------------------------------------------
bool launch_wizard::WizardService::expand_rootfs_for_skipped_boot()
{
    // CardputerQ has no raspi-config root expansion; the skip path must not
    // rewrite its partition table or reboot for resize2fs_once.
    if (platform_is_cardputerq())
        return false;
#if !LAUNCH_WIZARD_DRY_RUN
    if (geteuid() != 0) {
        fprintf(stderr,
                "LaunchWizard: skipped first boot must expand as root\n");
        return false;
    }
#endif

    // Only a factory marker may expand: it means this boot is the image's
    // first and the OOBE was skipped only because the account was already
    // configured (Imager). Every other skip happens on an already-expanded
    // card, whose partition table must not be rewritten again.
    if (!should_expand_rootfs_on_skip(access(kFactoryOobeMarker, F_OK) == 0))
        return false;

    std::string claim_error;
    switch (claim_rootfs_expansion_attempt(&claim_error)) {
    case ExpansionAttemptClaim::AlreadyAttempted:
        // The single attempt was already made (even if it failed or was cut
        // short); never retry it, just hand off.
        return false;
    case ExpansionAttemptClaim::Failed:
        fprintf(stderr,
                "LaunchWizard: cannot record the root expansion attempt (%s); "
                "starting APPLaunch\n",
                claim_error.c_str());
        return false;
    case ExpansionAttemptClaim::Claimed:
        break;
    }

    const std::string expansion_error = run_root_expansion();
    if (!expansion_error.empty()) {
        fprintf(stderr,
                "LaunchWizard: root expansion on skipped first boot failed: %s; "
                "starting APPLaunch\n",
                expansion_error.c_str());
        return false;
    }

    // Drop the OOBE markers before rebooting so the next boot hands off to
    // APPLaunch instead of showing the wizard again (the attempt marker already
    // guarantees the expansion itself is never retried). If the marker cannot
    // be removed, hand off now rather than reboot into another skip decision.
    std::string marker_error;
    remove_oobe_markers(&marker_error);
    if (!marker_error.empty()) {
        fprintf(stderr,
                "LaunchWizard: root expansion scheduled, but the OOBE marker "
                "could not be removed (%s); starting APPLaunch\n",
                marker_error.c_str());
        return false;
    }

#if !LAUNCH_WIZARD_DRY_RUN
    // raspi-config only rewrites the partition table and installs
    // resize2fs_once; the filesystem itself grows during the reboot.
    sync();
#endif

    printf("LaunchWizard: root filesystem expansion scheduled, rebooting\n");
    fflush(stdout);
    const std::string reboot_error = reboot();
    if (!reboot_error.empty()) {
        fprintf(stderr,
                "LaunchWizard: reboot failed after scheduling root expansion: "
                "%s; starting APPLaunch\n",
                reboot_error.c_str());
        return false;
    }
    return true;
}

std::string WizardService::connect_wifi(const std::string &ssid, const std::string &password,
                                        std::string *connected_ip, bool hidden)
{
    if (connected_ip)
        connected_ip->clear();
    if (ssid.empty())
        return "Wi-Fi SSID required";
#if LAUNCH_WIZARD_DRY_RUN
    print_command({hidden ? "cp0_wifi_connect_hidden" : "cp0_wifi_connect", ssid,
                   password.empty() ? "<saved/open>" : "<password>"}, nullptr);
    if (connected_ip)
        *connected_ip = "192.168.1.100";
#else
    if (cp0_wifi_radio_set_enabled(1) != 0)
        return "Wi-Fi radio could not be enabled";
    const char *credential = password.empty() ? nullptr : password.c_str();
    const int connect_result = hidden ? cp0_wifi_connect_hidden(ssid.c_str(), credential)
                                      : cp0_wifi_connect(ssid.c_str(), credential);
    if (connect_result != 0) {
        switch (connect_result) {
        case CP0_WIFI_ERROR_AUTH: return "Incorrect Wi-Fi password";
        case CP0_WIFI_ERROR_NOT_FOUND: return "Wi-Fi network is no longer available";
        case CP0_WIFI_ERROR_IP_CONFIG: return "Wi-Fi connected but IP setup failed";
        case CP0_WIFI_ERROR_RADIO_OFF: return "Wi-Fi radio is disabled";
        case CP0_WIFI_ERROR_TIMEOUT: return "Wi-Fi connection timed out; retry";
        default: return "Network service could not connect; retry";
        }
    }

    // Allow the status cache to observe the successful activation.
    cp0_wifi_status_t status{};
    const auto status_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(6);
    bool active = false;
    do {
        status = {};
        // A link can be marked connected while DHCP is still pending. Wait
        // for a non-empty IPv4 address before reporting success; otherwise
        // the UI advances to the connected page with "IP: Unavailable".
        active = cp0_wifi_status_read(&status) == 0 && status.connected &&
                 ssid == status.ssid && status.ip[0] != '\0';
        if (active)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    } while (std::chrono::steady_clock::now() < status_deadline);
    if (!active)
        return "Wi-Fi did not become active";
    if (connected_ip)
        *connected_ip = status.ip;
#endif
    return "";
}


std::string apply_ethernet(const WizardModel &g)
{
    run_command({"nmcli", "connection", "delete", "LaunchWizard-eth0"});
    std::vector<std::string> args = {
        "nmcli", "connection", "add", "type", "ethernet", "ifname", "eth0",
        "con-name", "LaunchWizard-eth0", "ipv4.method",
        g.ethernet_dhcp ? "auto" : "manual",
    };
    if (!g.ethernet_dhcp) {
        args.insert(args.end(), {"ipv4.addresses", g.ethernet_address,
                                 "ipv4.gateway", g.ethernet_gateway});
        if (!g.ethernet_dns.empty())
            args.insert(args.end(), {"ipv4.dns", g.ethernet_dns});
    }
    CommandResult add = run_command(args);
    if (add.code != 0)
        return add.output.empty() ? "Ethernet configuration failed" : add.output;
    CommandResult up = run_command({"nmcli", "connection", "up", "LaunchWizard-eth0"});
    return up.code == 0 ? "" : (up.output.empty() ? "Ethernet activation failed" : up.output);
}

WifiScanResult WizardService::scan_wifi()
{
    WifiScanResult result;
#if LAUNCH_WIZARD_DRY_RUN
    result.networks.push_back({"Studio_2.4G", 90, "WPA2"});
    result.networks.push_back({"CardputerLab", 70, ""});
    result.networks.push_back({"Home-5G", 45, "WPA3"});
#else
    if (cp0_wifi_radio_set_enabled(1) != 0) {
        result.error = CP0_WIFI_ERROR_RADIO_OFF;
        return result;
    }

    cp0_wifi_ap_t access_points[CP0_WIFI_AP_MAX]{};
    const int count = cp0_wifi_scan(access_points, CP0_WIFI_AP_MAX);
    if (count < 0) {
        result.error = count;
        return result;
    }
    for (int index = 0; index < count && index < CP0_WIFI_AP_MAX; ++index) {
        const cp0_wifi_ap_t &access_point = access_points[index];
        if (access_point.ssid[0] != '\0')
            result.networks.push_back(
                {access_point.ssid, access_point.signal, access_point.security});
    }
#endif
    return result;
}

WifiConnectionStatus WizardService::read_wifi_status()
{
    WifiConnectionStatus result;
#if !LAUNCH_WIZARD_DRY_RUN
    cp0_wifi_status_t status{};
    if (cp0_wifi_status_read(&status) == 0) {
        result.available = true;
        result.connected = status.connected != 0;
        result.ssid = status.ssid;
        result.ip = status.ip;
    }
#endif
    return result;
}

// ---------------------------------------------------------------------------
// Full apply (runs on a worker thread when the user confirms on the Done page).
// ---------------------------------------------------------------------------
std::string WizardService::apply(
    const WizardModel &g,
    const std::function<void(const ProgressEvent &)> &progress,
    const std::function<bool()> &cancelled)
{
    const Timezone timezone = g.current_timezone();
    const TimezoneMode timezone_mode = g.timezone_mode;
    const std::string hostname = g.hostname;
    const std::string username = g.username;
    const std::string password = g.password;
    const bool network_skipped = g.network_skipped;
    const std::string wifi_ssid = g.wifi_ssid;
    const std::string wifi_password = g.wifi_password;
    const bool wifi_hidden = g.wifi_hidden;
    const bool ssh_enabled = g.ssh_enabled;

#if !LAUNCH_WIZARD_DRY_RUN
    if (geteuid() != 0)
        return "LaunchWizard must run as root";
#endif

    struct CancelScope {
        ~CancelScope() { command_cancelled = {}; }
    } cancel_scope;
    command_cancelled = cancelled;
    const auto best_effort = [](const char *label, std::function<std::string()> execute) {
        return ApplyStep{label, [label, execute = std::move(execute)] {
            const std::string error = execute();
            if (!error.empty())
                fprintf(stderr, "LaunchWizard: %s failed: %s; continuing setup\n",
                        label, error.c_str());
            return std::string{};
        }};
    };
    std::vector<ApplyStep> steps = {
        {"Setting timezone...", [timezone, timezone_mode] {
            const std::string error = apply_timezone(timezone, timezone_mode, run_command);
            return error.empty() ? error : "Timezone failed: " + error;
        }},
        best_effort("Setting hostname...", [hostname] {
            const std::string error = apply_hostname(hostname);
            return error.empty() ? error : "Hostname failed: " + error;
        }),
        best_effort("Configuring network...", [&g, network_skipped, wifi_ssid,
                                                wifi_password, wifi_hidden] {
            if (!network_skipped && g.use_ethernet)
                return apply_ethernet(g);
            if (!network_skipped && !g.wifi_connected && !wifi_ssid.empty())
                return WizardService::connect_wifi(
                    wifi_ssid, wifi_password, nullptr, wifi_hidden);
            return std::string{};
        }),
        best_effort("Configuring SSH...", [ssh_enabled] {
            return apply_ssh(ssh_enabled);
        }),
        // On CardputerZero the account migration has its own sub-step journal;
        // CardputerQ only updates the fixed arduino password/aging metadata.
        // The outer checkpoint advances only after this step is fully complete.
        {"Configuring user account...", [username, password] {
            std::string error;
            return configure_account(username, password, error) == 0 ? error : std::string{};
        }},
        {"Configuring desktop login...", [username] {
            // CardputerQ has no LightDM desktop stack; the step remains in the
            // 9-step progress list but performs no work.
            return configure_desktop_startup(username);
        }},
        {"Enabling APPLaunch service...", [username] {
            return enable_applaunch_service(username, kDefaultUserUid);
        }},
        // Expansion rewrites the partition table and only takes effect on the
        // reboot that ends the OOBE, so it runs after every other configuration
        // step and before the final step drops the markers and disables the
        // service. The image gets one attempt only: it is recorded before
        // raspi-config runs, so a failure or an interrupted apply never retries
        // it automatically (run the command manually if it failed).
        // CardputerQ images do not use raspi-config expansion, so this step is
        // a no-op there as well.
        best_effort("Expanding root filesystem...", apply_root_expansion),
        {"Finalizing configuration...", [] {
            // Drop and sync the OOBE markers before disabling the unit: if
            // anything fails or the device loses power in between, a stale
            // marker can never remain on a boot where LaunchWizard is already
            // disabled.
            std::string error = clear_oobe_markers_durably();
            if (!error.empty())
                return error;

            CommandResult disabled =
                run_command({"systemctl", "disable", "LaunchWizard.service"});
            if (disabled.code != 0)
                return disabled.output.empty()
                    ? std::string("Failed to disable LaunchWizard.service")
                    : disabled.output;

#if !LAUNCH_WIZARD_DRY_RUN
            sync();
#endif
            return std::string{};
        }},
    };

    const ApplyCheckpointStore checkpoint(default_apply_checkpoint_path());
    return run_apply_steps(
        wizard_configuration_fingerprint(g), steps, checkpoint,
        [&progress](int step, int total, const std::string &label) {
            if (progress) progress({step, total, label});
        },
        cancelled);
}

std::string WizardService::reboot()
{
#if !LAUNCH_WIZARD_DRY_RUN
    if (geteuid() != 0) return "LaunchWizard must run as root";
#endif
    CommandResult result = run_command({"systemctl", "reboot"});
    return result.code == 0 ? std::string() :
        (result.output.empty() ? "Failed to restart device" : result.output);
}

}  // namespace launch_wizard

bool launch_wizard::WizardService::should_run()
{
#if LAUNCH_WIZARD_DRY_RUN
    // In dry-run/SDL builds always show the OOBE so it can be developed or
    // previewed; LAUNCH_WIZARD_PLATFORM only selects the Q or Zero defaults.
    return true;
#else
    const WizardPlatform &platform = platform_profile();
    FirstBootState state;
    // APPLaunch's "Run Setup Wizard" settings entry drops this file and
    // reboots, letting an already-configured device replay the OOBE on demand.
    // apply_all() clears it on completion, so the wizard still runs exactly
    // once.
    state.rearm_marker = access(kRearmOobeMarker, F_OK) == 0;
    // Every image bakes the factory marker. It must only trigger the OOBE while
    // the account is exactly in platform factory state: still named after the
    // factory user ("pi" or "arduino"), with no password or the platform's
    // baked default password ("raspberry" / "arduino"). On CardputerZero a
    // renamed user or user-chosen password means Raspberry Pi Imager
    // provisioned the device, and on CardputerQ any changed password means the
    // account was already configured, so first boot skips straight to the
    // launcher (finish_configured_system() hands off or expands/reboots Zero
    // cards once while the factory marker is still present, then removes it).
    state.factory_marker = access(kFactoryOobeMarker, F_OK) == 0;
    state.factory_username = first_user_has_factory_name();
    state.user_has_password = first_user_has_password();
    state.factory_credentials = first_user_has_factory_credentials();
    // Legacy piwiz/LightDM autologin is a CardputerZero-only first-boot
    // signal; CardputerQ has no LightDM desktop and ignores it.
    state.legacy_piwiz_active =
        platform.legacy_piwiz_signal &&
        lightdm_autologin_user() == kFirstBootWizardUser &&
        piwiz_autostart_enabled();
    return should_run_wizard(state);
#endif
}

void launch_wizard::WizardService::run_keyboard_guide()
{
#if LAUNCH_WIZARD_DRY_RUN
    // The guide is a separate on-device binary; nothing to preview in SDL.
    return;
#else
    const bool marker_present = access(kKeyboardGuideMarker, F_OK) == 0;
    const bool binary_present = access(kKeyboardGuideBinary, X_OK) == 0;
    if (!should_run_keyboard_guide(marker_present, binary_present)) {
        if (marker_present)
            fprintf(stderr,
                    "LaunchWizard: keyboard guide binary missing; keeping marker\n");
        return;
    }

    // The guide's key sounds use miniaudio's PulseAudio backend, which needs
    // the UID 1000 user's pipewire-pulse socket. Spawned as root (the wizard's
    // own identity) it has no XDG_RUNTIME_DIR, initialises no backend and runs
    // silently (bug #262). Drop to the first user with runuser and point it at
    // the user's session runtime dir; the user is in the video/input groups,
    // exactly like APPLaunch, so rendering and input keep working.
    // Keyboard-Guide v1.0.1 defaults to CardputerZero's I2C by-path
    // (platform-3f804000.i2c-event) and its I2C modifier_state attribute. On
    // CardputerQ that node does not exist: the TCA8418 keyboard is exposed at
    // platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event and
    // the guide's evdev modifier fallback is used, so only Q receives the
    // verified Q by-path through KEYBOARD_GUIDE_KEYBOARD_DEVICE. Zero keeps the
    // binary's built-in path and default behavior.
    const DevicePlatform device = platform_profile().device;
    const char *guide_device = keyboard_guide_device_for(device);
    std::vector<std::string> args;
    struct passwd *pw = getpwuid(kDefaultUserUid);
    if (pw && pw->pw_name) {
        const std::string username = pw->pw_name;
        const std::string runtime_dir =
            "/run/user/" + std::to_string(kDefaultUserUid);
        const std::string pulse_socket = runtime_dir + "/pulse/native";
        // A factory image ships without linger (pi-gen strips it; the wizard
        // only enables it after the OOBE), so on true first boot no user
        // session exists and pipewire-pulse would never come up. Start the
        // session explicitly; when linger already started it this is a no-op
        // join.
        const CommandResult session_start =
            run_command({"systemctl", "start", "--no-block",
                         "user@" + std::to_string(kDefaultUserUid) + ".service"});
        if (session_start.code != 0)
            fprintf(stderr,
                    "LaunchWizard: failed to request user session startup: %s\n",
                    session_start.output.empty() ? "unknown error"
                                                 : session_start.output.c_str());
        // Bound the blank-screen delay while still giving pipewire-pulse time
        // to create its socket. On timeout the guide still runs without sound.
        for (int attempt = 0;
             attempt < 15 && access(pulse_socket.c_str(), F_OK) != 0; ++attempt)
            usleep(200 * 1000);
        if (access(pulse_socket.c_str(), F_OK) != 0)
            fprintf(stderr,
                    "LaunchWizard: %s not ready; keyboard guide may be silent\n",
                    pulse_socket.c_str());
        std::vector<std::string> env_args = {
            "-u", "PULSE_SERVER", "-u", "PULSE_RUNTIME_PATH",
            "XDG_RUNTIME_DIR=" + runtime_dir,
        };
        if (guide_device)
            env_args.push_back(std::string(kKeyboardGuideKeyboardDeviceEnv) + "=" +
                               guide_device);
        args = {"/usr/sbin/runuser", "-u", username, "--", "/usr/bin/env"};
        args.insert(args.end(), env_args.begin(), env_args.end());
        args.push_back(kKeyboardGuideBinary);
        args.push_back(kKeyboardGuideExitLogoArgument);
    } else {
        fprintf(stderr,
                "LaunchWizard: UID 1000 user missing; running guide as root\n");
        if (guide_device) {
            args = {"/usr/bin/env",
                    std::string(kKeyboardGuideKeyboardDeviceEnv) + "=" + guide_device,
                    kKeyboardGuideBinary, kKeyboardGuideExitLogoArgument};
        } else {
            args = {kKeyboardGuideBinary, kKeyboardGuideExitLogoArgument};
        }
    }

    if (device == DevicePlatform::CardputerQ) {
        // CardputerQ images keep the per-user APPLaunch unit enabled and linger
        // on (Stage 27 policy), so starting user@1000 above for audio can bring
        // APPLaunch back up while we wait for pipewire-pulse. Stop it
        // best-effort after that wait and before the guide draws, so the guide
        // never overlaps APPLaunch; the later wizard or configured-skip handoff
        // is the only APPLaunch starter. A stop failure is logged and the guide
        // still runs. On CardputerZero first_boot_entry already stops APPLaunch
        // before the guide and the factory image does not pre-enable the unit.
        const std::string stop_error = stop_applaunch_for_oobe();
        if (!stop_error.empty())
            fprintf(stderr,
                    "LaunchWizard: could not stop APPLaunch before keyboard guide: "
                    "%s; continuing\n",
                    stop_error.c_str());
    }

    printf("LaunchWizard: starting keyboard guide\n");
    fflush(stdout);

    // The guide is interactive and can stay open for minutes. Intentionally
    // not run_command(): that captures stdout/stderr into a bounded buffer
    // (hiding the guide's logs from journald), busy-polls at 20ms, and is
    // built around a timeout. posix_spawn + blocking waitpid inherits our
    // stdio, costs nothing while waiting, and reports exec errors directly.
    std::vector<char *> argv;
    argv.reserve(args.size() + 1);
    for (std::string &arg : args)
        argv.push_back(arg.data());
    argv.push_back(nullptr);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    // Give the guide default signal dispositions regardless of what the
    // wizard's runtime may have changed (e.g. an ignored SIGPIPE).
    sigset_t default_signals;
    sigfillset(&default_signals);
    posix_spawnattr_setsigdefault(&attr, &default_signals);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGDEF);

    pid_t pid = -1;
    const int spawn_error =
        posix_spawn(&pid, argv[0], nullptr, &attr, argv.data(), environ);
    posix_spawnattr_destroy(&attr);
    if (spawn_error != 0) {
        fprintf(stderr, "LaunchWizard: failed to start keyboard guide: %s\n",
                strerror(spawn_error));
        return;
    }

    int status = 0;
    pid_t wait_result;
    do {
        wait_result = waitpid(pid, &status, 0);
    } while (wait_result < 0 && errno == EINTR);
    if (wait_result < 0) {
        fprintf(stderr, "LaunchWizard: wait for keyboard guide failed: %s\n",
                strerror(errno));
        return;
    }
    if (WIFSIGNALED(status))
        fprintf(stderr, "LaunchWizard: keyboard guide killed by signal %d\n",
                WTERMSIG(status));
    else if (WIFEXITED(status) && WEXITSTATUS(status) != 0)
        fprintf(stderr, "LaunchWizard: keyboard guide exited with %d\n",
                WEXITSTATUS(status));

    // Consume the one-shot marker only after the guide has exited normally.
    // If shutdown, a power cycle, or a failed launch interrupts the guide,
    // keeping the marker forces the tutorial to be shown on the next boot
    // instead of silently falling through to the OOBE.
    const bool exited_normally = WIFEXITED(status);
    const int exit_code = exited_normally ? WEXITSTATUS(status) : -1;
    if (!should_consume_keyboard_guide_marker(exited_normally, exit_code))
        return;
    if (remove(kKeyboardGuideMarker) != 0 && errno != ENOENT) {
        fprintf(stderr, "LaunchWizard: failed to consume keyboard guide marker: %s\n",
                strerror(errno));
        return;
    }
    sync();
#endif
}

int launch_wizard::WizardService::finish_configured_system()
{
#if !LAUNCH_WIZARD_DRY_RUN
    if (geteuid() != 0) {
        fprintf(stderr, "LaunchWizard: configured-system finish must run as root\n");
        return 3;
    }
#endif

    std::string user = current_first_user();
    if (user.empty() || user == "root") {
        fprintf(stderr, "LaunchWizard: UID 1000 user not found; cannot start APPLaunch\n");
        return 3;
    }

    // On CardputerZero, finish the Zero desktop first-boot state before the
    // skip-path expansion reboot and again (idempotently) before the APPLaunch
    // handoff below. Doing it before the reboot removes the legacy
    // piwiz/99-cardputerzero autologin state, so the next boot neither treats
    // it as an unfinished first boot nor logs in as rpi-first-boot-wizard; if
    // the expansion skips or fails and falls back to an immediate handoff, the
    // desktop is already configured. CardputerQ has no desktop stack or
    // raspi-config expansion, so both helpers are no-ops there and the Q skip
    // path goes straight to the APPLaunch handoff.
    const std::string desktop_error = configure_desktop_startup(user);
    if (!desktop_error.empty()) {
        fprintf(stderr,
                "LaunchWizard: desktop first-boot finalization failed: %s\n",
                desktop_error.c_str());
        if (WizardService::applaunch_is_active()) {
            fprintf(stderr,
                    "LaunchWizard: APPLaunch is active; exiting without falling back to the OOBE\n");
            return 2;
        }
        fprintf(stderr,
                "LaunchWizard: configured-system desktop finalization failed; "
                "exiting without falling back to the OOBE; "
                "LaunchWizard.service remains enabled for the next boot\n");
        return 3;
    }

    // A factory card can skip the OOBE when the account was already configured
    // (Raspberry Pi Imager). The apply pipeline then never runs, so grow the
    // card here and reboot; the skip check on the next boot hands off instead.
    if (expand_rootfs_for_skipped_boot())
        return 0;

    install_sample_files_best_effort(user);
    // The marker cleanup runs after APPLaunch is confirmed active and before
    // LaunchWizard.service is disabled, so the process is never stopped by a
    // self-issued `--now` before the markers are removed and synced.
    bool applaunch_active = false;
    std::string service_warning = handoff_to_applaunch(
        user, kDefaultUserUid, run_handoff_command, [] {
            return clear_oobe_markers_durably();
        }, &applaunch_active);
    if (!service_warning.empty()) {
        fprintf(stderr, "LaunchWizard: %s\n", service_warning.c_str());
        if (applaunch_active || WizardService::applaunch_is_active()) {
            // APPLaunch already owns the display. Keep LaunchWizard.service
            // enabled (the disable step did not complete) so the next boot
            // retries, but exit without entering the LVGL wizard so the two
            // UIs never draw over each other.
            fprintf(stderr,
                    "LaunchWizard: APPLaunch is active; exiting without drawing the wizard; "
                    "LaunchWizard.service remains enabled for retry\n");
            return 2;
        }
        fprintf(stderr,
                "LaunchWizard: configured-system handoff failed; exiting without drawing the wizard; "
                "LaunchWizard.service remains enabled for the next boot\n");
        return 3;
    }

#if !LAUNCH_WIZARD_DRY_RUN
    sync();
#endif

    printf("LaunchWizard: started APPLaunch for %s and disabled LaunchWizard.service\n",
           user.c_str());
    fflush(stdout);
    return 0;
}

bool launch_wizard::WizardService::applaunch_is_active()
{
#if LAUNCH_WIZARD_DRY_RUN
    // Tests/dry-run never inspect the host. They can opt into an "already
    // active" boot with a dry-run-only environment switch.
    const char *dry_run_active = getenv("LAUNCH_WIZARD_DRY_RUN_APPLAUNCH_ACTIVE");
    return dry_run_active && dry_run_active[0] != '\0' &&
           strcmp(dry_run_active, "0") != 0;
#else
    const std::string user = current_first_user();
    if (user.empty() || user == "root")
        return false;
    return applaunch_service_is_active(user, kDefaultUserUid,
                                       run_handoff_command, nullptr);
#endif
}

std::string launch_wizard::WizardService::stop_applaunch_for_oobe()
{
#if LAUNCH_WIZARD_DRY_RUN
    // Dry-run/SDL previews never touch the host's user services.
    return {};
#else
    const std::string user = current_first_user();
    if (user.empty() || user == "root")
        return "UID 1000 user not found; cannot stop APPLaunch.service";
    // Lingering/rearm boots can race the user manager startup; wait for it so
    // an APPLaunch that is about to start is still stopped before drawing.
    const bool user_manager_expected =
        access(("/var/lib/systemd/linger/" + user).c_str(), F_OK) == 0 ||
        access(("/run/user/" + std::to_string(kDefaultUserUid)).c_str(), F_OK) == 0;
    const AppLaunchStopResult result = stop_applaunch_service_for_oobe(
        user, kDefaultUserUid, run_handoff_command,
        [] {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(kAppLaunchStopPollMs));
        },
        kAppLaunchStopRounds, kAppLaunchStopVerifyAttempts,
        user_manager_expected);
    return result.error;
#endif
}
