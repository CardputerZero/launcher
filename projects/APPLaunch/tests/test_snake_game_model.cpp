/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/snake_game_model.hpp"

#include <algorithm>

TEST_CASE("SnakeGameModel initial state and direction queueing")
{
    SnakeGameModel model(7);
    CHECK(model.snake().size() == 3);
    CHECK((model.snake().front() == SnakeGameModel::Point{20, 9}));
    CHECK(model.direction() == SnakeGameModel::Direction::RIGHT);
    CHECK(model.score() == 0);
    CHECK(std::find(model.snake().begin(), model.snake().end(), model.food()) == model.snake().end());

    model.queue_direction(SnakeGameModel::Direction::LEFT);
    CHECK(model.tick());
    CHECK((model.snake().front() == SnakeGameModel::Point{21, 9}));
    CHECK(model.direction() == SnakeGameModel::Direction::RIGHT);

    model.queue_direction(SnakeGameModel::Direction::UP);
    CHECK(model.tick());
    CHECK((model.snake().front() == SnakeGameModel::Point{21, 8}));
    CHECK(model.direction() == SnakeGameModel::Direction::UP);

    model.reset();
    bool alive = true;
    for (int step = 0; step < 20 && alive; ++step) alive = model.tick();
    CHECK(!alive);

    model.reset();
    CHECK((model.snake().front() == SnakeGameModel::Point{20, 9}));
    CHECK(model.score() == 0);
}

TEST_CASE("SnakeGameModel tail entry without growing")
{
    // Entering the tail's former cell is valid when the snake is not growing.
    SnakeGameModel tail_entry(7);
    const SnakeGameModel::Direction path[] = {
        SnakeGameModel::Direction::UP,
        SnakeGameModel::Direction::LEFT,
        SnakeGameModel::Direction::LEFT,
        SnakeGameModel::Direction::LEFT,
        SnakeGameModel::Direction::LEFT,
        SnakeGameModel::Direction::UP,
        SnakeGameModel::Direction::UP,
        SnakeGameModel::Direction::RIGHT,
        SnakeGameModel::Direction::DOWN,
        SnakeGameModel::Direction::LEFT,
    };
    for (const auto direction : path) {
        tail_entry.queue_direction(direction);
        CHECK(tail_entry.tick());
    }
    CHECK(tail_entry.score() == 10);
    CHECK(tail_entry.snake().size() == 4);
    CHECK((tail_entry.snake().front() == SnakeGameModel::Point{16, 7}));
}
