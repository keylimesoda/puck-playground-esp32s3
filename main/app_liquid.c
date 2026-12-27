#include "apps.h"
#include "gfx.h"

#include <math.h>
#include <string.h>
#include "esp_heap_caps.h"

// 2D Position-Based Fluid (PBD) rendered as glowing glossy metaballs at half-res (233x233 -> 466x466)
#define NUM_FLUID 150
#define HALF_W 233
#define HALF_H 233
#define HALF_CX 116
#define HALF_CY 116
#define FLUID_R 110.0f

#define GRID_N 16
#define CELL_SZ (233.0f / GRID_N)
#define INTERACT_R 15.5f
#define KERNEL_R 9

typedef struct {
    float x, y, px, py, vx, vy;
} fpart_t;

static fpart_t s_p[NUM_FLUID];
static uint8_t *s_field; // HALF_W * HALF_H density field
static uint8_t s_kernel[(2 * KERNEL_R + 1) * (2 * KERNEL_R + 1)];
static uint16_t s_lut[4][256];
static int s_palette = 0;

// Spatial hash grid
static int16_t s_head[GRID_N * GRID_N];
static int16_t s_next[NUM_FLUID];
static float s_prev_tx = 0, s_prev_ty = 0;
static bool s_was_touch = false;

static void build_palettes(void) {
    for (int v = 0; v < 256; v++) {
        float t = v / 255.0f;
        // 0: Cyber Plasma (black -> deep indigo -> electric cyan -> hot white core)
        if (v < 42) s_lut[0][v] = 0;
        else {
            float u = (v - 42) / 213.0f;
            uint8_t r = (uint8_t)fminf(255.f, powf(u, 2.4f) * 240.f + (u > 0.72f ? (u - 0.72f) * 600.f : 0.f));
            uint8_t g = (uint8_t)fminf(255.f, powf(u, 1.15f) * 245.f);
            uint8_t b = (uint8_t)fminf(255.f, 70.f + u * 185.f);
            s_lut[0][v] = gfx_rgb(r, g, b);
        }
        // 1: Liquid Mercury (black -> steel -> chrome -> bright specular white)
        if (v < 46) s_lut[1][v] = 0;
        else {
            float u = (v - 46) / 209.0f;
            float spec = u > 0.65f ? (u - 0.65f) / 0.35f : 0.0f;
            uint8_t base = (uint8_t)(48.f + u * 155.f + spec * 52.f);
            uint8_t b = (uint8_t)fminf(255.f, base + 18);
            s_lut[1][v] = gfx_rgb(base, base, b);
        }
        // 2: Molten Lava (black -> crimson -> orange -> bright gold)
        if (v < 40) s_lut[2][v] = 0;
        else {
            float u = (v - 40) / 215.0f;
            uint8_t r = (uint8_t)fminf(255.f, 95.f + u * 210.f);
            uint8_t g = (uint8_t)fminf(255.f, powf(u, 1.5f) * 235.f);
            uint8_t b = (uint8_t)fminf(255.f, powf(u, 3.8f) * 210.f);
            s_lut[2][v] = gfx_rgb(r, g, b);
        }
        // 3: Bioluminescent Emerald
        if (v < 42) s_lut[3][v] = 0;
        else {
            float u = (v - 42) / 213.0f;
            uint8_t r = (uint8_t)fminf(255.f, powf(u, 2.8f) * 210.f);
            uint8_t g = (uint8_t)fminf(255.f, 45.f + u * 210.f);
            uint8_t b = (uint8_t)fminf(255.f, 35.f + powf(u, 1.3f) * 195.f);
            s_lut[3][v] = gfx_rgb(r, g, b);
        }
        (void)t;
    }
}

static void liquid_reset(void) {
    for (int i = 0; i < NUM_FLUID; i++) {
        float ang = (float)i * 2.39996f;
        float r = sqrtf((float)i / NUM_FLUID) * 82.0f;
        s_p[i].x = HALF_CX + cosf(ang) * r;
        s_p[i].y = HALF_CY + sinf(ang) * r;
        s_p[i].px = s_p[i].x;
        s_p[i].py = s_p[i].y;
        s_p[i].vx = 0;
        s_p[i].vy = 0;
    }
}

static void liquid_init(void) {
    s_field = heap_caps_calloc(HALF_W * HALF_H, 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_field) s_field = heap_caps_calloc(HALF_W * HALF_H, 1, MALLOC_CAP_SPIRAM);
    int ksz = 2 * KERNEL_R + 1;
    for (int dy = -KERNEL_R; dy <= KERNEL_R; dy++) {
        for (int dx = -KERNEL_R; dx <= KERNEL_R; dx++) {
            float d = sqrtf((float)(dx * dx + dy * dy)) / (float)KERNEL_R;
            float w = (d < 1.0f) ? (1.0f - d * d) : 0.0f;
            s_kernel[(dy + KERNEL_R) * ksz + (dx + KERNEL_R)] = (uint8_t)(w * w * 135.0f);
        }
    }
    build_palettes();
    liquid_reset();
}

static void liquid_enter(void) { s_was_touch = false; }

static void liquid_update(const board_input_t *in, const audio_analysis_t *aud, float dt,
                          bool double_tap, bool single_tap) {
    (void)aud;
    (void)single_tap;
    if (dt > 0.035f) dt = 0.035f;

    if (double_tap) {
        s_palette = (s_palette + 1) % 4;
        audio_play_sfx(SFX_CLICK, 1.1f + 0.12f * s_palette, 0.55f);
    }

    float gx = in->imu_ok ? in->ax * 480.0f : 0.0f;
    float gy = in->imu_ok ? in->ay * 480.0f : 260.0f;
    float swirl = in->imu_ok ? in->gz * 0.28f : 0.0f;

    float tx = in->x * 0.5f, ty = in->y * 0.5f;
    float tvx = 0, tvy = 0;
    if (in->touching && s_was_touch && dt > 0.001f) {
        tvx = (tx - s_prev_tx) / dt;
        tvy = (ty - s_prev_ty) / dt;
        if (tvx > 450.f) tvx = 450.f; else if (tvx < -450.f) tvx = -450.f;
        if (tvy > 450.f) tvy = 450.f; else if (tvy < -450.f) tvy = -450.f;
    }
    s_prev_tx = tx;
    s_prev_ty = ty;
    s_was_touch = in->touching;

    // 1. Predict positions
    for (int i = 0; i < NUM_FLUID; i++) {
        fpart_t *p = &s_p[i];
        p->px = p->x;
        p->py = p->y;
        float rx = p->x - HALF_CX, ry = p->y - HALF_CY;
        p->vx += (gx - ry * swirl * 0.03f) * dt;
        p->vy += (gy + rx * swirl * 0.03f) * dt;
        if (in->touching) {
            float dx = p->x - tx, dy = p->y - ty;
            float d2 = dx * dx + dy * dy;
            if (d2 < 24.0f * 24.0f && d2 > 0.05f) {
                float d = sqrtf(d2);
                float f = (1.0f - d / 24.0f);
                p->vx += (dx / d) * f * 240.0f + tvx * f * 0.45f;
                p->vy += (dy / d) * f * 240.0f + tvy * f * 0.45f;
            }
        }
        p->vx *= 0.992f;
        p->vy *= 0.992f;
        p->x += p->vx * dt;
        p->y += p->vy * dt;
    }

    // 2. Build spatial hash
    memset(s_head, -1, sizeof(s_head));
    for (int i = 0; i < NUM_FLUID; i++) {
        int cx = (int)(s_p[i].x / CELL_SZ);
        int cy = (int)(s_p[i].y / CELL_SZ);
        if (cx < 0) cx = 0; else if (cx >= GRID_N) cx = GRID_N - 1;
        if (cy < 0) cy = 0; else if (cy >= GRID_N) cy = GRID_N - 1;
        int cell = cy * GRID_N + cx;
        s_next[i] = s_head[cell];
        s_head[cell] = (int16_t)i;
    }

    // 3. Double-density relaxation (2 iterations: fast, incompressible, cohesive)
    const float h = INTERACT_R;
    const float inv_h = 1.0f / h;
    const float h2 = h * h;
    for (int iter = 0; iter < 2; iter++) {
        for (int i = 0; i < NUM_FLUID; i++) {
            float xi = s_p[i].x, yi = s_p[i].y;
            int gcx = (int)(xi / CELL_SZ);
            int gcy = (int)(yi / CELL_SZ);
            if (gcx < 0) gcx = 0; else if (gcx >= GRID_N) gcx = GRID_N - 1;
            if (gcy < 0) gcy = 0; else if (gcy >= GRID_N) gcy = GRID_N - 1;

            float rho = 0.0f, rho_near = 0.0f;
            int nb_idx[32];
            float nb_q[32], nb_dx[32], nb_dy[32];
            int ncnt = 0;

            for (int oy = -1; oy <= 1; oy++) {
                int cy = gcy + oy;
                if ((unsigned)cy >= GRID_N) continue;
                for (int ox = -1; ox <= 1; ox++) {
                    int cx = gcx + ox;
                    if ((unsigned)cx >= GRID_N) continue;
                    for (int j = s_head[cy * GRID_N + cx]; j >= 0; j = s_next[j]) {
                        if (j == i) continue;
                        float dx = s_p[j].x - xi;
                        float dy = s_p[j].y - yi;
                        float d2 = dx * dx + dy * dy;
                        if (d2 >= h2 || d2 < 0.0004f) continue;
                        float d = sqrtf(d2);
                        float q = 1.0f - d * inv_h;
                        rho += q * q;
                        rho_near += q * q * q;
                        if (ncnt < 32) {
                            nb_idx[ncnt] = j;
                            nb_q[ncnt] = q;
                            nb_dx[ncnt] = dx / d;
                            nb_dy[ncnt] = dy / d;
                            ncnt++;
                        }
                    }
                }
            }

            float press = 0.22f * (rho - 2.6f);
            float press_near = 0.42f * rho_near;
            float disp_x = 0.0f, disp_y = 0.0f;
            for (int k = 0; k < ncnt; k++) {
                float q = nb_q[k];
                float D = (press * q + press_near * q * q);
                float dpx = nb_dx[k] * D * 0.5f;
                float dpy = nb_dy[k] * D * 0.5f;
                s_p[nb_idx[k]].x += dpx;
                s_p[nb_idx[k]].y += dpy;
                disp_x -= dpx;
                disp_y -= dpy;
            }
            s_p[i].x += disp_x;
            s_p[i].y += disp_y;
        }

        // Constrain to circular bowl
        for (int i = 0; i < NUM_FLUID; i++) {
            float rx = s_p[i].x - HALF_CX, ry = s_p[i].y - HALF_CY;
            float d2 = rx * rx + ry * ry;
            if (d2 > FLUID_R * FLUID_R) {
                float d = sqrtf(d2);
                s_p[i].x = HALF_CX + rx * (FLUID_R / d);
                s_p[i].y = HALF_CY + ry * (FLUID_R / d);
            }
        }
    }

    // 4. Derive velocities from position deltas
    float inv_dt = 1.0f / dt;
    for (int i = 0; i < NUM_FLUID; i++) {
        s_p[i].vx = (s_p[i].x - s_p[i].px) * inv_dt;
        s_p[i].vy = (s_p[i].y - s_p[i].py) * inv_dt;
        // Clamp velocity for stability
        float sp2 = s_p[i].vx * s_p[i].vx + s_p[i].vy * s_p[i].vy;
        if (sp2 > 520.f * 520.f) {
            float sc = 520.f / sqrtf(sp2);
            s_p[i].vx *= sc;
            s_p[i].vy *= sc;
        }
    }
}

static void liquid_render(uint16_t *fb) {
    if (!s_field) { gfx_clear(fb, 0); return; }
    memset(s_field, 0, HALF_W * HALF_H);

    // Splat smooth metaball kernels into 233x233 field
    const int ksz = 2 * KERNEL_R + 1;
    for (int i = 0; i < NUM_FLUID; i++) {
        int px = (int)s_p[i].x;
        int py = (int)s_p[i].y;
        int y0 = py - KERNEL_R; if (y0 < 0) y0 = 0;
        int y1 = py + KERNEL_R; if (y1 >= HALF_H) y1 = HALF_H - 1;
        int x0 = px - KERNEL_R; if (x0 < 0) x0 = 0;
        int x1 = px + KERNEL_R; if (x1 >= HALF_W) x1 = HALF_W - 1;
        for (int y = y0; y <= y1; y++) {
            uint8_t *dst = s_field + y * HALF_W;
            const uint8_t *krow = s_kernel + (y - py + KERNEL_R) * ksz + (KERNEL_R - px);
            for (int x = x0; x <= x1; x++) {
                int v = dst[x] + krow[x];
                dst[x] = (uint8_t)(v > 255 ? 255 : v);
            }
        }
    }

    // Color-map and upscale 2x into 466x466 framebuffer
    const uint16_t *lut = s_lut[s_palette];
    for (int hy = 0; hy < HALF_H; hy++) {
        const uint8_t *src = s_field + hy * HALF_W;
        uint16_t *r0 = fb + (hy * 2) * LCD_W;
        uint16_t *r1 = r0 + LCD_W;
        for (int hx = 0; hx < HALF_W; hx++) {
            uint16_t c = lut[src[hx]];
            int dx = hx * 2;
            r0[dx] = c; r0[dx + 1] = c;
            r1[dx] = c; r1[dx + 1] = c;
        }
    }

    // Crisp subtle glass bezel ring
    gfx_draw_ring(fb, LCD_CX, LCD_CY, 226, 230, gfx_rgb(35, 45, 62));
}

const playground_app_t app_liquid = {
    .name = "LIQUID",
    .subtitle = "TILT + SWIRL + 2X TAP PALETTE",
    .mute_sfx = false,
    .init = liquid_init,
    .enter = liquid_enter,
    .update = liquid_update,
    .render = liquid_render,
};
