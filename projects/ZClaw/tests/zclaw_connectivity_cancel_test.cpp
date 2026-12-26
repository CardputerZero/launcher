/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_connectivity.h"

#include <memory>
#include <string>
#include <utility>

namespace {

class PendingProbe final : public zclaw::ConnectivityProbe {
public:
    bool get(const std::string &, Completion completion) override
    {
        if (cancelled_) {
            completion(false, "cancelled");
            return true;
        }
        completion_ = std::move(completion);
        return true;
    }

    void cancel() noexcept override
    {
        cancelled_ = true;
        Completion completion = std::move(completion_);
        if (completion)
            completion(false, "cancelled");
    }

private:
    Completion completion_;
    bool cancelled_ = false;
};

}  // namespace

TEST_CASE("zclaw connectivity cancel completes pending check")
{
    auto probe = std::make_shared<PendingProbe>();
    zclaw::ConnectivityChecker checker(probe);
    bool completed = false;
    bool online = true;
    std::string error;
    CHECK(checker.check([&](bool value, std::string detail) {
        completed = true;
        online = value;
        error = std::move(detail);
    }));
    CHECK(!completed);
    checker.cancel();
    checker.cancel();
    CHECK(completed);
    CHECK(!online);
    CHECK(error == "cancelled");
}
