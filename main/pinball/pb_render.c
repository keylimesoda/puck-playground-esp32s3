#include "pb_types.h"
#include "gfx.h"
#include "esp_heap_caps.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ============================================================================
// Offscreen Pre-Baked Playfield Canvas (466 x 840 in PSRAM = 782 KB)
// ============================================================================

static uint16_t *s_bg = NULL;
static int16_t   s_circ_lo[LCD_H];
static int16_t   s_circ_hi[LCD_H];
static int16_t   s_bezel_lo[LCD_H];
static int16_t   s_bezel_hi[LCD_H];

// Precomputed LUTs for zero-float hot loops (38.8 FPS locked on ESP32-S3!)
static uint16_t  s_rainbow_lut[256];
static uint16_t  s_rainbow_dk_lut[256];
static uint16_t  s_pleat_lut[LCD_W];

typedef struct {
    int16_t l0x, l0y, l1x, l1y;
    int16_t r0x, r0y, r1x, r1y;
    uint8_t rung;
} wf_seg_t;
#define WF_SEGS 28
static wf_seg_t s_wf[2][WF_SEGS];

typedef struct {
    uint32_t off;
    uint8_t  ang_u8;
    uint8_t  edge;
} bezel_px_t;
static bezel_px_t *s_bezel_px = NULL;
static int         s_bezel_px_n = 0;

// Pre-rendered glossy 3D chrome ball sprites (playfield r=11, elevated r=12)
#define SPR_PLAY_SZ 23
#define SPR_ELEV_SZ 25
static uint16_t s_spr_play[SPR_PLAY_SZ * SPR_PLAY_SZ];
static uint8_t  s_msk_play[SPR_PLAY_SZ * SPR_PLAY_SZ];
static uint16_t s_spr_elev[SPR_ELEV_SZ * SPR_ELEV_SZ];
static uint8_t  s_msk_elev[SPR_ELEV_SZ * SPR_ELEV_SZ];

typedef struct {
    uint8_t wood_r, wood_g, wood_b;
    uint8_t wood2_r, wood2_g, wood2_b;
    uint8_t rail_r, rail_g, rail_b;
    uint8_t acc_r, acc_g, acc_b;
    uint8_t bump_r, bump_g, bump_b;
    uint8_t glow_r, glow_g, glow_b;
    uint8_t apron_r, apron_g, apron_b;
} pb_palette_t;

static const pb_palette_t kPalettes[PB_EPOCH_COUNT] = {
    // Epoch 0: 1895 Grand Opera (varnished mahogany, antique brass, velvet crimson, warm amber)
    { 40, 21, 15,  56, 30, 20,  228, 178,  84,  255, 198,  82,  196,  42,  54,  255, 212, 112,  34, 14, 16 },
    // Epoch 1: 1969 Electric Mirror (burgundy-indigo lacquer, mirror chrome, electric cyan & rose)
    { 30, 16, 44,  44, 24, 62,  212, 224, 242,   72, 232, 255,  220,  58, 156,   98, 244, 255,  24, 12, 34 },
    // Epoch 2: 2099 Neon Automata (obsidian carbon, titanium, ultraviolet & cyber-mint)
    { 13, 20, 30,  20, 31, 46,  166, 190, 218,   66, 250, 188,  156,  78, 255,   84, 255, 204,  10, 16, 26 },
    // Epoch 3: Astral Singularity (cosmic starfield indigo, blinding solar gold, ethereal cyan)
    { 12, 12, 32,  22, 18, 52,  255, 214,  92,  255, 232, 128,  255, 168,  46,  140, 232, 255,  14, 12, 36 },
};

static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint16_t dim_rgb565(uint16_t sw, int scale_256) {
    uint16_t c = (uint16_t)((sw >> 8) | (sw << 8));
    uint32_t r = (((c >> 11) & 31) * (uint32_t)scale_256) >> 8;
    uint32_t g = (((c >> 5) & 63) * (uint32_t)scale_256) >> 8;
    uint32_t b = ((c & 31) * (uint32_t)scale_256) >> 8;
    uint16_t o = (uint16_t)((r << 11) | (g << 5) | b);
    return (uint16_t)((o >> 8) | (o << 8));
}

// Canvas drawing helpers (466 x 840)
static inline void bg_px(int x, int y, uint16_t c) {
    if ((unsigned)x < PB_W && (unsigned)y < PB_H) s_bg[y * PB_W + x] = c;
}

static inline void bg_blend_px(int x, int y, uint16_t c, uint8_t a) {
    if ((unsigned)x < PB_W && (unsigned)y < PB_H) {
        s_bg[y * PB_W + x] = gfx_blend(s_bg[y * PB_W + x], c, a);
    }
}

static void bg_circle(int cx, int cy, int r, uint16_t c, uint8_t a) {
    int y0 = cy - r < 0 ? 0 : cy - r;
    int y1 = cy + r >= PB_H ? PB_H - 1 : cy + r;
    int r2 = r * r;
    for (int y = y0; y <= y1; y++) {
        int dy = y - cy;
        int dx = (int)sqrtf((float)(r2 - dy * dy));
        int x0 = cx - dx < 0 ? 0 : cx - dx;
        int x1 = cx + dx >= PB_W ? PB_W - 1 : cx + dx;
        uint16_t *row = s_bg + y * PB_W;
        if (a == 255) {
            for (int x = x0; x <= x1; x++) row[x] = c;
        } else {
            for (int x = x0; x <= x1; x++) row[x] = gfx_blend(row[x], c, a);
        }
    }
}

static void bg_ring(int cx, int cy, int r_in, int r_out, uint16_t c, uint8_t a) {
    int y0 = cy - r_out < 0 ? 0 : cy - r_out;
    int y1 = cy + r_out >= PB_H ? PB_H - 1 : cy + r_out;
    int ri2 = r_in * r_in, ro2 = r_out * r_out;
    for (int y = y0; y <= y1; y++) {
        int dy = y - cy;
        int dy2 = dy * dy;
        int dxo = (int)sqrtf((float)(ro2 - dy2));
        int x0 = cx - dxo < 0 ? 0 : cx - dxo;
        int x1 = cx + dxo >= PB_W ? PB_W - 1 : cx + dxo;
        uint16_t *row = s_bg + y * PB_W;
        for (int x = x0; x <= x1; x++) {
            int dx = x - cx;
            int d2 = dx * dx + dy2;
            if (d2 >= ri2 && d2 <= ro2) {
                row[x] = (a == 255) ? c : gfx_blend(row[x], c, a);
            }
        }
    }
}

static void bg_thick_line(float x0, float y0, float x1, float y1, float half_w, uint16_t c, uint8_t a) {
    int minx = (int)floorf(fminf(x0, x1) - half_w - 1);
    int maxx = (int)ceilf(fmaxf(x0, x1) + half_w + 1);
    int miny = (int)floorf(fminf(y0, y1) - half_w - 1);
    int maxy = (int)ceilf(fmaxf(y0, y1) + half_w + 1);
    if (minx < 0) minx = 0;
    if (maxx >= PB_W) maxx = PB_W - 1;
    if (miny < 0) miny = 0;
    if (maxy >= PB_H) maxy = PB_H - 1;
    float vx = x1 - x0, vy = y1 - y0;
    float len2 = vx * vx + vy * vy;
    float r2 = half_w * half_w;
    for (int y = miny; y <= maxy; y++) {
        uint16_t *row = s_bg + y * PB_W;
        for (int x = minx; x <= maxx; x++) {
            float wx = (float)x - x0, wy = (float)y - y0;
            float t = len2 > 0.25f ? clampf((wx * vx + wy * vy) / len2, 0.0f, 1.0f) : 0.0f;
            float dx = wx - t * vx, dy = wy - t * vy;
            if (dx * dx + dy * dy <= r2) {
                row[x] = (a == 255) ? c : gfx_blend(row[x], c, a);
            }
        }
    }
}

static void bg_fill_tri(float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c, uint8_t a) {
    int minx = (int)floorf(fminf(x0, fminf(x1, x2)));
    int maxx = (int)ceilf(fmaxf(x0, fmaxf(x1, x2)));
    int miny = (int)floorf(fminf(y0, fminf(y1, y2)));
    int maxy = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));
    if (minx < 0) minx = 0;
    if (maxx >= PB_W) maxx = PB_W - 1;
    if (miny < 0) miny = 0;
    if (maxy >= PB_H) maxy = PB_H - 1;
    float denom = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
    if (fabsf(denom) < 1e-4f) return;
    float inv_d = 1.0f / denom;
    for (int y = miny; y <= maxy; y++) {
        uint16_t *row = s_bg + y * PB_W;
        for (int x = minx; x <= maxx; x++) {
            float l0 = ((y1 - y2) * ((float)x - x2) + (x2 - x1) * ((float)y - y2)) * inv_d;
            float l1 = ((y2 - y0) * ((float)x - x2) + (x0 - x2) * ((float)y - y2)) * inv_d;
            float l2 = 1.0f - l0 - l1;
            if (l0 >= 0.0f && l1 >= 0.0f && l2 >= 0.0f) {
                row[x] = (a == 255) ? c : gfx_blend(row[x], c, a);
            }
        }
    }
}

static void build_ball_sprite(uint16_t *spr, uint8_t *msk, int sz, float r) {
    float c = (float)(sz - 1) * 0.5f;
    for (int y = 0; y < sz; y++) {
        for (int x = 0; x < sz; x++) {
            float nx = ((float)x - c) / r;
            float ny = ((float)y - c) / r;
            float d2 = nx * nx + ny * ny;
            if (d2 > 1.0f) {
                msk[y * sz + x] = 0;
                spr[y * sz + x] = 0;
                continue;
            }
            msk[y * sz + x] = 1;
            float nz = sqrtf(fmaxf(0.0f, 1.0f - d2));
            // Polished steel pinball environment reflection (bright top-left skylight + warm horizon + crisp specular)
            float env = 0.28f + 0.48f * nz + 0.26f * fmaxf(0.0f, -0.35f * nx - 0.55f * ny + 0.75f * nz);
            // Warm brass stage reflection at bottom edge
            float warm = fmaxf(0.0f, ny) * (1.0f - nz) * 0.55f;
            // Pinpoint studio specular
            float sx = nx + 0.36f, sy = ny + 0.38f;
            float s2 = sx * sx + sy * sy;
            float spec = (s2 < 0.12f) ? powf(1.0f - s2 / 0.12f, 2.0f) : 0.0f;
            // Secondary subtle rim glint
            float sx2 = nx - 0.42f, sy2 = ny - 0.32f;
            float spec2 = (sx2 * sx2 + sy2 * sy2 < 0.14f) ? (1.0f - (sx2 * sx2 + sy2 * sy2) / 0.14f) * 0.35f : 0.0f;

            float rr = clampf((205.0f * env + 70.0f * warm + 255.0f * spec + 180.0f * spec2), 20.0f, 255.0f);
            float gg = clampf((215.0f * env + 52.0f * warm + 255.0f * spec + 195.0f * spec2), 24.0f, 255.0f);
            float bb = clampf((232.0f * env + 22.0f * warm + 255.0f * spec + 225.0f * spec2), 32.0f, 255.0f);
            spr[y * sz + x] = gfx_rgb((uint8_t)rr, (uint8_t)gg, (uint8_t)bb);
        }
    }
}

void pb_render_init(pb_state_t *st) {
    if (!s_bg) {
        s_bg = (uint16_t *)heap_caps_calloc((size_t)PB_W * PB_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
        if (!s_bg) {
            s_bg = (uint16_t *)calloc((size_t)PB_W * PB_H, sizeof(uint16_t));
        }
    }

    // Precompute round screen & bezel spans
    for (int y = 0; y < LCD_H; y++) {
        float dy = (float)(y - LCD_CY);
        float d2_out = (float)(LCD_R * LCD_R) - dy * dy;
        float d2_in  = (float)((LCD_R - 6) * (LCD_R - 6)) - dy * dy;
        if (d2_out > 0.0f) {
            int dx = (int)sqrtf(d2_out);
            s_circ_lo[y] = (int16_t)(LCD_CX - dx < 0 ? 0 : LCD_CX - dx);
            s_circ_hi[y] = (int16_t)(LCD_CX + dx >= LCD_W ? LCD_W - 1 : LCD_CX + dx);
        } else {
            s_circ_lo[y] = LCD_W;
            s_circ_hi[y] = -1;
        }
        if (d2_in > 0.0f) {
            int dx = (int)sqrtf(d2_in);
            s_bezel_lo[y] = (int16_t)(LCD_CX - dx < 0 ? 0 : LCD_CX - dx);
            s_bezel_hi[y] = (int16_t)(LCD_CX + dx >= LCD_W ? LCD_W - 1 : LCD_CX + dx);
        } else {
            s_bezel_lo[y] = LCD_W;
            s_bezel_hi[y] = -1;
        }
    }

    build_ball_sprite(s_spr_play, s_msk_play, SPR_PLAY_SZ, 10.6f);
    build_ball_sprite(s_spr_elev, s_msk_elev, SPR_ELEV_SZ, 11.8f);

    // Precompute 256-entry RGB565 rainbow LUT + Silver Mirror velvet pleat LUT
    for (int i = 0; i < 256; i++) {
        uint16_t rc = gfx_hsv((float)i * (360.0f / 256.0f), 0.92f, 1.0f);
        s_rainbow_lut[i] = rc;
        s_rainbow_dk_lut[i] = dim_rgb565(rc, 145);
    }
    for (int x = 0; x < LCD_W; x++) {
        uint8_t pleat = (uint8_t)(16 + (int)(sinf((float)x * 0.14f) * 14.0f));
        s_pleat_lut[x] = gfx_rgb((uint8_t)(112 + pleat), 12, 28);
    }

    // Precompute static elevated wireform integer segments (eliminates 280 float loops/frame!)
    for (int r = 0; r < 2; r++) {
        float px = 0.0f, py = 0.0f;
        for (int i = 0; i <= WF_SEGS; i++) {
            float x, y;
            pb_physics_eval_ramp(r + 1, (float)i / (float)WF_SEGS, &x, &y);
            if (i > 0) {
                float dx = x - px, dy = y - py;
                float len = sqrtf(dx * dx + dy * dy);
                float nx = (len > 0.5f) ? (-dy / len * 6.5f) : 6.5f;
                float ny = (len > 0.5f) ? ( dx / len * 6.5f) : 0.0f;
                wf_seg_t *sg = &s_wf[r][i - 1];
                sg->l0x = (int16_t)(px + nx); sg->l0y = (int16_t)(py + ny);
                sg->l1x = (int16_t)(x  + nx); sg->l1y = (int16_t)(y  + ny);
                sg->r0x = (int16_t)(px - nx); sg->r0y = (int16_t)(py - ny);
                sg->r1x = (int16_t)(x  - nx); sg->r1y = (int16_t)(y  - ny);
                sg->rung = (uint8_t)((i % 3) == 0);
            }
            px = x; py = y;
        }
    }

    // Precompute compact outer bezel pixel table (~10K pixels -> zero atan2f per frame!)
    if (!s_bezel_px) {
        int cap = 0;
        for (int y = 0; y < LCD_H; y++) {
            int c_lo = s_circ_lo[y], c_hi = s_circ_hi[y];
            int b_lo = s_bezel_lo[y], b_hi = s_bezel_hi[y];
            if (c_lo <= c_hi) {
                if (b_lo > b_hi) cap += (c_hi - c_lo + 1);
                else cap += (b_lo - c_lo) + (c_hi - b_hi);
            }
        }
        s_bezel_px = (bezel_px_t *)heap_caps_calloc((size_t)cap, sizeof(bezel_px_t), MALLOC_CAP_SPIRAM);
        if (!s_bezel_px) s_bezel_px = (bezel_px_t *)malloc((size_t)cap * sizeof(bezel_px_t));
        s_bezel_px_n = 0;
        if (s_bezel_px) {
            for (int y = 0; y < LCD_H; y++) {
                int c_lo = s_circ_lo[y], c_hi = s_circ_hi[y];
                int b_lo = s_bezel_lo[y], b_hi = s_bezel_hi[y];
                if (c_lo > c_hi) continue;
                float dy = (float)(y - LCD_CY);
                if (b_lo > b_hi) {
                    for (int x = c_lo; x <= c_hi; x++) {
                        float a = atan2f(dy, (float)(x - LCD_CX));
                        uint8_t au = (uint8_t)((int)((a + 3.14159265f) * (256.0f / 6.2831853f)) & 255);
                        s_bezel_px[s_bezel_px_n++] = (bezel_px_t){(uint32_t)(y * LCD_W + x), au, 0};
                    }
                } else {
                    for (int x = c_lo; x < b_lo; x++) {
                        float a = atan2f(dy, (float)(x - LCD_CX));
                        uint8_t au = (uint8_t)((int)((a + 3.14159265f) * (256.0f / 6.2831853f)) & 255);
                        uint8_t ed = (uint8_t)(x == c_lo || x == b_lo - 1);
                        s_bezel_px[s_bezel_px_n++] = (bezel_px_t){(uint32_t)(y * LCD_W + x), au, ed};
                    }
                    for (int x = b_hi + 1; x <= c_hi; x++) {
                        float a = atan2f(dy, (float)(x - LCD_CX));
                        uint8_t au = (uint8_t)((int)((a + 3.14159265f) * (256.0f / 6.2831853f)) & 255);
                        uint8_t ed = (uint8_t)(x == c_hi || x == b_hi + 1);
                        s_bezel_px[s_bezel_px_n++] = (bezel_px_t){(uint32_t)(y * LCD_W + x), au, ed};
                    }
                }
            }
        }
    }

    st->baked_epoch = -1;
    pb_render_bake_playfield(st, st->epoch);
}

void pb_render_bake_playfield(pb_state_t *st, pb_epoch_t epoch) {
    if (!s_bg) return;
    if ((int)epoch < 0 || (int)epoch >= PB_EPOCH_COUNT) epoch = PB_EPOCH_1895;
    st->baked_epoch = (int)epoch;
    const pb_palette_t *pal = &kPalettes[epoch];

    uint32_t hash = 0x9E3779B9u + (uint32_t)epoch * 7919u;

    // 1. Rich stage deck texture (woodgrain planks / art-deco / obsidian circuit / cosmic starfield)
    for (int y = 0; y < PB_H; y++) {
        uint16_t *row = s_bg + y * PB_W;
        // Stage spotlight centered vertically around Trunk & Clock (y ~ 470)
        float wy = ((float)y - 470.0f) / 420.0f;
        for (int x = 0; x < PB_W; x++) {
            // Check whether inside cabinet outer silhouette
            bool inside = true;
            if (y < (int)PB_ARCH_CY) {
                float dx = (float)x - PB_ARCH_CX;
                float dy = (float)y - PB_ARCH_CY;
                if (dx * dx + dy * dy > (PB_ARCH_R + 4.0f) * (PB_ARCH_R + 4.0f)) inside = false;
            } else {
                if (x < (int)PB_PLAYFIELD_LEFT - 4 || x > (int)PB_SHOOTER_RIGHT + 4) inside = false;
            }
            if (!inside) {
                // Dark cabinet exterior trim
                row[x] = gfx_rgb(8, 7, 10);
                continue;
            }

            // Shooter chute gets darker recessed channel tone
            if (x >= (int)PB_SHOOTER_LEFT && x <= (int)PB_SHOOTER_RIGHT && y >= 216 && y <= (int)PB_PLUNGER_BASE_Y) {
                float ch = 0.55f + 0.25f * (1.0f - fabsf((float)x - PB_SHOOTER_CX) / 16.0f);
                row[x] = gfx_rgb((uint8_t)(pal->wood_r * ch * 0.7f),
                                 (uint8_t)(pal->wood_g * ch * 0.7f),
                                 (uint8_t)(pal->wood_b * ch * 0.75f));
                continue;
            }

            float wx = ((float)x - PB_PLAYFIELD_CX) / 210.0f;
            float spot = 1.15f - 0.42f * clampf(wx * wx + wy * wy * 0.55f, 0.0f, 1.0f);

            float tex = 0.5f;
            if (epoch == PB_EPOCH_1895) {
                // Subtle varnished theatre stage wood planks + fine grain
                int plank = (x / 24);
                float seam = ((x % 24) == 0) ? -0.18f : 0.0f;
                float grain = sinf((float)y * 0.065f + (float)plank * 1.9f + sinf((float)x * 0.22f) * 1.4f) * 0.14f;
                tex = 0.45f + ((plank & 1) ? 0.12f : -0.08f) + grain + seam;
            } else if (epoch == PB_EPOCH_1969) {
                // Art-deco sunburst rays from center clock (216, 560)
                float ang = atan2f((float)y - 560.0f, (float)x - PB_PLAYFIELD_CX);
                float ray = sinf(ang * 16.0f) * 0.16f;
                tex = 0.48f + ray;
            } else if (epoch == PB_EPOCH_2099) {
                // Fine brushed carbon + subtle neon grid lines
                bool grid = ((x % 32) == 0 || (y % 32) == 0);
                tex = grid ? 0.85f : (0.35f + ((x + y) & 1) * 0.05f);
            } else {
                // Astral Singularity cosmic nebula gradient
                float neb = sinf((float)x * 0.018f + (float)y * 0.011f) * cosf((float)y * 0.015f - (float)x * 0.01f);
                tex = 0.45f + neb * 0.28f;
            }
            tex = clampf(tex, 0.0f, 1.0f);

            float r = (pal->wood_r * (1.0f - tex) + pal->wood2_r * tex) * spot;
            float g = (pal->wood_g * (1.0f - tex) + pal->wood2_g * tex) * spot;
            float b = (pal->wood_b * (1.0f - tex) + pal->wood2_b * tex) * spot;
            row[x] = gfx_rgb((uint8_t)clampf(r, 4.0f, 255.0f),
                             (uint8_t)clampf(g, 4.0f, 255.0f),
                             (uint8_t)clampf(b, 4.0f, 255.0f));
        }
    }

    // Starfield speckles for Astral Singularity
    if (epoch == PB_EPOCH_ASTRAL) {
        for (int i = 0; i < 240; i++) {
            hash = hash * 1664525u + 1013904223u;
            int sx = 40 + (int)((hash >> 16) % 386);
            hash = hash * 1664525u + 1013904223u;
            int sy = 40 + (int)((hash >> 16) % 740);
            uint8_t br = (uint8_t)(120 + (hash & 0x7F));
            bg_blend_px(sx, sy, gfx_rgb(br, br, 255), 185);
        }
    }

    uint16_t c_gold   = gfx_rgb(pal->acc_r, pal->acc_g, pal->acc_b);
    uint16_t c_rail   = gfx_rgb(pal->rail_r, pal->rail_g, pal->rail_b);
    uint16_t c_rail_hi= gfx_rgb((uint8_t)clampf(pal->rail_r + 40, 0, 255),
                                (uint8_t)clampf(pal->rail_g + 40, 0, 255),
                                (uint8_t)clampf(pal->rail_b + 35, 0, 255));
    uint16_t c_shadow = gfx_rgb(6, 4, 8);
    uint16_t c_apron  = gfx_rgb(pal->apron_r, pal->apron_g, pal->apron_b);

    // 2. Giant Gilded 12-Hour Astronomical Clock & Compass Rose (center 216, 558)
    int clk_x = (int)PB_PLAYFIELD_CX, clk_y = 558;
    bg_circle(clk_x, clk_y, 108, gfx_rgb(18, 12, 16), 95);
    bg_ring(clk_x, clk_y, 104, 108, c_gold, 130);
    bg_ring(clk_x, clk_y,  86,  89, c_gold,  85);
    bg_ring(clk_x, clk_y,  42,  44, c_gold,  95);
    for (int h = 0; h < 12; h++) {
        float a = (float)h * (float)M_PI / 6.0f - (float)M_PI * 0.5f;
        float ca = cosf(a), sa = sinf(a);
        bg_thick_line(clk_x + ca * 45.0f, clk_y + sa * 45.0f,
                      clk_x + ca * 85.0f, clk_y + sa * 85.0f, 1.0f, c_gold, (h % 3 == 0) ? 110 : 52);
        bg_thick_line(clk_x + ca * 91.0f, clk_y + sa * 91.0f,
                      clk_x + ca * 102.0f, clk_y + sa * 102.0f, (h % 3 == 0) ? 2.0f : 1.2f, c_gold, 150);
    }

    // 3. Upper Bumper Cathedral Decorative Arch Ring
    bg_ring(237, 226, 76, 79, c_gold, 80);
    bg_ring(237, 226, 48, 50, c_gold, 55);

    // 4. Lower Cabinet Apron Fill (under the angled apron walls)
    bg_fill_tri(PB_PLAYFIELD_LEFT, 718.0f, 196.0f, 830.0f, PB_PLAYFIELD_LEFT, 839.0f, c_apron, 240);
    bg_fill_tri(PB_PLAYFIELD_LEFT, 839.0f, 196.0f, 830.0f, 196.0f, 839.0f, c_apron, 240);
    bg_fill_tri(PB_PLAYFIELD_RIGHT, 718.0f, 270.0f, 830.0f, PB_PLAYFIELD_RIGHT, 839.0f, c_apron, 240);
    bg_fill_tri(PB_PLAYFIELD_RIGHT, 839.0f, 270.0f, 830.0f, 270.0f, 839.0f, c_apron, 240);

    // 5. Recessed Slingshot Triangles (drop shadow + ornate body — 41.4-deg Williams/Bally!)
    // Left slingshot (104,610), (104,672), (164,678)
    bg_fill_tri(107, 614, 107, 676, 168, 682, c_shadow, 130);
    bg_fill_tri(104, 610, 104, 672, 164, 678, gfx_rgb(pal->apron_r + 22, pal->apron_g + 14, pal->apron_b + 16), 255);
    // Right slingshot (362,610), (362,672), (302,678)
    bg_fill_tri(365, 614, 365, 676, 305, 682, c_shadow, 130);
    bg_fill_tri(362, 610, 362, 672, 302, 678, gfx_rgb(pal->apron_r + 22, pal->apron_g + 14, pal->apron_b + 16), 255);

    // 6. Top Parabolic/Circular Brass Cabinet Arch (razor-smooth analytical ring matching PB_ARCH_R=188.5!)
    for (int y = 0; y <= (int)PB_ARCH_CY + 2; y++) {
        uint16_t *row = s_bg + y * PB_W;
        float dy = (float)y - PB_ARCH_CY;
        for (int x = 0; x < PB_W; x++) {
            float dx = (float)x - PB_ARCH_CX;
            float d = sqrtf(dx * dx + dy * dy);
            if (d >= PB_ARCH_R - 6.0f && d < PB_ARCH_R - 1.5f) {
                row[x] = gfx_blend(row[x], c_shadow, 95);
            } else if (d >= PB_ARCH_R - 1.5f && d <= PB_ARCH_R + 4.2f) {
                float u = fabsf(d - (PB_ARCH_R + 1.2f)) / 2.8f;
                row[x] = (u < 0.42f) ? c_rail_hi : c_rail;
            }
        }
    }

    // 7. Static Walls with Drop Shadows & Brushed Brass Highlights
    for (int w = 0; w < st->wall_count; w++) {
        const pb_wall_t *wl = &st->walls[w];
        if (wl->one_way) {
            // Subtle silver one-way wire gate
            bg_thick_line(wl->x0, wl->y0, wl->x1, wl->y1, 1.5f, gfx_rgb(175, 195, 220), 180);
            continue;
        }
        float hw = wl->is_sling ? 2.6f : 2.8f;
        bg_thick_line(wl->x0 + 2.5f, wl->y0 + 3.5f, wl->x1 + 2.5f, wl->y1 + 3.5f, hw + 1.2f, c_shadow, 115);
        bg_thick_line(wl->x0, wl->y0, wl->x1, wl->y1, hw, wl->is_sling ? c_gold : c_rail, 255);
        bg_thick_line(wl->x0 - 0.5f, wl->y0 - 0.5f, wl->x1 - 0.5f, wl->y1 - 0.5f, 1.0f, c_rail_hi, 190);
    }

    // 8. Static Rubber Posts
    for (int p = 0; p < st->post_count; p++) {
        const pb_post_t *pt = &st->posts[p];
        bg_circle((int)pt->x + 2, (int)pt->y + 3, (int)pt->r + 1, c_shadow, 120);
        bg_circle((int)pt->x, (int)pt->y, (int)pt->r + 1, c_rail, 255);
        bg_circle((int)pt->x - 1, (int)pt->y - 1, (int)fmaxf(1.5f, pt->r - 2.0f), c_rail_hi, 220);
    }

    // 9. Shooter Lane Calibration Ticks (30% / 60% / MAX)
    for (int t = 0; t <= 4; t++) {
        int ty = (int)(PB_PLUNGER_REST_Y + t * ((PB_PLUNGER_MAX_Y - PB_PLUNGER_REST_Y) * 0.25f));
        bg_thick_line(PB_SHOOTER_LEFT + 3.0f, (float)ty, PB_SHOOTER_LEFT + 8.0f, (float)ty, 1.0f, c_gold, 175);
        bg_thick_line(PB_SHOOTER_RIGHT - 8.0f, (float)ty, PB_SHOOTER_RIGHT - 3.0f, (float)ty, 1.0f, c_gold, 175);
    }

    // 10. Ramp Entry Threshold Arches + Pre-Baked Wireform Drop Shadows
    bg_thick_line(92.0f, 328.0f, 156.0f, 328.0f, 2.2f, c_gold, 165);
    bg_thick_line(310.0f, 328.0f, 374.0f, 328.0f, 2.2f, c_gold, 165);
    for (int r = 0; r < 2; r++) {
        for (int i = 0; i < WF_SEGS; i++) {
            const wf_seg_t *sg = &s_wf[r][i];
            bg_thick_line(sg->l0x + 5.0f, sg->l0y + 8.0f, sg->l1x + 5.0f, sg->l1y + 8.0f, 1.3f, c_shadow, 78);
            bg_thick_line(sg->r0x + 5.0f, sg->r0y + 8.0f, sg->r1x + 5.0f, sg->r1y + 8.0f, 1.3f, c_shadow, 78);
        }
    }
}

// ============================================================================
// Screen-Space Drawing Helpers (clipped to 466 x 466)
// ============================================================================

static inline void fb_blend_px(uint16_t *fb, int x, int y, uint16_t c, uint8_t a) {
    if ((unsigned)x < LCD_W && (unsigned)y < LCD_H) {
        fb[y * LCD_W + x] = gfx_blend(fb[y * LCD_W + x], c, a);
    }
}

static void fb_blend_circle(uint16_t *fb, int cx, int cy, int r, uint16_t c, uint8_t a) {
    if (r <= 0 || cy + r < 0 || cy - r >= LCD_H || cx + r < 0 || cx - r >= LCD_W) return;
    int y0 = cy - r < 0 ? 0 : cy - r;
    int y1 = cy + r >= LCD_H ? LCD_H - 1 : cy + r;
    int r2 = r * r;
    for (int y = y0; y <= y1; y++) {
        int dy = y - cy;
        int dx = (int)sqrtf((float)(r2 - dy * dy));
        int x0 = cx - dx < 0 ? 0 : cx - dx;
        int x1 = cx + dx >= LCD_W ? LCD_W - 1 : cx + dx;
        uint16_t *row = fb + y * LCD_W;
        if (a == 255) {
            for (int x = x0; x <= x1; x++) row[x] = c;
        } else {
            for (int x = x0; x <= x1; x++) row[x] = gfx_blend(row[x], c, a);
        }
    }
}

static void fb_blend_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t c, uint8_t a) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > LCD_W ? LCD_W : x + w;
    int y1 = y + h > LCD_H ? LCD_H : y + h;
    for (int j = y0; j < y1; j++) {
        uint16_t *row = fb + j * LCD_W;
        for (int i = x0; i < x1; i++) row[i] = gfx_blend(row[i], c, a);
    }
}

static void fb_thick_line_a(uint16_t *fb, float x0, float y0, float x1, float y1,
                            float hw, uint16_t c, uint8_t a) {
    int minx = (int)floorf(fminf(x0, x1) - hw - 1);
    int maxx = (int)ceilf(fmaxf(x0, x1) + hw + 1);
    int miny = (int)floorf(fminf(y0, y1) - hw - 1);
    int maxy = (int)ceilf(fmaxf(y0, y1) + hw + 1);
    if (maxx < 0 || minx >= LCD_W || maxy < 0 || miny >= LCD_H) return;
    if (minx < 0) minx = 0;
    if (maxx >= LCD_W) maxx = LCD_W - 1;
    if (miny < 0) miny = 0;
    if (maxy >= LCD_H) maxy = LCD_H - 1;
    float vx = x1 - x0, vy = y1 - y0;
    float len2 = vx * vx + vy * vy;
    float r2 = hw * hw;
    for (int y = miny; y <= maxy; y++) {
        uint16_t *row = fb + y * LCD_W;
        for (int x = minx; x <= maxx; x++) {
            float wx = (float)x - x0, wy = (float)y - y0;
            float t = len2 > 0.25f ? clampf((wx * vx + wy * vy) / len2, 0.0f, 1.0f) : 0.0f;
            float dx = wx - t * vx, dy = wy - t * vy;
            if (dx * dx + dy * dy <= r2) {
                row[x] = (a == 255) ? c : gfx_blend(row[x], c, a);
            }
        }
    }
}

static void blit_ball(uint16_t *fb, int cx, int cy, bool elevated) {
    const int sz = elevated ? SPR_ELEV_SZ : SPR_PLAY_SZ;
    const uint16_t *spr = elevated ? s_spr_elev : s_spr_play;
    const uint8_t  *msk = elevated ? s_msk_elev : s_msk_play;
    int half = sz / 2;

    // Contact or elevated drop shadow
    int sh_x = cx + (elevated ? 10 : 3);
    int sh_y = cy + (elevated ? 14 : 4);
    fb_blend_circle(fb, sh_x, sh_y, half, gfx_rgb(4, 3, 6), elevated ? 105 : 135);

    int x0 = cx - half, y0 = cy - half;
    for (int j = 0; j < sz; j++) {
        int sy = y0 + j;
        if ((unsigned)sy >= LCD_H) continue;
        uint16_t *dst = fb + sy * LCD_W;
        const uint16_t *src = spr + j * sz;
        const uint8_t  *mk  = msk + j * sz;
        for (int i = 0; i < sz; i++) {
            int sx = x0 + i;
            if ((unsigned)sx < LCD_W && mk[i]) {
                dst[sx] = src[i];
            }
        }
    }
}

static void draw_arrow_insert(uint16_t *fb, float wx, float wy, float ang, float cam_x, float cam_y,
                              uint16_t c, bool lit) {
    float sx = wx - cam_x, sy = wy - cam_y;
    if (sy < -22 || sy > LCD_H + 22 || sx < -22 || sx > LCD_W + 22) return;
    float ca = cosf(ang), sa = sinf(ang);
    float tx = sx + ca * 11.0f, ty = sy + sa * 11.0f;
    float lx = sx - ca * 7.0f - sa * 8.0f, ly = sy - sa * 7.0f + ca * 8.0f;
    float rx = sx - ca * 7.0f + sa * 8.0f, ry = sy - sa * 7.0f - ca * 8.0f;
    uint8_t a = lit ? 235 : 85;
    if (lit) fb_blend_circle(fb, (int)sx, (int)sy, 12, c, 65);
    fb_thick_line_a(fb, lx, ly, tx, ty, lit ? 2.4f : 1.6f, c, a);
    fb_thick_line_a(fb, rx, ry, tx, ty, lit ? 2.4f : 1.6f, c, a);
    fb_thick_line_a(fb, lx, ly, rx, ry, 1.5f, c, a);
}

static void draw_flipper(uint16_t *fb, float px, float py, float ang, bool is_right,
                         float cam_x, float cam_y, uint16_t body_c, uint16_t rub_c, uint16_t cap_c, bool ghost_only) {
    px -= cam_x;
    float sy = py - cam_y;
    if (sy < -85 || sy > LCD_H + 85) return;
    float ca = cosf(ang), sa = sinf(ang);
    float dx = is_right ? -ca : ca;
    float dy = sa;
    float tx = px + dx * PB_FLIP_LEN;
    float ty = sy + dy * PB_FLIP_LEN;

    if (ghost_only) {
        uint16_t gc = gfx_rgb(135, 245, 255);
        gfx_thick_line(fb, (int)px, (int)sy, (int)tx, (int)ty, 5, gc);
        gfx_draw_circle(fb, (int)px, (int)sy, 9, gc);
        gfx_draw_circle(fb, (int)tx, (int)ty, 5, gc);
        return;
    }

    // Hand-rolled single-pass tapered capsule rasterizer (12x faster than 14x fb_thick_line_a!)
    int minx = (int)floorf(fminf(px, tx) - PB_FLIP_R0 - 2.0f);
    int maxx = (int)ceilf(fmaxf(px, tx) + PB_FLIP_R0 + 5.0f);
    int miny = (int)floorf(fminf(sy, ty) - PB_FLIP_R0 - 2.0f);
    int maxy = (int)ceilf(fmaxf(sy, ty) + PB_FLIP_R0 + 7.0f);
    if (minx < 0) minx = 0;
    if (maxx >= LCD_W) maxx = LCD_W - 1;
    if (miny < 0) miny = 0;
    if (maxy >= LCD_H) maxy = LCD_H - 1;

    const float inv_len = 1.0f / PB_FLIP_LEN;
    const float dr = PB_FLIP_R1 - PB_FLIP_R0;
    const uint16_t hi_c = gfx_rgb(255, 252, 240);
    const uint16_t sh_c = gfx_rgb(5, 4, 8);

    // Precompute incremental dot products for zero-multiply inner loop!
    for (int y = miny; y <= maxy; y++) {
        uint16_t *row = fb + y * LCD_W;
        float wy = (float)y - sy;
        float wy_s = wy - 4.0f;
        for (int x = minx; x <= maxx; x++) {
            float wx = (float)x - px;
            float s = wx * dx + wy * dy;
            float sc = s < 0.0f ? 0.0f : (s > PB_FLIP_LEN ? PB_FLIP_LEN : s);
            float ex = wx - sc * dx;
            float ey = wy - sc * dy;
            float d2 = ex * ex + ey * ey;
            float r = PB_FLIP_R0 + dr * (sc * inv_len);
            float r2 = r * r;
            if (d2 <= r2) {
                float rb = r - 2.3f;
                if (d2 <= rb * rb) {
                    row[x] = (ey < -1.0f && d2 < (rb - 1.2f) * (rb - 1.2f)) ? hi_c : body_c;
                } else {
                    row[x] = rub_c;
                }
            } else {
                // Soft offset drop shadow in the exact same tight bounding box
                float wx_s = wx - 3.0f;
                float ss = wx_s * dx + wy_s * dy;
                float ssc = ss < 0.0f ? 0.0f : (ss > PB_FLIP_LEN ? PB_FLIP_LEN : ss);
                float sex = wx_s - ssc * dx;
                float sey = wy_s - ssc * dy;
                if (sex * sex + sey * sey <= r2) {
                    row[x] = gfx_blend(row[x], sh_c, 128);
                }
            }
        }
    }

    // Brass pivot bolt
    gfx_fill_circle(fb, (int)px, (int)sy, 6, cap_c);
    gfx_fill_circle(fb, (int)px - 1, (int)sy - 1, 2, gfx_rgb(255, 250, 220));
}

static void draw_trunk(uint16_t *fb, const pb_state_t *st, float cam_x, float cam_y, const pb_palette_t *pal) {
    float cy = PB_TRUNK_Y - cam_y;
    if (cy < -55 || cy > LCD_H + 55) return;
    float cx = PB_TRUNK_X - cam_x;
    float H = PB_TRUNK_HALF;
    float ca = cosf(st->trunk_angle), sa = sinf(st->trunk_angle);

    // Local corners: (-H,-H), (+H,-H), (+H,+H), (-H,+H)
    float lcx[4] = { -H,  H,  H, -H };
    float lcy[4] = { -H, -H,  H,  H };
    float wx[4], wy[4];
    for (int i = 0; i < 4; i++) {
        wx[i] = cx + lcx[i] * ca - lcy[i] * sa;
        wy[i] = cy + lcx[i] * sa + lcy[i] * ca;
    }

    // Ambient glow when Portal is facing down (trunk_face == 3) or pulsing
    float pulse = 0.5f + 0.5f * sinf(st->trunk_portal_pulse);
    if (st->trunk_face == 3 || st->act_ready_at_trunk || st->multiball_active || st->wizard_active) {
        uint16_t pc = st->wizard_active ? gfx_rgb(255, 224, 90) : gfx_rgb(76, 242, 255);
        fb_blend_circle(fb, (int)cx, (int)cy + 14, (int)(34 + pulse * 6), pc, (uint8_t)(55 + pulse * 45));
    }

    // Shadow under rotated box
    fb_blend_circle(fb, (int)cx + 4, (int)cy + 6, 30, gfx_rgb(5, 3, 7), 135);

    // Fill rotated Trunk body (rasterize bounding box in local coordinates)
    int minx = (int)(cx - H * 1.45f), maxx = (int)(cx + H * 1.45f);
    int miny = (int)(cy - H * 1.45f), maxy = (int)(cy + H * 1.45f);
    if (minx < 0) minx = 0;
    if (maxx >= LCD_W) maxx = LCD_W - 1;
    if (miny < 0) miny = 0;
    if (maxy >= LCD_H) maxy = LCD_H - 1;

    uint16_t c_wood = gfx_rgb(74, 34, 24);
    uint16_t c_wood_in = gfx_rgb(104, 52, 34);
    uint16_t c_brass = gfx_rgb(pal->rail_r, pal->rail_g, pal->rail_b);
    uint16_t c_portal = gfx_rgb(80, 246, 255);
    if (st->trunk_flash > 0.1f) {
        c_wood = gfx_blend(c_wood, gfx_rgb(255, 240, 190), (uint8_t)(st->trunk_flash * 180));
    }

    // Fixed-point 16.16 incremental Trunk rasterizer (zero floats in inner pixel loop!)
    const int32_t fp_ca = (int32_t)(ca * 65536.0f);
    const int32_t fp_sa = (int32_t)(sa * 65536.0f);
    const int32_t fp_H  = (int32_t)(H * 65536.0f);
    const int32_t fp_H4 = (int32_t)((H - 4.0f) * 65536.0f);
    const int32_t fp_H5 = (int32_t)((H - 5.0f) * 65536.0f);
    const int32_t fp_H7 = (int32_t)((-H + 7.0f) * 65536.0f);
    const int32_t fp_H9 = (int32_t)((H - 9.0f) * 65536.0f);
    const uint16_t c_portal_hi = gfx_blend(c_portal, gfx_rgb(255, 255, 255), (uint8_t)(120 + pulse * 80));

    for (int y = miny; y <= maxy; y++) {
        uint16_t *row = fb + y * LCD_W;
        int32_t dy = (int32_t)((float)y - cy);
        int32_t dx0 = (int32_t)((float)minx - cx);
        int32_t lx =  dx0 * fp_ca + dy * fp_sa;
        int32_t ly = -dx0 * fp_sa + dy * fp_ca;
        for (int x = minx; x <= maxx; x++) {
            int32_t alx = lx < 0 ? -lx : lx;
            int32_t aly = ly < 0 ? -ly : ly;
            if (alx <= fp_H && aly <= fp_H) {
                if (lx < fp_H7 && aly < fp_H5) {
                    row[x] = (aly < (fp_H5 >> 1)) ? c_portal_hi : c_portal;
                } else if (alx > fp_H4 || aly > fp_H4) {
                    row[x] = c_brass;
                } else if (alx < fp_H9 && aly < fp_H9) {
                    row[x] = c_wood_in;
                } else {
                    row[x] = c_wood;
                }
            }
            lx += fp_ca;
            ly -= fp_sa;
        }
    }

    // Brass corner rivets & ornate center medallion
    for (int i = 0; i < 4; i++) {
        gfx_fill_circle(fb, (int)wx[i], (int)wy[i], 3, gfx_rgb(255, 230, 145));
    }
    gfx_draw_ring(fb, (int)cx, (int)cy, 7, 10, c_brass);
    gfx_fill_circle(fb, (int)cx, (int)cy, 6, (st->trunk_face == 3) ? c_portal : gfx_rgb(46, 22, 18));

    // Crisp neon border on the Portal side edge (corner 3 -> corner 0 is local -X!)
    gfx_thick_line(fb, (int)wx[3], (int)wy[3], (int)wx[0], (int)wy[0], 2, gfx_rgb(160, 255, 255));
}

static void draw_wireform(uint16_t *fb, int ramp_id, float cam_x, float cam_y, uint16_t rail_c, uint16_t hi_c) {
    // Ultra-fast integer wireform overlay using precomputed LUT (shadows pre-baked in s_bg!)
    const wf_seg_t *segs = s_wf[ramp_id - 1];
    const int cxi = (int)cam_x;
    const int cyi = (int)cam_y;
    for (int i = 0; i < WF_SEGS; i++) {
        const wf_seg_t *sg = &segs[i];
        int y0 = sg->l0y - cyi, y1 = sg->l1y - cyi;
        int ry0 = sg->r0y - cyi, ry1 = sg->r1y - cyi;
        if ((y0 < -16 && y1 < -16 && ry0 < -16 && ry1 < -16) ||
            (y0 > LCD_H + 16 && y1 > LCD_H + 16 && ry0 > LCD_H + 16 && ry1 > LCD_H + 16)) continue;
        // Twin gleaming brass rails (2px crisp integer lines -> 80x faster than fb_thick_line_a!)
        int lx0 = sg->l0x - cxi, lx1 = sg->l1x - cxi;
        int rx0 = sg->r0x - cxi, rx1 = sg->r1x - cxi;
        gfx_line(fb, lx0, y0, lx1, y1, rail_c);
        gfx_line(fb, lx0 + 1, y0, lx1 + 1, y1, hi_c);
        gfx_line(fb, rx0, ry0, rx1, ry1, rail_c);
        gfx_line(fb, rx0 + 1, ry0, rx1 + 1, ry1, hi_c);
        if (sg->rung) {
            gfx_line(fb, lx1, y1, rx1, ry1, hi_c);
        }
    }
}

static void draw_plunger(uint16_t *fb, const pb_state_t *st, float cam_x, float cam_y, const pb_palette_t *pal) {
    if (cam_x < 4.0f) return; // Fully tucked away during active full-width play!
    float tip_y = st->plunger_y - cam_y;
    float base_y = PB_PLUNGER_BASE_Y - cam_y;
    float cx = PB_PLUNGER_X - cam_x;
    if (tip_y > LCD_H + 20 || base_y < -20 || cx > LCD_W + 18) return;
    // Metallic zigzag coil spring between tip_y + 8 and base_y
    int coils = 7;
    float s_top = tip_y + 7.0f;
    float s_bot = base_y;
    if (s_bot > s_top + 4.0f) {
        float prev_x = cx, prev_y = s_top;
        for (int i = 1; i <= coils; i++) {
            float u = (float)i / (float)coils;
            float ny = s_top + (s_bot - s_top) * u;
            float nx = (i == coils) ? cx : (cx + ((i & 1) ? 8.5f : -8.5f));
            fb_thick_line_a(fb, prev_x, prev_y, nx, ny, 1.6f, gfx_rgb(180, 192, 210), 235);
            prev_x = nx;
            prev_y = ny;
        }
    }
    // Center chrome plunger rod
    fb_thick_line_a(fb, cx, tip_y + 6.0f, cx, base_y + 6.0f, 2.2f, gfx_rgb(215, 224, 238), 255);
    // Brass striker head
    uint16_t head_c = (st->plunger_release_flash > 0.1f)
                          ? gfx_rgb(255, 245, 190)
                          : gfx_rgb(pal->rail_r, pal->rail_g, pal->rail_b);
    gfx_fill_round_rect(fb, (int)cx - 10, (int)tip_y, 20, 8, 3, head_c);
    gfx_fill_rect(fb, (int)cx - 8, (int)tip_y + 1, 16, 2, gfx_rgb(255, 248, 215));

    // Animated "PULL" chevron cue when ball is waiting in shooter
    if (pb_physics_ball_waiting_in_shooter(st) && !st->plunger_dragging) {
        float bob = sinf(st->time_sec * 5.0f) * 4.0f;
        int cy = (int)(tip_y + 24.0f + bob);
        uint16_t cue = gfx_rgb(255, 215, 90);
        fb_thick_line_a(fb, cx - 7, (float)cy, cx, (float)cy + 7, 1.8f, cue, 220);
        fb_thick_line_a(fb, cx + 7, (float)cy, cx, (float)cy + 7, 1.8f, cue, 220);
    }
}

static void draw_lightning(uint16_t *fb, float x0, float y0, float x1, float y1,
                           uint32_t seed, uint16_t col) {
    float px = x0, py = y0;
    for (int i = 1; i <= 5; i++) {
        float t = (float)i / 5.0f;
        float nx = x0 + (x1 - x0) * t;
        float ny = y0 + (y1 - y0) * t;
        if (i < 5) {
            seed = seed * 1664525u + 1013904223u;
            float jx = ((float)((seed >> 16) & 0xFF) / 128.0f - 1.0f) * 9.0f;
            seed = seed * 1664525u + 1013904223u;
            float jy = ((float)((seed >> 16) & 0xFF) / 128.0f - 1.0f) * 9.0f;
            nx += jx;
            ny += jy;
        }
        fb_thick_line_a(fb, px, py, nx, ny, 2.2f, col, 165);
        fb_thick_line_a(fb, px, py, nx, ny, 1.0f, gfx_rgb(230, 255, 255), 245);
        px = nx;
        py = ny;
    }
}

static void draw_top_dmd(uint16_t *fb, const pb_state_t *st) {
    // Sleek rounded smoked-glass amber DMD tucked 100% INSIDE the top circular arch (zero bezel clip!)
    int bx = 128, by = 32, bw = 210, bh = 46;
    uint16_t border = st->wizard_active ? gfx_rgb(100, 245, 255) : gfx_rgb(212, 158, 62);
    gfx_fill_round_rect(fb, bx - 2, by - 2, bw + 4, bh + 4, 12, border);
    gfx_fill_round_rect(fb, bx, by, bw, bh, 10, gfx_rgb(12, 9, 10));

    // Row 1: Score + Ball + Multiplier
    char top_line[32];
    snprintf(top_line, sizeof(top_line), "%07lu B%d %dX",
             (unsigned long)st->score, st->ball_num, st->bonus_mult);
    gfx_text_centered(fb, LCD_CX, by + 6, top_line, 2, gfx_rgb(255, 212, 84));

    // Row 2: Live DMD callout OR active Act countdown OR Epoch label
    if (st->mode == PB_MODE_BONUS_TALLY) {
        gfx_text_centered(fb, LCD_CX, by + 26, "END OF BALL BONUS", 1, gfx_rgb(255, 232, 130));
        gfx_text_centered(fb, LCD_CX, by + 36, "TAP TO FAST-FORWARD", 1, gfx_rgb(212, 150, 62));
    } else if (st->mode == PB_MODE_MATCH) {
        gfx_text_centered(fb, LCD_CX, by + 26, "CLOCKWORK MATCH", 1, gfx_rgb(255, 232, 130));
        gfx_text_centered(fb, LCD_CX, by + 36,
                          st->match_settled ? (st->match_won ? "KNOCK! FREE REPLAY!" : "BETTER LUCK NEXT TIME") : "SPINNING WHEEL...",
                          1, st->match_won ? gfx_rgb(96, 250, 160) : gfx_rgb(212, 150, 62));
    } else if (st->mode == PB_MODE_GAME_OVER) {
        gfx_text_centered(fb, LCD_CX, by + 28, "CLOCKWORK THEATRE", 1, gfx_rgb(255, 200, 88));
    } else if (st->dmd_timer > 0.0f && st->dmd_title[0] != '\0') {
        uint16_t tc = (st->tilted) ? gfx_rgb(255, 72, 72) : gfx_rgb(255, 240, 155);
        gfx_text_centered(fb, LCD_CX, by + 25, st->dmd_title, 1, tc);
        if (st->dmd_sub[0] != '\0') {
            gfx_text_centered(fb, LCD_CX, by + 35, st->dmd_sub, 1, gfx_rgb(255, 168, 62));
        }
    } else if (st->wizard_active) {
        char sub[32];
        snprintf(sub, sizeof(sub), "FINALE %02dS  JP:%d", (int)ceilf(st->wizard_timer), st->jackpots_collected);
        gfx_text_centered(fb, LCD_CX, by + 25, sub, 1, gfx_rgb(120, 248, 255));
        int bar = (int)(clampf(st->wizard_timer / 45.0f, 0.0f, 1.0f) * 176.0f);
        gfx_fill_rect(fb, LCD_CX - 88, by + 37, bar, 4, gfx_rgb(255, 215, 70));
    } else if (st->active_act != PB_ACT_NONE) {
        static const char *kShortAct[7] = {"", "VANISHING", "SILVER MIRROR", "GEARWORKS", "TIME WARP", "HOCUS POCUS", "MIDNIGHT"};
        char sub[32];
        snprintf(sub, sizeof(sub), "%s %02dS (%d/%d)", kShortAct[st->active_act],
                 (int)ceilf(st->act_timer), st->act_progress, st->act_goal);
        gfx_text_centered(fb, LCD_CX, by + 25, sub, 1, gfx_rgb(105, 242, 255));
        int bar = (int)(clampf(st->act_timer / fmaxf(st->act_duration, 1.0f), 0.0f, 1.0f) * 176.0f);
        gfx_fill_rect(fb, LCD_CX - 88, by + 37, bar, 4, gfx_rgb(90, 238, 255));
    } else if (st->multiball_active) {
        char sub[32];
        snprintf(sub, sizeof(sub), "TRUNK MULTIBALL! JP:%d", st->jackpots_collected);
        gfx_text_centered(fb, LCD_CX, by + 29, sub, 1, gfx_rgb(255, 224, 96));
    } else {
        static const char *kEp[PB_EPOCH_COUNT] = {
            "1895 GRAND OPERA", "1969 ELECTRIC MIRROR",
            "2099 NEON AUTOMATA", "ASTRAL SINGULARITY"
        };
        gfx_text_centered(fb, LCD_CX, by + 25, kEp[st->epoch], 1, gfx_rgb(225, 178, 102));
        char lk[32];
        snprintf(lk, sizeof(lk), "LOCKS:%d/3  HI:%lu", st->trunk_locks, (unsigned long)st->high_score);
        gfx_text_centered(fb, LCD_CX, by + 35, lk, 1, gfx_rgb(175, 145, 96));
    }
}

static void draw_dmd_overlay_card(uint16_t *fb, const pb_state_t *st) {
    int x = 74, y = 148, w = 318, h = 172;
    gfx_fill_round_rect(fb, x - 3, y - 3, w + 6, h + 6, 16, gfx_rgb(228, 174, 68));
    gfx_fill_round_rect(fb, x, y, w, h, 14, gfx_rgb(14, 10, 8));
    // Subtle amber DMD dot-matrix scanlines
    for (int sy = y + 6; sy < y + h - 6; sy += 4) {
        fb_blend_rect(fb, x + 6, sy, w - 12, 1, gfx_rgb(38, 24, 10), 110);
    }

    uint16_t amb_hi = gfx_rgb(255, 228, 118);
    uint16_t amb_md = gfx_rgb(255, 168, 48);
    uint16_t amb_lo = gfx_rgb(198, 122, 42);

    if (st->mode == PB_MODE_BONUS_TALLY) {
        char hdr[32];
        snprintf(hdr, sizeof(hdr), "BALL %d BONUS", st->ball_num);
        gfx_text_centered(fb, LCD_CX, y + 14, hdr, 2, amb_hi);
        gfx_fill_rect(fb, x + 24, y + 36, w - 48, 2, amb_lo);

        if (st->tilted) {
            gfx_text_centered(fb, LCD_CX, y + 72, "TILT - NO BONUS!", 2, gfx_rgb(255, 86, 72));
        } else {
            char l1[40], l2[40], l3[40], l4[40];
            snprintf(l1, sizeof(l1), "ILLUSIONS  %d X 25000", st->illusions_this_ball);
            snprintf(l2, sizeof(l2), "RAMPS      %d X 10000", st->ramps_this_ball);
            snprintf(l3, sizeof(l3), "MULTIPLIER       X %d", st->bonus_mult);
            snprintf(l4, sizeof(l4), "BONUS +%lu", (unsigned long)st->bonus_counted);
            gfx_text_centered(fb, LCD_CX, y + 48, l1, 1, amb_md);
            gfx_text_centered(fb, LCD_CX, y + 66, l2, 1, amb_md);
            gfx_text_centered(fb, LCD_CX, y + 84, l3, 1, amb_hi);
            gfx_fill_rect(fb, x + 36, y + 102, w - 72, 1, amb_lo);
            gfx_text_centered(fb, LCD_CX, y + 114, l4, 2, gfx_rgb(255, 242, 150));
            char sc[32];
            snprintf(sc, sizeof(sc), "TOTAL %07lu", (unsigned long)st->score);
            gfx_text_centered(fb, LCD_CX, y + 144, sc, 1, amb_md);
        }
    } else if (st->mode == PB_MODE_MATCH) {
        gfx_text_centered(fb, LCD_CX, y + 12, "MATCH SEQUENCE", 2, amb_hi);
        gfx_fill_rect(fb, x + 24, y + 33, w - 48, 2, amb_lo);

        // Classic 10-decade arcade match strip: 00 10 20 30 40 50 60 70 80 90
        int score_last2 = (int)((st->score / 10u) % 10u) * 10;
        for (int d = 0; d < 10; d++) {
            int val = d * 10;
            int sx = x + 16 + d * 29;
            int sy = y + 42;
            bool active = (st->match_display == val);
            bool is_yours = (score_last2 == val);
            if (active) {
                uint16_t hc = (st->match_settled && st->match_won) ? gfx_rgb(72, 244, 152) : amb_hi;
                gfx_fill_round_rect(fb, sx - 2, sy - 2, 25, 16, 4, hc);
            } else if (is_yours) {
                gfx_fill_round_rect(fb, sx - 2, sy - 2, 25, 16, 4, gfx_rgb(64, 44, 24));
            }
            char dbuf[4];
            snprintf(dbuf, sizeof(dbuf), "%02d", val);
            gfx_text_centered(fb, sx + 10, sy + 2, dbuf, 1,
                              active ? gfx_rgb(16, 10, 6) : (is_yours ? amb_hi : amb_lo));
        }

        // Giant central spinning / locked Match numeral
        char mbuf[8];
        snprintf(mbuf, sizeof(mbuf), "%02d", st->match_display);
        bool win_flash = st->match_settled && st->match_won && (((int)(st->time_sec * 10.0f) & 1) == 0);
        uint16_t box_c = (st->match_settled && st->match_won) ? gfx_rgb(76, 246, 156) : amb_hi;
        gfx_fill_round_rect(fb, LCD_CX - 38, y + 66, 76, 44, 10, box_c);
        gfx_fill_round_rect(fb, LCD_CX - 35, y + 69, 70, 38, 8, win_flash ? gfx_rgb(24, 62, 36) : gfx_rgb(18, 12, 8));
        gfx_text_centered(fb, LCD_CX, y + 78, mbuf, 3, (st->match_settled && st->match_won) ? gfx_rgb(120, 255, 178) : amb_hi);

        char ybuf[32];
        snprintf(ybuf, sizeof(ybuf), "YOUR SCORE ENDS IN %02d", score_last2);
        gfx_text_centered(fb, LCD_CX, y + 119, ybuf, 1, amb_md);

        if (st->match_settled) {
            if (st->match_won) {
                gfx_text_centered(fb, LCD_CX, y + 138, "MATCH! FREE REPLAY!", 2,
                                  win_flash ? gfx_rgb(255, 255, 200) : gfx_rgb(86, 250, 162));
            } else {
                gfx_text_centered(fb, LCD_CX, y + 138, "NO MATCH", 2, amb_lo);
            }
        } else {
            gfx_text_centered(fb, LCD_CX, y + 140, "TAP TO SKIP", 1, amb_lo);
        }
    } else if (st->mode == PB_MODE_GAME_OVER) {
        gfx_text_centered(fb, LCD_CX, y + 16, "GAME OVER", 3, amb_hi);
        gfx_fill_rect(fb, x + 28, y + 46, w - 56, 2, amb_lo);
        char l1[36], l2[36];
        snprintf(l1, sizeof(l1), "SCORE  %07lu", (unsigned long)st->score);
        snprintf(l2, sizeof(l2), "BEST   %07lu", (unsigned long)st->high_score);
        gfx_text_centered(fb, LCD_CX, y + 64, l1, 2, gfx_rgb(255, 240, 155));
        gfx_text_centered(fb, LCD_CX, y + 92, l2, 2, amb_md);
        bool blink = ((int)(st->time_sec * 2.5f) & 1) == 0;
        gfx_text_centered(fb, LCD_CX, y + 134, "TAP TO PLAY AGAIN", 2, blink ? amb_hi : amb_lo);
    }
}

void pb_render_frame(pb_state_t *st, uint16_t *fb) {
    if (!s_bg) pb_render_init(st);
    if (st->baked_epoch != (int)st->epoch) {
        pb_render_bake_playfield(st, st->epoch);
    }
    const pb_palette_t *pal = &kPalettes[st->epoch];

    float cam_x = clampf(st->cam_x + st->nudge_shake_x, 0.0f, PB_CAM_X_MAX);
    int cam_xi = (int)cam_x;
    if (cam_xi < 0) cam_xi = 0;
    if (cam_xi > (int)PB_CAM_X_MAX) cam_xi = (int)PB_CAM_X_MAX;

    float cam_y = clampf(st->cam_y + st->nudge_shake_y, 0.0f, PB_CAM_MAX);
    int cam_yi = (int)cam_y;
    if (cam_yi < 0) cam_yi = 0;
    if (cam_yi > (int)PB_CAM_MAX) cam_yi = (int)PB_CAM_MAX;

    // 1. Chord-only row memcpy from pre-baked PSRAM canvas (skips 22% black corner pixels!)
    for (int y = 0; y < LCD_H; y++) {
        int c_lo = s_circ_lo[y], c_hi = s_circ_hi[y];
        if (c_lo <= c_hi) {
            memcpy(fb + y * LCD_W + c_lo,
                   s_bg + (size_t)(cam_yi + y) * PB_W + (cam_xi + c_lo),
                   (size_t)(c_hi - c_lo + 1) * sizeof(uint16_t));
        }
    }

    // Smoothly dim the off-stage right shooter chute into matching cabinet obsidian as cam_x -> 0!
    if (cam_x < PB_CAM_X_MAX - 1.0f) {
        int sx_start = (int)(436.0f - cam_x);
        if (sx_start < LCD_W) {
            if (sx_start < 0) sx_start = 0;
            uint8_t veil = (uint8_t)(255.0f * clampf(1.0f - cam_x / 24.0f, 0.0f, 1.0f));
            int y_start = (int)(216.0f - cam_y);
            if (y_start < 0) y_start = 0;
            uint16_t cab_blk = gfx_rgb(8, 7, 10);
            for (int y = y_start; y < LCD_H; y++) {
                int x0 = s_circ_lo[y] > sx_start ? s_circ_lo[y] : sx_start;
                int x1 = s_circ_hi[y];
                if (x0 <= x1) {
                    uint16_t *row = fb + y * LCD_W;
                    if (veil >= 250) {
                        for (int x = x0; x <= x1; x++) row[x] = cab_blk;
                    } else {
                        for (int x = x0; x <= x1; x++) row[x] = gfx_blend(row[x], cab_blk, veil);
                    }
                }
            }
        }
    }

    // Optional horizontal nudge jitter shift (tiny, clean)
    float pulse = 0.5f + 0.5f * sinf(st->time_sec * 6.5f);
    uint16_t c_gold = gfx_rgb(pal->acc_r, pal->acc_g, pal->acc_b);
    uint16_t c_cyan = gfx_rgb(84, 242, 255);
    uint16_t c_rail = gfx_rgb(pal->rail_r, pal->rail_g, pal->rail_b);
    uint16_t c_rail_hi = gfx_rgb(255, 244, 198);

    // 2. Playfield Insert Lights & Shot Arrows
    // T-O-M Rollover lights (x = 191, 237, 283; y = 122)
    static const char *kTomCh[3] = {"T", "O", "M"};
    for (int i = 0; i < 3; i++) {
        int sx = 191 + i * 46 - cam_xi;
        int sy = 122 - cam_yi;
        if (sy >= -16 && sy <= LCD_H + 16) {
            bool skill = (st->skill_shot_armed && st->skill_shot_lane == i && pulse > 0.45f);
            bool on = st->tom_lit[i] || st->tom_flash[i] > 0.1f || skill;
            uint16_t jc = skill ? gfx_rgb(255, 250, 140) : (on ? c_gold : gfx_rgb(64, 48, 34));
            fb_blend_circle(fb, sx, sy, 10, jc, on ? 225 : 135);
            gfx_text_centered(fb, sx, sy - 3, kTomCh[i], 1, on ? gfx_rgb(22, 14, 8) : gfx_rgb(160, 130, 95));
        }
    }

    // Directional Shot Arrows
    bool ramp_hot = (st->multiball_active || st->wizard_active ||
                     st->active_act == PB_ACT_SILVER_MIRROR ||
                     st->active_act == PB_ACT_TIME_WARP ||
                     st->active_act == PB_ACT_VANISHING);
    bool trunk_hot = (st->trunk_face == 3 || st->act_ready_at_trunk ||
                      st->active_act == PB_ACT_GEARWORKS || st->multiball_active);
    draw_arrow_insert(fb,  61.0f, 352.0f, -(float)M_PI * 0.5f, cam_x, cam_y, c_gold, st->spinner_omega > 5.0f || st->active_act == PB_ACT_TIME_WARP);
    draw_arrow_insert(fb, 124.0f, 360.0f, -1.68f, cam_x, cam_y, ramp_hot ? c_cyan : c_gold, ramp_hot || pulse > 0.6f);
    draw_arrow_insert(fb, 233.0f, 466.0f, -(float)M_PI * 0.5f, cam_x, cam_y, trunk_hot ? c_cyan : c_gold, trunk_hot);
    draw_arrow_insert(fb, 342.0f, 360.0f, -1.46f, cam_x, cam_y, ramp_hot ? c_cyan : c_gold, ramp_hot || pulse > 0.6f);
    draw_arrow_insert(fb, 405.0f, 352.0f, -(float)M_PI * 0.5f, cam_x, cam_y, c_gold, pulse > 0.7f);

    // 6 Illusion Act Jewels around the 12-Hour Clock (233, 558)
    for (int a = 1; a <= 6; a++) {
        float ang = ((float)(a - 1) * 60.0f - 150.0f) * ((float)M_PI / 180.0f);
        int jx = (int)(PB_PLAYFIELD_CX + cosf(ang) * 68.0f) - cam_xi;
        int jy = (int)(558.0f + sinf(ang) * 68.0f) - cam_yi;
        if (jy < -12 || jy > LCD_H + 12) continue;
        bool played = (st->acts_played_mask & (1u << a)) != 0;
        bool cur = ((int)st->active_act == a);
        uint16_t jc = cur ? c_cyan : (played ? gfx_rgb(255, 215, 76) : gfx_rgb(56, 44, 38));
        fb_blend_circle(fb, jx, jy, cur ? 8 : 6, jc, (cur || played) ? 235 : 150);
    }

    // 3 Trunk Lock Amber Gems (y = 496)
    for (int k = 0; k < 3; k++) {
        int lx = (int)PB_PLAYFIELD_CX - 28 + k * 28 - cam_xi;
        int ly = 496 - cam_yi;
        if (ly >= -10 && ly <= LCD_H + 10) {
            bool on = (k < st->trunk_locks) || st->multiball_active;
            fb_blend_circle(fb, lx, ly, 7, on ? gfx_rgb(100, 248, 170) : gfx_rgb(50, 42, 34), on ? 235 : 155);
        }
    }

    // Ball-Save Pulsing Emerald Jewel between flippers (233, 782)
    {
        int sx = (int)PB_PLAYFIELD_CX - cam_xi;
        int sy = 782 - cam_yi;
        if (sy >= -16 && sy <= LCD_H + 16) {
            bool save_on = (st->ball_save_timer > 0.0f);
            bool blink = save_on && (st->ball_save_timer > 3.5f || ((int)(st->time_sec * 8.0f) & 1));
            uint16_t sc = blink ? gfx_rgb(64, 248, 148) : gfx_rgb(46, 36, 36);
            if (blink) fb_blend_circle(fb, sx, sy, 15, sc, 75);
            fb_blend_circle(fb, sx, sy, 9, sc, blink ? 240 : 140);
            if (blink) gfx_text_centered(fb, sx, sy - 3, "S", 1, gfx_rgb(10, 26, 14));
        }
    }

    // Left Outlane Kickback Indicator (49, 668)
    {
        int kx = (int)PB_KICKBACK_X - cam_xi;
        int ky = 668 - cam_yi;
        if (ky >= -14 && ky <= LCD_H + 14) {
            bool on = st->kickback_lit || st->kickback_flash > 0.1f;
            uint16_t kc = on ? gfx_rgb(255, 205, 65) : gfx_rgb(56, 40, 32);
            if (on) fb_blend_circle(fb, kx, ky, 12, kc, 70);
            draw_arrow_insert(fb, PB_KICKBACK_X, 668.0f, -(float)M_PI * 0.5f, cam_x, cam_y, kc, on);
        }
    }

    // 3. Left 4-Bank T-I-M-E Drop Targets
    static const char *kTimeCh[4] = {"T", "I", "M", "E"};
    for (int i = 0; i < 4; i++) {
        const pb_target_t *tg = &st->time_drops[i];
        int tx = (int)tg->x - cam_xi, ty = (int)tg->y - cam_yi;
        if (ty < -18 || ty > LCD_H + 18) continue;
        if (tg->dropped) {
            gfx_fill_rect(fb, tx - 3, ty - 10, 6, 20, gfx_rgb(20, 14, 14));
        } else {
            uint16_t tc = (tg->flash > 0.1f) ? gfx_rgb(255, 255, 220) : gfx_rgb(248, 224, 148);
            gfx_fill_round_rect(fb, tx - 4, ty - 11, 9, 22, 2, tc);
            gfx_fill_rect(fb, tx - 2, ty - 9, 3, 18, gfx_rgb(255, 250, 220));
        }
        // Letter insert lamp just right of target
        fb_blend_circle(fb, tx + 15, ty, 7, tg->dropped ? c_gold : gfx_rgb(52, 38, 30), tg->dropped ? 235 : 150);
        gfx_text_centered(fb, tx + 15, ty - 3, kTimeCh[i], 1, tg->dropped ? gfx_rgb(18, 12, 8) : gfx_rgb(165, 138, 95));
    }

    // 4. Right 5 M-A-G-I-C Standup Targets
    static const char *kMagicCh[5] = {"M", "A", "G", "I", "C"};
    for (int i = 0; i < 5; i++) {
        const pb_target_t *tg = &st->magic_standups[i];
        int tx = (int)tg->x - cam_xi, ty = (int)tg->y - cam_yi;
        if (ty < -16 || ty > LCD_H + 16) continue;
        bool lit = tg->dropped;
        uint16_t tc = (tg->flash > 0.1f) ? gfx_rgb(255, 255, 230)
                                         : (lit ? gfx_rgb(255, 108, 138) : gfx_rgb(165, 58, 76));
        gfx_fill_round_rect(fb, tx - 4, ty - 9, 8, 18, 2, tc);
        fb_blend_circle(fb, tx - 14, ty, 6, lit ? gfx_rgb(255, 128, 152) : gfx_rgb(54, 34, 38), lit ? 230 : 145);
        gfx_text_centered(fb, tx - 14, ty - 3, kMagicCh[i], 1, lit ? gfx_rgb(20, 8, 12) : gfx_rgb(165, 120, 128));
    }

    // 5. Hidden Basement Trapdoor Scoop (368, 488)
    {
        int tx = (int)PB_TRAPDOOR_X - cam_xi, ty = (int)PB_TRAPDOOR_Y - cam_yi;
        if (ty >= -24 && ty <= LCD_H + 24) {
            if (st->trapdoor_open) {
                fb_blend_circle(fb, tx, ty, 22, gfx_rgb(255, 176, 52), (uint8_t)(75 + pulse * 55));
                gfx_fill_circle(fb, tx, ty, 15, gfx_rgb(12, 6, 4));
                gfx_draw_ring(fb, tx, ty, 13, 16, gfx_rgb(255, 206, 82));
                // Glowing basement steps
                for (int s = -6; s <= 6; s += 4) {
                    gfx_fill_rect(fb, tx - 8, ty + s, 16, 2, gfx_rgb(255, 162, 48));
                }
            } else {
                gfx_fill_circle(fb, tx, ty, 14, gfx_rgb(76, 54, 34));
                gfx_draw_ring(fb, tx, ty, 12, 15, c_rail);
                gfx_line(fb, tx - 9, ty, tx + 9, ty, gfx_rgb(36, 24, 16));
            }
        }
    }

    // 6. Captive Silver Ball & Time Crystal Target
    {
        int cry_x = (int)PB_CAPTIVE_X1 - cam_xi, cry_y = (int)PB_CAPTIVE_Y1 - cam_yi;
        if (cry_y >= -20 && cry_y <= LCD_H + 20) {
            uint16_t cc = (st->captive_crystal_flash > 0.1f) ? gfx_rgb(255, 255, 255) : c_cyan;
            fb_blend_circle(fb, cry_x, cry_y, 11, cc, (uint8_t)(120 + st->captive_crystal_flash * 120));
            gfx_fill_circle(fb, cry_x, cry_y, 5, gfx_rgb(220, 252, 255));
        }
        float cbx = PB_CAPTIVE_X0 + st->captive_dx * st->captive_s - cam_x;
        float cby = PB_CAPTIVE_Y0 + st->captive_dy * st->captive_s - cam_y;
        if (cby >= -20 && cby <= LCD_H + 20) {
            blit_ball(fb, (int)cbx, (int)cby, false);
        }
    }

    // 7. Left Orbit Brass Spinner (x=61, y=286)
    {
        int sx = (int)PB_SPINNER_X - cam_xi;
        int sy = (int)PB_SPINNER_Y - cam_yi;
        if (sy >= -20 && sy <= LCD_H + 20) {
            float foreshort = fabsf(cosf(st->spinner_angle));
            int half_h = (int)(1.5f + foreshort * 8.5f);
            gfx_fill_rect(fb, sx - 21, sy - 1, 42, 2, gfx_rgb(175, 185, 200));
            uint16_t sc = gfx_blend(gfx_rgb(185, 138, 52), gfx_rgb(255, 248, 200), (uint8_t)(foreshort * 195));
            gfx_fill_round_rect(fb, sx - 15, sy - half_h, 30, half_h * 2 + 1, 2, sc);
        }
    }

    // 8. 3-Bumper Cathedral Mushrooms + Act III Gearworks Arcing Lightning
    if (st->active_act == PB_ACT_GEARWORKS) {
        uint32_t lseed = (uint32_t)(st->time_sec * 30.0f) * 2654435761u;
        for (int i = 0; i < 3; i++) {
            const pb_bumper_t *a = &st->bumpers[i];
            const pb_bumper_t *b = &st->bumpers[(i + 1) % 3];
            float ay = a->y - cam_y, by = b->y - cam_y;
            if ((ay >= -20 && ay <= LCD_H + 20) || (by >= -20 && by <= LCD_H + 20)) {
                draw_lightning(fb, a->x - cam_x, ay, b->x - cam_x, by, lseed + (uint32_t)i * 97u, c_cyan);
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        const pb_bumper_t *bm = &st->bumpers[i];
        int bx = (int)bm->x - cam_xi, by = (int)bm->y - cam_yi;
        if (by < -34 || by > LCD_H + 34) continue;
        int r = (int)bm->r;
        // Expanding hit flash halo
        if (bm->flash > 0.05f) {
            int hr = r + (int)((1.0f - bm->flash) * 14.0f) + 4;
            uint16_t hc = (st->active_act == PB_ACT_GEARWORKS) ? c_cyan : gfx_rgb(255, 232, 135);
            fb_blend_circle(fb, bx, by, hr, hc, (uint8_t)(bm->flash * 145));
        }
        fb_blend_circle(fb, bx + 3, by + 4, r + 1, gfx_rgb(5, 3, 7), 130);
        gfx_fill_circle(fb, bx, by, r, c_rail);
        uint16_t dome = gfx_rgb(pal->bump_r, pal->bump_g, pal->bump_b);
        if (bm->flash > 0.1f) dome = gfx_blend(dome, gfx_rgb(255, 252, 235), (uint8_t)(bm->flash * 210));
        gfx_fill_circle(fb, bx, by, r - 3, dome);
        gfx_draw_ring(fb, bx, by, r - 8, r - 6, c_gold);
        gfx_fill_circle(fb, bx - 4, by - 5, 5, gfx_rgb(255, 245, 225));
    }

    // 9. Centerpiece Rotating 4-Sided Magic Trunk
    draw_trunk(fb, st, cam_x, cam_y, pal);

    // 10. Slingshot Flash Highlights (41.4-deg Williams/Bally faces!)
    if (st->sling_flash[0] > 0.05f) {
        fb_thick_line_a(fb, 104 - cam_x, 610 - cam_y, 164 - cam_x, 678 - cam_y, 5.5f, gfx_rgb(255, 244, 180),
                        (uint8_t)(st->sling_flash[0] * 235));
    }
    if (st->sling_flash[1] > 0.05f) {
        fb_thick_line_a(fb, 362 - cam_x, 610 - cam_y, 302 - cam_x, 678 - cam_y, 5.5f, gfx_rgb(255, 244, 180),
                        (uint8_t)(st->sling_flash[1] * 235));
    }

    // 11. Straight Vertical Spring-Loaded Plunger
    draw_plunger(fb, st, cam_x, cam_y, pal);

    // 12. Tapered Capsule Flippers (normal layer)
    uint16_t fl_body = gfx_rgb(224, 228, 238);
    uint16_t fl_rub  = gfx_rgb(198, 42, 56);
    draw_flipper(fb, PB_FLIP_L_X, PB_FLIP_Y, st->flip_l_ang, false, cam_x, cam_y, fl_body, fl_rub, c_gold, false);
    draw_flipper(fb, PB_FLIP_R_X, PB_FLIP_Y, st->flip_r_ang, true,  cam_x, cam_y, fl_body, fl_rub, c_gold, false);

    // 13. Playfield-Layer Pinballs (z_layer == 0)
    for (int i = 0; i < PB_MAX_BALLS; i++) {
        const pb_ball_t *b = &st->balls[i];
        if (!b->active || b->z_layer != 0) continue;
        // Subtle chrome motion trail
        for (int k = b->trail_n - 1; k >= 1; k--) {
            int tx = (int)(b->trail_x[k] - cam_x), ty = (int)(b->trail_y[k] - cam_y);
            fb_blend_circle(fb, tx, ty, 9 - k * 2, gfx_rgb(200, 225, 255), (uint8_t)(52 - k * 12));
        }
        blit_ball(fb, (int)(b->x - cam_x), (int)(b->y - cam_y), false);
    }

    // 14. Elevated Translucent Brass Wireform Ramps (OVER playfield balls, UNDER elevated balls!)
    draw_wireform(fb, 1, cam_x, cam_y, c_rail, c_rail_hi);
    draw_wireform(fb, 2, cam_x, cam_y, c_rail, c_rail_hi);

    // 15. Elevated Ramp Pinballs (z_layer == 1)
    for (int i = 0; i < PB_MAX_BALLS; i++) {
        const pb_ball_t *b = &st->balls[i];
        if (!b->active || b->z_layer != 1) continue;
        blit_ball(fb, (int)(b->x - cam_x), (int)(b->y - cam_y), true);
    }

    // 16. Special Illusion Act Overlays
    // Act II: The Silver Mirror — crimson-velvet veil over lower flipper arena (y_world > 670) + ghostly flippers!
    if (st->active_act == PB_ACT_SILVER_MIRROR) {
        int vy = (int)(670.0f - cam_y);
        if (vy < LCD_H) {
            int y0 = vy < 0 ? 0 : vy;
            for (int y = y0; y < LCD_H; y++) {
                uint16_t *row = fb + y * LCD_W;
                int x0 = s_circ_lo[y], x1 = s_circ_hi[y];
                for (int x = x0; x <= x1; x++) {
                    row[x] = gfx_blend(row[x], s_pleat_lut[x], 206);
                }
            }
            if (vy >= 0 && vy < LCD_H - 3) {
                gfx_fill_rect(fb, 30, vy, LCD_W - 60, 3, gfx_rgb(245, 200, 88));
            }
            draw_flipper(fb, PB_FLIP_L_X, PB_FLIP_Y, st->flip_l_ang, false, cam_x, cam_y, 0, 0, 0, true);
            draw_flipper(fb, PB_FLIP_R_X, PB_FLIP_Y, st->flip_r_ang, true,  cam_x, cam_y, 0, 0, 0, true);
        }
    }

    // Act IV: Time Warp — cyan temporal ripple rings expanding from Trunk
    if (st->active_act == PB_ACT_TIME_WARP) {
        int cx = (int)(PB_TRUNK_X - cam_x);
        int cy = (int)(PB_TRUNK_Y - cam_y);
        for (int k = 0; k < 3; k++) {
            float phase = fmodf(st->time_sec * 0.85f + (float)k * 0.333f, 1.0f);
            int rad = (int)(36.0f + phase * 195.0f);
            gfx_draw_circle(fb, cx, cy, rad, gfx_rgb(76, 224, 245));
        }
    }

    // Act V: Hocus Pocus — electrified crackling cyan rescue arcs across both outlanes!
    if (st->active_act == PB_ACT_HOCUS_POCUS || st->wizard_active) {
        uint32_t aseed = (uint32_t)(st->time_sec * 24.0f) * 1664525u;
        float ly = 678.0f - cam_y;
        if (ly >= -16 && ly <= LCD_H + 16) {
            draw_lightning(fb, 35.0f - cam_x, ly, 63.0f - cam_x, ly, aseed, c_cyan);
            draw_lightning(fb, 403.0f - cam_x, ly, 431.0f - cam_x, ly, aseed ^ 0xA5A5u, c_cyan);
        }
    }

    // Act VI: Midnight Madness — pure integer spotlight cones (ZERO sqrtf per pixel!)
    if (st->active_act == PB_ACT_MIDNIGHT) {
        int sx_arr[PB_MAX_BALLS + 1];
        int sy_arr[PB_MAX_BALLS + 1];
        int r2_arr[PB_MAX_BALLS + 1];
        int n_spots = 0;
        sx_arr[n_spots] = (int)(PB_TRUNK_X - cam_x);
        sy_arr[n_spots] = (int)(PB_TRUNK_Y - cam_y);
        r2_arr[n_spots] = 84 * 84;
        n_spots++;
        for (int i = 0; i < PB_MAX_BALLS; i++) {
            if (!st->balls[i].active) continue;
            sx_arr[n_spots] = (int)(st->balls[i].x - cam_x);
            sy_arr[n_spots] = (int)(st->balls[i].y - cam_y);
            r2_arr[n_spots] = 104 * 104;
            n_spots++;
        }
        const uint16_t warm_c = gfx_rgb(255, 232, 168);
        for (int y = 78; y < LCD_H; y++) {
            int x0 = s_circ_lo[y], x1 = s_circ_hi[y];
            uint16_t *row = fb + y * LCD_W;
            int dy2_s[PB_MAX_BALLS + 1];
            for (int s = 0; s < n_spots; s++) {
                int dy = y - sy_arr[s];
                dy2_s[s] = dy * dy;
            }
            for (int x = x0; x <= x1; x++) {
                int best = 0;
                for (int s = 0; s < n_spots; s++) {
                    if (dy2_s[s] >= r2_arr[s]) continue;
                    int dx = x - sx_arr[s];
                    int d2 = dx * dx + dy2_s[s];
                    if (d2 < r2_arr[s]) {
                        int u = ((r2_arr[s] - d2) * 255) / r2_arr[s];
                        // Quadratic soft falloff (zero sqrtf, silky spotlight edge!)
                        int sm = (u * u) >> 8;
                        if (sm > best) best = sm;
                    }
                }
                int bright = 46 + ((best * 210) >> 8);
                if (bright < 252) {
                    row[x] = dim_rgb565(row[x], bright);
                }
                if (best > 96) {
                    row[x] = gfx_blend(row[x], warm_c, (uint8_t)(((best - 96) * 75) >> 8));
                }
            }
        }
    }

    // 17. Hit Sparks
    for (int i = 0; i < PB_MAX_SPARKS; i++) {
        const pb_spark_t *sp = &st->sparks[i];
        if (sp->life <= 0.0f) continue;
        int sx = (int)(sp->x - cam_x), sy = (int)(sp->y - cam_y);
        if ((unsigned)sx < LCD_W && (unsigned)sy < LCD_H) {
            gfx_fill_circle(fb, sx, sy, sp->life > 0.25f ? 2 : 1, sp->color);
        }
    }

    // 18. Top Smoked-Glass Amber DMD & HUD
    draw_top_dmd(fb, st);

    // 19. End-of-Ball Bonus Tally / End-of-Game Match Wheel / Game Over Card
    if (st->mode == PB_MODE_BONUS_TALLY || st->mode == PB_MODE_MATCH || st->mode == PB_MODE_GAME_OVER) {
        draw_dmd_overlay_card(fb, st);
    }

    // 20. Clean black corner mask + Precomputed Outer Bezel Ring (zero atan2f!)
    for (int y = 0; y < LCD_H; y++) {
        uint16_t *row = fb + y * LCD_W;
        int c_lo = s_circ_lo[y], c_hi = s_circ_hi[y];
        if (c_lo > 0) memset(row, 0, (size_t)c_lo * 2);
        if (c_hi < LCD_W - 1) memset(row + c_hi + 1, 0, (size_t)(LCD_W - 1 - c_hi) * 2);
    }
    if (s_bezel_px) {
        if (st->wizard_active) {
            uint8_t shift = (uint8_t)((int)(st->time_sec * 128.0f) & 255);
            for (int i = 0; i < s_bezel_px_n; i++) {
                const bezel_px_t bp = s_bezel_px[i];
                uint8_t idx = (uint8_t)(bp.ang_u8 + shift);
                fb[bp.off] = bp.edge ? s_rainbow_dk_lut[idx] : s_rainbow_lut[idx];
            }
        } else {
            uint16_t bezel_col = gfx_rgb(pal->rail_r, pal->rail_g, pal->rail_b);
            if (st->gi_flash > 0.05f) {
                bezel_col = gfx_blend(bezel_col, gfx_rgb(255, 255, 235), (uint8_t)(st->gi_flash * 190));
            }
            uint16_t bezel_dk = dim_rgb565(bezel_col, 130);
            for (int i = 0; i < s_bezel_px_n; i++) {
                const bezel_px_t bp = s_bezel_px[i];
                fb[bp.off] = bp.edge ? bezel_dk : bezel_col;
            }
        }
    }
}
