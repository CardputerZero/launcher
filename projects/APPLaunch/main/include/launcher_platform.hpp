/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "hal_lvgl_bsp.h"
#include "../ui/model/board_info_model.hpp"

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

// Product identity is cached once at startup.  launcher_board_info reads the
// kernel device-tree `compatible` property and stores both the compatible list
// and the detected board type enum in the process-wide cp0_cpos_kv database
// ("board.compatible" / "board_type").  Every platform decision below reads
// that cached board_type enum; nothing re-reads sysfs or any marker file.
enum class ProductPlatform {
    CardputerZero,
    CardputerQ,
};

// Policy view of the inspection result, for callers that gate product-specific
// behavior.  CardputerZero is the only policy that permits CardputerZero
// automatic behavior; CardputerQ uses the Q safety gates.
enum class ProductPlatformPolicy {
    CardputerZero,
    CardputerQ,
};

inline bool product_platform_allows_zero_auto(ProductPlatformPolicy policy)
{
    return policy == ProductPlatformPolicy::CardputerZero;
}

inline bool product_platform_requires_q_safety(ProductPlatformPolicy policy)
{
    return policy != ProductPlatformPolicy::CardputerZero;
}

inline bool product_platform_locks_in_app_updates(ProductPlatformPolicy policy)
{
    return policy != ProductPlatformPolicy::CardputerZero;
}

struct ProductPlatformInspection {
    ProductPlatform platform = ProductPlatform::CardputerZero;
    ProductPlatformPolicy policy = ProductPlatformPolicy::CardputerZero;
    // Fixed reason token shared with the logs:
    //   platform-default, platform-board-type, platform-board-type-unknown
    std::string reason = "platform-default";
    // True when the cached board_type enum holds CardputerZero or CardputerQ.
    bool board_type_cached = false;
};

#if defined(_WIN32) || defined(__EMSCRIPTEN__)

// Desktop and web emulators have no cached device product entry; keep the
// CardputerZero default path there.
inline ProductPlatformInspection inspect_product_platform()
{
    return {};
}

inline bool product_is_cardputerq()
{
    return false;
}

#else

inline ProductPlatformInspection inspect_product_platform()
{
    ProductPlatformInspection result;
    switch (launcher_board_info::board_type()) {
    case launcher_board_info::BoardType::CardputerQ:
        result.platform = ProductPlatform::CardputerQ;
        result.policy = ProductPlatformPolicy::CardputerQ;
        result.reason = "platform-board-type";
        result.board_type_cached = true;
        break;
    case launcher_board_info::BoardType::CardputerZero:
        result.reason = "platform-board-type";
        result.board_type_cached = true;
        break;
    default:
        result.reason = "platform-board-type-unknown";
        break;
    }
    return result;
}

// Compatibility probe: true only when the cached board type is CardputerQ.
inline bool product_is_cardputerq()
{
    return inspect_product_platform().platform == ProductPlatform::CardputerQ;
}

#endif

} // namespace launcher_platform
