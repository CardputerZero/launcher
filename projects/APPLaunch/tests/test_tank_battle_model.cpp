/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/tank_battle_model.hpp"
#include "../main/ui/model/tank_battle_page_contract.hpp"

#include <algorithm>

static int active_bullet_count(const TankBattleModel &model)
{
    return static_cast<int>(std::count_if(model.bullets().begin(), model.bullets().end(),
                                          [](const TankBattleBullet &bullet) { return bullet.alive; }));
}

static void check_same_state(const TankBattleModel &left, const TankBattleModel &right)
{
    CHECK(left.player().x == right.player().x);
    CHECK(left.player().y == right.player().y);
    CHECK(left.player().alive == right.player().alive);
    CHECK(left.score() == right.score());
    CHECK(left.game_over() == right.game_over());
    CHECK(left.won() == right.won());
    CHECK(left.enemies().size() == right.enemies().size());
    CHECK(left.bullets().size() == right.bullets().size());
    for (size_t index = 0; index < left.enemies().size(); ++index) {
        CHECK(left.enemies()[index].x == right.enemies()[index].x);
        CHECK(left.enemies()[index].y == right.enemies()[index].y);
        CHECK(left.enemies()[index].alive == right.enemies()[index].alive);
    }
    for (size_t index = 0; index < left.bullets().size(); ++index) {
        CHECK(left.bullets()[index].x == right.bullets()[index].x);
        CHECK(left.bullets()[index].y == right.bullets()[index].y);
        CHECK(left.bullets()[index].alive == right.bullets()[index].alive);
    }
}

TEST_CASE("tank battle ui readiness and callback ownership contracts")
{
    int background = 0;
    int arena = 0;
    int player = 0;
    CHECK(tank_battle_ui_ready(&background, &arena, &player));
    CHECK(!tank_battle_ui_ready(nullptr, &arena, &player));
    CHECK(!tank_battle_ui_ready(&background, nullptr, &player));
    CHECK(!tank_battle_ui_ready(&background, &arena, nullptr));
    static_assert(noexcept(tank_battle_tick_callback_allowed(
        false, false, static_cast<int *>(nullptr), static_cast<int *>(nullptr),
        static_cast<int *>(nullptr))));
    CHECK(tank_battle_tick_callback_allowed(
        true, true, &background, &arena, &player));
    CHECK(!tank_battle_tick_callback_allowed(
        false, true, &background, &arena, &player));
    CHECK(!tank_battle_tick_callback_allowed(
        true, false, &background, &arena, &player));
    CHECK(!tank_battle_tick_callback_allowed(
        true, true, &background, &arena, static_cast<int *>(nullptr)));
    int root_screen = 0;
    int stale_root = 0;
    static_assert(noexcept(tank_battle_root_event_callback_allowed(
        static_cast<int *>(nullptr), static_cast<int *>(nullptr))));
    CHECK(tank_battle_root_event_callback_allowed(&root_screen, &root_screen));
    CHECK(!tank_battle_root_event_callback_allowed(&stale_root, &root_screen));
    CHECK(!tank_battle_root_event_callback_allowed(
        static_cast<int *>(nullptr), &root_screen));
    int child = 0;
    static_assert(noexcept(tank_battle_owned_delete_callback_allowed(
        static_cast<int *>(nullptr), static_cast<int *>(nullptr))));
    CHECK(tank_battle_owned_delete_callback_allowed(&arena, &arena));
    CHECK(!tank_battle_owned_delete_callback_allowed(&child, &arena));
    CHECK(!tank_battle_owned_delete_callback_allowed(
        static_cast<int *>(nullptr), &arena));
}

TEST_CASE("tank battle player movement, firing and reset")
{
    TankBattleModel model;
    CHECK(model.player().x == TankBattleModel::GRID_COLUMNS / 2);
    CHECK(model.player().y == TankBattleModel::GRID_ROWS - 1);
    CHECK(model.alive_enemy_count() == TankBattleModel::ENEMY_COUNT);
    CHECK(model.bullets().size() == TankBattleModel::BULLET_CAPACITY);

    CHECK(!model.move_player(TankDirection::DOWN));
    for (int column = model.player().x; column > 0; --column)
        CHECK(model.move_player(TankDirection::LEFT));
    CHECK(model.player().x == 0);
    CHECK(!model.move_player(TankDirection::LEFT));
    CHECK(model.player().direction == TankDirection::LEFT);

    CHECK(model.move_player(TankDirection::RIGHT));
    CHECK(model.player_fire());
    CHECK(!model.player_fire());
    CHECK(active_bullet_count(model) == 1);
    for (int tick = 0; tick < 4; ++tick) model.tick();
    CHECK(model.player().fire_cooldown == 0);
    CHECK(model.player_fire());

    model.reset();
    CHECK(model.score() == 0);
    CHECK(model.tick_count() == 0);
    CHECK(!model.game_over());
    CHECK(active_bullet_count(model) == 0);
}

TEST_CASE("tank battle bullet pool exhaustion and enemy cooldown")
{
    TankBattleModel full_pool_model(1);
    auto &full_pool_bullets = const_cast<std::vector<TankBattleBullet> &>(
        full_pool_model.bullets());
    for (auto &bullet : full_pool_bullets) {
        bullet.x = TankBattleModel::GRID_COLUMNS / 2;
        bullet.y = TankBattleModel::GRID_ROWS / 2;
        bullet.direction = TankDirection::UP;
        bullet.from_player = false;
        bullet.alive = true;
    }
    CHECK(!full_pool_model.player_fire());
    CHECK(full_pool_model.player().fire_cooldown == 0);
    full_pool_model.tick();
    CHECK(full_pool_model.enemies()[0].fire_cooldown == 0);

    TankBattleModel available_pool_model(1);
    available_pool_model.tick();
    CHECK(available_pool_model.enemies()[0].fire_cooldown > 0);
}

TEST_CASE("tank battle deterministic replay is stable")
{
    TankBattleModel replay_a(1234);
    TankBattleModel replay_b(1234);
    replay_a.move_player(TankDirection::LEFT);
    replay_b.move_player(TankDirection::LEFT);
    replay_a.player_fire();
    replay_b.player_fire();
    for (int tick = 0; tick < 40; ++tick) {
        replay_a.tick();
        replay_b.tick();
    }
    check_same_state(replay_a, replay_b);
}
