/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"
#include "zclaw_authorization_session_model.h"

TEST_CASE("zclaw authorization session generation lifecycle")
{
    zclaw::AuthorizationSession session;
    CHECK(!session.in_flight());
    CHECK(session.generation() == 0);

    const zclaw::AuthorizationSession::Generation first = session.begin();
    CHECK(first != 0);
    CHECK(session.in_flight());
    CHECK(session.generation() == first);

    const zclaw::AuthorizationSession::Generation second = session.begin();
    CHECK(second != first);
    CHECK(session.in_flight());
    CHECK(!session.finish(first));
    CHECK(session.in_flight());
    CHECK(session.finish(second));
    CHECK(!session.in_flight());
    CHECK(!session.finish(second));

    const zclaw::AuthorizationSession::Generation cleared = session.begin();
    session.invalidate();
    CHECK(!session.in_flight());
    CHECK(session.generation() != cleared);
    CHECK(!session.finish(cleared));

    const zclaw::AuthorizationSession::Generation failed = session.begin();
    CHECK(session.finish(failed));
    CHECK(!session.in_flight());

    const zclaw::AuthorizationSession::Generation current = session.begin();
    CHECK(!session.finish(failed));
    CHECK(session.in_flight());
    CHECK(session.finish(current));
}
