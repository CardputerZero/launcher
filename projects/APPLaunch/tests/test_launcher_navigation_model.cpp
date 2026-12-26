/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/launcher_navigation_model.hpp"
#include "../main/ui/model/launcher_startup_contract.hpp"

TEST_CASE("launcher startup contract and navigation model")
{
    int timer = 0;
    int stale_timer = 0;
    CHECK(launcher_startup_timer_is_current(&timer, &timer));
    CHECK(!launcher_startup_timer_is_current(&stale_timer, &timer));
    CHECK(!launcher_startup_timer_is_current(nullptr, &timer));
    CHECK(!launcher_startup_timer_is_current(&timer, static_cast<int *>(nullptr)));

    auto one_shot = launcher_startup_one_shot_decision(true, true, true);
    CHECK(one_shot.retire_timer);
    CHECK(one_shot.release_context);
    CHECK(one_shot.complete);

    one_shot = launcher_startup_one_shot_decision(true, true, false);
    CHECK(one_shot.retire_timer);
    CHECK(one_shot.release_context);
    CHECK(!one_shot.complete);

    one_shot = launcher_startup_one_shot_decision(true, false, false);
    CHECK(one_shot.retire_timer);
    CHECK(!one_shot.release_context);
    CHECK(!one_shot.complete);

    one_shot = launcher_startup_one_shot_decision(false, true, true);
    CHECK(!one_shot.retire_timer);
    CHECK(!one_shot.release_context);
    CHECK(!one_shot.complete);

    CHECK(launcher_startup_should_recover_deleted_gif(true, false));
    CHECK(!launcher_startup_should_recover_deleted_gif(true, true));
    CHECK(!launcher_startup_should_recover_deleted_gif(false, false));

    LauncherStartupGeneration generation;
    const auto first_generation = generation.begin();
    CHECK(generation.current(first_generation));
    CHECK(generation.stop(first_generation));
    const auto second_generation = generation.begin();
    CHECK(second_generation != first_generation);
    CHECK(!generation.current(first_generation));
    CHECK(!generation.stop(first_generation));
    CHECK(generation.current(second_generation));

    LauncherStartupDelayModel startup_delay;
    CHECK(startup_delay.state() == LauncherStartupDelayState::IDLE);
    CHECK(startup_delay.begin());
    CHECK(!startup_delay.begin());
    CHECK(!startup_delay.timer_created(true));
    CHECK(startup_delay.state() == LauncherStartupDelayState::WAITING);
    CHECK(startup_delay.complete());
    CHECK(!startup_delay.complete());

    LauncherStartupDelayModel creation_failure;
    CHECK(creation_failure.begin());
    CHECK(creation_failure.timer_created(false));
    CHECK(creation_failure.state() == LauncherStartupDelayState::COMPLETE);
    CHECK(!creation_failure.complete());

    LauncherStartupDelayModel stopped;
    CHECK(stopped.begin());
    stopped.stop();
    CHECK(stopped.state() == LauncherStartupDelayState::STOPPED);
    CHECK(!stopped.complete());
    CHECK(!stopped.timer_created(false));

    LauncherPageLifecycleModel lifecycle;
    CHECK(lifecycle.state() == LauncherPageState::HOME);
    CHECK(!lifecycle.request_home());
    CHECK(!lifecycle.abort_app());
    CHECK(lifecycle.begin_app());
    CHECK(!lifecycle.begin_app());
    CHECK(lifecycle.abort_app());
    CHECK(lifecycle.state() == LauncherPageState::HOME);
    CHECK(!lifecycle.abort_app());
    CHECK(lifecycle.begin_app());
    CHECK(lifecycle.request_home());
    CHECK(!lifecycle.request_home());
    CHECK(!lifecycle.abort_app());
    lifecycle.cancel_home_request();
    CHECK(lifecycle.state() == LauncherPageState::APP_ACTIVE);
    CHECK(lifecycle.request_home());
    CHECK(lifecycle.complete_home());
    CHECK(!lifecycle.complete_home());
    CHECK(lifecycle.state() == LauncherPageState::HOME);
    CHECK(lifecycle.begin_app());
    lifecycle.stop();
    CHECK(lifecycle.state() == LauncherPageState::STOPPED);
    CHECK(!lifecycle.abort_app());
    CHECK(!lifecycle.request_home());
    CHECK(!lifecycle.begin_app());

    LauncherNavigationModel model;
    CHECK(model.selected_page() == LauncherNavigationModel::INITIAL_PAGE);
    CHECK(model.keyboard_navigation_enabled());

    CHECK(model.begin_navigation(LauncherNavigationDirection::PREVIOUS));
    CHECK(model.selected_page() == 1);
    CHECK(model.is_animating());
    CHECK(!model.keyboard_navigation_enabled());
    CHECK(!model.begin_navigation(LauncherNavigationDirection::NEXT));
    CHECK(model.selected_page() == 1);

    CHECK(model.cancel_navigation());
    CHECK(model.selected_page() == LauncherNavigationModel::INITIAL_PAGE);
    CHECK(!model.is_animating());
    CHECK(!model.cancel_navigation());

    CHECK(model.begin_navigation(LauncherNavigationDirection::PREVIOUS));
    model.finish_navigation();
    CHECK(model.begin_navigation(LauncherNavigationDirection::PREVIOUS));
    model.finish_navigation();
    CHECK(model.begin_navigation(LauncherNavigationDirection::PREVIOUS));
    CHECK(model.selected_page() == LauncherNavigationModel::PAGE_COUNT - 1);
    model.finish_navigation();

    CHECK(model.begin_navigation(LauncherNavigationDirection::NEXT));
    CHECK(model.selected_page() == 0);
    model.finish_navigation();
}
