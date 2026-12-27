#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "board.h"
#include "audio.h"

typedef struct {
    const char *name;
    const char *subtitle;
    bool mute_sfx;
    bool no_long_press_calib;
    void (*init)(void);
    void (*enter)(void);
    void (*update)(const board_input_t *in, const audio_analysis_t *aud, float dt, bool double_tap, bool single_tap);
    void (*render)(uint16_t *fb);
    // Optional dirty-rect query for TE-synced partial updates (NULL = full screen).
    // Called only when no toast/launcher overlay is active; return true to push only (x,y,w,h).
    bool (*get_dirty_rect)(int *x, int *y, int *w, int *h);
} playground_app_t;

extern const playground_app_t app_marbles;
extern const playground_app_t app_liquid;
extern const playground_app_t app_sand;
extern const playground_app_t app_labyrinth;
extern const playground_app_t app_madness;
extern const playground_app_t app_visualizer;
extern const playground_app_t app_pinball;
