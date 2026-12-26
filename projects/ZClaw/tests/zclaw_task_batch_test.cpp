/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_task_batch.h"

#include <stdexcept>
#include <utility>
#include <vector>

TEST_CASE("execute_task_batch runs every task in order and counts failures")
{
    std::vector<int> execution_order;
    std::vector<std::function<void()>> tasks;
    tasks.push_back([&execution_order] { execution_order.push_back(1); });
    tasks.push_back([&execution_order] {
        execution_order.push_back(2);
        throw std::runtime_error("callback failed");
    });
    tasks.push_back([&execution_order] {
        execution_order.push_back(3);
        throw 42;
    });
    tasks.push_back([&execution_order] { execution_order.push_back(4); });
    tasks.emplace_back();
    tasks.push_back([&execution_order] { execution_order.push_back(5); });

    const zclaw::TaskBatchResult result =
        zclaw::execute_task_batch(std::move(tasks));
    CHECK(result.executed == 6);
    CHECK(result.failed == 3);
    CHECK((execution_order == std::vector<int>{1, 2, 3, 4, 5}));
}

TEST_CASE("execute_task_batch on an empty batch executes and fails nothing")
{
    const zclaw::TaskBatchResult empty = zclaw::execute_task_batch({});
    CHECK(empty.executed == 0);
    CHECK(empty.failed == 0);
}
