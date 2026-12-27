#include "apps.h"
#include "gfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"

#define NUM_MARBLES 22
#define ARENA_R 224.0f
#define MAX_MR 24

typedef struct {
    float x, y, vx, vy;
    float r, mass, inv_mass;
    uint8_t cr, cg, cb;
    uint16_t *sprite; // pre-baked (2r+1)x(2r+1), 0 = transparent
    int sp_sz;
} marble_t;

static marble_t s_m[NUM_MARBLES];
static float s_shock_t = 0.0f;
static float s_shock_x = LCD_CX, s_shock_y = LCD_CY;
static float s_sfx_cd = 0.0f;
static float s_prev_tx = 0, s_prev_ty = 0;
static bool s_was_touch = false;

static const uint8_t kPalette[][3] = {
    {255,  72,  98}, // Ruby
    { 56, 182, 255}, // Sapphire
    { 52, 232, 158}, // Emerald
    {255, 204,  51}, // Gold
    {196, 108, 255}, // Amethyst
    {255, 128,  52}, // Amber
    {218, 232, 245}, // Chrome
    { 64, 240, 235}, // Aqua
    {255,  96, 196}, // Rose
};

static void bake_marble_sprite(marble_t *m) {
    int r = (int)m->r;
    int sz = 2 * r + 1;
    m->sp_sz = sz;
    m->sprite = heap_caps_calloc(sz * sz, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    if (!m->sprite) return;
    float inv_r = 1.0f / (float)r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            float d2 = (float)(dx * dx + dy * dy);
            if (d2 > (float)(r * r)) continue;
            float nx = dx * inv_r;
            float ny = dy * inv_r;
            float nz = sqrtf(fmaxf(0.0f, 1.0f - nx * nx - ny * ny));
            float diff = -0.38f * nx - 0.44f * ny + 0.81f * nz;
            if (diff < 0.12f) diff = 0.12f;
            float rim = (1.0f - nz) * (0.20f + 0.45f * fmaxf(0.0f, nx + ny));
            float lum = diff + rim * 0.55f;
            float sx = nx + 0.36f, sy = ny + 0.38f;
            float s2 = sx * sx + sy * sy;
            float spec = (s2 < 0.13f) ? (1.0f - s2 / 0.13f) : 0.0f;
            spec = spec * spec * 0.95f;
            int rr = (int)(m->cr * lum + 255.0f * spec);
            int gg = (int)(m->cg * lum + 255.0f * spec);
            int bb = (int)(m->cb * lum + 255.0f * spec);
            if (rr > 255) rr = 255;
            if (gg > 255) gg = 255;
            if (bb > 255) bb = 255;
            uint16_t c = gfx_rgb((uint8_t)rr, (uint8_t)gg, (uint8_t)bb);
            if (c == 0) c = gfx_rgb(4, 4, 4);
            m->sprite[(dy + r) * sz + (dx + r)] = c;
        }
    }
}

static void marbles_reset(void) {
    for (int i = 0; i < NUM_MARBLES; i++) {
        float ang = (float)i * 2.39996f; // golden angle
        float dist = 28.0f + sqrtf((float)i / NUM_MARBLES) * 145.0f;
        s_m[i].x = LCD_CX + cosf(ang) * dist;
        s_m[i].y = LCD_CY + sinf(ang) * dist;
        s_m[i].vx = ((i % 3) - 1) * 40.0f;
        s_m[i].vy = (((i + 1) % 3) - 1) * 40.0f;
    }
}

static void marbles_init(void) {
    const int n_pal = (int)(sizeof(kPalette) / sizeof(kPalette[0]));
    for (int i = 0; i < NUM_MARBLES; i++) {
        int r = (i < 4) ? 22 : (i < 12) ? 17 : 13;
        s_m[i].r = (float)r;
        s_m[i].mass = (float)(r * r);
        s_m[i].inv_mass = 1.0f / s_m[i].mass;
        s_m[i].cr = kPalette[i % n_pal][0];
        s_m[i].cg = kPalette[i % n_pal][1];
        s_m[i].cb = kPalette[i % n_pal][2];
        bake_marble_sprite(&s_m[i]);
    }
    marbles_reset();
}

static void marbles_enter(void) {
    s_shock_t = 0.0f;
    s_was_touch = false;
}

static void marbles_update(const board_input_t *in, const audio_analysis_t *aud, float dt,
                           bool double_tap, bool single_tap) {
    (void)aud;
    (void)single_tap;
    if (dt > 0.05f) dt = 0.05f;
    if (s_sfx_cd > 0.0f) s_sfx_cd -= dt;
    if (s_shock_t > 0.0f) s_shock_t -= dt;

    float gx = in->imu_ok ? in->ax * 1350.0f : 0.0f;
    float gy = in->imu_ok ? in->ay * 1350.0f : 650.0f;
    float swirl = in->imu_ok ? in->gz * 0.6f : 0.0f;

    if (double_tap) {
        s_shock_x = in->touching ? (float)in->x : (float)LCD_CX;
        s_shock_y = in->touching ? (float)in->y : (float)LCD_CY;
        s_shock_t = 0.35f;
        for (int i = 0; i < NUM_MARBLES; i++) {
            float dx = s_m[i].x - s_shock_x;
            float dy = s_m[i].y - s_shock_y;
            float d = sqrtf(dx * dx + dy * dy) + 1.0f;
            float kick = 650.0f / (0.35f + d * 0.008f);
            s_m[i].vx += (dx / d) * kick;
            s_m[i].vy += (dy / d) * kick;
        }
        audio_play_sfx(SFX_BUMPER, 1.15f, 0.7f);
    }

    float fvx = 0, fvy = 0;
    if (in->touching && s_was_touch && dt > 0.001f) {
        fvx = ((float)in->x - s_prev_tx) / dt;
        fvy = ((float)in->y - s_prev_ty) / dt;
        if (fvx > 1200.f) fvx = 1200.f; else if (fvx < -1200.f) fvx = -1200.f;
        if (fvy > 1200.f) fvy = 1200.f; else if (fvy < -1200.f) fvy = -1200.f;
    }
    s_prev_tx = (float)in->x;
    s_prev_ty = (float)in->y;
    s_was_touch = in->touching;

    const int sub = 4;
    const float sdt = dt / (float)sub;
    float loudest_hit = 0.0f;
    float loudest_pitch = 1.0f;
    bool wall_hit = false;

    for (int s = 0; s < sub; s++) {
        for (int i = 0; i < NUM_MARBLES; i++) {
            marble_t *m = &s_m[i];
            float rx = m->x - LCD_CX, ry = m->y - LCD_CY;
            m->vx += (gx - ry * swirl * 0.02f) * sdt;
            m->vy += (gy + rx * swirl * 0.02f) * sdt;

            // Touch interaction: glowing finger repulsor / flinger
            if (in->touching) {
                float dx = m->x - (float)in->x;
                float dy = m->y - (float)in->y;
                float d2 = dx * dx + dy * dy;
                float min_d = m->r + 28.0f;
                if (d2 < min_d * min_d && d2 > 0.1f) {
                    float d = sqrtf(d2);
                    float nx = dx / d, ny = dy / d;
                    float pen = min_d - d;
                    m->x += nx * pen * 0.8f;
                    m->y += ny * pen * 0.8f;
                    m->vx += nx * 180.0f + fvx * 0.25f;
                    m->vy += ny * 180.0f + fvy * 0.25f;
                }
            }

            m->vx *= 0.9965f;
            m->vy *= 0.9965f;
            m->x += m->vx * sdt;
            m->y += m->vy * sdt;

            // Circular arena rim collision
            rx = m->x - LCD_CX;
            ry = m->y - LCD_CY;
            float dist = sqrtf(rx * rx + ry * ry);
            float lim = ARENA_R - m->r;
            if (dist > lim && dist > 0.01f) {
                float nx = rx / dist, ny = ry / dist;
                m->x = LCD_CX + nx * lim;
                m->y = LCD_CY + ny * lim;
                float vn = m->vx * nx + m->vy * ny;
                if (vn > 0.0f) {
                    m->vx -= 1.80f * vn * nx;
                    m->vy -= 1.80f * vn * ny;
                    if (vn > loudest_hit) {
                        loudest_hit = vn;
                        loudest_pitch = 17.0f / m->r;
                        wall_hit = true;
                    }
                }
            }
        }

        // Pairwise elastic collisions
        for (int i = 0; i < NUM_MARBLES; i++) {
            for (int j = i + 1; j < NUM_MARBLES; j++) {
                float dx = s_m[j].x - s_m[i].x;
                float dy = s_m[j].y - s_m[i].y;
                float min_d = s_m[i].r + s_m[j].r;
                float d2 = dx * dx + dy * dy;
                if (d2 >= min_d * min_d || d2 < 0.001f) continue;
                float d = sqrtf(d2);
                float nx = dx / d, ny = dy / d;
                float overlap = min_d - d;
                float tot_inv = s_m[i].inv_mass + s_m[j].inv_mass;
                s_m[i].x -= nx * overlap * (s_m[i].inv_mass / tot_inv);
                s_m[i].y -= ny * overlap * (s_m[i].inv_mass / tot_inv);
                s_m[j].x += nx * overlap * (s_m[j].inv_mass / tot_inv);
                s_m[j].y += ny * overlap * (s_m[j].inv_mass / tot_inv);

                float rvx = s_m[j].vx - s_m[i].vx;
                float rvy = s_m[j].vy - s_m[i].vy;
                float vn = rvx * nx + rvy * ny;
                if (vn < 0.0f) {
                    float imp = -(1.85f * vn) / tot_inv;
                    s_m[i].vx -= imp * s_m[i].inv_mass * nx;
                    s_m[i].vy -= imp * s_m[i].inv_mass * ny;
                    s_m[j].vx += imp * s_m[j].inv_mass * nx;
                    s_m[j].vy += imp * s_m[j].inv_mass * ny;
                    float spd = -vn;
                    if (spd > loudest_hit) {
                        loudest_hit = spd;
                        loudest_pitch = 32.0f / (s_m[i].r + s_m[j].r);
                        wall_hit = false;
                    }
                }
            }
        }
    }

    if (loudest_hit > 135.0f && s_sfx_cd <= 0.0f) {
        float gain = fminf(0.75f, (loudest_hit - 110.0f) / 520.0f);
        audio_play_sfx(wall_hit ? SFX_WALL : SFX_CLACK, loudest_pitch, gain);
        s_sfx_cd = 0.045f;
    }
}

static void marbles_render(uint16_t *fb) {
    gfx_clear(fb, 0);
    // Subtle dark sapphire rim ring
    gfx_draw_ring(fb, LCD_CX, LCD_CY, 224, 229, gfx_rgb(28, 36, 52));
    gfx_draw_circle(fb, LCD_CX, LCD_CY, 224, gfx_rgb(60, 78, 110));

    // Shockwave ring
    if (s_shock_t > 0.0f) {
        float p = 1.0f - (s_shock_t / 0.35f);
        int sr = (int)(16 + p * 195);
        uint8_t b = (uint8_t)((1.0f - p) * 200);
        gfx_draw_circle(fb, (int)s_shock_x, (int)s_shock_y, sr, gfx_rgb(b / 2, b, b));
    }

    // Blit pre-baked glossy marble sprites
    for (int i = 0; i < NUM_MARBLES; i++) {
        marble_t *m = &s_m[i];
        int r = (int)m->r;
        int cx = (int)m->x, cy = (int)m->y;
        if (!m->sprite) {
            gfx_fill_circle(fb, cx, cy, r, gfx_rgb(m->cr, m->cg, m->cb));
            continue;
        }
        int sz = m->sp_sz;
        int x0 = cx - r, y0 = cy - r;
        int sy0 = y0 < 0 ? -y0 : 0;
        int sy1 = (y0 + sz > LCD_H) ? (LCD_H - y0) : sz;
        int sx0 = x0 < 0 ? -x0 : 0;
        int sx1 = (x0 + sz > LCD_W) ? (LCD_W - x0) : sz;
        for (int sy = sy0; sy < sy1; sy++) {
            const uint16_t *src = m->sprite + sy * sz;
            uint16_t *dst = fb + (y0 + sy) * LCD_W + x0;
            for (int sx = sx0; sx < sx1; sx++) {
                uint16_t px = src[sx];
                if (px) dst[sx] = px;
            }
        }
    }

    if (s_was_touch) {
        gfx_draw_circle(fb, (int)s_prev_tx, (int)s_prev_ty, 26, gfx_rgb(90, 220, 255));
        gfx_draw_circle(fb, (int)s_prev_tx, (int)s_prev_ty, 24, gfx_rgb(40, 120, 160));
    }
}

const playground_app_t app_marbles = {
    .name = "MARBLES",
    .subtitle = "TILT + TOUCH + 2X TAP BURST",
    .mute_sfx = false,
    .init = marbles_init,
    .enter = marbles_enter,
    .update = marbles_update,
    .render = marbles_render,
};
