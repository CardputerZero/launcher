/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_sdl_keyboard_events.h"

#include <cstdio>

TEST_CASE("SDL pending keyboard events are discarded across a pause boundary")
{
    REQUIRE(SDL_Init(SDL_INIT_EVENTS) == 0);
    SDL_Event event{};
    event.type = SDL_KEYDOWN;
    event.key.windowID = 1;
    event.key.keysym.scancode = SDL_SCANCODE_RETURN;
    REQUIRE(SDL_PushEvent(&event) == 1);
    event.type = SDL_KEYUP;
    REQUIRE(SDL_PushEvent(&event) == 1);
    event.type = SDL_TEXTINPUT;
    event.text.windowID = 1;
    event.text.text[0] = 'x';
    REQUIRE(SDL_PushEvent(&event) == 1);
    event = SDL_Event{};
    event.type = SDL_MOUSEMOTION;
    event.motion.windowID = 1;
    REQUIRE(SDL_PushEvent(&event) == 1);
    event = SDL_Event{};
    event.type = SDL_MOUSEBUTTONDOWN;
    event.button.windowID = 1;
    REQUIRE(SDL_PushEvent(&event) == 1);
    event = SDL_Event{};
    event.type = SDL_MOUSEBUTTONUP;
    event.button.windowID = 1;
    REQUIRE(SDL_PushEvent(&event) == 1);
    event = SDL_Event{};
    event.type = SDL_MOUSEWHEEL;
    event.wheel.windowID = 1;
    REQUIRE(SDL_PushEvent(&event) == 1);
    event = SDL_Event{};
    event.type = SDL_WINDOWEVENT;
    event.window.windowID = 1;
    event.window.event = SDL_WINDOWEVENT_CLOSE;
    REQUIRE(SDL_PushEvent(&event) == 1);
    event.type = SDL_QUIT;
    REQUIRE(SDL_PushEvent(&event) == 1);

    cp0_sdl_discard_pending_keyboard_events();
    int remaining = 0;
    while (SDL_PollEvent(&event)) {
        CHECK((event.type == SDL_WINDOWEVENT || event.type == SDL_QUIT));
        ++remaining;
    }
    CHECK(remaining == 2);

    // A press discarded while paused must swallow its later release, repeats
    // and text input; a fresh press/release pair works normally afterwards.
    cp0_sdl_keyboard_discard_state_t state = {{0}, 0};
    event = SDL_Event{};
    event.type = SDL_KEYDOWN;
    event.key.windowID = 1;
    event.key.keysym.scancode = SDL_SCANCODE_RETURN;
    REQUIRE(SDL_PushEvent(&event) == 1);
    cp0_sdl_discard_pending_keyboard_events_with_state(&state);
    CHECK(state.discard_release[SDL_SCANCODE_RETURN] == 1);
    event = SDL_Event{};
    event.type = SDL_TEXTINPUT;
    event.text.windowID = 1;
    event.text.text[0] = 'x';
    CHECK(cp0_sdl_keyboard_event_discarded(&state, &event) == 1);
    CHECK(state.swallow_text == 0);

    event = SDL_Event{};
    event.type = SDL_KEYDOWN;
    event.key.repeat = SDL_TRUE;
    event.key.keysym.scancode = SDL_SCANCODE_RETURN;
    CHECK(cp0_sdl_keyboard_event_discarded(&state, &event) == 1);
    event = SDL_Event{};
    event.type = SDL_TEXTINPUT;
    event.text.windowID = 1;
    event.text.text[0] = 'x';
    CHECK(cp0_sdl_keyboard_event_discarded(&state, &event) == 1);
    event = SDL_Event{};
    event.type = SDL_KEYUP;
    event.key.windowID = 1;
    event.key.keysym.scancode = SDL_SCANCODE_RETURN;
    REQUIRE(SDL_PushEvent(&event) == 1);
    while (SDL_PollEvent(&event)) {
        CHECK(cp0_sdl_keyboard_event_discarded(&state, &event) == 1);
    }

    event = SDL_Event{};
    event.type = SDL_KEYDOWN;
    event.key.windowID = 1;
    event.key.keysym.scancode = SDL_SCANCODE_RETURN;
    CHECK(cp0_sdl_keyboard_event_discarded(&state, &event) == 0);
    event.type = SDL_KEYUP;
    CHECK(cp0_sdl_keyboard_event_discarded(&state, &event) == 0);

    // A discarded press/release pair wholly inside pause leaves no stale release.
    event = SDL_Event{};
    event.type = SDL_KEYDOWN;
    event.key.windowID = 1;
    event.key.keysym.scancode = SDL_SCANCODE_ESCAPE;
    REQUIRE(SDL_PushEvent(&event) == 1);
    event.type = SDL_KEYUP;
    REQUIRE(SDL_PushEvent(&event) == 1);
    cp0_sdl_discard_pending_keyboard_events_with_state(&state);
    CHECK(state.discard_release[SDL_SCANCODE_ESCAPE] == 0);

    SDL_Quit();
    std::puts("test_sdl_keyboard_discard: ok");
}
