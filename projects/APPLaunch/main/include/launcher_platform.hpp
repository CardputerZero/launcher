/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "hal_lvgl_bsp.h"

#include <atomic>
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <cerrno>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <cstddef>
#include <string>
#include <unordered_map>
#include <utility>

namespace launcher_platform {

inline bool decode_field(const std::string &encoded, std::string &decoded)
{
    auto hex_value = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    decoded.clear();
    for (size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] != '%') { decoded.push_back(encoded[i]); continue; }
        if (i + 2 >= encoded.size()) return false;
        const int high = hex_value(encoded[i + 1]);
        const int low = hex_value(encoded[i + 2]);
        if (high < 0 || low < 0) return false;
        decoded.push_back(static_cast<char>((high << 4) | low));
        i += 2;
    }
    return true;
}

inline std::string path(std::string name)
{
    std::string resolved;
    cp0_signal_filesystem_api({"Path", std::move(name)}, [&](int code, std::string data) {
        if (code == 0) resolved = std::move(data);
    });
    return resolved;
}

inline const char *path_c(const std::string &name)
{
    static thread_local std::unordered_map<std::string, std::string> cache;
    auto it = cache.find(name);
    if (it == cache.end()) it = cache.emplace(name, path(name)).first;
    return it->second.c_str();
}

// Product identity is written by the image build.  UNO Q images carry
// /etc/applaunch/platform (root:root 0644) with the single line
// "cardputerq"; CardputerZero images leave it absent.  Runtime code must use
// this only to enable product-specific behavior.  A missing marker with no
// UNO Q buildinfo provenance stays on the CardputerZero path.  A damaged or
// conflicting identity is NOT silently treated as CardputerZero: callers must
// follow ProductPlatformPolicy::FailClosed (block automatic product-specific
// actions and record the reason).
//
// Older UNO Q images predate the marker.  When the marker is absent, a
// tightly validated /etc/buildinfo is accepted as a controlled fallback only
// when it carries known UNO Q image provenance keys.  Accounts, UID, desktop
// presence and device-tree compatible strings are never product detection.
enum class ProductPlatform {
    CardputerZero,
    CardputerQ,
    LegacyCardputerQ,
    Invalid,
};

// Policy view of the inspection result, for callers that gate product-specific
// behavior.  CardputerZero is the only policy that permits CardputerZero
// automatic behavior; CardputerQ and FailClosed both use the Q safety gates,
// and FailClosed additionally blocks automatic handling and logs the reason.
enum class ProductPlatformPolicy {
    CardputerZero,
    CardputerQ,
    FailClosed,
};

inline bool product_platform_allows_zero_auto(ProductPlatformPolicy policy)
{
    return policy == ProductPlatformPolicy::CardputerZero;
}

inline bool product_platform_requires_q_safety(ProductPlatformPolicy policy)
{
    return policy != ProductPlatformPolicy::CardputerZero;
}

inline bool product_platform_is_fail_closed(ProductPlatformPolicy policy)
{
    return policy == ProductPlatformPolicy::FailClosed;
}

inline bool product_platform_locks_in_app_updates(ProductPlatformPolicy policy)
{
    return policy != ProductPlatformPolicy::CardputerZero;
}

struct ProductMarkerPolicy {
    // Production callers use the defaults (root:root 0644).  Tests may override
    // these fields to exercise temporary paths without privileged ownership.
    unsigned int owner = 0;
    unsigned int group = 0;
    unsigned int mode = 0644;
    bool verify_parent_directory = true;
};

struct ProductPlatformInspection {
    ProductPlatform platform = ProductPlatform::CardputerZero;
    ProductPlatformPolicy policy = ProductPlatformPolicy::CardputerZero;
    // Fixed reason token shared with the maintainer scripts/logs:
    //   platform-default, platform-marker, platform-buildinfo-fallback,
    //   platform-buildinfo-ignored, buildinfo-conflict,
    //   marker-invalid-symlink, marker-invalid-not-regular,
    //   marker-invalid-owner-or-mode, marker-invalid-parent-directory,
    //   marker-invalid-content, marker-invalid-stat
    std::string reason = "platform-default";
    bool marker_present = false;
    bool marker_secure = false;
    bool marker_content_valid = false;
    bool buildinfo_checked = false;
    bool buildinfo_secure = false;
    bool buildinfo_used = false;
    bool conflict = false;
};

inline bool product_marker_metadata_valid(unsigned int owner,
                                          unsigned int group,
                                          unsigned int mode,
                                          const ProductMarkerPolicy &policy = {})
{
    return owner == policy.owner && group == policy.group &&
           (mode & 07777) == policy.mode;
}

inline bool product_marker_content_valid(const std::string &content)
{
    return content == "cardputerq" || content == "cardputerq\n";
}

inline std::string product_platform_issue_message(const ProductPlatformInspection &inspection)
{
    const std::string reason =
        inspection.reason.empty() ? std::string("platform-invalid") : inspection.reason;
    return "invalid product platform identity (" + reason + "); failing closed";
}

// Return true once per process for a fail-closed inspection so startup/UI
// callers can record the reason without spamming logs on every probe.
inline bool product_platform_log_issue_once(const ProductPlatformInspection &inspection,
                                            std::string *message = nullptr)
{
    if (!product_platform_is_fail_closed(inspection.policy)) return false;
    static std::atomic<bool> logged{false};
    bool expected = false;
    if (!logged.compare_exchange_strong(expected, true)) return false;
    if (message) *message = product_platform_issue_message(inspection);
    return true;
}

#if defined(_WIN32) || defined(__EMSCRIPTEN__)

// Desktop and web emulators have no device product marker; keep the
// CardputerZero default path there.
inline ProductPlatformInspection inspect_product_platform(
    const std::string & = "/etc/applaunch/platform",
    const std::string & = "/etc/buildinfo",
    const ProductMarkerPolicy & = {})
{
    return {};
}

inline bool product_is_cardputerq(const std::string & = "/etc/applaunch/platform",
                                  const std::string & = "/etc/buildinfo",
                                  const ProductMarkerPolicy & = {})
{
    return false;
}

#else

namespace detail {

inline std::string parent_directory(const std::string &file_path)
{
    const std::size_t separator = file_path.find_last_of('/');
    if (separator == std::string::npos) return ".";
    if (separator == 0) return "/";
    return file_path.substr(0, separator);
}

inline bool secure_parent_directory(const std::string &file_path,
                                    const ProductMarkerPolicy &policy)
{
    if (!policy.verify_parent_directory) return true;
    const std::string parent = parent_directory(file_path);
    struct stat info {};
    if (::lstat(parent.c_str(), &info) != 0) return false;
    if (!S_ISDIR(info.st_mode)) return false;
    if (info.st_uid != policy.owner || info.st_gid != policy.group) return false;
    return (info.st_mode & 0022) == 0;
}

inline bool read_secure_regular_file(const std::string &file_path,
                                     std::size_t maximum_size,
                                     const ProductMarkerPolicy &policy,
                                     std::string &content)
{
    content.clear();
    struct stat info {};
    if (::lstat(file_path.c_str(), &info) != 0) return false;
    if (!S_ISREG(info.st_mode)) return false;
    if (!product_marker_metadata_valid(info.st_uid, info.st_gid, info.st_mode, policy))
        return false;
    if (!secure_parent_directory(file_path, policy)) return false;
    if (info.st_size < 0 || static_cast<std::size_t>(info.st_size) > maximum_size)
        return false;

    std::ifstream input(file_path, std::ios::binary);
    if (!input) return false;
    char buffer[4096];
    while (input.read(buffer, sizeof(buffer)) || input.gcount() > 0) {
        content.append(buffer, static_cast<std::size_t>(input.gcount()));
        if (content.size() > maximum_size) return false;
        if (input.eof()) break;
    }
    return !input.bad();
}

inline std::string ascii_lowercase(std::string value)
{
    for (char &character : value) {
        if (character >= 'A' && character <= 'Z')
            character = static_cast<char>(character - 'A' + 'a');
    }
    return value;
}

struct BuildinfoFacts {
    bool has_unoq_evidence = false;
    bool conflict = false;
};

inline bool is_unoq_cpq_key(const std::string &key)
{
    return key == "CPQ_REPO" || key == "CPQ_COMMIT" || key == "CPQ_KVERS" ||
           key == "CPQ_PATCHES" || key == "CPQ_EFI_DTB" ||
           key == "CPQ_EFI_ENTRY" || key == "CPQ_BOOT_TIMEOUT" ||
           key == "CPQ_STOCK_ENTRY";
}

inline void inspect_buildinfo_content(const std::string &content,
                                      BuildinfoFacts &facts)
{
    facts = {};
    std::size_t position = 0;
    while (position <= content.size()) {
        const std::size_t newline = content.find('\n', position);
        const std::size_t end = newline == std::string::npos ? content.size() : newline;
        std::string line = content.substr(position, end - position);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line[0] != '#') {
            const std::size_t separator = line.find('=');
            if (separator != std::string::npos) {
                const std::string key = line.substr(0, separator);
                const std::string value = line.substr(separator + 1);
                if (key == "PIPELINE") {
                    if (!value.empty()) {
                        if (value == "unoq-image-pipeline") facts.has_unoq_evidence = true;
                        else facts.conflict = true;
                    }
                } else if (key == "PRODUCT") {
                    if (!value.empty()) {
                        if (value == "unoq-product") {
                            facts.has_unoq_evidence = true;
                        } else if (ascii_lowercase(value).rfind("cardputerzero", 0) == 0) {
                            facts.conflict = true;
                        }
                    }
                } else if (is_unoq_cpq_key(key) && !value.empty()) {
                    facts.has_unoq_evidence = true;
                }
            }
        }
        if (newline == std::string::npos) break;
        position = newline + 1;
    }
}

} // namespace detail

inline ProductPlatformInspection inspect_product_platform(
    const std::string &marker_path = "/etc/applaunch/platform",
    const std::string &buildinfo_path = "/etc/buildinfo",
    const ProductMarkerPolicy &policy = {})
{
    ProductPlatformInspection result;
    struct stat marker_info {};
    if (::lstat(marker_path.c_str(), &marker_info) == 0) {
        result.marker_present = true;
        bool marker_invalid = false;
        if (S_ISLNK(marker_info.st_mode)) {
            result.reason = "marker-invalid-symlink";
            marker_invalid = true;
        } else if (!S_ISREG(marker_info.st_mode)) {
            result.reason = "marker-invalid-not-regular";
            marker_invalid = true;
        } else if (!product_marker_metadata_valid(marker_info.st_uid, marker_info.st_gid,
                                                  marker_info.st_mode, policy)) {
            result.reason = "marker-invalid-owner-or-mode";
            marker_invalid = true;
        } else if (!detail::secure_parent_directory(marker_path, policy)) {
            result.reason = "marker-invalid-parent-directory";
            marker_invalid = true;
        } else {
            std::string content;
            if (detail::read_secure_regular_file(marker_path, 64, policy, content)) {
                result.marker_secure = true;
                result.marker_content_valid = product_marker_content_valid(content);
            }
            if (!result.marker_content_valid) {
                result.reason = "marker-invalid-content";
                marker_invalid = true;
            }
        }
        if (marker_invalid) {
            result.platform = ProductPlatform::Invalid;
            result.policy = ProductPlatformPolicy::FailClosed;
            return result;
        }

        // A valid marker remains authoritative, except that a readable and
        // trusted buildinfo naming a different product is a conflict that
        // blocks Q-specific handling (fail-closed) instead of guessing.
        std::string buildinfo_content;
        if (detail::read_secure_regular_file(buildinfo_path, 65536, policy,
                                             buildinfo_content)) {
            result.buildinfo_checked = true;
            result.buildinfo_secure = true;
            detail::BuildinfoFacts facts;
            detail::inspect_buildinfo_content(buildinfo_content, facts);
            if (facts.conflict) {
                result.conflict = true;
                result.platform = ProductPlatform::Invalid;
                result.policy = ProductPlatformPolicy::FailClosed;
                result.reason = "buildinfo-conflict";
                return result;
            }
        }
        result.platform = ProductPlatform::CardputerQ;
        result.policy = ProductPlatformPolicy::CardputerQ;
        result.reason = "platform-marker";
        return result;
    }
    if (errno != ENOENT && errno != ENOTDIR) {
        result.platform = ProductPlatform::Invalid;
        result.policy = ProductPlatformPolicy::FailClosed;
        result.reason = "marker-invalid-stat";
        return result;
    }

    // Marker absent: only trusted UNO Q buildinfo provenance can select the
    // legacy CardputerQ path; a trusted conflicting evidence pair is
    // fail-closed, and everything else stays CardputerZero.
    struct stat buildinfo_info {};
    const bool buildinfo_present =
        ::lstat(buildinfo_path.c_str(), &buildinfo_info) == 0;
    std::string buildinfo_content;
    if (detail::read_secure_regular_file(buildinfo_path, 65536, policy,
                                         buildinfo_content)) {
        result.buildinfo_checked = true;
        result.buildinfo_secure = true;
        detail::BuildinfoFacts facts;
        detail::inspect_buildinfo_content(buildinfo_content, facts);
        if (facts.has_unoq_evidence) {
            if (facts.conflict) {
                result.conflict = true;
                result.platform = ProductPlatform::Invalid;
                result.policy = ProductPlatformPolicy::FailClosed;
                result.reason = "buildinfo-conflict";
                return result;
            }
            result.buildinfo_used = true;
            result.platform = ProductPlatform::LegacyCardputerQ;
            result.policy = ProductPlatformPolicy::CardputerQ;
            result.reason = "platform-buildinfo-fallback";
            return result;
        }
        result.reason = "platform-buildinfo-ignored";
    } else if (buildinfo_present) {
        result.reason = "platform-buildinfo-ignored";
    }
    result.platform = ProductPlatform::CardputerZero;
    result.policy = ProductPlatformPolicy::CardputerZero;
    return result;
}

// Compatibility probe: true only for a trusted UNO Q identity (marker or
// legacy buildinfo fallback).  Invalid/conflicting identities return false;
// callers that must fail closed should branch on inspect_product_platform()'s
// policy instead of treating false as CardputerZero.
inline bool product_is_cardputerq(const std::string &path = "/etc/applaunch/platform",
                                  const std::string &buildinfo_path = "/etc/buildinfo",
                                  const ProductMarkerPolicy &policy = {})
{
    const ProductPlatformInspection inspection =
        inspect_product_platform(path, buildinfo_path, policy);
    return inspection.platform == ProductPlatform::CardputerQ ||
           inspection.platform == ProductPlatform::LegacyCardputerQ;
}

#endif

} // namespace launcher_platform
