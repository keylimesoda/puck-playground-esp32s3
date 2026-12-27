#include "apps.h"
#include "gfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"

// 360-degree rotating-gravity Falling Sand on 155x155 circular grid (3x crisp -> 465x465)
#define GW 155
#define GH 155
#define GCX 77
#define GCY 77
#define GR  75

#define MAT_EMPTY 0
#define MAT_SAND  1
#define MAT_WATER 2
#define MAT_EMBER 3

static uint8_t  *s_mat;
static uint16_t *s_col;
static uint8_t  *s_step;
static uint8_t   s_tick = 1;
static int       s_brush = MAT_SAND;
static float     s_hue = 25.0f;
static float     s_sfx_cd = 0.0f;
static uint32_t  s_rng = 0x5A17C0DEu;

static inline uint32_t xorshift(void) {
    uint32_t x = s_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return (s_rng = x);
}

static inline bool in_dish(int x, int y) {
    int dx = x - GCX, dy = y - GCY;
    return (dx * dx + dy * dy) <= (GR * GR);
}

static void sand_fill_preset(void) {
    memset(s_mat, 0, GW * GH);
    memset(s_col, 0, GW * GH * 2);
    // Fill bottom half with layered colorful sand dunes
    for (int y = GCY + 4; y < GH; y++) {
        for (int x = 0; x < GW; x++) {
            if (!in_dish(x, y)) continue;
            if ((xorshift() & 7) == 0) continue;
            int idx = y * GW + x;
            s_mat[idx] = MAT_SAND;
            float h = 20.0f + (float)(y - GCY) * 2.8f + (float)(xorshift() & 15);
            s_col[idx] = gfx_hsv(h, 0.85f, 0.82f + (float)(xorshift() & 15) * 0.011f);
        }
    }
}

static void sand_init(void) {
    s_mat  = heap_caps_calloc(GW * GH, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_step = heap_caps_calloc(GW * GH, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_col  = heap_caps_calloc(GW * GH, 2, MALLOC_CAP_SPIRAM);
    if (!s_mat) s_mat = heap_caps_calloc(GW * GH, 1, MALLOC_CAP_SPIRAM);
    if (!s_step) s_step = heap_caps_calloc(GW * GH, 1, MALLOC_CAP_SPIRAM);
    sand_fill_preset();
}

static void sand_enter(void) {
    s_sfx_cd = 0.0f;
}

static inline bool try_swap(int x0, int y0, int x1, int y1) {
    if (!in_dish(x1, y1)) return false;
    int i0 = y0 * GW + x0, i1 = y1 * GW + x1;
    uint8_t m0 = s_mat[i0], m1 = s_mat[i1];
    if (m1 == MAT_EMPTY || (m0 == MAT_SAND && m1 == MAT_WATER)) {
        s_mat[i1] = m0; s_mat[i0] = m1;
        uint16_t tc = s_col[i1]; s_col[i1] = s_col[i0]; s_col[i0] = tc;
        s_step[i1] = s_tick;
        return true;
    }
    return false;
}

static void sand_update(const board_input_t *in, const audio_analysis_t *aud, float dt,
                        bool double_tap, bool single_tap) {
    (void)aud;
    (void)single_tap;
    if (!s_mat || !s_col || !s_step) return;
    if (s_sfx_cd > 0.0f) s_sfx_cd -= dt;
    s_hue = fmodf(s_hue + dt * 42.0f, 360.0f);

    if (double_tap) {
        s_brush++;
        if (s_brush > MAT_EMBER) {
            s_brush = MAT_SAND;
            sand_fill_preset();
        }
        audio_play_sfx(SFX_CLICK, 1.0f + 0.15f * s_brush, 0.55f);
    }

    // Touch to pour grains
    if (in->touching) {
        int gx = in->x / 3;
        int gy = in->y / 3;
        for (int dy = -5; dy <= 5; dy++) {
            for (int dx = -5; dx <= 5; dx++) {
                if (dx * dx + dy * dy > 25) continue;
                if ((xorshift() & 3) != 0) continue;
                int px = gx + dx, py = gy + dy;
                if (!in_dish(px, py)) continue;
                int idx = py * GW + px;
                if (s_mat[idx] != MAT_EMPTY) continue;
                s_mat[idx] = (uint8_t)s_brush;
                if (s_brush == MAT_SAND) {
                    s_col[idx] = gfx_hsv(s_hue + (float)(xorshift() & 15), 0.88f, 0.78f + (xorshift() & 7) * 0.03f);
                } else if (s_brush == MAT_WATER) {
                    s_col[idx] = gfx_rgb(35 + (xorshift() & 31), 155 + (xorshift() & 63), 255);
                } else {
                    s_col[idx] = gfx_rgb(255, 110 + (xorshift() & 127), 20 + (xorshift() & 31));
                }
            }
        }
        if (s_sfx_cd <= 0.0f) {
            audio_play_sfx(SFX_SAND, 1.0f, 0.25f);
            s_sfx_cd = 0.06f;
        }
    }

    // Determine continuous 360-degree gravity direction from IMU
    float ax = in->imu_ok ? in->ax : 0.0f;
    float ay = in->imu_ok ? in->ay : 1.0f;
    float mag = sqrtf(ax * ax + ay * ay);
    if (mag < 0.08f) { ax = 0.0f; ay = 1.0f; mag = 1.0f; }
    float nx = ax / mag, ny = ay / mag;

    // Hard shake tosses grains!
    if (in->imu_ok && in->shake > 1.25f) {
        for (int k = 0; k < 400; k++) {
            int x = (int)(xorshift() % GW);
            int y = (int)(xorshift() % GH);
            if (!in_dish(x, y)) continue;
            int tx = x + (int)(xorshift() % 11) - 5;
            int ty = y + (int)(xorshift() % 11) - 5;
            if (in_dish(tx, ty) && s_mat[y * GW + x] != MAT_EMPTY && s_mat[ty * GW + tx] == MAT_EMPTY) {
                s_mat[ty * GW + tx] = s_mat[y * GW + x];
                s_col[ty * GW + tx] = s_col[y * GW + x];
                s_mat[y * GW + x] = MAT_EMPTY;
                s_col[y * GW + x] = 0;
            }
        }
    }

    // Run 2 cellular automata steps per frame for crisp responsive flow
    for (int pass = 0; pass < 2; pass++) {
        if (++s_tick == 0) {
            memset(s_step, 0, GW * GH);
            s_tick = 1;
        }
        // Stochastic Bresenham-like primary gravity vector so grains follow exact 360 deg tilt!
        int dx_g = 0, dy_g = 0;
        float r1 = (float)(xorshift() & 255) / 255.0f;
        float r2 = (float)(xorshift() & 255) / 255.0f;
        if (fabsf(nx) > r1 * 0.85f) dx_g = (nx > 0) ? 1 : -1;
        if (fabsf(ny) > r2 * 0.85f) dy_g = (ny > 0) ? 1 : -1;
        if (dx_g == 0 && dy_g == 0) {
            if (fabsf(nx) >= fabsf(ny)) dx_g = (nx >= 0) ? 1 : -1;
            else dy_g = (ny >= 0) ? 1 : -1;
        }
        // Perpendicular (sideways) vector for avalanching / water spreading
        int px_g = -dy_g, py_g = dx_g;

        int x_start = (nx > 0) ? (GW - 1) : 0;
        int x_end   = (nx > 0) ? -1 : GW;
        int x_inc   = (nx > 0) ? -1 : 1;
        int y_start = (ny > 0) ? (GH - 1) : 0;
        int y_end   = (ny > 0) ? -1 : GH;
        int y_inc   = (ny > 0) ? -1 : 1;

        for (int y = y_start; y != y_end; y += y_inc) {
            for (int x = x_start; x != x_end; x += x_inc) {
                int idx = y * GW + x;
                uint8_t m = s_mat[idx];
                if (m == MAT_EMPTY || s_step[idx] == s_tick) continue;

                if (m == MAT_EMBER) {
                    // Embers float opposite gravity and gently flicker out
                    if ((xorshift() & 63) == 0) {
                        s_mat[idx] = MAT_EMPTY; s_col[idx] = 0;
                        continue;
                    }
                    int jx = (int)(xorshift() % 3) - 1;
                    int jy = (int)(xorshift() % 3) - 1;
                    try_swap(x, y, x - dx_g + jx, y - dy_g + jy);
                    continue;
                }

                // 1. Fall along gravity
                if (try_swap(x, y, x + dx_g, y + dy_g)) continue;

                // 2. Slide diagonally
                int dir = (xorshift() & 1) ? 1 : -1;
                int s1x = dx_g + px_g * dir, s1y = dy_g + py_g * dir;
                if (s1x > 1) s1x = 1; else if (s1x < -1) s1x = -1;
                if (s1y > 1) s1y = 1; else if (s1y < -1) s1y = -1;
                if (try_swap(x, y, x + s1x, y + s1y)) continue;

                int s2x = dx_g - px_g * dir, s2y = dy_g - py_g * dir;
                if (s2x > 1) s2x = 1; else if (s2x < -1) s2x = -1;
                if (s2y > 1) s2y = 1; else if (s2y < -1) s2y = -1;
                if (try_swap(x, y, x + s2x, y + s2y)) continue;

                // 3. Water flows sideways freely
                if (m == MAT_WATER) {
                    if (!try_swap(x, y, x + px_g * dir, y + py_g * dir)) {
                        try_swap(x, y, x - px_g * dir, y - py_g * dir);
                    }
                }
            }
        }
    }
}

static void sand_render(uint16_t *fb) {
    gfx_clear(fb, 0);
    if (!s_col) return;
    // Crisp 3x3 upscale into 466x466
    for (int gy = 0; gy < GH; gy++) {
        const uint16_t *src = s_col + gy * GW;
        uint16_t *r0 = fb + (gy * 3) * LCD_W;
        uint16_t *r1 = r0 + LCD_W;
        uint16_t *r2 = r1 + LCD_W;
        for (int gx = 0; gx < GW; gx++) {
            uint16_t c = src[gx];
            if (!c) continue;
            int dx = gx * 3;
            r0[dx] = c; r0[dx + 1] = c; r0[dx + 2] = c;
            r1[dx] = c; r1[dx + 1] = c; r1[dx + 2] = c;
            r2[dx] = c; r2[dx + 1] = c; r2[dx + 2] = c;
        }
    }
    // Brush indicator dot at bottom
    uint16_t rim = (s_brush == MAT_SAND) ? gfx_rgb(255, 190, 70)
                 : (s_brush == MAT_WATER) ? gfx_rgb(60, 190, 255)
                 : gfx_rgb(255, 90, 40);
    gfx_draw_ring(fb, LCD_CX, LCD_CY, 226, 229, rim);
}

const playground_app_t app_sand = {
    .name = "FALLING SAND",
    .subtitle = "TOUCH POUR + 2X TAP MATERIAL",
    .mute_sfx = false,
    .init = sand_init,
    .enter = sand_enter,
    .update = sand_update,
    .render = sand_render,
};
