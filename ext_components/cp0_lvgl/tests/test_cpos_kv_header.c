/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_cpos_kv.h"

/* Compile-only check that cp0_cpos_kv.h stays usable from C. */
int cp0_cpos_kv_header_compile_check(const char *key)
{
    const cp0_cpos_kv_type_t type = cp0_cpos_kv_type(key);
    return type != CP0_CPOS_KV_TYPE_NONE && cp0_cpos_kv_has(key) && cp0_cpos_kv_get_bool(key, 0) == 0;
}
