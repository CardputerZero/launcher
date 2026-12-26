/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_async_backend.h"
#include "zclaw_async_service.h"
#include "zclaw_ui_task_sink.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

class FakeTaskSink : public zclaw::UiTaskSink {
public:
    bool post(Task task) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.push_back(std::move(task));
        changed_.notify_all();
        return true;
    }

    bool wait_for_count(std::size_t count)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(1),
                                 [this, count] { return tasks_.size() >= count; });
    }

    void drain()
    {
        std::vector<Task> tasks;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            tasks.swap(tasks_);
        }
        for (Task &task : tasks)
            task();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<Task> tasks_;
};

class FakeAsyncBackend : public zclaw::AsyncBackend {
public:
    void shutdown() noexcept override
    {
        shutdown_called = true;
    }

    bool check_network(NetworkCompletion completion) const override
    {
        completion({true, ""});
        return true;
    }

    bool send_chat(
        zclaw::UiConfig config, std::string message,
        ApprovalHandler, OperationCompletion completion) const override
    {
        completion({"chat:" + message, true, std::move(config)});
        return true;
    }

    bool pair(zclaw::UiConfig config, std::string code,
              OperationCompletion completion) const override
    {
        completion({"pair:" + code, true, std::move(config)});
        return true;
    }

    zclaw::OperationResult setup(
        zclaw::UiConfig config, zclaw::ProviderConfig,
        const ProgressHandler &progress_handler) const override
    {
        progress_handler({"Halfway", 50});
        return {"setup complete", true, std::move(config)};
    }

    std::atomic<bool> shutdown_called{false};
};

class ThrowingAsyncBackend : public zclaw::AsyncBackend {
public:
    bool check_network(NetworkCompletion) const override
    {
        throw std::runtime_error("network exploded");
    }

    bool send_chat(zclaw::UiConfig, std::string, ApprovalHandler,
                   OperationCompletion) const override
    {
        throw std::runtime_error("chat exploded");
    }

    bool pair(zclaw::UiConfig, std::string,
              OperationCompletion) const override
    {
        throw 42;
    }

    zclaw::OperationResult setup(
        zclaw::UiConfig, zclaw::ProviderConfig,
        const ProgressHandler &) const override
    {
        throw std::runtime_error("setup exploded");
    }
};

}  // namespace

TEST_CASE("zclaw async service dispatches completions through the task sink")
{
    auto tasks = std::make_shared<FakeTaskSink>();
    auto backend = std::make_shared<FakeAsyncBackend>();
    zclaw::AsyncService service(tasks, backend);

    bool network_called = false;
    CHECK(service.check_network([&network_called](zclaw::NetworkCheckResult result) {
        CHECK(result.online);
        network_called = true;
    }));
    CHECK(tasks->wait_for_count(1));
    CHECK_FALSE(network_called);
    tasks->drain();
    CHECK(network_called);

    std::string chat_result;
    CHECK(service.send_chat({}, "hello", {},
                            [&chat_result](zclaw::OperationResult result) {
                                chat_result = result.text;
                            }));
    CHECK(tasks->wait_for_count(1));
    CHECK(chat_result.empty());
    tasks->drain();
    CHECK(chat_result == "chat:hello");

    std::vector<std::string> setup_events;
    CHECK(service.setup(
        {}, {},
        [&setup_events](zclaw::SetupProgress progress) {
            setup_events.push_back("progress:" + std::to_string(progress.percent));
        },
        [&setup_events](zclaw::OperationResult result) {
            setup_events.push_back(result.text);
        }));
    CHECK(tasks->wait_for_count(2));
    CHECK(setup_events.empty());
    tasks->drain();
    CHECK((setup_events ==
           std::vector<std::string>{"progress:50", "setup complete"}));

    CHECK_FALSE(service.check_network({}));
    CHECK_FALSE(service.pair({}, "code", {}));
    zclaw::AsyncService missing_tasks(nullptr, backend);
    CHECK_FALSE(missing_tasks.send_chat({}, "hello", {},
                                        [](zclaw::OperationResult) {}));

    auto lifetime_tasks = std::make_shared<FakeTaskSink>();
    auto lifetime_backend = std::make_shared<FakeAsyncBackend>();
    std::string lifetime_result;
    {
        zclaw::AsyncService transient(lifetime_tasks, lifetime_backend);
        CHECK(transient.send_chat(
            {}, "after-destruction", {},
            [&lifetime_result](zclaw::OperationResult result) {
                lifetime_result = result.text;
            }));
    }
    lifetime_backend.reset();
    CHECK(lifetime_tasks->wait_for_count(1));
    lifetime_tasks->drain();
    CHECK(lifetime_result == "chat:after-destruction");

    zclaw::AsyncService missing_backend(tasks, nullptr);
    CHECK_FALSE(missing_backend.check_network([](zclaw::NetworkCheckResult) {}));

    auto throwing_tasks = std::make_shared<FakeTaskSink>();
    zclaw::AsyncService throwing_service(
        throwing_tasks, std::make_shared<ThrowingAsyncBackend>());
    std::vector<std::string> failures;
    zclaw::UiConfig fallback_config;
    fallback_config.agent_alias = "preserved";
    CHECK(throwing_service.check_network(
        [&failures](zclaw::NetworkCheckResult result) {
            CHECK_FALSE(result.online);
            failures.push_back(result.error);
        }));
    CHECK(throwing_service.send_chat(
        fallback_config, "hello", {},
        [&failures](zclaw::OperationResult result) {
            CHECK_FALSE(result.ok);
            CHECK(result.config.agent_alias == "preserved");
            failures.push_back(result.text);
        }));
    CHECK(throwing_service.pair(
        fallback_config, "code", [&failures](zclaw::OperationResult result) {
            CHECK_FALSE(result.ok);
            CHECK(result.config.agent_alias == "preserved");
            failures.push_back(result.text);
        }));
    CHECK(throwing_service.setup(
        fallback_config, {}, {},
        [&failures](zclaw::OperationResult result) {
            CHECK_FALSE(result.ok);
            CHECK(result.config.agent_alias == "preserved");
            failures.push_back(result.text);
        }));
    CHECK(throwing_tasks->wait_for_count(4));
    CHECK(failures.empty());
    throwing_tasks->drain();
    REQUIRE(failures.size() == 4);
    CHECK(failures[0].find("network exploded") != std::string::npos);
    CHECK(failures[1].find("chat exploded") != std::string::npos);
    CHECK(failures[2].find("unknown exception") != std::string::npos);
    CHECK(failures[3].find("setup exploded") != std::string::npos);
    throwing_service.shutdown();

    service.shutdown();
    service.shutdown();
    CHECK(backend->shutdown_called.load());
    CHECK_FALSE(service.check_network([](zclaw::NetworkCheckResult) {}));
}
