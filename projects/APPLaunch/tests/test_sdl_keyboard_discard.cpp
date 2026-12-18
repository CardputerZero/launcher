/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_sdl_keyboard_events.h"

#include <cassert>
#include <cstdio>

int main()
{
    assert(SDL_Init(SDL_INIT_EVENTS) == 0);
    SDL_Event event{};
    event.type = SDL_KEYDOWN;
    event.key.windowID = 1;
    event.key.keysym.scancode = SDL_SCANCODE_RETURN;
    assert(SDL_PushEvent(&event) == 1);
    event.type = SDL_KEYUP;
    assert(SDL_PushEvent(&event) == 1);
    event.type = SDL_TEXTINPUT;
    event.text.windowID = 1;
    event.text.text[0] = 'x';
    assert(SDL_PushEvent(&event) == 1);
    event.type = SDL_WINDOWEVENT;
    event.window.windowID = 1;
    event.window.event = SDL_WINDOWEVENT_CLOSE;
    assert(SDL_PushEvent(&event) == 1);
    event.type = SDL_QUIT;
    assert(SDL_PushEvent(&event) == 1);

    cp0_sdl_discard_pending_keyboard_events();
    int remaining = 0;
    while (SDL_PollEvent(&event)) {
        assert(event.type == SDL_WINDOWEVENT || event.type == SDL_QUIT);
        ++remaining;
    }
    assert(remaining == 2);
    SDL_Quit();
    std::puts("test_sdl_keyboard_discard: ok");
    return 0;
}
