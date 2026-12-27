#include "apps.h"
#include "gfx.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ============================================================================
// Isometric Marble Madness (1984 Atari-inspired 3D heightmap racer)
// Built for Waveshare ESP32-S3-Touch-AMOLED-1.75C (466x466 round AMOLED)
// ============================================================================

#define GRID_W          28
#define GRID_H          28

// 2:1 isometric projection metrics (chunky, crisp arcade proportions)
#define TILE_HW         28
#define TILE_HH         14
#define TILE_ZH         16

#define MARBLE_WR       0.28f
#define MARBLE_SR       13
#define STEELIE_WR      0.27f
#define STEELIE_SR      12

#define MAX_STEELIES    4
#define MAX_BUMPERS     2
#define MAX_SHARDS      16
#define NUM_COURSES     3
#define NUM_STARS       28

// Physics constants
#define PHYS_SUBSTEPS   6
#define GRAV_Z          22.0f
#define SLOPE_ACCEL     8.6f
#define TILT_ACCEL      14.8f
#define BOOST_ACCEL     27.0f
#define MAX_SPEED       9.4f
#define INV_SQRT2       0.70710678f

typedef enum {
    TILE_VOID = 0,
    TILE_FLAT,
    TILE_SLOPE_E,       // descends toward +x (u=0 -> h, u=1 -> h-1)
    TILE_SLOPE_W,       // descends toward -x (u=0 -> h-1, u=1 -> h)
    TILE_SLOPE_S,       // descends toward +y (v=0 -> h, v=1 -> h-1)
    TILE_SLOPE_N,       // descends toward -y (v=0 -> h-1, v=1 -> h)
    TILE_ICE,           // low-friction terrace
    TILE_BOOST_E,       // turbo strip (+x)
    TILE_BOOST_W,       // turbo strip (-x)
    TILE_BOOST_S,       // turbo strip (+y)
    TILE_BOOST_N,       // turbo strip (-y)
    TILE_ACID,          // bubbling toxic green hazard
    TILE_GOAL,          // checkered finish pad
    TILE_CHECKPOINT,    // safe respawn pad
} tile_type_t;

typedef struct {
    uint8_t type;
    uint8_t h;          // 0 = abyss, 1..8 = terrace level
} tile_t;

typedef struct {
    float ax, ay;
    float bx, by;
    float x, y, z;
    float vx, vy;
    float speed;
    float phase;
    float hit_flash;
} steelie_t;

typedef struct {
    float ax, ay;
    float bx, by;
    float x, y, z;
    float half_w;
    float height;
    float speed;
    float phase;
    float hit_flash;
} bumper_block_t;

typedef struct {
    float x, y, z;
    float vx, vy, vz;
    float life;
    uint16_t color;
} shard_t;

typedef struct {
    const char *hud_label;
    const char *title;
    float time_limit;
    uint8_t top_r, top_g, top_b;
    uint8_t left_r, left_g, left_b;
    uint8_t right_r, right_g, right_b;
    uint8_t bevel_r, bevel_g, bevel_b;
} course_theme_t;

typedef enum {
    STATE_READY = 0,
    STATE_PLAY,
    STATE_FALLING,
    STATE_SHATTER,
    STATE_COURSE_CLEAR,
    STATE_GRAND_WIN,
    STATE_TIME_UP,
} game_state_t;

static const course_theme_t kThemes[NUM_COURSES] = {
    {
        .hud_label = "RACE 1/3",
        .title     = "PRACTICE RACE",
        .time_limit = 60.0f,
        .top_r = 46,  .top_g = 214, .top_b = 198,
        .left_r = 26, .left_g = 126, .left_b = 132,
        .right_r = 16, .right_g = 74, .right_b = 90,
        .bevel_r = 132, .bevel_g = 246, .bevel_b = 234,
    },
    {
        .hud_label = "RACE 2/3",
        .title     = "BEGINNER RACE",
        .time_limit = 60.0f,
        .top_r = 76,  .top_g = 154, .top_b = 248,
        .left_r = 44, .left_g = 86, .left_b = 172,
        .right_r = 24, .right_g = 48, .right_b = 108,
        .bevel_r = 158, .bevel_g = 208, .bevel_b = 255,
    },
    {
        .hud_label = "RACE 3/3",
        .title     = "SILLY RACE",
        .time_limit = 65.0f,
        .top_r = 228, .top_g = 90,  .top_b = 158,
        .left_r = 144, .left_g = 48, .left_b = 104,
        .right_r = 84, .right_g = 26, .right_b = 68,
        .bevel_r = 255, .bevel_g = 168, .bevel_b = 216,
    },
};

// ============================================================================
// Module state
// ============================================================================

static tile_t s_grid[GRID_H][GRID_W];
static int s_course = 0;
static game_state_t s_state = STATE_READY;
static float s_state_t = 0.0f;
static float s_anim = 0.0f;

// Player marble state (mz = bottom of marble in terrace height levels)
static float s_mx, s_my, s_mz;
static float s_mvx, s_mvy, s_mvz;
static bool  s_grounded = true;
static float s_air_peak_z = 0.0f;
static float s_tilt_x = 0.0f, s_tilt_y = 0.0f;

// Checkpoint & goal center (for off-screen guide arrow)
static float s_cp_x, s_cp_y, s_cp_z;
static int   s_cp_ix = -1, s_cp_iy = -1;
static float s_cp_banner_t = 0.0f;
static float s_goal_x = 22.0f, s_goal_y = 22.0f;

// Camera (smoothly tracks marble in world coords)
static float s_cam_x, s_cam_y, s_cam_z;
static float s_shake = 0.0f;

// Scoring & clock
static float s_time_left = 60.0f;
static int   s_score = 0;
static int   s_last_bonus = 0;
static int   s_low_time_sec = 10;
static float s_sfx_cd = 0.0f;
static float s_boost_sfx_cd = 0.0f;

// Hazards & particles
static int s_n_steelies = 0;
static steelie_t s_steelies[MAX_STEELIES];
static int s_n_bumpers = 0;
static bumper_block_t s_bumpers[MAX_BUMPERS];
static shard_t s_shards[MAX_SHARDS];
static int s_n_shards = 0;

// Circular AMOLED scanline clipping LUT & rasterizer scratch spans
static bool    s_lut_ready = false;
static int16_t s_circ_x0[LCD_H];
static int16_t s_circ_x1[LCD_H];
static int16_t s_span_min[LCD_H];
static int16_t s_span_max[LCD_H];

// Deterministic parallax starfield
static struct {
    int16_t x;
    int16_t y;
    uint16_t c;
} s_stars[NUM_STARS];

// ============================================================================
// Fast color & scanline rasterizer helpers (zero sqrt in tile loops)
// ============================================================================

static inline uint16_t rgb_scale(uint8_t r, uint8_t g, uint8_t b, int num, int den) {
    int rr = (r * num) / den;
    int gg = (g * num) / den;
    int bb = (b * num) / den;
    if (rr > 255) {
        rr = 255;
    }
    if (gg > 255) {
        gg = 255;
    }
    if (bb > 255) {
        bb = 255;
    }
    return gfx_rgb((uint8_t)rr, (uint8_t)gg, (uint8_t)bb);
}

static inline uint16_t darken50(uint16_t sw) {
    uint16_t c = (uint16_t)((sw >> 8) | (sw << 8));
    c = (uint16_t)((c >> 1) & 0x7BEF);
    return (uint16_t)((c >> 8) | (c << 8));
}

static void init_luts(void) {
    if (s_lut_ready) {
        return;
    }
    int r2 = LCD_R * LCD_R;
    for (int y = 0; y < LCD_H; y++) {
        int dy = y - LCD_CY;
        int rem = r2 - dy * dy;
        if (rem <= 0) {
            s_circ_x0[y] = LCD_W;
            s_circ_x1[y] = 0;
        } else {
            int dx = (int)sqrtf((float)rem);
            int x0 = LCD_CX - dx;
            int x1 = LCD_CX + dx + 1;
            if (x0 < 0) {
                x0 = 0;
            }
            if (x1 > LCD_W) {
                x1 = LCD_W;
            }
            s_circ_x0[y] = (int16_t)x0;
            s_circ_x1[y] = (int16_t)x1;
        }
    }

    uint32_t seed = 0x1984A7A1u;
    for (int i = 0; i < NUM_STARS; i++) {
        seed = seed * 1664525u + 1013904223u;
        s_stars[i].x = (int16_t)(seed % LCD_W);
        seed = seed * 1664525u + 1013904223u;
        s_stars[i].y = (int16_t)(seed % LCD_H);
        uint8_t lum = (uint8_t)(42 + ((seed >> 16) % 72));
        s_stars[i].c = gfx_rgb(lum, (uint8_t)(lum + 8), (uint8_t)(lum + 28));
    }
    s_lut_ready = true;
}

static inline void fill_hline_circ(uint16_t *fb, int y, int x0, int x1, uint16_t c) {
    if ((unsigned)y >= LCD_H) {
        return;
    }
    int cx0 = s_circ_x0[y];
    int cx1 = s_circ_x1[y];
    if (x0 < cx0) {
        x0 = cx0;
    }
    if (x1 > cx1) {
        x1 = cx1;
    }
    if (x0 >= x1) {
        return;
    }
    uint16_t *row = fb + y * LCD_W;
    int x = x0;
    if ((x & 1) && x < x1) {
        row[x++] = c;
    }
    uint32_t c32 = ((uint32_t)c << 16) | c;
    uint32_t *p32 = (uint32_t *)(row + x);
    int pairs = (x1 - x) >> 1;
    for (int i = 0; i < pairs; i++) {
        p32[i] = c32;
    }
    x += pairs << 1;
    if (x < x1) {
        row[x] = c;
    }
}

// Watertight integer scanline convex quad filler (half-open [ymin, ymax) & [xmin, xmax))
static void fill_quad(uint16_t *fb,
                      int x0, int y0, int x1, int y1,
                      int x2, int y2, int x3, int y3,
                      uint16_t color) {
    int vx[4] = { x0, x1, x2, x3 };
    int vy[4] = { y0, y1, y2, y3 };

    int ymin = vy[0];
    int ymax = vy[0];
    int xmin_bb = vx[0];
    int xmax_bb = vx[0];
    for (int i = 1; i < 4; i++) {
        if (vy[i] < ymin) {
            ymin = vy[i];
        }
        if (vy[i] > ymax) {
            ymax = vy[i];
        }
        if (vx[i] < xmin_bb) {
            xmin_bb = vx[i];
        }
        if (vx[i] > xmax_bb) {
            xmax_bb = vx[i];
        }
    }
    if (ymax <= 0 || ymin >= LCD_H || xmax_bb <= 0 || xmin_bb >= LCD_W) {
        return;
    }
    if (ymin < 0) {
        ymin = 0;
    }
    if (ymax > LCD_H) {
        ymax = LCD_H;
    }

    for (int y = ymin; y < ymax; y++) {
        s_span_min[y] = 32767;
        s_span_max[y] = -32768;
    }

    for (int e = 0; e < 4; e++) {
        int a = e;
        int b = (e + 1) & 3;
        int ax = vx[a], ay = vy[a];
        int bx = vx[b], by = vy[b];
        if (ay == by) {
            continue;
        }
        if (ay > by) {
            int tx = ax; ax = bx; bx = tx;
            int ty = ay; ay = by; by = ty;
        }
        int ys = ay < ymin ? ymin : ay;
        int ye = by > ymax ? ymax : by;
        int dy = by - ay;
        int dx = bx - ax;
        int den = 2 * dy;
        for (int y = ys; y < ye; y++) {
            int x = ax + (dx * (2 * (y - ay) + 1)) / den;
            if (x < s_span_min[y]) {
                s_span_min[y] = (int16_t)x;
            }
            if (x > s_span_max[y]) {
                s_span_max[y] = (int16_t)x;
            }
        }
    }

    for (int y = ymin; y < ymax; y++) {
        if (s_span_min[y] < s_span_max[y]) {
            fill_hline_circ(fb, y, s_span_min[y], s_span_max[y], color);
        }
    }
}

static void line_circ(uint16_t *fb, int x0, int y0, int x1, int y1, uint16_t c) {
    int dx = abs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if ((unsigned)y0 < LCD_H && x0 >= s_circ_x0[y0] && x0 < s_circ_x1[y0]) {
            fb[y0 * LCD_W + x0] = c;
        }
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

// Fast 50% translucent flattened shadow ellipse (zero sqrtf via integer radius table)
static void draw_shadow_ellipse(uint16_t *fb, int cx, int cy, int rx, int ry) {
    if (rx < 2 || ry < 1) {
        return;
    }
    int rx2 = rx * rx;
    int ry2 = ry * ry;
    int rhs = rx2 * ry2;
    for (int dy = -ry; dy <= ry; dy++) {
        int y = cy + dy;
        if ((unsigned)y >= LCD_H) {
            continue;
        }
        int rem = rhs - dy * dy * rx2;
        if (rem < 0) {
            continue;
        }
        // Fast integer span search (rx <= 14)
        int dx = rx;
        while (dx > 0 && dx * dx * ry2 > rem) {
            dx--;
        }
        int x0 = cx - dx;
        int x1 = cx + dx + 1;
        if (x0 < s_circ_x0[y]) {
            x0 = s_circ_x0[y];
        }
        if (x1 > s_circ_x1[y]) {
            x1 = s_circ_x1[y];
        }
        uint16_t *row = fb + y * LCD_W;
        for (int x = x0; x < x1; x++) {
            row[x] = darken50(row[x]);
        }
    }
}

// ============================================================================
// Heightfield geometry & tile corner helpers
// ============================================================================

static inline void tile_corners_z(const tile_t *t, int *z00, int *z10, int *z11, int *z01) {
    int h = (int)t->h;
    int hm = h > 0 ? h - 1 : 0;
    switch (t->type) {
        case TILE_SLOPE_E:
            *z00 = h;  *z01 = h;  *z10 = hm; *z11 = hm;
            break;
        case TILE_SLOPE_W:
            *z00 = hm; *z01 = hm; *z10 = h;  *z11 = h;
            break;
        case TILE_SLOPE_S:
            *z00 = h;  *z10 = h;  *z01 = hm; *z11 = hm;
            break;
        case TILE_SLOPE_N:
            *z00 = hm; *z10 = hm; *z01 = h;  *z11 = h;
            break;
        default:
            *z00 = h;  *z10 = h;  *z11 = h;  *z01 = h;
            break;
    }
}

static inline float tile_surface_z(int ix, int iy, float u, float v) {
    if (ix < 0 || ix >= GRID_W || iy < 0 || iy >= GRID_H) {
        return -10.0f;
    }
    const tile_t *t = &s_grid[iy][ix];
    if (t->type == TILE_VOID || t->h == 0) {
        return -10.0f;
    }
    if (u < 0.0f) {
        u = 0.0f;
    } else if (u > 1.0f) {
        u = 1.0f;
    }
    if (v < 0.0f) {
        v = 0.0f;
    } else if (v > 1.0f) {
        v = 1.0f;
    }
    float h = (float)t->h;
    switch (t->type) {
        case TILE_SLOPE_E: return h - u;
        case TILE_SLOPE_W: return (h - 1.0f) + u;
        case TILE_SLOPE_S: return h - v;
        case TILE_SLOPE_N: return (h - 1.0f) + v;
        default:           return h;
    }
}

static float query_terrain(float wx, float wy, tile_type_t *out_type, float *out_sx, float *out_sy) {
    int ix = (int)floorf(wx);
    int iy = (int)floorf(wy);
    if (ix < 0 || ix >= GRID_W || iy < 0 || iy >= GRID_H) {
        if (out_type) {
            *out_type = TILE_VOID;
        }
        if (out_sx) {
            *out_sx = 0.0f;
        }
        if (out_sy) {
            *out_sy = 0.0f;
        }
        return -10.0f;
    }
    const tile_t *t = &s_grid[iy][ix];
    if (out_type) {
        *out_type = (tile_type_t)t->type;
    }
    float sx = 0.0f;
    float sy = 0.0f;
    if (t->type == TILE_SLOPE_E) {
        sx = 1.0f;
    } else if (t->type == TILE_SLOPE_W) {
        sx = -1.0f;
    } else if (t->type == TILE_SLOPE_S) {
        sy = 1.0f;
    } else if (t->type == TILE_SLOPE_N) {
        sy = -1.0f;
    }
    if (out_sx) {
        *out_sx = sx;
    }
    if (out_sy) {
        *out_sy = sy;
    }
    return tile_surface_z(ix, iy, wx - (float)ix, wy - (float)iy);
}

// ============================================================================
// Declarative Course Builder (3 escalating 28x28 heightmap courses)
// ============================================================================

static void set_tile(int x, int y, tile_type_t type, int h) {
    if (x < 0 || x >= GRID_W || y < 0 || y >= GRID_H) {
        return;
    }
    s_grid[y][x].type = (uint8_t)type;
    s_grid[y][x].h = (uint8_t)(type == TILE_VOID ? 0 : h);
}

static void fill_tiles(int x0, int y0, int x1, int y1, tile_type_t type, int h) {
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            set_tile(x, y, type, h);
        }
    }
}

static void add_steelie(float ax, float ay, float bx, float by, float speed, float phase) {
    if (s_n_steelies >= MAX_STEELIES) {
        return;
    }
    steelie_t *st = &s_steelies[s_n_steelies++];
    st->ax = ax;
    st->ay = ay;
    st->bx = bx;
    st->by = by;
    st->speed = speed;
    st->phase = phase;
    float t = 0.5f - 0.5f * cosf(phase);
    st->x = ax + (bx - ax) * t;
    st->y = ay + (by - ay) * t;
    st->z = query_terrain(st->x, st->y, NULL, NULL, NULL);
    st->vx = 0.0f;
    st->vy = 0.0f;
    st->hit_flash = 0.0f;
}

static void add_bumper(float ax, float ay, float bx, float by, float speed, float phase) {
    if (s_n_bumpers >= MAX_BUMPERS) {
        return;
    }
    bumper_block_t *bm = &s_bumpers[s_n_bumpers++];
    bm->ax = ax;
    bm->ay = ay;
    bm->bx = bx;
    bm->by = by;
    bm->half_w = 0.36f;
    bm->height = 0.85f;
    bm->speed = speed;
    bm->phase = phase;
    float t = 0.5f - 0.5f * cosf(phase);
    bm->x = ax + (bx - ax) * t;
    bm->y = ay + (by - ay) * t;
    bm->z = query_terrain(bm->x, bm->y, NULL, NULL, NULL);
    bm->hit_flash = 0.0f;
}

static void load_course(int idx, bool keep_score, float carry_bonus) {
    s_course = idx % NUM_COURSES;
    memset(s_grid, 0, sizeof(s_grid));
    s_n_steelies = 0;
    s_n_bumpers = 0;
    s_n_shards = 0;

    if (!keep_score) {
        s_score = 0;
    }

    float start_x = 3.5f;
    float start_y = 3.5f;

    if (s_course == 0) {
        // --------------------------------------------------------------------
        // COURSE 1: PRACTICE RACE
        // Wide bright-teal checkered terraces, gentle ramps, bridge, boost, goal
        // --------------------------------------------------------------------
        // Start terrace (h=7)
        fill_tiles(2, 2, 6, 6, TILE_FLAT, 7);
        set_tile(2, 2, TILE_FLAT, 8); // decorative corner pillar
        set_tile(6, 2, TILE_FLAT, 8);

        // Gentle downhill ramp East (7 -> 5)
        fill_tiles(7, 3, 7, 5, TILE_SLOPE_E, 7);
        fill_tiles(8, 3, 8, 5, TILE_SLOPE_E, 6);

        // Upper Plaza (h=5) with friendly outer backstop wall
        fill_tiles(9, 2, 14, 7, TILE_FLAT, 5);
        fill_tiles(15, 2, 15, 5, TILE_FLAT, 6);
        set_tile(11, 5, TILE_CHECKPOINT, 5);

        // Wide downhill ramp South (5 -> 3)
        fill_tiles(10, 8, 13, 8, TILE_SLOPE_S, 5);
        fill_tiles(10, 9, 13, 9, TILE_SLOPE_S, 4);

        // Mid Terrace + Wide Scenic Bridge over the Void (h=3)
        fill_tiles(9, 10, 14, 13, TILE_FLAT, 3);
        fill_tiles(15, 11, 19, 12, TILE_FLAT, 3);
        fill_tiles(20, 10, 24, 14, TILE_FLAT, 3);
        set_tile(24, 10, TILE_FLAT, 4);
        set_tile(21, 12, TILE_CHECKPOINT, 3);

        // Final descent with turbo boost strip to checkered goal (3 -> 1)
        fill_tiles(21, 15, 23, 15, TILE_SLOPE_S, 3);
        fill_tiles(21, 16, 23, 18, TILE_FLAT, 2);
        set_tile(22, 16, TILE_BOOST_S, 2);
        set_tile(22, 17, TILE_BOOST_S, 2);
        fill_tiles(21, 19, 23, 19, TILE_SLOPE_S, 2);

        // Checkered Goal Arena (h=1)
        fill_tiles(20, 20, 24, 24, TILE_FLAT, 1);
        fill_tiles(21, 21, 23, 23, TILE_GOAL, 1);

        start_x = 4.0f;
        start_y = 4.0f;
        s_goal_x = 22.5f;
        s_goal_y = 22.5f;
    } else if (s_course == 1) {
        // --------------------------------------------------------------------
        // COURSE 2: BEGINNER RACE
        // Narrower cliffs, steep S-ramps, ice chicane, drop ledge, 2 Steelies!
        // --------------------------------------------------------------------
        // High start cliff (h=8)
        fill_tiles(2, 2, 5, 5, TILE_FLAT, 8);

        // Steep S-Ramp #1 East (8 -> 6)
        fill_tiles(6, 3, 6, 4, TILE_SLOPE_E, 8);
        fill_tiles(7, 3, 7, 4, TILE_SLOPE_E, 7);
        fill_tiles(8, 2, 12, 5, TILE_FLAT, 6);
        fill_tiles(13, 2, 13, 5, TILE_FLAT, 7); // bounce backstop

        // Steep S-Ramp #2 South (6 -> 4)
        fill_tiles(9, 6, 11, 6, TILE_SLOPE_S, 6);
        fill_tiles(9, 7, 11, 7, TILE_SLOPE_S, 5);
        fill_tiles(6, 8, 12, 11, TILE_FLAT, 4);
        set_tile(10, 9, TILE_CHECKPOINT, 4);

        // West ramp down into Ice Chicane (4 -> 3)
        fill_tiles(5, 9, 5, 10, TILE_SLOPE_W, 4);

        // Ice Chicane (h=3) with protective bumper posts on outer turns
        fill_tiles(2, 9, 4, 13, TILE_ICE, 3);
        fill_tiles(2, 14, 9, 16, TILE_ICE, 3);
        fill_tiles(1, 9, 1, 15, TILE_FLAT, 4); // outer cliff wall
        fill_tiles(2, 17, 6, 17, TILE_FLAT, 4); // bottom rail on first curve
        set_tile(9, 15, TILE_CHECKPOINT, 3);

        // Narrow Cliff Spine (h=3) -> 1-level Airborne Drop Ledge into h=2 Arena!
        fill_tiles(10, 14, 15, 15, TILE_FLAT, 3);
        fill_tiles(16, 13, 22, 18, TILE_FLAT, 2);
        fill_tiles(23, 14, 23, 17, TILE_FLAT, 3); // far backstop
        set_tile(17, 15, TILE_CHECKPOINT, 2);

        // Final ramp to Goal (2 -> 1)
        fill_tiles(19, 19, 21, 19, TILE_SLOPE_S, 2);
        fill_tiles(18, 20, 23, 24, TILE_FLAT, 1);
        fill_tiles(19, 21, 21, 23, TILE_GOAL, 1);

        // Patrolling Black Steelies
        add_steelie(6.8f, 10.2f, 11.6f, 10.2f, 2.2f, 0.0f);
        add_steelie(19.5f, 13.7f, 19.5f, 17.6f, 2.5f, 1.5f);

        start_x = 3.5f;
        start_y = 3.5f;
        s_goal_x = 20.5f;
        s_goal_y = 22.5f;
    } else {
        // --------------------------------------------------------------------
        // COURSE 3: SILLY / INTERMEDIATE RACE
        // Split paths: Boost Jump Ramp over Void OR Acid Plaza, Dual Steelies,
        // Oscillating Neon Bumper Block, Ice-Acid Deck, Dramatic Turbo Finale!
        // --------------------------------------------------------------------
        // High start terrace (h=8)
        fill_tiles(2, 2, 5, 5, TILE_FLAT, 8);

        // --- PATH A (Upper-Right): Boost Jump Ramp across 2-tile chasm! ---
        fill_tiles(6, 3, 6, 4, TILE_SLOPE_E, 8);
        fill_tiles(7, 3, 7, 4, TILE_SLOPE_E, 7);
        fill_tiles(8, 3, 10, 4, TILE_BOOST_E, 6);
        fill_tiles(11, 3, 11, 4, TILE_SLOPE_W, 7); // uphill launch lip (6 -> 7)
        // x=12..13 is TILE_VOID chasm!
        fill_tiles(14, 2, 19, 6, TILE_FLAT, 5);   // landing terrace (h=5)
        fill_tiles(20, 2, 20, 6, TILE_FLAT, 6);   // catch backstop
        fill_tiles(15, 7, 17, 8, TILE_FLAT, 5);   // bridge into Central Hub

        // --- PATH B (Lower-Left): Acid Gauntlet ---
        fill_tiles(3, 6, 4, 6, TILE_SLOPE_S, 8);
        fill_tiles(3, 7, 4, 7, TILE_SLOPE_S, 7);
        fill_tiles(2, 8, 9, 13, TILE_FLAT, 6);
        fill_tiles(4, 10, 5, 11, TILE_ACID, 6);
        fill_tiles(7, 8, 7, 9, TILE_ACID, 6);
        fill_tiles(10, 10, 10, 12, TILE_SLOPE_E, 6); // 6 -> 5
        fill_tiles(11, 10, 13, 12, TILE_FLAT, 5);

        // --- CENTRAL HUB (h=5) with Acid Pools, Steelie #1 & Neon Bumper ---
        fill_tiles(14, 9, 21, 14, TILE_FLAT, 5);
        set_tile(15, 11, TILE_CHECKPOINT, 5);
        fill_tiles(19, 9, 20, 10, TILE_ACID, 5);
        fill_tiles(14, 13, 15, 14, TILE_ACID, 5);

        // Descent South to Ice-Acid Deck (5 -> 3)
        fill_tiles(18, 15, 20, 15, TILE_SLOPE_S, 5);
        fill_tiles(18, 16, 20, 16, TILE_SLOPE_S, 4);

        // Ice-Acid Deck (h=3)
        fill_tiles(14, 17, 21, 19, TILE_ICE, 3);
        fill_tiles(17, 18, 18, 18, TILE_ACID, 3);
        fill_tiles(22, 17, 22, 19, TILE_FLAT, 4); // East rail

        // West Turnaround & Guarded Approach (h=3)
        fill_tiles(10, 17, 13, 22, TILE_FLAT, 3);
        set_tile(12, 18, TILE_CHECKPOINT, 3);

        // Dramatic Final Turbo Ramp East (3 -> 2 -> 1)
        fill_tiles(14, 21, 14, 22, TILE_SLOPE_E, 3);
        fill_tiles(15, 21, 16, 22, TILE_BOOST_E, 2);
        fill_tiles(17, 21, 17, 22, TILE_SLOPE_E, 2);

        // Grand Checkered Goal Plaza (h=1)
        fill_tiles(18, 20, 24, 24, TILE_FLAT, 1);
        fill_tiles(20, 21, 22, 23, TILE_GOAL, 1);
        fill_tiles(25, 20, 25, 24, TILE_FLAT, 2); // finish backstop

        // Dual Steelies + Oscillating Bumper Block
        add_steelie(16.2f, 10.6f, 20.6f, 12.2f, 2.3f, 0.0f);
        add_steelie(10.6f, 20.2f, 13.4f, 20.2f, 2.7f, 1.2f);
        add_bumper(16.8f, 13.4f, 20.4f, 13.4f, 2.1f, 0.5f);

        start_x = 3.5f;
        start_y = 3.5f;
        s_goal_x = 21.5f;
        s_goal_y = 22.5f;
    }

    s_mx = start_x;
    s_my = start_y;
    s_mz = query_terrain(s_mx, s_my, NULL, NULL, NULL);
    s_mvx = 0.0f;
    s_mvy = 0.0f;
    s_mvz = 0.0f;
    s_grounded = true;
    s_air_peak_z = s_mz;

    s_cp_x = s_mx;
    s_cp_y = s_my;
    s_cp_z = s_mz;
    s_cp_ix = (int)floorf(s_mx);
    s_cp_iy = (int)floorf(s_my);
    s_cp_banner_t = 0.0f;

    s_cam_x = s_mx;
    s_cam_y = s_my;
    s_cam_z = s_mz;
    s_shake = 0.0f;

    s_time_left = kThemes[s_course].time_limit + carry_bonus;
    if (s_time_left > 99.0f) {
        s_time_left = 99.0f;
    }
    s_low_time_sec = 10;
    s_state = STATE_READY;
    s_state_t = 0.0f;
}

static void respawn_at_checkpoint(void) {
    s_mx = s_cp_x;
    s_my = s_cp_y;
    s_mz = s_cp_z + 1.4f; // brief drop-in onto checkpoint!
    s_mvx = 0.0f;
    s_mvy = 0.0f;
    s_mvz = 0.0f;
    s_grounded = false;
    s_air_peak_z = s_mz;
    s_n_shards = 0;

    // Small time penalty on respawn (classic arcade tension)
    s_time_left -= 3.0f;
    if (s_time_left < 0.0f) {
        s_time_left = 0.0f;
    }

    s_state = STATE_PLAY;
    s_state_t = 0.0f;
    audio_play_sfx(SFX_CLICK, 1.15f, 0.5f);
}

static void spawn_shatter(float wx, float wy, float wz, bool acid_tint) {
    s_n_shards = MAX_SHARDS;
    uint32_t seed = (uint32_t)(s_anim * 10000.0f) ^ 0x5A3C91u;
    for (int i = 0; i < MAX_SHARDS; i++) {
        seed = seed * 1664525u + 1013904223u;
        float ang = (float)(i) * (6.2831853f / (float)MAX_SHARDS) + ((float)(seed & 255) / 255.0f) * 0.35f;
        seed = seed * 1664525u + 1013904223u;
        float spd = 1.6f + ((float)(seed & 255) / 255.0f) * 3.4f;
        seed = seed * 1664525u + 1013904223u;
        float vz = 3.2f + ((float)(seed & 255) / 255.0f) * 4.5f;

        s_shards[i].x = wx;
        s_shards[i].y = wy;
        s_shards[i].z = wz + 0.25f;
        s_shards[i].vx = cosf(ang) * spd;
        s_shards[i].vy = sinf(ang) * spd;
        s_shards[i].vz = vz;
        s_shards[i].life = 0.72f;
        if (acid_tint && (i & 1)) {
            s_shards[i].color = gfx_rgb(130, 255, 95);
        } else {
            s_shards[i].color = (i & 1) ? gfx_rgb(90, 210, 255) : gfx_rgb(200, 240, 255);
        }
    }
}

// ============================================================================
// Physics & Update Loop (6 substeps/frame)
// ============================================================================

static void update_hazards(float dt) {
    for (int i = 0; i < s_n_steelies; i++) {
        steelie_t *st = &s_steelies[i];
        st->phase += st->speed * dt;
        if (st->hit_flash > 0.0f) {
            st->hit_flash -= dt * 3.5f;
            if (st->hit_flash < 0.0f) {
                st->hit_flash = 0.0f;
            }
        }
        float old_x = st->x;
        float old_y = st->y;
        float t = 0.5f - 0.5f * cosf(st->phase);
        st->x = st->ax + (st->bx - st->ax) * t;
        st->y = st->ay + (st->by - st->ay) * t;
        if (dt > 0.0001f) {
            st->vx = (st->x - old_x) / dt;
            st->vy = (st->y - old_y) / dt;
        }
        st->z = query_terrain(st->x, st->y, NULL, NULL, NULL);
    }

    for (int i = 0; i < s_n_bumpers; i++) {
        bumper_block_t *bm = &s_bumpers[i];
        bm->phase += bm->speed * dt;
        if (bm->hit_flash > 0.0f) {
            bm->hit_flash -= dt * 3.5f;
            if (bm->hit_flash < 0.0f) {
                bm->hit_flash = 0.0f;
            }
        }
        float t = 0.5f - 0.5f * cosf(bm->phase);
        bm->x = bm->ax + (bm->bx - bm->ax) * t;
        bm->y = bm->ay + (bm->by - bm->ay) * t;
        bm->z = query_terrain(bm->x, bm->y, NULL, NULL, NULL);
    }
}

static void update_shards(float dt) {
    for (int i = 0; i < s_n_shards; i++) {
        if (s_shards[i].life <= 0.0f) {
            continue;
        }
        s_shards[i].life -= dt;
        s_shards[i].vz -= GRAV_Z * dt;
        s_shards[i].x += s_shards[i].vx * dt;
        s_shards[i].y += s_shards[i].vy * dt;
        s_shards[i].z += s_shards[i].vz * dt;
    }
}

static void madness_init(void) {
    init_luts();
    load_course(0, false, 0.0f);
}

static bool s_music_on = true;

static void madness_sync_music(void) {
    bool playing = (s_state == STATE_READY || s_state == STATE_PLAY ||
                    s_state == STATE_FALLING || s_state == STATE_SHATTER);
    if (s_music_on && playing) {
        audio_set_music(s_course + 1, s_time_left <= 15.0f);
    } else {
        audio_set_music(0, false);
    }
}

static void madness_enter(void) {
    init_luts();
    load_course(s_course, false, 0.0f);
    madness_sync_music();
}

static void madness_update(const board_input_t *in, const audio_analysis_t *aud, float dt,
                           bool double_tap, bool single_tap) {
    (void)aud;
    if (dt > 0.04f) {
        dt = 0.04f;
    }
    s_anim += dt;
    if (s_sfx_cd > 0.0f) {
        s_sfx_cd -= dt;
    }
    if (s_boost_sfx_cd > 0.0f) {
        s_boost_sfx_cd -= dt;
    }
    if (s_cp_banner_t > 0.0f) {
        s_cp_banner_t -= dt;
    }
    if (s_shake > 0.0f) {
        s_shake -= dt * 24.0f;
        if (s_shake < 0.0f) {
            s_shake = 0.0f;
        }
    }

    // Single-tap during active race toggles FM arcade music on/off
    if (single_tap && (s_state == STATE_PLAY || s_state == STATE_READY)) {
        s_music_on = !s_music_on;
        audio_play_sfx(SFX_CLICK, s_music_on ? 1.4f : 0.9f, 0.45f);
    }

    // Double-tap skips to next course (or restarts from course 1 on end screens)
    if (double_tap) {
        if (s_state == STATE_TIME_UP || s_state == STATE_GRAND_WIN) {
            load_course(0, false, 0.0f);
        } else {
            load_course((s_course + 1) % NUM_COURSES, false, 0.0f);
        }
        madness_sync_music();
        audio_play_sfx(SFX_CLICK, 1.35f, 0.55f);
        return;
    }

    madness_sync_music();

    update_hazards(dt);
    update_shards(dt);

    // Smooth camera tracking
    float cam_rate = fminf(1.0f, dt * 8.5f);
    s_cam_x += (s_mx - s_cam_x) * cam_rate;
    s_cam_y += (s_my - s_cam_y) * cam_rate;
    float target_cz = s_mz > 0.5f ? s_mz : 0.5f;
    s_cam_z += (target_cz - s_cam_z) * fminf(1.0f, dt * 6.5f);

    if (s_state == STATE_READY) {
        s_state_t += dt;
        if (s_state_t >= 0.65f) {
            s_state = STATE_PLAY;
            s_state_t = 0.0f;
            audio_play_sfx(SFX_CLICK, 1.5f, 0.55f);
        }
        return;
    }

    if (s_state == STATE_FALLING) {
        s_state_t += dt;
        s_mvz -= GRAV_Z * dt;
        s_mx += s_mvx * dt * 0.45f;
        s_my += s_mvy * dt * 0.45f;
        s_mz += s_mvz * dt;
        if (s_state_t >= 0.70f) {
            if (s_time_left <= 0.0f) {
                s_state = STATE_TIME_UP;
                s_state_t = 0.0f;
            } else {
                respawn_at_checkpoint();
            }
        }
        return;
    }

    if (s_state == STATE_SHATTER) {
        s_state_t += dt;
        if (s_state_t >= 0.78f) {
            if (s_time_left <= 0.0f) {
                s_state = STATE_TIME_UP;
                s_state_t = 0.0f;
            } else {
                respawn_at_checkpoint();
            }
        }
        return;
    }

    if (s_state == STATE_COURSE_CLEAR) {
        s_state_t += dt;
        s_mvx *= 0.88f;
        s_mvy *= 0.88f;
        if (s_state_t >= 2.2f || (single_tap && s_state_t > 0.45f)) {
            float carry = fminf(15.0f, s_time_left * 0.30f);
            load_course(s_course + 1, true, carry);
        }
        return;
    }

    if (s_state == STATE_GRAND_WIN || s_state == STATE_TIME_UP) {
        s_state_t += dt;
        if (s_state_t >= 3.4f || (single_tap && s_state_t > 0.5f)) {
            load_course(0, false, 0.0f);
        }
        return;
    }

    // --- Active Gameplay (STATE_PLAY) ---
    s_time_left -= dt;
    if (s_time_left <= 0.0f) {
        s_time_left = 0.0f;
        s_state = STATE_TIME_UP;
        s_state_t = 0.0f;
        audio_play_sfx(SFX_HOLE, 0.75f, 0.75f);
        return;
    }
    int cur_sec = (int)ceilf(s_time_left);
    if (cur_sec < s_low_time_sec && cur_sec <= 9 && cur_sec > 0) {
        s_low_time_sec = cur_sec;
        audio_play_sfx(SFX_CLICK, 1.85f, 0.28f);
    }

    // Screen-aligned IMU tilt -> 45-degree inverse isometric world acceleration
    float raw_gx = in->imu_ok ? in->ax : 0.0f;
    float raw_gy = in->imu_ok ? in->ay : 0.0f;
    s_tilt_x = s_tilt_x * 0.72f + raw_gx * 0.28f;
    s_tilt_y = s_tilt_y * 0.72f + raw_gy * 0.28f;

    float gx = s_tilt_x;
    float gy = s_tilt_y;
    if (fabsf(gx) < 0.032f) {
        gx = 0.0f;
    }
    if (fabsf(gy) < 0.032f) {
        gy = 0.0f;
    }
    // Clamp tilt input magnitude nicely
    float tmag = sqrtf(gx * gx + gy * gy);
    if (tmag > 0.85f) {
        float sc = 0.85f / tmag;
        gx *= sc;
        gy *= sc;
    }

    // 45-degree inverse isometric rotation:
    // screen +x (gx) -> world (+x, -y); screen +y (gy) -> world (+x, +y)
    float w_ax = (gx + gy) * INV_SQRT2;
    float w_ay = (gy - gx) * INV_SQRT2;

    const float sdt = dt / (float)PHYS_SUBSTEPS;

    for (int sub = 0; sub < PHYS_SUBSTEPS; sub++) {
        tile_type_t ttype = TILE_VOID;
        float slp_x = 0.0f;
        float slp_y = 0.0f;
        float gh = query_terrain(s_mx, s_my, &ttype, &slp_x, &slp_y);

        // Surface control authority & friction
        float ctrl = 1.0f;
        float fric = 2.05f;
        if (!s_grounded) {
            ctrl = 0.24f;
            fric = 0.14f;
        } else if (ttype == TILE_ICE) {
            ctrl = 0.44f;
            fric = 0.24f;
        }

        s_mvx += w_ax * TILT_ACCEL * ctrl * sdt;
        s_mvy += w_ay * TILT_ACCEL * ctrl * sdt;

        if (s_grounded) {
            // Real downhill terrain gradient pull!
            s_mvx += slp_x * SLOPE_ACCEL * sdt;
            s_mvy += slp_y * SLOPE_ACCEL * sdt;

            // Turbo boost strips
            if (ttype == TILE_BOOST_E) {
                s_mvx += BOOST_ACCEL * sdt;
                if (s_boost_sfx_cd <= 0.0f) {
                    audio_play_sfx(SFX_CLICK, 1.75f, 0.38f);
                    s_boost_sfx_cd = 0.14f;
                }
            } else if (ttype == TILE_BOOST_W) {
                s_mvx -= BOOST_ACCEL * sdt;
                if (s_boost_sfx_cd <= 0.0f) {
                    audio_play_sfx(SFX_CLICK, 1.75f, 0.38f);
                    s_boost_sfx_cd = 0.14f;
                }
            } else if (ttype == TILE_BOOST_S) {
                s_mvy += BOOST_ACCEL * sdt;
                if (s_boost_sfx_cd <= 0.0f) {
                    audio_play_sfx(SFX_CLICK, 1.75f, 0.38f);
                    s_boost_sfx_cd = 0.14f;
                }
            } else if (ttype == TILE_BOOST_N) {
                s_mvy -= BOOST_ACCEL * sdt;
                if (s_boost_sfx_cd <= 0.0f) {
                    audio_play_sfx(SFX_CLICK, 1.75f, 0.38f);
                    s_boost_sfx_cd = 0.14f;
                }
            }
        }

        // Friction damping & horizontal speed cap
        float damp = 1.0f - fric * sdt;
        if (damp < 0.85f) {
            damp = 0.85f;
        }
        s_mvx *= damp;
        s_mvy *= damp;

        float spd2 = s_mvx * s_mvx + s_mvy * s_mvy;
        if (spd2 > MAX_SPEED * MAX_SPEED) {
            float sc = MAX_SPEED / sqrtf(spd2);
            s_mvx *= sc;
            s_mvy *= sc;
        }

        // Advance horizontal position
        s_mx += s_mvx * sdt;
        s_my += s_mvy * sdt;

        // Cliff wall collision against taller neighboring tiles (3x3 check)
        int cur_ix = (int)floorf(s_mx);
        int cur_iy = (int)floorf(s_my);
        for (int ty = cur_iy - 1; ty <= cur_iy + 1; ty++) {
            for (int tx = cur_ix - 1; tx <= cur_ix + 1; tx++) {
                if (tx < 0 || tx >= GRID_W || ty < 0 || ty >= GRID_H) {
                    continue;
                }
                if (s_grid[ty][tx].type == TILE_VOID) {
                    continue;
                }
                float cx = s_mx;
                if (cx < (float)tx) {
                    cx = (float)tx;
                } else if (cx > (float)(tx + 1)) {
                    cx = (float)(tx + 1);
                }
                float cy = s_my;
                if (cy < (float)ty) {
                    cy = (float)ty;
                } else if (cy > (float)(ty + 1)) {
                    cy = (float)(ty + 1);
                }
                float dx = s_mx - cx;
                float dy = s_my - cy;
                float d2 = dx * dx + dy * dy;
                if (d2 > 1e-7f && d2 < MARBLE_WR * MARBLE_WR) {
                    float edge_h = tile_surface_z(tx, ty, cx - (float)tx, cy - (float)ty);
                    if (edge_h > s_mz + 0.24f) {
                        float d = sqrtf(d2);
                        float nx = dx / d;
                        float ny = dy / d;
                        s_mx = cx + nx * MARBLE_WR;
                        s_my = cy + ny * MARBLE_WR;
                        float vn = s_mvx * nx + s_mvy * ny;
                        if (vn < 0.0f) {
                            s_mvx -= 1.62f * vn * nx;
                            s_mvy -= 1.62f * vn * ny;
                            if (-vn > 1.2f && s_sfx_cd <= 0.0f) {
                                audio_play_sfx(SFX_WALL, 1.05f, fminf(0.65f, -vn * 0.12f));
                                s_sfx_cd = 0.06f;
                            }
                        }
                    }
                }
            }
        }

        // Steelie enemy collisions (elastic 3D sphere-sphere bump)
        for (int i = 0; i < s_n_steelies; i++) {
            steelie_t *st = &s_steelies[i];
            float dz = s_mz - st->z;
            if (fabsf(dz) > 0.72f) {
                continue;
            }
            float dx = s_mx - st->x;
            float dy = s_my - st->y;
            float min_d = MARBLE_WR + STEELIE_WR;
            float d2 = dx * dx + dy * dy;
            if (d2 < min_d * min_d && d2 > 1e-6f) {
                float d = sqrtf(d2);
                float nx = dx / d;
                float ny = dy / d;
                s_mx = st->x + nx * min_d;
                s_my = st->y + ny * min_d;
                float rvx = s_mvx - st->vx;
                float rvy = s_mvy - st->vy;
                float vn = rvx * nx + rvy * ny;
                if (vn < 0.0f) {
                    s_mvx -= 1.85f * vn * nx;
                    s_mvy -= 1.85f * vn * ny;
                }
                s_mvx += nx * 3.6f;
                s_mvy += ny * 3.6f;
                st->hit_flash = 1.0f;
                s_shake = 4.5f;
                if (s_sfx_cd <= 0.0f) {
                    audio_play_sfx(SFX_BUMPER, 0.85f + 0.15f * (float)i, 0.75f);
                    s_sfx_cd = 0.07f;
                }
            }
        }

        // Oscillating Neon Bumper Block collisions
        for (int i = 0; i < s_n_bumpers; i++) {
            bumper_block_t *bm = &s_bumpers[i];
            if (s_mz > bm->z + bm->height || s_mz < bm->z - 0.35f) {
                continue;
            }
            float bx0 = bm->x - bm->half_w;
            float bx1 = bm->x + bm->half_w;
            float by0 = bm->y - bm->half_w;
            float by1 = bm->y + bm->half_w;
            float cx = s_mx < bx0 ? bx0 : (s_mx > bx1 ? bx1 : s_mx);
            float cy = s_my < by0 ? by0 : (s_my > by1 ? by1 : s_my);
            float dx = s_mx - cx;
            float dy = s_my - cy;
            float d2 = dx * dx + dy * dy;
            if (d2 < MARBLE_WR * MARBLE_WR) {
                float nx = 0.0f;
                float ny = 1.0f;
                if (d2 > 1e-6f) {
                    float d = sqrtf(d2);
                    nx = dx / d;
                    ny = dy / d;
                }
                s_mx = cx + nx * MARBLE_WR;
                s_my = cy + ny * MARBLE_WR;
                float vn = s_mvx * nx + s_mvy * ny;
                if (vn < 0.0f) {
                    s_mvx -= 1.9f * vn * nx;
                    s_mvy -= 1.9f * vn * ny;
                }
                s_mvx += nx * 4.0f;
                s_mvy += ny * 4.0f;
                bm->hit_flash = 1.0f;
                s_shake = 5.0f;
                if (s_sfx_cd <= 0.0f) {
                    audio_play_sfx(SFX_BUMPER, 1.3f, 0.75f);
                    s_sfx_cd = 0.07f;
                }
            }
        }

        // Re-evaluate ground height after horizontal move + collisions
        gh = query_terrain(s_mx, s_my, &ttype, &slp_x, &slp_y);

        if (s_grounded) {
            if (s_mz > gh + 0.09f) {
                // Rolled off a ledge or launched off an uphill jump ramp!
                s_grounded = false;
                s_air_peak_z = s_mz;
                // Cap upward ramp launch so boost jumps arc cleanly onto landing pads
                if (s_mvz > 5.0f) {
                    s_mvz = 5.0f;
                }
            } else {
                s_mz = gh;
                // Track slope vertical velocity (scales uphill launch realistically)
                float slope_vz = -(s_mvx * slp_x + s_mvy * slp_y);
                s_mvz = slope_vz > 0.0f ? slope_vz * 0.68f : slope_vz * 0.25f;
            }
        } else {
            // True 3D ballistic arc under gravity
            s_mvz -= GRAV_Z * sdt;
            s_mz += s_mvz * sdt;
            if (s_mz > s_air_peak_z) {
                s_air_peak_z = s_mz;
            }
            if (gh > 0.0f && s_mz <= gh) {
                float impact = -s_mvz;
                float drop_h = s_air_peak_z - gh;
                s_mz = gh;
                if (impact > 3.1f) {
                    s_mvz = impact * 0.42f;
                    s_air_peak_z = gh;
                    if (drop_h > 0.6f) {
                        s_shake = fminf(5.5f, drop_h * 1.4f);
                    }
                    if (s_sfx_cd <= 0.0f) {
                        float gain = fminf(0.85f, 0.22f + drop_h * 0.22f);
                        float pitch = fmaxf(0.62f, 1.15f - drop_h * 0.12f);
                        audio_play_sfx(SFX_WALL, pitch, gain);
                        s_sfx_cd = 0.055f;
                    }
                } else {
                    s_mvz = 0.0f;
                    s_grounded = true;
                    if (impact > 1.1f && s_sfx_cd <= 0.0f) {
                        audio_play_sfx(SFX_CLACK, 1.1f, fminf(0.45f, impact * 0.12f));
                        s_sfx_cd = 0.05f;
                    }
                }
            }
        }

        // Fall into Void (only triggers once below lowest terrace so gap jumps work!)
        if (ttype == TILE_VOID && s_mz < 0.35f) {
            s_state = STATE_FALLING;
            s_state_t = 0.0f;
            audio_play_sfx(SFX_HOLE, 1.0f, 0.80f);
            return;
        }

        // Bubbling Acid Hazard
        if (ttype == TILE_ACID && s_mz <= gh + 0.06f) {
            s_state = STATE_SHATTER;
            s_state_t = 0.0f;
            s_shake = 7.0f;
            spawn_shatter(s_mx, s_my, s_mz, true);
            audio_play_sfx(SFX_HOLE, 1.25f, 0.82f);
            return;
        }

        // Checkpoint Activation
        if (ttype == TILE_CHECKPOINT && s_grounded) {
            int cix = (int)floorf(s_mx);
            int ciy = (int)floorf(s_my);
            if (cix != s_cp_ix || ciy != s_cp_iy) {
                s_cp_ix = cix;
                s_cp_iy = ciy;
                s_cp_x = (float)cix + 0.5f;
                s_cp_y = (float)ciy + 0.5f;
                s_cp_z = (float)s_grid[ciy][cix].h;
                s_cp_banner_t = 1.15f;
                s_score += 250;
                audio_play_sfx(SFX_CLICK, 1.65f, 0.65f);
            }
        }

        // Checkered Goal Finish!
        if (ttype == TILE_GOAL && s_grounded) {
            s_last_bonus = 1000 + (int)(s_time_left * 100.0f);
            s_score += s_last_bonus;
            s_state_t = 0.0f;
            if (s_course + 1 < NUM_COURSES) {
                s_state = STATE_COURSE_CLEAR;
            } else {
                s_state = STATE_GRAND_WIN;
            }
            audio_play_sfx(SFX_WIN, 1.0f, 0.88f);
            return;
        }
    }
}

// ============================================================================
// Isometric Rendering Engine (culled integer scanlines + crisp 3D depth)
// ============================================================================

static void draw_tile(uint16_t *fb, int ix, int iy, int orig_x, int orig_y, const course_theme_t *th) {
    const tile_t *t = &s_grid[iy][ix];
    if (t->type == TILE_VOID || t->h == 0) {
        return;
    }

    int z00, z10, z11, z01;
    tile_corners_z(t, &z00, &z10, &z11, &z01);

    // Integer isometric projection of the 4 top corners
    int x00 = orig_x + (ix - iy) * TILE_HW;
    int y00 = orig_y + (ix + iy) * TILE_HH - z00 * TILE_ZH;

    int x10 = x00 + TILE_HW;
    int y10 = orig_y + (ix + 1 + iy) * TILE_HH - z10 * TILE_ZH;

    int x11 = x00;
    int y11 = orig_y + (ix + 1 + iy + 1) * TILE_HH - z11 * TILE_ZH;

    int x01 = x00 - TILE_HW;
    int y01 = orig_y + (ix + iy + 1) * TILE_HH - z01 * TILE_ZH;

    // Fast coarse bounding-box cull (bottom cliff can extend down to z=0)
    int y_bot_max = orig_y + (ix + iy + 2) * TILE_HH;
    int y_top_min = y00 < y10 ? y00 : y10;
    if (y01 < y_top_min) {
        y_top_min = y01;
    }
    if (y11 < y_top_min) {
        y_top_min = y11;
    }
    if (x10 <= 0 || x01 >= LCD_W || y_bot_max <= 0 || y_top_min >= LCD_H) {
        return;
    }

    // Check exposed South (front-left) cliff face against neighbor (ix, iy+1)
    int s_b0 = 0;
    int s_b1 = 0;
    bool has_s_cliff = false;
    if (iy + 1 < GRID_H && s_grid[iy + 1][ix].type != TILE_VOID) {
        int nz00, nz10, nz11, nz01;
        tile_corners_z(&s_grid[iy + 1][ix], &nz00, &nz10, &nz11, &nz01);
        s_b0 = nz00;
        s_b1 = nz10;
    }
    if (z01 > s_b0 || z11 > s_b1) {
        has_s_cliff = true;
        if (s_b0 > z01) {
            s_b0 = z01;
        }
        if (s_b1 > z11) {
            s_b1 = z11;
        }
        int yb01 = orig_y + (ix + iy + 1) * TILE_HH - s_b0 * TILE_ZH;
        int yb11 = orig_y + (ix + 1 + iy + 1) * TILE_HH - s_b1 * TILE_ZH;
        int shade = 92 + (int)t->h * 2;
        uint16_t c_left = rgb_scale(th->left_r, th->left_g, th->left_b, shade, 100);
        fill_quad(fb, x01, y01, x11, y11, x11, yb11, x01, yb01, c_left);
        // Subtle terrace strata bands every 2 elevation levels
        uint16_t c_strata = rgb_scale(th->left_r, th->left_g, th->left_b, shade - 18, 100);
        int z_lo = s_b0 > s_b1 ? s_b0 : s_b1;
        int z_hi = z01 < z11 ? z01 : z11;
        for (int zs = (z_lo + 2) & ~1; zs < z_hi; zs += 2) {
            int yl = orig_y + (ix + iy + 1) * TILE_HH - zs * TILE_ZH;
            int yr = orig_y + (ix + 1 + iy + 1) * TILE_HH - zs * TILE_ZH;
            line_circ(fb, x01, yl, x11, yr, c_strata);
        }
    }

    // Check exposed East (front-right) cliff face against neighbor (ix+1, iy)
    int e_b0 = 0;
    int e_b1 = 0;
    bool has_e_cliff = false;
    if (ix + 1 < GRID_W && s_grid[iy][ix + 1].type != TILE_VOID) {
        int nz00, nz10, nz11, nz01;
        tile_corners_z(&s_grid[iy][ix + 1], &nz00, &nz10, &nz11, &nz01);
        e_b0 = nz00;
        e_b1 = nz01;
    }
    if (z10 > e_b0 || z11 > e_b1) {
        has_e_cliff = true;
        if (e_b0 > z10) {
            e_b0 = z10;
        }
        if (e_b1 > z11) {
            e_b1 = z11;
        }
        int yb10 = orig_y + (ix + 1 + iy) * TILE_HH - e_b0 * TILE_ZH;
        int yb11 = orig_y + (ix + 1 + iy + 1) * TILE_HH - e_b1 * TILE_ZH;
        int shade = 90 + (int)t->h * 2;
        uint16_t c_right = rgb_scale(th->right_r, th->right_g, th->right_b, shade, 100);
        fill_quad(fb, x11, y11, x10, y10, x10, yb10, x11, yb11, c_right);
        uint16_t c_strata = rgb_scale(th->right_r, th->right_g, th->right_b, shade - 20, 100);
        int z_lo = e_b0 > e_b1 ? e_b0 : e_b1;
        int z_hi = z10 < z11 ? z10 : z11;
        for (int zs = (z_lo + 2) & ~1; zs < z_hi; zs += 2) {
            int yl = orig_y + (ix + 1 + iy + 1) * TILE_HH - zs * TILE_ZH;
            int yr = orig_y + (ix + 1 + iy) * TILE_HH - zs * TILE_ZH;
            line_circ(fb, x11, yl, x10, yr, c_strata);
        }
    }

    // Crisp vertical seam where South and East cliffs meet at front corner
    if (has_s_cliff && has_e_cliff) {
        int cb = s_b1 < e_b1 ? s_b1 : e_b1;
        int yb11 = orig_y + (ix + 1 + iy + 1) * TILE_HH - cb * TILE_ZH;
        uint16_t c_edge = rgb_scale(th->right_r, th->right_g, th->right_b, 62, 100);
        line_circ(fb, x11, y11, x11, yb11, c_edge);
    }

    // Top face color (checkerboard + altitude lift + slope lighting)
    int checker = (ix + iy) & 1;
    int h_lift = 84 + (int)t->h * 3; // 87% at h=1 .. 108% at h=8

    if (t->type == TILE_GOAL) {
        // Authentic 2x2 black & white checkered finish sub-diamonds!
        int mx01 = (x00 + x10) >> 1, my01 = (y00 + y10) >> 1;
        int mx12 = (x10 + x11) >> 1, my12 = (y10 + y11) >> 1;
        int mx23 = (x11 + x01) >> 1, my23 = (y11 + y01) >> 1;
        int mx30 = (x01 + x00) >> 1, my30 = (y01 + y00) >> 1;
        int mcx  = (x00 + x11) >> 1, mcy  = (y00 + y11) >> 1;
        uint16_t cw = gfx_rgb(248, 252, 255);
        uint16_t cb = gfx_rgb(16, 22, 30);
        fill_quad(fb, x00, y00, mx01, my01, mcx, mcy, mx30, my30, cw);
        fill_quad(fb, mx01, my01, x10, y10, mx12, my12, mcx, mcy, cb);
        fill_quad(fb, mcx, mcy, mx12, my12, x11, y11, mx23, my23, cw);
        fill_quad(fb, mx30, my30, mcx, mcy, mx23, my23, x01, y01, cb);
        return;
    }

    if (t->type == TILE_ICE) {
        uint16_t c_ice = checker ? gfx_rgb(162, 240, 255) : gfx_rgb(126, 218, 248);
        fill_quad(fb, x00, y00, x10, y10, x11, y11, x01, y01, c_ice);
        // Subtle crisp icy specular glint
        uint16_t c_glint = gfx_rgb(235, 252, 255);
        line_circ(fb, x00 - 4, y00 + 8, x00 + 10, y00 + 15, c_glint);
        return;
    }

    if (t->type == TILE_ACID) {
        uint16_t c_acid = checker ? gfx_rgb(22, 184, 58) : gfx_rgb(14, 152, 44);
        fill_quad(fb, x00, y00, x10, y10, x11, y11, x01, y01, c_acid);
        // Animated bubbling neon-lime ring
        int cx = (x00 + x11) >> 1;
        int cy = (y00 + y11) >> 1;
        float ph = fmodf(s_anim * 2.4f + (float)((ix * 7 + iy * 13) & 15) * 0.2f, 1.0f);
        int bx = cx + ((ix & 1) ? 5 : -5);
        int by = cy + ((iy & 1) ? 2 : -2) - (int)(ph * 4.0f);
        int br = 2 + (int)(ph * 4.0f);
        uint16_t c_bub = ph < 0.7f ? gfx_rgb(148, 255, 80) : gfx_rgb(220, 255, 160);
        gfx_draw_circle(fb, bx, by, br, c_bub);
        return;
    }

    if (t->type == TILE_BOOST_E || t->type == TILE_BOOST_W ||
        t->type == TILE_BOOST_S || t->type == TILE_BOOST_N) {
        uint16_t c_pad = gfx_rgb(22, 34, 58);
        fill_quad(fb, x00, y00, x10, y10, x11, y11, x01, y01, c_pad);
        // Animated scrolling neon chevron arrows in boost direction
        float phase = fmodf(s_anim * 4.5f, 1.0f);
        int cx = (x00 + x11) >> 1;
        int cy = (y00 + y11) >> 1;
        int dx = 0;
        int dy = 0;
        if (t->type == TILE_BOOST_E) {
            dx = 12; dy = 6;
        } else if (t->type == TILE_BOOST_W) {
            dx = -12; dy = -6;
        } else if (t->type == TILE_BOOST_S) {
            dx = -12; dy = 6;
        } else {
            dx = 12; dy = -6;
        }
        int px = -dy / 2;
        int py = dx / 2;
        for (int k = 0; k < 2; k++) {
            float f = fmodf(phase + (float)k * 0.5f, 1.0f) - 0.5f;
            int tip_x = cx + (int)((float)dx * (f + 0.35f));
            int tip_y = cy + (int)((float)dy * (f + 0.35f));
            int tail_x = cx + (int)((float)dx * (f - 0.25f));
            int tail_y = cy + (int)((float)dy * (f - 0.25f));
            uint16_t c_arr = (k == 0) ? gfx_rgb(255, 224, 56) : gfx_rgb(64, 240, 255);
            line_circ(fb, tail_x - px, tail_y - py, tip_x, tip_y, c_arr);
            line_circ(fb, tail_x + px, tail_y + py, tip_x, tip_y, c_arr);
        }
        return;
    }

    // Standard flat / slope / checkpoint top face with directional lighting
    int top_num = h_lift + (checker ? 7 : -8);
    if (t->type == TILE_SLOPE_W || t->type == TILE_SLOPE_N) {
        top_num += 18; // faces top-left light -> bright highlight!
    } else if (t->type == TILE_SLOPE_E) {
        top_num -= 10; // faces away right-down -> rich shadow tone
    } else if (t->type == TILE_SLOPE_S) {
        top_num -= 4;
    }
    uint16_t c_top = rgb_scale(th->top_r, th->top_g, th->top_b, top_num, 100);
    fill_quad(fb, x00, y00, x10, y10, x11, y11, x01, y01, c_top);

    // Crisp top-edge highlight bevel on exposed cliff rims for instant 3D pop
    if (z01 > s_b0 || z11 > s_b1 || z10 > e_b0 || z11 > e_b1) {
        uint16_t c_bev = gfx_rgb(th->bevel_r, th->bevel_g, th->bevel_b);
        if (z01 > s_b0 || z11 > s_b1) {
            line_circ(fb, x01, y01, x11, y11, c_bev);
        }
        if (z10 > e_b0 || z11 > e_b1) {
            line_circ(fb, x11, y11, x10, y10, c_bev);
        }
    }

    // Subtle contour stripe on slopes so ramps read unmistakably
    if (t->type == TILE_SLOPE_E || t->type == TILE_SLOPE_W) {
        uint16_t c_str = rgb_scale(th->top_r, th->top_g, th->top_b, top_num - 18, 100);
        line_circ(fb, (x00 + x10) >> 1, (y00 + y10) >> 1, (x01 + x11) >> 1, (y01 + y11) >> 1, c_str);
    } else if (t->type == TILE_SLOPE_S || t->type == TILE_SLOPE_N) {
        uint16_t c_str = rgb_scale(th->top_r, th->top_g, th->top_b, top_num - 18, 100);
        line_circ(fb, (x00 + x01) >> 1, (y00 + y01) >> 1, (x10 + x11) >> 1, (y10 + y11) >> 1, c_str);
    }

    // Checkpoint golden inset diamond marker
    if (t->type == TILE_CHECKPOINT) {
        bool active = (ix == s_cp_ix && iy == s_cp_iy);
        uint16_t c_cp = active ? gfx_rgb(255, 238, 110) : gfx_rgb(220, 172, 48);
        int cx = (x00 + x11) >> 1;
        int cy = (y00 + y11) >> 1;
        int ax = (x00 + cx) >> 1, ay = (y00 + cy) >> 1;
        int bx = (x10 + cx) >> 1, by = (y10 + cy) >> 1;
        int dx = (x11 + cx) >> 1, dy = (y11 + cy) >> 1;
        int ex = (x01 + cx) >> 1, ey = (y01 + cy) >> 1;
        line_circ(fb, ax, ay, bx, by, c_cp);
        line_circ(fb, bx, by, dx, dy, c_cp);
        line_circ(fb, dx, dy, ex, ey, c_cp);
        line_circ(fb, ex, ey, ax, ay, c_cp);
    }
}

static void draw_bumper_block(uint16_t *fb, const bumper_block_t *bm, int orig_x, int orig_y) {
    float x0 = bm->x - bm->half_w;
    float x1 = bm->x + bm->half_w;
    float y0 = bm->y - bm->half_w;
    float y1 = bm->y + bm->half_w;
    float zb = bm->z;
    float zt = bm->z + bm->height;

    int tx00 = orig_x + (int)lroundf((x0 - y0) * (float)TILE_HW);
    int ty00 = orig_y + (int)lroundf((x0 + y0) * (float)TILE_HH - zt * (float)TILE_ZH);
    int tx10 = orig_x + (int)lroundf((x1 - y0) * (float)TILE_HW);
    int ty10 = orig_y + (int)lroundf((x1 + y0) * (float)TILE_HH - zt * (float)TILE_ZH);
    int tx11 = orig_x + (int)lroundf((x1 - y1) * (float)TILE_HW);
    int ty11 = orig_y + (int)lroundf((x1 + y1) * (float)TILE_HH - zt * (float)TILE_ZH);
    int tx01 = orig_x + (int)lroundf((x0 - y1) * (float)TILE_HW);
    int ty01 = orig_y + (int)lroundf((x0 + y1) * (float)TILE_HH - zt * (float)TILE_ZH);

    int hpx = (int)lroundf((zt - zb) * (float)TILE_ZH);
    float fl = bm->hit_flash;
    uint16_t c_top = gfx_rgb((uint8_t)(235 + fl * 20), (uint8_t)(65 + fl * 180), (uint8_t)(210 + fl * 45));
    uint16_t c_l   = gfx_rgb((uint8_t)(165 + fl * 70), (uint8_t)(30 + fl * 130), (uint8_t)(150 + fl * 80));
    uint16_t c_r   = gfx_rgb((uint8_t)(105 + fl * 60), (uint8_t)(18 + fl * 90),  (uint8_t)(100 + fl * 60));

    fill_quad(fb, tx01, ty01, tx11, ty11, tx11, ty11 + hpx, tx01, ty01 + hpx, c_l);
    fill_quad(fb, tx11, ty11, tx10, ty10, tx10, ty10 + hpx, tx11, ty11 + hpx, c_r);
    fill_quad(fb, tx00, ty00, tx10, ty10, tx11, ty11, tx01, ty01, c_top);
}

// Re-draw only the 0..4 tall foreground tiles directly in front of an entity
// so marbles tuck cleanly behind higher cliffs while never clipping flat ground!
static void draw_foreground_occluders(uint16_t *fb, float ex, float ey, float ez,
                                      int orig_x, int orig_y, const course_theme_t *th) {
    int eix = (int)floorf(ex);
    int eiy = (int)floorf(ey);
    for (int dy = 0; dy <= 2; dy++) {
        for (int dx = 0; dx <= 2; dx++) {
            if (dx == 0 && dy == 0) {
                continue;
            }
            if (dx + dy > 3) {
                continue;
            }
            int tx = eix + dx;
            int ty = eiy + dy;
            if (tx < 0 || tx >= GRID_W || ty < 0 || ty >= GRID_H) {
                continue;
            }
            const tile_t *t = &s_grid[ty][tx];
            if (t->type == TILE_VOID) {
                continue;
            }
            if ((float)t->h > ez + 0.35f) {
                draw_tile(fb, tx, ty, orig_x, orig_y, th);
            }
        }
    }
}

static void draw_goal_arrow(uint16_t *fb, int orig_x, int orig_y) {
    int gx = orig_x + (int)lroundf((s_goal_x - s_goal_y) * (float)TILE_HW);
    int gy = orig_y + (int)lroundf((s_goal_x + s_goal_y) * (float)TILE_HH - 1.0f * (float)TILE_ZH);
    float dx = (float)(gx - LCD_CX);
    float dy = (float)(gy - LCD_CY);
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist < 195.0f) {
        return; // Goal is already clearly visible on screen
    }
    float nx = dx / dist;
    float ny = dy / dist;
    float pulse = 204.0f + sinf(s_anim * 7.0f) * 3.5f;
    int cx = LCD_CX + (int)(nx * pulse);
    int cy = LCD_CY + (int)(ny * pulse);
    gfx_fill_circle(fb, cx, cy, 11, gfx_rgb(10, 16, 26));
    int tip_x = cx + (int)(nx * 8.0f);
    int tip_y = cy + (int)(ny * 8.0f);
    int bx = cx - (int)(nx * 5.0f);
    int by = cy - (int)(ny * 5.0f);
    int px = (int)(-ny * 6.0f);
    int py = (int)(nx * 6.0f);
    uint16_t c = gfx_rgb(90, 255, 160);
    fill_quad(fb, tip_x, tip_y, bx - px, by - py, bx, by, bx + px, by + py, c);
}

static void madness_render(uint16_t *fb) {
    init_luts();
    gfx_clear(fb, 0); // True-black AMOLED void

    const course_theme_t *th = &kThemes[s_course];

    // Integer camera pixel origin (exact shared vertices, zero tile seams!)
    int shake_x = 0;
    int shake_y = 0;
    if (s_shake > 0.2f) {
        shake_x = (int)(sinf(s_anim * 65.0f) * s_shake);
        shake_y = (int)(cosf(s_anim * 78.0f) * s_shake);
    }
    int orig_x = LCD_CX - (int)lroundf((s_cam_x - s_cam_y) * (float)TILE_HW) + shake_x;
    int orig_y = LCD_CY - (int)lroundf((s_cam_x + s_cam_y) * (float)TILE_HH - s_cam_z * (float)TILE_ZH) + shake_y;

    // Subtle drifting parallax starfield in true-black space
    int star_ox = (orig_x / 6) % LCD_W;
    int star_oy = (orig_y / 6) % LCD_H;
    for (int i = 0; i < NUM_STARS; i++) {
        int sx = (s_stars[i].x + star_ox + LCD_W * 4) % LCD_W;
        int sy = (s_stars[i].y + star_oy + LCD_H * 4) % LCD_H;
        if (sx >= s_circ_x0[sy] && sx < s_circ_x1[sy]) {
            fb[sy * LCD_W + sx] = s_stars[i].c;
        }
    }

    // Back-to-front isometric heightmap tile pass (iy outer, ix inner = strictly painter's order)
    for (int iy = 0; iy < GRID_H; iy++) {
        for (int ix = 0; ix < GRID_W; ix++) {
            draw_tile(fb, ix, iy, orig_x, orig_y, th);
        }
    }

    // --- Dynamic Ground Shadows (anchored directly on terrain under each entity) ---
    // Steelie shadows
    for (int i = 0; i < s_n_steelies; i++) {
        const steelie_t *st = &s_steelies[i];
        int shx = orig_x + (int)lroundf((st->x - st->y) * (float)TILE_HW);
        int shy = orig_y + (int)lroundf((st->x + st->y) * (float)TILE_HH - st->z * (float)TILE_ZH);
        draw_shadow_ellipse(fb, shx, shy, 11, 5);
    }

    // Player marble dynamic ground shadow (tracks ground_h directly below marble!)
    if (s_state != STATE_SHATTER) {
        float gh = query_terrain(s_mx, s_my, NULL, NULL, NULL);
        if (gh > 0.0f) {
            float alt = s_mz - gh;
            if (alt < 0.0f) {
                alt = 0.0f;
            }
            int sh_rx = (int)(12.0f - alt * 2.2f);
            if (sh_rx < 4) {
                sh_rx = 4;
            }
            int sh_ry = sh_rx / 2;
            if (sh_ry < 2) {
                sh_ry = 2;
            }
            int shx = orig_x + (int)lroundf((s_mx - s_my) * (float)TILE_HW);
            int shy = orig_y + (int)lroundf((s_mx + s_my) * (float)TILE_HH - gh * (float)TILE_ZH);
            draw_shadow_ellipse(fb, shx, shy, sh_rx, sh_ry);
        }
    }

    // --- Depth-sorted Entities (Player Marble, Steelies, Oscillating Bumpers) ---
    typedef struct {
        int kind; // 0 = player, 1 = steelie, 2 = bumper
        int idx;
        float depth;
    } ent_ref_t;
    ent_ref_t ents[1 + MAX_STEELIES + MAX_BUMPERS];
    int n_ents = 0;

    if (s_state != STATE_SHATTER) {
        ents[n_ents].kind = 0;
        ents[n_ents].idx = 0;
        ents[n_ents].depth = s_mx + s_my;
        n_ents++;
    }
    for (int i = 0; i < s_n_steelies; i++) {
        ents[n_ents].kind = 1;
        ents[n_ents].idx = i;
        ents[n_ents].depth = s_steelies[i].x + s_steelies[i].y;
        n_ents++;
    }
    for (int i = 0; i < s_n_bumpers; i++) {
        ents[n_ents].kind = 2;
        ents[n_ents].idx = i;
        ents[n_ents].depth = s_bumpers[i].x + s_bumpers[i].y;
        n_ents++;
    }
    // Insertion sort (<= 7 entities)
    for (int i = 1; i < n_ents; i++) {
        ent_ref_t key = ents[i];
        int j = i - 1;
        while (j >= 0 && ents[j].depth > key.depth) {
            ents[j + 1] = ents[j];
            j--;
        }
        ents[j + 1] = key;
    }

    for (int i = 0; i < n_ents; i++) {
        if (ents[i].kind == 0) {
            // Glossy bright-blue Player Marble
            int r = MARBLE_SR;
            if (s_state == STATE_FALLING) {
                float sc = fmaxf(0.25f, 1.0f - s_state_t * 1.15f);
                r = (int)((float)MARBLE_SR * sc);
            }
            if (r >= 3) {
                int sx = orig_x + (int)lroundf((s_mx - s_my) * (float)TILE_HW);
                int sy = orig_y + (int)lroundf((s_mx + s_my) * (float)TILE_HH - s_mz * (float)TILE_ZH) - r + 2;
                gfx_draw_sphere(fb, sx, sy, r, 58, 178, 255);
                draw_foreground_occluders(fb, s_mx, s_my, s_mz, orig_x, orig_y, th);
            }
        } else if (ents[i].kind == 1) {
            // Patrolling Black Chrome Steelie
            const steelie_t *st = &s_steelies[ents[i].idx];
            int sx = orig_x + (int)lroundf((st->x - st->y) * (float)TILE_HW);
            int sy = orig_y + (int)lroundf((st->x + st->y) * (float)TILE_HH - st->z * (float)TILE_ZH) - STEELIE_SR + 2;
            uint8_t cr = (uint8_t)(48 + st->hit_flash * 190);
            uint8_t cg = (uint8_t)(52 + st->hit_flash * 40);
            uint8_t cb = (uint8_t)(66 + st->hit_flash * 30);
            gfx_draw_sphere(fb, sx, sy, STEELIE_SR, cr, cg, cb);
            draw_foreground_occluders(fb, st->x, st->y, st->z, orig_x, orig_y, th);
        } else {
            // Oscillating Neon Bumper Block
            const bumper_block_t *bm = &s_bumpers[ents[i].idx];
            draw_bumper_block(fb, bm, orig_x, orig_y);
            draw_foreground_occluders(fb, bm->x, bm->y, bm->z, orig_x, orig_y, th);
        }
    }

    // 3D Shatter shards (acid / explosion effect)
    for (int i = 0; i < s_n_shards; i++) {
        if (s_shards[i].life <= 0.0f) {
            continue;
        }
        int sx = orig_x + (int)lroundf((s_shards[i].x - s_shards[i].y) * (float)TILE_HW);
        int sy = orig_y + (int)lroundf((s_shards[i].x + s_shards[i].y) * (float)TILE_HH - s_shards[i].z * (float)TILE_ZH);
        int r = s_shards[i].life > 0.35f ? 3 : 2;
        gfx_fill_circle(fb, sx, sy, r, s_shards[i].color);
    }

    // Subtle off-screen Goal directional chevron at outer rim
    if (s_state == STATE_PLAY) {
        draw_goal_arrow(fb, orig_x, orig_y);
    }

    // --- Compact Top-of-Circle Arcade HUD ---
    gfx_fill_round_rect(fb, LCD_CX - 102, 16, 204, 58, 16, gfx_rgb(10, 14, 24));
    gfx_text_centered(fb, LCD_CX, 22, th->hud_label, 1, gfx_rgb(120, 220, 255));

    char buf[32];
    uint16_t clk_col = (s_time_left <= 10.0f && ((int)(s_anim * 6.0f) & 1))
                           ? gfx_rgb(255, 72, 72)
                           : gfx_rgb(255, 224, 76);
    snprintf(buf, sizeof(buf), "%.1FS", s_time_left);
    gfx_text_centered(fb, LCD_CX, 35, buf, 2, clk_col);

    snprintf(buf, sizeof(buf), "PTS %05d", s_score);
    gfx_text_centered(fb, LCD_CX, 57, buf, 1, gfx_rgb(190, 215, 240));

    // Checkpoint floating pill
    if (s_cp_banner_t > 0.0f && s_state == STATE_PLAY) {
        gfx_fill_round_rect(fb, LCD_CX - 76, 82, 152, 24, 10, gfx_rgb(26, 42, 18));
        gfx_text_centered(fb, LCD_CX, 90, "CHECKPOINT +250", 1, gfx_rgb(255, 232, 95));
    }

    // --- State Banners ---
    if (s_state == STATE_READY) {
        gfx_fill_round_rect(fb, LCD_CX - 134, LCD_CY - 38, 268, 76, 18, gfx_rgb(10, 18, 32));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 22, th->title, 2, gfx_rgb(105, 245, 235));
        gfx_text_centered(fb, LCD_CX, LCD_CY + 8, "GET READY!", 2, gfx_rgb(255, 232, 90));
    } else if (s_state == STATE_COURSE_CLEAR) {
        gfx_fill_round_rect(fb, LCD_CX - 136, LCD_CY - 48, 272, 96, 18, gfx_rgb(10, 38, 26));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 32, "COURSE CLEAR!", 2, gfx_rgb(90, 255, 165));
        snprintf(buf, sizeof(buf), "BONUS +%d", s_last_bonus);
        gfx_text_centered(fb, LCD_CX, LCD_CY - 2, buf, 2, gfx_rgb(255, 234, 96));
        snprintf(buf, sizeof(buf), "SCORE %05d", s_score);
        gfx_text_centered(fb, LCD_CX, LCD_CY + 24, buf, 1, gfx_rgb(210, 245, 225));
    } else if (s_state == STATE_GRAND_WIN) {
        gfx_fill_round_rect(fb, LCD_CX - 142, LCD_CY - 52, 284, 104, 18, gfx_rgb(24, 18, 48));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 36, "MADNESS MASTER!", 2, gfx_rgb(255, 224, 72));
        snprintf(buf, sizeof(buf), "FINAL %05d", s_score);
        gfx_text_centered(fb, LCD_CX, LCD_CY - 6, buf, 2, gfx_rgb(110, 248, 255));
        gfx_text_centered(fb, LCD_CX, LCD_CY + 26, "TAP TO PLAY AGAIN", 1, gfx_rgb(205, 195, 240));
    } else if (s_state == STATE_TIME_UP) {
        gfx_fill_round_rect(fb, LCD_CX - 124, LCD_CY - 44, 248, 88, 18, gfx_rgb(44, 12, 18));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 28, "TIME UP!", 3, gfx_rgb(255, 86, 92));
        snprintf(buf, sizeof(buf), "SCORE %05d", s_score);
        gfx_text_centered(fb, LCD_CX, LCD_CY + 14, buf, 2, gfx_rgb(255, 215, 215));
    }
}

const playground_app_t app_madness = {
    .name = "MARBLE MADNESS",
    .subtitle = "TILT ISO RACE + 2X TAP NEXT",
    .mute_sfx = false,
    .init = madness_init,
    .enter = madness_enter,
    .update = madness_update,
    .render = madness_render,
};
