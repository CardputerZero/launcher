/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <SDL.h>

typedef struct {
    unsigned char discard_release[SDL_NUM_SCANCODES];
    unsigned char swallow_text;
} cp0_sdl_keyboard_discard_state_t;

static cp0_sdl_keyboard_discard_state_t cp0_sdl_keyboard_discard_state = {{0}, 0};

static inline void cp0_sdl_keyboard_note_discarded_event(
    cp0_sdl_keyboard_discard_state_t *state, const SDL_Event *event)
{
    if (state == NULL || event == NULL) return;
    if (event->type == SDL_KEYDOWN) {
        const int scancode = event->key.keysym.scancode;
        if (scancode >= 0 && scancode < SDL_NUM_SCANCODES) {
            state->discard_release[scancode] = 1;
            state->swallow_text = 1;
        }
    } else if (event->type == SDL_KEYUP) {
        const int scancode = event->key.keysym.scancode;
        if (scancode >= 0 && scancode < SDL_NUM_SCANCODES) {
            state->discard_release[scancode] = 0;
            state->swallow_text = 0;
            for (int i = 0; i < SDL_NUM_SCANCODES; ++i) {
                if (state->discard_release[i]) {
                    state->swallow_text = 1;
                    break;
                }
            }
        }
    }
}

static inline int cp0_sdl_keyboard_event_discarded(
    cp0_sdl_keyboard_discard_state_t *state, const SDL_Event *event)
{
    if (state == NULL || event == NULL) return 0;
    if (event->type == SDL_KEYDOWN) {
        const int scancode = event->key.keysym.scancode;
        if (scancode < 0 || scancode >= SDL_NUM_SCANCODES) return 0;
        if (state->discard_release[scancode]) {
            if (event->key.repeat) {
                state->swallow_text = 1;
                return 1;
            }
            state->discard_release[scancode] = 0;
        }
        state->swallow_text = 0;
        return 0;
    }
    if (event->type == SDL_KEYUP) {
        const int scancode = event->key.keysym.scancode;
        if (scancode >= 0 && scancode < SDL_NUM_SCANCODES &&
            state->discard_release[scancode]) {
            state->discard_release[scancode] = 0;
            state->swallow_text = 0;
            return 1;
        }
        return 0;
    }
    if (event->type == SDL_TEXTINPUT) {
        if (state->swallow_text) {
            state->swallow_text = 0;
            return 1;
        }
        return 0;
    }
    return 0;
}

static inline void cp0_sdl_discard_pending_keyboard_events_with_state(
    cp0_sdl_keyboard_discard_state_t *state)
{
    SDL_PumpEvents();
    SDL_Event event;
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_KEYDOWN, SDL_TEXTINPUT) > 0) {
        cp0_sdl_keyboard_note_discarded_event(state, &event);
    }
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_MOUSEMOTION, SDL_MOUSEWHEEL) > 0) {
    }
}

static inline void cp0_sdl_discard_pending_keyboard_events(void)
{
    cp0_sdl_discard_pending_keyboard_events_with_state(&cp0_sdl_keyboard_discard_state);
}
