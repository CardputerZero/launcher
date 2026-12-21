/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_cpos_kv.h"

static void kv_header_listener(const cp0_cpos_kv_event_t *event, void *user_data)
{
    (void)event;
    (void)user_data;
}

/* Compile-only check that cp0_cpos_kv.h stays usable from C. */
int cp0_cpos_kv_header_compile_check(const char *key)
{
    const cp0_cpos_kv_type_t type = cp0_cpos_kv_type(key);
    const cp0_cpos_kv_subscription_t subscription = cp0_cpos_kv_subscribe(key, kv_header_listener, 0);
    const int unsubscribed = cp0_cpos_kv_unsubscribe(subscription);
    return type != CP0_CPOS_KV_TYPE_NONE && cp0_cpos_kv_has(key) && cp0_cpos_kv_get_bool(key, 0) == 0 &&
           unsubscribed >= 0;
}
