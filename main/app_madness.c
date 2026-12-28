#include "apps.h"
#include "gfx.h"
#include "madness_music.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ============================================================================
// Complete 6-Race Isometric MARBLE MADNESS (1984 Atari Tribute)
// All 6 Classic Races: Practice, Beginner, Intermediate, Aerial, Silly, Ultimate
// Built for Waveshare ESP32-S3-Touch-AMOLED-1.75C (466x466 round AMOLED)
// ============================================================================

#define GRID_W          36
#define GRID_H          36

// 2:1 isometric projection metrics (chunky, crisp arcade proportions)
#define TILE_HW         28
#define TILE_HH         14
#define TILE_ZH         16

#define MARBLE_WR       0.28f
#define MARBLE_SR       13
#define STEELIE_WR      0.27f
#define STEELIE_SR      12

#define MAX_STEELIES    5
#define MAX_BUMPERS     3
#define MAX_MUNCHERS    4
#define MAX_HAMMERS     3
#define MAX_VACUUMS     3
#define MAX_BIRDS       4
#define MAX_WANDS       2
#define MAX_SHARDS      16
#define NUM_COURSES     6
#define NUM_STARS       30

// Physics constants
#define PHYS_SUBSTEPS   6
#define GRAV_Z          22.0f
#define SLOPE_ACCEL     8.6f
#define TILT_ACCEL      15.0f
#define BOOST_ACCEL     27.0f
#define MAX_SPEED       9.6f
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
    TILE_BONUS_3K,      // Practice half-pipe +3000 corner bonus
    TILE_BONUS_5K,      // Practice half-pipe +5000 corner bonus
    TILE_CATAPULT_E,    // Aerial/Ultimate springboard catapult (+x chasm leap)
    TILE_CATAPULT_S,    // Aerial/Ultimate springboard catapult (+y chasm leap)
    TILE_WAVE,          // Intermediate/Ultimate animated rolling floor wave
    TILE_VANISH,        // Ultimate disappearing floor block (telegraph -> void -> solid)
} tile_type_t;

typedef struct {
    uint8_t type;
    uint8_t h;          // 0 = abyss, 1..10 = terrace level
    uint8_t phase;      // optional per-tile phase (wave/vanish/bonus collected)
} tile_t;

typedef struct {
    float ax, ay;
    float bx, by;
    float x, y, z;
    float vx, vy;
    float speed;
    float phase;
    float hit_flash;
    bool  knocked_off;
    float knock_vx, knock_vy, knock_vz;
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

// Hopping Marble Muncher ("Stuffed Olive" green slinky worm!)
typedef struct {
    float ax, ay;
    float bx, by;
    float x, y, z;
    float hop_z;
    float speed;
    float phase;
} muncher_t;

// Pounding Overhead Mechanical Hammer
typedef struct {
    float x, y, z;
    float speed;
    float phase;
    float lift;     // 0.0 = slammed onto track, 1.0 = raised high
    bool  slammed;
} hammer_t;

// Swirling Vacuum Hoover
typedef struct {
    float x, y, z;
    float radius;
    float strength;
} vacuum_t;

// Sweeping Acid Bird (Silly Race)
typedef struct {
    float ax, ay;
    float bx, by;
    float x, y, z;
    float speed;
    float phase;
} bird_t;

// Magic Wand / Fairy (+5s normal, -5s mischievous on Silly Race!)
typedef struct {
    float x, y, z;
    bool  collected;
    bool  mischievous;
} wand_t;

typedef struct {
    float x, y, z;
    float vx, vy, vz;
    float life;
    uint16_t color;
} shard_t;

typedef struct {
    const char *hud_label;
    const char *title;
    const char *hint;
    float time_limit;
    bool  carry_from_prev;
    bool  reverse_slopes;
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
    // 1. PRACTICE RACE — iconic Atari bright teal/aqua
    {
        .hud_label = "RACE 1/6",
        .title     = "PRACTICE RACE",
        .hint      = "HALF-PIPE BONUSES!",
        .time_limit = 60.0f,
        .carry_from_prev = false,
        .reverse_slopes = false,
        .top_r = 46,  .top_g = 214, .top_b = 198,
        .left_r = 26, .left_g = 126, .left_b = 132,
        .right_r = 16, .right_g = 74, .right_b = 90,
        .bevel_r = 132, .bevel_g = 246, .bevel_b = 234,
    },
    // 2. BEGINNER RACE — royal sapphire blue
    {
        .hud_label = "RACE 2/6",
        .title     = "BEGINNER RACE",
        .hint      = "WATCH STEELIES + MUNCHERS",
        .time_limit = 60.0f,
        .carry_from_prev = false, // Atari rule: Practice leftover time does NOT carry into Beginner!
        .reverse_slopes = false,
        .top_r = 76,  .top_g = 154, .top_b = 248,
        .left_r = 44, .left_g = 86, .left_b = 172,
        .right_r = 24, .right_g = 48, .right_b = 108,
        .bevel_r = 158, .bevel_g = 208, .bevel_b = 255,
    },
    // 3. INTERMEDIATE RACE — warm Atari bronze & crimson
    {
        .hud_label = "RACE 3/6",
        .title     = "INTERMEDIATE",
        .hint      = "ACID, WAVES + HAMMERS!",
        .time_limit = 65.0f,
        .carry_from_prev = true,
        .reverse_slopes = false,
        .top_r = 224, .top_g = 138, .top_b = 72,
        .left_r = 148, .left_g = 76, .left_b = 38,
        .right_r = 92, .right_g = 42, .right_b = 22,
        .bevel_r = 255, .bevel_g = 206, .bevel_b = 148,
    },
    // 4. AERIAL RACE — vertigo sky-cobalt & ivory clouds
    {
        .hud_label = "RACE 4/6",
        .title     = "AERIAL RACE",
        .hint      = "CATAPULTS + VACUUMS!",
        .time_limit = 65.0f,
        .carry_from_prev = true,
        .reverse_slopes = false,
        .top_r = 128, .top_g = 192, .top_b = 255,
        .left_r = 68, .left_g = 114, .left_b = 186,
        .right_r = 38, .right_g = 64, .right_b = 122,
        .bevel_r = 220, .bevel_g = 242, .bevel_b = 255,
    },
    // 5. SILLY RACE — whimsical magenta & bubblegum (REVERSED SLOPES!)
    {
        .hud_label = "RACE 5/6",
        .title     = "SILLY RACE",
        .hint      = "REVERSE SLOPES + BIRDS!",
        .time_limit = 65.0f,
        .carry_from_prev = true,
        .reverse_slopes = true,
        .top_r = 232, .top_g = 92,  .top_b = 166,
        .left_r = 148, .left_g = 48, .left_b = 108,
        .right_r = 86, .right_g = 26, .right_b = 72,
        .bevel_r = 255, .bevel_g = 176, .bevel_b = 224,
    },
    // 6. ULTIMATE RACE — obsidian indigo & gilded gold finale!
    {
        .hud_label = "RACE 6/6",
        .title     = "ULTIMATE RACE",
        .hint      = "VANISHING FLOORS + ALL!",
        .time_limit = 70.0f,
        .carry_from_prev = true,
        .reverse_slopes = false,
        .top_r = 152, .top_g = 118, .top_b = 236,
        .left_r = 88, .left_g = 62, .left_b = 158,
        .right_r = 48, .right_g = 34, .right_b = 98,
        .bevel_r = 255, .bevel_g = 216, .bevel_b = 112,
    },
};

// ============================================================================
// Module State
// ============================================================================

static tile_t s_grid[GRID_H][GRID_W];
static int s_course = 0;
static game_state_t s_state = STATE_READY;
static float s_state_t = 0.0f;
static float s_anim = 0.0f;

// Player marble state
static float s_mx, s_my, s_mz;
static float s_mvx, s_mvy, s_mvz;
static bool  s_grounded = true;
static float s_air_peak_z = 0.0f;
static float s_tilt_x = 0.0f, s_tilt_y = 0.0f;
static float s_catapult_cd = 0.0f;

// Checkpoint, floating toast & goal center
static float s_cp_x, s_cp_y, s_cp_z;
static int   s_cp_ix = -1, s_cp_iy = -1;
static float s_banner_t = 0.0f;
static char  s_banner_txt[32] = "";
static uint16_t s_banner_col = 0;
static float s_goal_x = 28.0f, s_goal_y = 28.0f;

// Camera
static float s_cam_x, s_cam_y, s_cam_z;
static float s_shake = 0.0f;

// Scoring & clock
static float s_time_left = 60.0f;
static int   s_score = 0;
static int   s_last_bonus = 0;
static int   s_low_time_sec = 10;
static float s_sfx_cd = 0.0f;
static float s_boost_sfx_cd = 0.0f;
static bool  s_music_on = true;

// Entities & particles
static int s_n_steelies = 0;
static steelie_t s_steelies[MAX_STEELIES];
static int s_n_bumpers = 0;
static bumper_block_t s_bumpers[MAX_BUMPERS];
static int s_n_munchers = 0;
static muncher_t s_munchers[MAX_MUNCHERS];
static int s_n_hammers = 0;
static hammer_t s_hammers[MAX_HAMMERS];
static int s_n_vacuums = 0;
static vacuum_t s_vacuums[MAX_VACUUMS];
static int s_n_birds = 0;
static bird_t s_birds[MAX_BIRDS];
static int s_n_wands = 0;
static wand_t s_wands[MAX_WANDS];
static shard_t s_shards[MAX_SHARDS];
static int s_n_shards = 0;

// Circular AMOLED scanline clipping LUT & rasterizer scratch spans
static bool    s_lut_ready = false;
static int16_t s_circ_x0[LCD_H];
static int16_t s_circ_x1[LCD_H];
static int16_t s_span_min[LCD_H];
static int16_t s_span_max[LCD_H];

static struct {
    int16_t x;
    int16_t y;
    uint16_t c;
} s_stars[NUM_STARS];

// ============================================================================
// Fast Color & Scanline Rasterizer Helpers
// ============================================================================

static inline uint16_t rgb_scale(uint8_t r, uint8_t g, uint8_t b, int num, int den) {
    int rr = (r * num) / den;
    int gg = (g * num) / den;
    int bb = (b * num) / den;
    if (rr > 255) rr = 255;
    if (gg > 255) gg = 255;
    if (bb > 255) bb = 255;
    if (rr < 0) rr = 0;
    if (gg < 0) gg = 0;
    if (bb < 0) bb = 0;
    return gfx_rgb((uint8_t)rr, (uint8_t)gg, (uint8_t)bb);
}

static inline uint16_t darken50(uint16_t sw) {
    uint16_t c = (uint16_t)((sw >> 8) | (sw << 8));
    c = (uint16_t)((c >> 1) & 0x7BEF);
    return (uint16_t)((c >> 8) | (c << 8));
}

static void show_banner(const char *msg, uint16_t col, float dur) {
    snprintf(s_banner_txt, sizeof(s_banner_txt), "%s", msg ? msg : "");
    s_banner_col = col;
    s_banner_t = dur;
}

static void init_luts(void) {
    if (s_lut_ready) return;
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
            if (x0 < 0) x0 = 0;
            if (x1 > LCD_W) x1 = LCD_W;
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
    if ((unsigned)y >= LCD_H) return;
    int cx0 = s_circ_x0[y];
    int cx1 = s_circ_x1[y];
    if (x0 < cx0) x0 = cx0;
    if (x1 > cx1) x1 = cx1;
    if (x0 >= x1) return;
    uint16_t *row = fb + y * LCD_W;
    int x = x0;
    if ((x & 1) && x < x1) row[x++] = c;
    uint32_t c32 = ((uint32_t)c << 16) | c;
    uint32_t *p32 = (uint32_t *)(row + x);
    int pairs = (x1 - x) >> 1;
    for (int i = 0; i < pairs; i++) p32[i] = c32;
    x += pairs << 1;
    if (x < x1) row[x] = c;
}

static void fill_quad(uint16_t *fb,
                      int x0, int y0, int x1, int y1,
                      int x2, int y2, int x3, int y3,
                      uint16_t color) {
    int vx[4] = { x0, x1, x2, x3 };
    int vy[4] = { y0, y1, y2, y3 };
    int ymin = vy[0], ymax = vy[0], xmin_bb = vx[0], xmax_bb = vx[0];
    for (int i = 1; i < 4; i++) {
        if (vy[i] < ymin) ymin = vy[i];
        if (vy[i] > ymax) ymax = vy[i];
        if (vx[i] < xmin_bb) xmin_bb = vx[i];
        if (vx[i] > xmax_bb) xmax_bb = vx[i];
    }
    if (ymax <= 0 || ymin >= LCD_H || xmax_bb <= 0 || xmin_bb >= LCD_W) return;
    if (ymin < 0) ymin = 0;
    if (ymax > LCD_H) ymax = LCD_H;

    for (int y = ymin; y < ymax; y++) {
        s_span_min[y] = 32767;
        s_span_max[y] = -32768;
    }
    for (int e = 0; e < 4; e++) {
        int a = e, b = (e + 1) & 3;
        int ax = vx[a], ay = vy[a], bx = vx[b], by = vy[b];
        if (ay == by) continue;
        if (ay > by) { int t = ax; ax = bx; bx = t; t = ay; ay = by; by = t; }
        int ys = ay < ymin ? ymin : ay;
        int ye = by > ymax ? ymax : by;
        int dy = by - ay, dx = bx - ax, den = 2 * dy;
        for (int y = ys; y < ye; y++) {
            int x = ax + (dx * (2 * (y - ay) + 1)) / den;
            if (x < s_span_min[y]) s_span_min[y] = (int16_t)x;
            if (x > s_span_max[y]) s_span_max[y] = (int16_t)x;
        }
    }
    for (int y = ymin; y < ymax; y++) {
        if (s_span_min[y] < s_span_max[y]) fill_hline_circ(fb, y, s_span_min[y], s_span_max[y], color);
    }
}

static void line_circ(uint16_t *fb, int x0, int y0, int x1, int y1, uint16_t c) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if ((unsigned)y0 < LCD_H && x0 >= s_circ_x0[y0] && x0 < s_circ_x1[y0]) {
            fb[y0 * LCD_W + x0] = c;
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_shadow_ellipse(uint16_t *fb, int cx, int cy, int rx, int ry) {
    if (rx < 2 || ry < 1) return;
    int rx2 = rx * rx, ry2 = ry * ry, rhs = rx2 * ry2;
    for (int dy = -ry; dy <= ry; dy++) {
        int y = cy + dy;
        if ((unsigned)y >= LCD_H) continue;
        int rem = rhs - dy * dy * rx2;
        if (rem < 0) continue;
        int dx = rx;
        while (dx > 0 && dx * dx * ry2 > rem) dx--;
        int x0 = cx - dx, x1 = cx + dx + 1;
        if (x0 < s_circ_x0[y]) x0 = s_circ_x0[y];
        if (x1 > s_circ_x1[y]) x1 = s_circ_x1[y];
        uint16_t *row = fb + y * LCD_W;
        for (int x = x0; x < x1; x++) row[x] = darken50(row[x]);
    }
}

// ============================================================================
// Dynamic Terrain Helpers (Waves, Disappearing Floors, Heightfields)
// ============================================================================

// Returns: 0 = vanished (void), 1 = warning flash, 2 = solid
static inline int vanish_state(int ix, int iy) {
    const tile_t *t = &s_grid[iy][ix];
    float cyc = fmodf(s_anim * 0.42f + (float)t->phase * 0.25f, 1.0f);
    if (cyc < 0.56f) return 2;       // solid
    if (cyc < 0.76f) return 1;       // amber warning flash!
    return 0;                        // vanished into abyss!
}

// Animated vertical wave offset & sideways push for TILE_WAVE
static inline float wave_offset_z(int ix, int iy) {
    return 0.42f * sinf(s_anim * 3.1f - (float)ix * 0.85f + (float)iy * 0.25f);
}

static inline void tile_corners_z(int ix, int iy, const tile_t *t, int *z00, int *z10, int *z11, int *z01) {
    int h = (int)t->h;
    int hm = h > 0 ? h - 1 : 0;
    switch (t->type) {
        case TILE_SLOPE_E: *z00 = h;  *z01 = h;  *z10 = hm; *z11 = hm; break;
        case TILE_SLOPE_W: *z00 = hm; *z01 = hm; *z10 = h;  *z11 = h;  break;
        case TILE_SLOPE_S: *z00 = h;  *z10 = h;  *z01 = hm; *z11 = hm; break;
        case TILE_SLOPE_N: *z00 = hm; *z10 = hm; *z01 = h;  *z11 = h;  break;
        default:           *z00 = h;  *z10 = h;  *z11 = h;  *z01 = h;  break;
    }
    (void)ix; (void)iy;
}

static inline float tile_surface_z(int ix, int iy, float u, float v) {
    if (ix < 0 || ix >= GRID_W || iy < 0 || iy >= GRID_H) return -10.0f;
    const tile_t *t = &s_grid[iy][ix];
    if (t->type == TILE_VOID || t->h == 0) return -10.0f;
    if (t->type == TILE_VANISH && vanish_state(ix, iy) == 0) return -10.0f;
    if (u < 0.0f) u = 0.0f; else if (u > 1.0f) u = 1.0f;
    if (v < 0.0f) v = 0.0f; else if (v > 1.0f) v = 1.0f;
    float h = (float)t->h;
    switch (t->type) {
        case TILE_SLOPE_E: return h - u;
        case TILE_SLOPE_W: return (h - 1.0f) + u;
        case TILE_SLOPE_S: return h - v;
        case TILE_SLOPE_N: return (h - 1.0f) + v;
        case TILE_WAVE:    return h + wave_offset_z(ix, iy);
        default:           return h;
    }
}

static float query_terrain(float wx, float wy, tile_type_t *out_type, float *out_sx, float *out_sy) {
    int ix = (int)floorf(wx);
    int iy = (int)floorf(wy);
    if (ix < 0 || ix >= GRID_W || iy < 0 || iy >= GRID_H) {
        if (out_type) *out_type = TILE_VOID;
        if (out_sx) *out_sx = 0.0f;
        if (out_sy) *out_sy = 0.0f;
        return -10.0f;
    }
    const tile_t *t = &s_grid[iy][ix];
    tile_type_t eff = (tile_type_t)t->type;
    if (eff == TILE_VANISH && vanish_state(ix, iy) == 0) eff = TILE_VOID;
    if (out_type) *out_type = eff;

    float sx = 0.0f, sy = 0.0f;
    if (eff == TILE_SLOPE_E) sx = 1.0f;
    else if (eff == TILE_SLOPE_W) sx = -1.0f;
    else if (eff == TILE_SLOPE_S) sy = 1.0f;
    else if (eff == TILE_SLOPE_N) sy = -1.0f;
    else if (eff == TILE_WAVE) {
        // Traveling wave pushes the marble smoothly along the crest!
        sx = 0.55f * cosf(s_anim * 3.1f - (float)ix * 0.85f + (float)iy * 0.25f);
        sy = 0.45f * sinf(s_anim * 3.1f - (float)ix * 0.85f + (float)iy * 0.25f);
    }

    // Silly Race signature twist: slopes push the opposite direction!
    if (kThemes[s_course].reverse_slopes &&
        (eff == TILE_SLOPE_E || eff == TILE_SLOPE_W || eff == TILE_SLOPE_S || eff == TILE_SLOPE_N)) {
        sx = -sx * 0.80f;
        sy = -sy * 0.80f;
    }

    if (out_sx) *out_sx = sx;
    if (out_sy) *out_sy = sy;
    return tile_surface_z(ix, iy, wx - (float)ix, wy - (float)iy);
}

// ============================================================================
// Declarative Course Builders — ALL 6 Classic 1984 Atari Marble Madness Races!
// ============================================================================

static void set_tile_p(int x, int y, tile_type_t type, int h, int phase) {
    if (x < 0 || x >= GRID_W || y < 0 || y >= GRID_H) return;
    s_grid[y][x].type = (uint8_t)type;
    s_grid[y][x].h = (uint8_t)(type == TILE_VOID ? 0 : h);
    s_grid[y][x].phase = (uint8_t)phase;
}

static void set_tile(int x, int y, tile_type_t type, int h) {
    set_tile_p(x, y, type, h, 0);
}

static void fill_tiles(int x0, int y0, int x1, int y1, tile_type_t type, int h) {
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) set_tile(x, y, type, h);
    }
}

static void add_steelie(float ax, float ay, float bx, float by, float speed, float phase) {
    if (s_n_steelies >= MAX_STEELIES) return;
    steelie_t *st = &s_steelies[s_n_steelies++];
    memset(st, 0, sizeof(*st));
    st->ax = ax; st->ay = ay; st->bx = bx; st->by = by;
    st->speed = speed; st->phase = phase;
    float t = 0.5f - 0.5f * cosf(phase);
    st->x = ax + (bx - ax) * t;
    st->y = ay + (by - ay) * t;
    st->z = query_terrain(st->x, st->y, NULL, NULL, NULL);
}

static void add_bumper(float ax, float ay, float bx, float by, float speed, float phase) {
    if (s_n_bumpers >= MAX_BUMPERS) return;
    bumper_block_t *bm = &s_bumpers[s_n_bumpers++];
    memset(bm, 0, sizeof(*bm));
    bm->ax = ax; bm->ay = ay; bm->bx = bx; bm->by = by;
    bm->half_w = 0.36f; bm->height = 0.85f;
    bm->speed = speed; bm->phase = phase;
    float t = 0.5f - 0.5f * cosf(phase);
    bm->x = ax + (bx - ax) * t;
    bm->y = ay + (by - ay) * t;
    bm->z = query_terrain(bm->x, bm->y, NULL, NULL, NULL);
}

static void add_muncher(float ax, float ay, float bx, float by, float speed, float phase) {
    if (s_n_munchers >= MAX_MUNCHERS) return;
    muncher_t *m = &s_munchers[s_n_munchers++];
    memset(m, 0, sizeof(*m));
    m->ax = ax; m->ay = ay; m->bx = bx; m->by = by;
    m->speed = speed; m->phase = phase;
    float t = 0.5f - 0.5f * cosf(phase);
    m->x = ax + (bx - ax) * t;
    m->y = ay + (by - ay) * t;
    m->z = query_terrain(m->x, m->y, NULL, NULL, NULL);
}

static void add_hammer(float x, float y, float speed, float phase) {
    if (s_n_hammers >= MAX_HAMMERS) return;
    hammer_t *hm = &s_hammers[s_n_hammers++];
    memset(hm, 0, sizeof(*hm));
    hm->x = x; hm->y = y;
    hm->z = query_terrain(x, y, NULL, NULL, NULL);
    hm->speed = speed; hm->phase = phase;
    hm->lift = 1.0f;
}

static void add_vacuum(float x, float y, float radius, float strength) {
    if (s_n_vacuums >= MAX_VACUUMS) return;
    vacuum_t *vc = &s_vacuums[s_n_vacuums++];
    vc->x = x; vc->y = y;
    vc->z = query_terrain(x, y, NULL, NULL, NULL);
    vc->radius = radius;
    vc->strength = strength;
}

static void add_bird(float ax, float ay, float bx, float by, float speed, float phase) {
    if (s_n_birds >= MAX_BIRDS) return;
    bird_t *bd = &s_birds[s_n_birds++];
    bd->ax = ax; bd->ay = ay; bd->bx = bx; bd->by = by;
    bd->speed = speed; bd->phase = phase;
    float t = 0.5f - 0.5f * cosf(phase);
    bd->x = ax + (bx - ax) * t;
    bd->y = ay + (by - ay) * t;
    bd->z = query_terrain(bd->x, bd->y, NULL, NULL, NULL);
}

static void add_wand(float x, float y, bool mischievous) {
    if (s_n_wands >= MAX_WANDS) return;
    wand_t *w = &s_wands[s_n_wands++];
    w->x = x; w->y = y;
    w->z = query_terrain(x, y, NULL, NULL, NULL);
    w->collected = false;
    w->mischievous = mischievous;
}

static void load_course(int idx, bool keep_score, float carry_bonus) {
    s_course = ((idx % NUM_COURSES) + NUM_COURSES) % NUM_COURSES;
    memset(s_grid, 0, sizeof(s_grid));
    s_n_steelies = 0;
    s_n_bumpers = 0;
    s_n_munchers = 0;
    s_n_hammers = 0;
    s_n_vacuums = 0;
    s_n_birds = 0;
    s_n_wands = 0;
    s_n_shards = 0;
    s_catapult_cd = 0.0f;

    if (!keep_score) s_score = 0;

    float start_x = 4.0f, start_y = 4.0f;

    if (s_course == 0) {
        // ====================================================================
        // RACE 1/6: PRACTICE RACE
        // Wide terraces, Half-Pipe with +3000/+5000 corners, Zigzag Pipe, Boost!
        // ====================================================================
        fill_tiles(2, 2, 6, 6, TILE_FLAT, 8);
        set_tile(2, 2, TILE_FLAT, 9);
        set_tile(6, 2, TILE_FLAT, 9);

        // Gentle East ramp (8 -> 6)
        fill_tiles(7, 3, 7, 5, TILE_SLOPE_E, 8);
        fill_tiles(8, 3, 8, 5, TILE_SLOPE_E, 7);

        // Signature Half-Pipe Trough (h=6 center, raised sloped walls at y=2 & y=8!)
        fill_tiles(9, 3, 16, 7, TILE_FLAT, 6);
        fill_tiles(10, 2, 15, 2, TILE_SLOPE_S, 7);
        fill_tiles(10, 8, 15, 8, TILE_SLOPE_N, 7);
        set_tile(11, 2, TILE_BONUS_3K, 7); // Iconic +3000 corner pad!
        set_tile(14, 8, TILE_BONUS_5K, 7); // Iconic +5000 corner pad!
        fill_tiles(17, 3, 17, 7, TILE_FLAT, 7); // friendly east backstop
        set_tile(13, 5, TILE_CHECKPOINT, 6);

        // South descent (6 -> 4) into Zigzag Narrow Pipe Bridge!
        fill_tiles(12, 9, 14, 9, TILE_SLOPE_S, 6);
        fill_tiles(12, 10, 14, 10, TILE_SLOPE_S, 5);
        fill_tiles(11, 11, 15, 13, TILE_FLAT, 4);

        // Narrow Zigzag Pipe (2 tiles wide — classic Atari warmup!)
        fill_tiles(16, 12, 21, 13, TILE_FLAT, 4);
        fill_tiles(20, 14, 21, 18, TILE_FLAT, 4);
        fill_tiles(22, 17, 26, 18, TILE_FLAT, 4);
        fill_tiles(25, 19, 30, 22, TILE_FLAT, 4);
        set_tile(27, 20, TILE_CHECKPOINT, 4);

        // Turbo Boost Descent to Checkered Goal (4 -> 1)
        fill_tiles(27, 23, 29, 23, TILE_SLOPE_S, 4);
        fill_tiles(27, 24, 29, 26, TILE_FLAT, 3);
        set_tile(28, 24, TILE_BOOST_S, 3);
        set_tile(28, 25, TILE_BOOST_S, 3);
        fill_tiles(27, 27, 29, 27, TILE_SLOPE_S, 3);
        fill_tiles(27, 28, 29, 28, TILE_SLOPE_S, 2);

        // Goal Arena (h=1)
        fill_tiles(26, 29, 31, 33, TILE_FLAT, 1);
        fill_tiles(27, 30, 29, 32, TILE_GOAL, 1);

        start_x = 4.0f; start_y = 4.0f;
        s_goal_x = 28.5f; s_goal_y = 31.5f;
    } else if (s_course == 1) {
        // ====================================================================
        // RACE 2/6: BEGINNER RACE
        // Steep S-ramps, Black Steelies, Hopping Marble Munchers, Ice Chicane!
        // ====================================================================
        fill_tiles(2, 2, 5, 5, TILE_FLAT, 9);

        // S-Ramp #1 East (9 -> 7)
        fill_tiles(6, 3, 6, 4, TILE_SLOPE_E, 9);
        fill_tiles(7, 3, 7, 4, TILE_SLOPE_E, 8);
        fill_tiles(8, 2, 14, 6, TILE_FLAT, 7);
        fill_tiles(15, 2, 15, 6, TILE_FLAT, 8); // backstop

        // S-Ramp #2 South (7 -> 5) -> Steelie Plaza
        fill_tiles(10, 7, 13, 7, TILE_SLOPE_S, 7);
        fill_tiles(10, 8, 13, 8, TILE_SLOPE_S, 6);
        fill_tiles(7, 9, 15, 14, TILE_FLAT, 5);
        set_tile(11, 10, TILE_CHECKPOINT, 5);

        // West Ramp into Ice Chicane (5 -> 4)
        fill_tiles(6, 11, 6, 12, TILE_SLOPE_W, 5);
        fill_tiles(2, 11, 5, 16, TILE_ICE, 4);
        fill_tiles(2, 17, 11, 19, TILE_ICE, 4);
        fill_tiles(1, 11, 1, 18, TILE_FLAT, 5); // outer protective cliff
        fill_tiles(2, 20, 7, 20, TILE_FLAT, 5); // curve rail
        set_tile(11, 18, TILE_CHECKPOINT, 4);

        // Muncher Bridge -> Airborne Drop Ledge (h=4 -> h=3 Arena!)
        fill_tiles(12, 17, 18, 19, TILE_FLAT, 4);
        fill_tiles(19, 16, 27, 23, TILE_FLAT, 3);
        fill_tiles(28, 17, 28, 22, TILE_FLAT, 4); // far backstop
        set_tile(20, 19, TILE_CHECKPOINT, 3);

        // Final Descent (3 -> 1) -> Goal
        fill_tiles(22, 24, 25, 24, TILE_SLOPE_S, 3);
        fill_tiles(22, 25, 25, 25, TILE_SLOPE_S, 2);
        fill_tiles(21, 26, 27, 31, TILE_FLAT, 1);
        fill_tiles(23, 27, 25, 29, TILE_GOAL, 1);

        // Patrolling Black Steelies + Hopping Marble Munchers ("Stuffed Olives")
        add_steelie(8.0f, 12.2f, 14.2f, 12.2f, 2.2f, 0.0f);
        add_steelie(22.5f, 17.2f, 22.5f, 22.2f, 2.5f, 1.4f);
        add_muncher(13.2f, 18.2f, 17.4f, 18.2f, 2.4f, 0.0f);
        add_muncher(25.2f, 17.5f, 25.2f, 21.8f, 2.2f, 1.9f);

        start_x = 3.5f; start_y = 3.5f;
        s_goal_x = 24.5f; s_goal_y = 28.5f;
    } else if (s_course == 2) {
        // ====================================================================
        // RACE 3/6: INTERMEDIATE RACE
        // Acid Pools, Animated Rolling Floor Waves, Pounding Hammers, Magic Wand!
        // ====================================================================
        fill_tiles(2, 2, 5, 5, TILE_FLAT, 9);

        // Fork Path A (East): Acid Chute (9 -> 7)
        fill_tiles(6, 3, 6, 4, TILE_SLOPE_E, 9);
        fill_tiles(7, 3, 7, 4, TILE_SLOPE_E, 8);
        fill_tiles(8, 2, 15, 6, TILE_FLAT, 7);
        fill_tiles(10, 3, 11, 4, TILE_ACID, 7);
        fill_tiles(13, 5, 14, 5, TILE_ACID, 7);
        fill_tiles(12, 7, 14, 7, TILE_SLOPE_S, 7); // 7 -> 6

        // Fork Path B (South): Steelie Bypass (9 -> 6)
        fill_tiles(3, 6, 4, 6, TILE_SLOPE_S, 9);
        fill_tiles(3, 7, 4, 7, TILE_SLOPE_S, 8);
        fill_tiles(2, 8, 9, 13, TILE_FLAT, 7);
        fill_tiles(10, 10, 10, 12, TILE_SLOPE_E, 7); // 7 -> 6

        // Central Animated ROLLING WAVE PLAZA (h=6)
        fill_tiles(11, 8, 21, 14, TILE_FLAT, 6);
        fill_tiles(13, 9, 19, 13, TILE_WAVE, 6);
        set_tile(12, 11, TILE_CHECKPOINT, 6);

        // Descent East into POUNDING HAMMER CORRIDOR (6 -> 4)
        fill_tiles(22, 10, 22, 12, TILE_SLOPE_E, 6);
        fill_tiles(23, 10, 23, 12, TILE_SLOPE_E, 5);
        fill_tiles(24, 9, 29, 19, TILE_FLAT, 4);
        fill_tiles(24, 13, 25, 13, TILE_ACID, 4);
        fill_tiles(28, 16, 29, 16, TILE_ACID, 4);
        set_tile(26, 10, TILE_CHECKPOINT, 4);

        // Acid Causeway South (4 -> 2 -> 1) -> Goal
        fill_tiles(25, 20, 28, 20, TILE_SLOPE_S, 4);
        fill_tiles(25, 21, 28, 21, TILE_SLOPE_S, 3);
        fill_tiles(21, 22, 29, 26, TILE_FLAT, 2);
        fill_tiles(23, 24, 24, 24, TILE_ACID, 2);
        fill_tiles(24, 27, 26, 27, TILE_SLOPE_S, 2);
        fill_tiles(22, 28, 28, 32, TILE_FLAT, 1);
        fill_tiles(24, 29, 26, 31, TILE_GOAL, 1);

        // Hazards + Helpful Magic Wand (+5s!)
        add_steelie(3.2f, 10.5f, 8.5f, 10.5f, 2.3f, 0.0f);
        add_hammer(26.5f, 13.5f, 2.6f, 0.0f);
        add_hammer(26.5f, 16.5f, 2.6f, 3.14f);
        add_muncher(22.2f, 23.0f, 28.0f, 23.0f, 2.4f, 0.8f);
        add_wand(20.5f, 9.5f, false); // +5s bonus!

        start_x = 3.5f; start_y = 3.5f;
        s_goal_x = 25.5f; s_goal_y = 30.5f;
    } else if (s_course == 3) {
        // ====================================================================
        // RACE 4/6: AERIAL RACE
        // Narrow Sky Bridges, 2 Springboard Catapults over 3-tile Chasms,
        // Swirling Vacuum Hoovers, Oscillating Neon Piston Bumpers!
        // ====================================================================
        fill_tiles(2, 2, 5, 5, TILE_FLAT, 10);

        // Narrow Sky-Bridge East (h=10 -> h=9) leading to CATAPULT #1!
        fill_tiles(6, 3, 6, 4, TILE_SLOPE_E, 10);
        fill_tiles(7, 3, 10, 4, TILE_FLAT, 9);
        fill_tiles(11, 3, 11, 4, TILE_CATAPULT_E, 9); // Launches cleanly over x=12..14 chasm!

        // Landing Sky-Island #1 (x=15..22, y=2..7, h=8)
        fill_tiles(15, 2, 22, 7, TILE_FLAT, 8);
        fill_tiles(23, 2, 23, 7, TILE_FLAT, 9); // safety catch backstop
        set_tile(16, 4, TILE_CHECKPOINT, 8);

        // Vertigo Bridge South -> VACUUM HOOVER PLAZA (h=8 -> h=6)
        fill_tiles(18, 8, 20, 8, TILE_SLOPE_S, 8);
        fill_tiles(18, 9, 20, 9, TILE_SLOPE_S, 7);
        fill_tiles(16, 10, 26, 16, TILE_FLAT, 6);
        set_tile(19, 11, TILE_CHECKPOINT, 6);

        // Narrow Piston Bridge East -> CATAPULT #2 South!
        fill_tiles(24, 17, 26, 18, TILE_FLAT, 6);
        fill_tiles(24, 19, 26, 19, TILE_CATAPULT_S, 6); // Launches cleanly over y=20..22 chasm!

        // Landing Sky-Deck #2 (x=22..29, y=23..28, h=5)
        fill_tiles(22, 23, 29, 28, TILE_FLAT, 5);
        fill_tiles(22, 29, 29, 29, TILE_FLAT, 6); // catch backstop
        set_tile(25, 24, TILE_CHECKPOINT, 5);

        // Final Descent West (5 -> 1) -> Goal Island
        fill_tiles(21, 25, 21, 27, TILE_SLOPE_W, 5);
        fill_tiles(20, 25, 20, 27, TILE_SLOPE_W, 4);
        fill_tiles(19, 25, 19, 27, TILE_SLOPE_W, 3);
        fill_tiles(18, 25, 18, 27, TILE_SLOPE_W, 2);
        fill_tiles(12, 24, 17, 29, TILE_FLAT, 1);
        fill_tiles(13, 25, 15, 27, TILE_GOAL, 1);

        // Vacuum Hoovers, Oscillating Neon Bumpers, Helpful Wand
        add_vacuum(20.5f, 13.5f, 3.2f, 11.5f);
        add_vacuum(24.5f, 12.0f, 2.8f, 10.5f);
        add_bumper(18.5f, 5.2f, 21.5f, 5.2f, 2.3f, 0.0f);
        add_bumper(23.0f, 26.2f, 28.0f, 26.2f, 2.4f, 1.5f);
        add_wand(17.5f, 14.5f, false); // +5s!

        start_x = 3.5f; start_y = 3.5f;
        s_goal_x = 14.5f; s_goal_y = 26.5f;
    } else if (s_course == 4) {
        // ====================================================================
        // RACE 5/6: SILLY RACE
        // REVERSED SLOPES! Square Steelie Rink, Sweeping Acid Birds,
        // Mischievous Magic Wand (-5s trap!), Whimsical Turbo Run!
        // ====================================================================
        fill_tiles(2, 2, 5, 5, TILE_FLAT, 7);

        // Silly Reverse-Slope Wave Ramp East (7 -> 6 -> 5 -> 6 -> 5!)
        fill_tiles(6, 3, 6, 4, TILE_SLOPE_E, 7);
        fill_tiles(7, 3, 9, 4, TILE_FLAT, 6);
        fill_tiles(10, 3, 10, 4, TILE_SLOPE_E, 6);
        fill_tiles(11, 2, 16, 6, TILE_FLAT, 5);
        set_tile(13, 4, TILE_CHECKPOINT, 5);

        // Descent into THE SQUARE RINK (h=4, knock Steelies off the edges!)
        fill_tiles(13, 7, 15, 7, TILE_SLOPE_S, 5);
        fill_tiles(10, 8, 20, 16, TILE_FLAT, 4);
        set_tile(15, 12, TILE_CHECKPOINT, 4);

        // Bird-Swept Elevated Bridges East & South (h=4 -> h=3)
        fill_tiles(21, 11, 26, 13, TILE_FLAT, 4);
        fill_tiles(24, 14, 26, 14, TILE_SLOPE_S, 4);
        fill_tiles(23, 15, 27, 23, TILE_FLAT, 3);
        set_tile(25, 16, TILE_CHECKPOINT, 3);

        // Whimsical Turbo Finale (3 -> 1)
        fill_tiles(24, 24, 26, 24, TILE_SLOPE_S, 3);
        fill_tiles(24, 25, 26, 26, TILE_BOOST_S, 2);
        fill_tiles(24, 27, 26, 27, TILE_SLOPE_S, 2);
        fill_tiles(22, 28, 28, 32, TILE_FLAT, 1);
        fill_tiles(24, 29, 26, 31, TILE_GOAL, 1);

        // 3 Rink Steelies + 3 Sweeping Acid Birds + MISCHIEVOUS WAND (-5s!)
        add_steelie(11.5f, 10.0f, 19.0f, 10.0f, 2.4f, 0.0f);
        add_steelie(19.0f, 14.5f, 11.5f, 14.5f, 2.4f, 1.6f);
        add_steelie(15.5f, 9.0f,  15.5f, 15.5f, 2.1f, 3.1f);
        add_bird(22.0f, 10.5f, 22.0f, 14.5f, 2.8f, 0.0f);
        add_bird(22.5f, 18.0f, 28.0f, 18.0f, 3.1f, 0.9f);
        add_bird(28.0f, 21.0f, 22.5f, 21.0f, 3.1f, 2.5f);
        add_wand(15.5f, 10.0f, true); // MISCHIEVOUS! Steals -5s on Silly Race!

        start_x = 3.5f; start_y = 3.5f;
        s_goal_x = 25.5f; s_goal_y = 30.5f;
    } else {
        // ====================================================================
        // RACE 6/6: ULTIMATE RACE
        // Ice Gauntlet, DISAPPEARING FLOOR BRIDGE, Catapult Chasm,
        // Acid + Vacuum Citadel, Hammers, Waves, Steelies, Munchers, GRAND GOAL!
        // ====================================================================
        fill_tiles(2, 2, 5, 5, TILE_FLAT, 10);

        // Stage 1: Slippery Ice Gauntlet East (10 -> 8)
        fill_tiles(6, 3, 6, 4, TILE_SLOPE_E, 10);
        fill_tiles(7, 3, 7, 4, TILE_SLOPE_E, 9);
        fill_tiles(8, 2, 12, 6, TILE_ICE, 8);
        fill_tiles(8, 1, 12, 1, TILE_FLAT, 9); // north rail
        set_tile(11, 4, TILE_CHECKPOINT, 8);

        // Stage 2: DISAPPEARING FLOOR BRIDGE (x=13..20, y=3..5, h=8)
        // Alternating phase groups (0 vs 2) so player times each span cleanly!
        for (int x = 13; x <= 16; x++) {
            set_tile_p(x, 3, TILE_VANISH, 8, 0);
            set_tile_p(x, 4, TILE_VANISH, 8, 0);
            set_tile_p(x, 5, TILE_VANISH, 8, 0);
        }
        set_tile(17, 4, TILE_FLAT, 8); // solid mid-bridge rest stone!
        set_tile(17, 3, TILE_FLAT, 8);
        set_tile(17, 5, TILE_FLAT, 8);
        for (int x = 18; x <= 20; x++) {
            set_tile_p(x, 3, TILE_VANISH, 8, 2);
            set_tile_p(x, 4, TILE_VANISH, 8, 2);
            set_tile_p(x, 5, TILE_VANISH, 8, 2);
        }

        // Rest Plaza + CATAPULT SOUTH over 3-tile chasm (y=9..11)!
        fill_tiles(21, 2, 25, 7, TILE_FLAT, 8);
        set_tile(23, 4, TILE_CHECKPOINT, 8);
        fill_tiles(22, 8, 24, 8, TILE_CATAPULT_S, 8); // launches over y=9..11 onto y=12..18 (h=7)!

        // Stage 3: Acid + Vacuum + Hammer Citadel (h=7)
        fill_tiles(18, 12, 27, 19, TILE_FLAT, 7);
        fill_tiles(18, 20, 27, 20, TILE_FLAT, 8); // south catch wall
        fill_tiles(20, 14, 21, 15, TILE_ACID, 7);
        fill_tiles(25, 16, 26, 17, TILE_ACID, 7);
        set_tile(23, 13, TILE_CHECKPOINT, 7);

        // Stage 4: Rolling Wave Causeway West -> Descent (7 -> 4)
        fill_tiles(17, 15, 17, 17, TILE_SLOPE_W, 7);
        fill_tiles(11, 14, 16, 18, TILE_WAVE, 6);
        fill_tiles(8, 14, 10, 21, TILE_FLAT, 6);
        set_tile(9, 16, TILE_CHECKPOINT, 6);

        // Stage 5: Final Gauntlet South & East (6 -> 1) -> GRAND GOAL!
        fill_tiles(8, 22, 10, 22, TILE_SLOPE_S, 6);
        fill_tiles(8, 23, 10, 23, TILE_SLOPE_S, 5);
        fill_tiles(8, 24, 16, 28, TILE_FLAT, 4);
        fill_tiles(17, 25, 17, 27, TILE_SLOPE_E, 4);
        fill_tiles(18, 25, 20, 27, TILE_BOOST_E, 3);
        fill_tiles(21, 25, 21, 27, TILE_SLOPE_E, 3);
        fill_tiles(22, 25, 22, 27, TILE_SLOPE_E, 2);
        fill_tiles(23, 24, 29, 29, TILE_FLAT, 1);
        fill_tiles(25, 25, 27, 27, TILE_GOAL, 1);
        fill_tiles(30, 24, 30, 29, TILE_FLAT, 2); // finish backstop

        // Full Ultimate Ensemble!
        add_vacuum(19.2f, 13.2f, 2.6f, 9.5f);
        add_hammer(19.5f, 17.5f, 2.8f, 0.0f);
        add_hammer(9.5f,  19.5f, 2.8f, 3.14f);
        add_steelie(10.0f, 25.0f, 15.5f, 25.0f, 2.8f, 0.0f);
        add_muncher(15.5f, 27.2f, 10.0f, 27.2f, 2.6f, 1.5f);
        add_bumper(21.5f, 18.2f, 25.5f, 18.2f, 2.4f, 0.5f);
        add_wand(9.5f, 14.8f, false); // +5s lifesaver!

        start_x = 3.5f; start_y = 3.5f;
        s_goal_x = 26.5f; s_goal_y = 26.5f;
    }

    s_mx = start_x;
    s_my = start_y;
    s_mz = query_terrain(s_mx, s_my, NULL, NULL, NULL);
    s_mvx = 0.0f; s_mvy = 0.0f; s_mvz = 0.0f;
    s_grounded = true;
    s_air_peak_z = s_mz;

    s_cp_x = s_mx; s_cp_y = s_my; s_cp_z = s_mz;
    s_cp_ix = (int)floorf(s_mx);
    s_cp_iy = (int)floorf(s_my);
    s_banner_t = 0.0f;

    s_cam_x = s_mx; s_cam_y = s_my; s_cam_z = s_mz;
    s_shake = 0.0f;

    float add_carry = kThemes[s_course].carry_from_prev ? carry_bonus : 0.0f;
    s_time_left = kThemes[s_course].time_limit + add_carry;
    if (s_time_left > 99.0f) s_time_left = 99.0f;
    s_low_time_sec = 10;
    s_state = STATE_READY;
    s_state_t = 0.0f;
}

static void respawn_at_checkpoint(void) {
    s_mx = s_cp_x;
    s_my = s_cp_y;
    s_mz = s_cp_z + 1.4f;
    s_mvx = 0.0f; s_mvy = 0.0f; s_mvz = 0.0f;
    s_grounded = false;
    s_air_peak_z = s_mz;
    s_n_shards = 0;
    s_time_left -= 3.0f;
    if (s_time_left < 0.0f) s_time_left = 0.0f;
    s_state = STATE_PLAY;
    s_state_t = 0.0f;
    audio_play_sfx(SFX_CLICK, 1.15f, 0.5f);
}

static void spawn_shatter(float wx, float wy, float wz, bool acid_tint) {
    s_n_shards = MAX_SHARDS;
    uint32_t seed = (uint32_t)(s_anim * 10000.0f) ^ 0x5A3C91u;
    for (int i = 0; i < MAX_SHARDS; i++) {
        seed = seed * 1664525u + 1013904223u;
        float ang = (float)i * (6.2831853f / (float)MAX_SHARDS) + ((float)(seed & 255) / 255.0f) * 0.35f;
        seed = seed * 1664525u + 1013904223u;
        float spd = 1.6f + ((float)(seed & 255) / 255.0f) * 3.4f;
        seed = seed * 1664525u + 1013904223u;
        float vz = 3.2f + ((float)(seed & 255) / 255.0f) * 4.5f;
        s_shards[i].x = wx; s_shards[i].y = wy; s_shards[i].z = wz + 0.25f;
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
// Physics & Entity Updates
// ============================================================================

static void update_hazards(float dt) {
    for (int i = 0; i < s_n_steelies; i++) {
        steelie_t *st = &s_steelies[i];
        if (st->hit_flash > 0.0f) st->hit_flash = fmaxf(0.0f, st->hit_flash - dt * 3.5f);
        if (st->knocked_off) {
            st->knock_vz -= GRAV_Z * dt;
            st->x += st->knock_vx * dt;
            st->y += st->knock_vy * dt;
            st->z += st->knock_vz * dt;
            continue;
        }
        st->phase += st->speed * dt;
        float old_x = st->x, old_y = st->y;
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
        if (bm->hit_flash > 0.0f) bm->hit_flash = fmaxf(0.0f, bm->hit_flash - dt * 3.5f);
        float t = 0.5f - 0.5f * cosf(bm->phase);
        bm->x = bm->ax + (bm->bx - bm->ax) * t;
        bm->y = bm->ay + (bm->by - bm->ay) * t;
        bm->z = query_terrain(bm->x, bm->y, NULL, NULL, NULL);
    }

    for (int i = 0; i < s_n_munchers; i++) {
        muncher_t *m = &s_munchers[i];
        m->phase += m->speed * dt;
        float t = 0.5f - 0.5f * cosf(m->phase * 0.55f);
        m->x = m->ax + (m->bx - m->ax) * t;
        m->y = m->ay + (m->by - m->ay) * t;
        m->z = query_terrain(m->x, m->y, NULL, NULL, NULL);
        // Classic rhythmic hop arc!
        float hop = sinf(m->phase * 2.2f);
        m->hop_z = hop > 0.0f ? hop * 1.15f : 0.0f;
    }

    for (int i = 0; i < s_n_hammers; i++) {
        hammer_t *hm = &s_hammers[i];
        hm->phase += hm->speed * dt;
        float cyc = fmodf(hm->phase, 6.2831853f) / 6.2831853f;
        // 0.0..0.60: raised high; 0.60..0.72: rapid slam down; 0.72..0.85: pinned on track; 0.85..1.0: lift
        bool was_slammed = hm->slammed;
        if (cyc < 0.60f) {
            hm->lift = 1.0f;
            hm->slammed = false;
        } else if (cyc < 0.72f) {
            hm->lift = 1.0f - (cyc - 0.60f) / 0.12f;
            hm->slammed = (hm->lift < 0.15f);
        } else if (cyc < 0.85f) {
            hm->lift = 0.0f;
            hm->slammed = true;
        } else {
            hm->lift = (cyc - 0.85f) / 0.15f;
            hm->slammed = false;
        }
        if (hm->slammed && !was_slammed) {
            float dx = s_mx - hm->x, dy = s_my - hm->y;
            if (dx * dx + dy * dy < 36.0f) {
                s_shake = fmaxf(s_shake, 2.5f);
                if (s_sfx_cd <= 0.0f) {
                    audio_play_sfx(SFX_WALL, 0.55f, 0.42f);
                    s_sfx_cd = 0.10f;
                }
            }
        }
    }

    for (int i = 0; i < s_n_birds; i++) {
        bird_t *bd = &s_birds[i];
        bd->phase += bd->speed * dt;
        float t = 0.5f - 0.5f * cosf(bd->phase);
        bd->x = bd->ax + (bd->bx - bd->ax) * t;
        bd->y = bd->ay + (bd->by - bd->ay) * t;
        float gz = query_terrain(bd->x, bd->y, NULL, NULL, NULL);
        if (gz > 0.0f) bd->z = gz + 0.35f + 0.18f * sinf(bd->phase * 4.0f);
    }
}

static void update_shards(float dt) {
    for (int i = 0; i < s_n_shards; i++) {
        if (s_shards[i].life <= 0.0f) continue;
        s_shards[i].life -= dt;
        s_shards[i].vz -= GRAV_Z * dt;
        s_shards[i].x += s_shards[i].vx * dt;
        s_shards[i].y += s_shards[i].vy * dt;
        s_shards[i].z += s_shards[i].vz * dt;
    }
}

static void madness_sync_music(void) {
    bool playing = (s_state == STATE_READY || s_state == STATE_PLAY ||
                    s_state == STATE_FALLING || s_state == STATE_SHATTER);
    if (s_music_on && playing) {
        audio_set_music(MM_TRACK_BASE + s_course, s_time_left <= 12.0f);
    } else {
        audio_set_music(0, false);
    }
}

static void madness_init(void) {
    init_luts();
    load_course(0, false, 0.0f);
}

static void madness_enter(void) {
    init_luts();
    audio_set_custom_music_cb(madness_music_next_sample);
    madness_music_reset();
    load_course(s_course, false, 0.0f);
    madness_sync_music();
}

static void madness_update(const board_input_t *in, const audio_analysis_t *aud, float dt,
                           bool double_tap, bool single_tap) {
    (void)aud;
    if (dt > 0.04f) dt = 0.04f;
    s_anim += dt;
    if (s_sfx_cd > 0.0f) s_sfx_cd -= dt;
    if (s_boost_sfx_cd > 0.0f) s_boost_sfx_cd -= dt;
    if (s_catapult_cd > 0.0f) s_catapult_cd -= dt;
    if (s_banner_t > 0.0f) s_banner_t -= dt;
    if (s_shake > 0.0f) s_shake = fmaxf(0.0f, s_shake - dt * 24.0f);

    // Single-tap during active race toggles FM arcade music on/off
    if (single_tap && (s_state == STATE_PLAY || s_state == STATE_READY)) {
        s_music_on = !s_music_on;
        audio_play_sfx(SFX_CLICK, s_music_on ? 1.4f : 0.9f, 0.45f);
    }

    // Double-tap jumps to next race (lets you practice any of the 6 races!)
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
        if (s_state_t >= 0.85f) {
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
            if (s_time_left <= 0.0f) { s_state = STATE_TIME_UP; s_state_t = 0.0f; }
            else respawn_at_checkpoint();
        }
        return;
    }

    if (s_state == STATE_SHATTER) {
        s_state_t += dt;
        if (s_state_t >= 0.78f) {
            if (s_time_left <= 0.0f) { s_state = STATE_TIME_UP; s_state_t = 0.0f; }
            else respawn_at_checkpoint();
        }
        return;
    }

    if (s_state == STATE_COURSE_CLEAR) {
        s_state_t += dt;
        s_mvx *= 0.88f; s_mvy *= 0.88f;
        if (s_state_t >= 2.2f || (single_tap && s_state_t > 0.45f)) {
            float carry = fminf(20.0f, s_time_left * 0.35f);
            load_course(s_course + 1, true, carry);
        }
        return;
    }

    if (s_state == STATE_GRAND_WIN || s_state == STATE_TIME_UP) {
        s_state_t += dt;
        if (s_state_t >= 4.0f || (single_tap && s_state_t > 0.5f)) {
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

    float raw_gx = in->imu_ok ? in->ax : 0.0f;
    float raw_gy = in->imu_ok ? in->ay : 0.0f;
    s_tilt_x = s_tilt_x * 0.72f + raw_gx * 0.28f;
    s_tilt_y = s_tilt_y * 0.72f + raw_gy * 0.28f;

    float gx = fabsf(s_tilt_x) < 0.032f ? 0.0f : s_tilt_x;
    float gy = fabsf(s_tilt_y) < 0.032f ? 0.0f : s_tilt_y;
    float tmag = sqrtf(gx * gx + gy * gy);
    if (tmag > 0.85f) { gx *= 0.85f / tmag; gy *= 0.85f / tmag; }

    float w_ax = (gx + gy) * INV_SQRT2;
    float w_ay = (gy - gx) * INV_SQRT2;
    const float sdt = dt / (float)PHYS_SUBSTEPS;

    for (int sub = 0; sub < PHYS_SUBSTEPS; sub++) {
        tile_type_t ttype = TILE_VOID;
        float slp_x = 0.0f, slp_y = 0.0f;
        float gh = query_terrain(s_mx, s_my, &ttype, &slp_x, &slp_y);

        float ctrl = 1.0f, fric = 2.05f;
        if (!s_grounded) { ctrl = 0.24f; fric = 0.14f; }
        else if (ttype == TILE_ICE) { ctrl = 0.42f; fric = 0.22f; }

        s_mvx += w_ax * TILT_ACCEL * ctrl * sdt;
        s_mvy += w_ay * TILT_ACCEL * ctrl * sdt;

        // Swirling Vacuum Hoover pull!
        for (int vi = 0; vi < s_n_vacuums; vi++) {
            const vacuum_t *vc = &s_vacuums[vi];
            if (fabsf(s_mz - vc->z) > 1.2f) continue;
            float dx = vc->x - s_mx, dy = vc->y - s_my;
            float d2 = dx * dx + dy * dy;
            if (d2 < 0.30f * 0.30f) {
                // Sucked right into the Vacuum Hoover!
                s_state = STATE_SHATTER;
                s_state_t = 0.0f;
                s_shake = 6.5f;
                spawn_shatter(vc->x, vc->y, vc->z, false);
                show_banner("VACUUMED!", gfx_rgb(205, 130, 255), 1.1f);
                audio_play_sfx(SFX_HOLE, 1.45f, 0.80f);
                return;
            }
            if (d2 < vc->radius * vc->radius && d2 > 1e-4f) {
                float d = sqrtf(d2);
                float f = vc->strength / (d + 0.45f);
                s_mvx += (dx / d) * f * sdt;
                s_mvy += (dy / d) * f * sdt;
            }
        }

        if (s_grounded) {
            s_mvx += slp_x * SLOPE_ACCEL * sdt;
            s_mvy += slp_y * SLOPE_ACCEL * sdt;

            // Springboard Catapult Launch (clears 3-tile chasm cleanly onto landing island!)
            if ((ttype == TILE_CATAPULT_E || ttype == TILE_CATAPULT_S) && s_catapult_cd <= 0.0f) {
                s_catapult_cd = 0.55f;
                s_grounded = false;
                s_air_peak_z = s_mz;
                s_mvz = 8.4f;
                if (ttype == TILE_CATAPULT_E) { s_mvx = 6.9f; s_mvy *= 0.25f; }
                else                          { s_mvy = 6.9f; s_mvx *= 0.25f; }
                s_shake = 3.5f;
                audio_play_sfx(SFX_KICKBACK, 1.25f, 0.82f);
                show_banner("CATAPULT!", gfx_rgb(100, 245, 255), 0.9f);
            }

            // Turbo boost strips
            if (ttype == TILE_BOOST_E || ttype == TILE_BOOST_W ||
                ttype == TILE_BOOST_S || ttype == TILE_BOOST_N) {
                if (ttype == TILE_BOOST_E) s_mvx += BOOST_ACCEL * sdt;
                else if (ttype == TILE_BOOST_W) s_mvx -= BOOST_ACCEL * sdt;
                else if (ttype == TILE_BOOST_S) s_mvy += BOOST_ACCEL * sdt;
                else s_mvy -= BOOST_ACCEL * sdt;
                if (s_boost_sfx_cd <= 0.0f) {
                    audio_play_sfx(SFX_CLICK, 1.75f, 0.38f);
                    s_boost_sfx_cd = 0.14f;
                }
            }
        }

        float damp = fmaxf(0.85f, 1.0f - fric * sdt);
        s_mvx *= damp;
        s_mvy *= damp;

        float spd2 = s_mvx * s_mvx + s_mvy * s_mvy;
        if (spd2 > MAX_SPEED * MAX_SPEED) {
            float sc = MAX_SPEED / sqrtf(spd2);
            s_mvx *= sc; s_mvy *= sc;
        }

        s_mx += s_mvx * sdt;
        s_my += s_mvy * sdt;

        // Cliff wall collision (3x3 check)
        int cur_ix = (int)floorf(s_mx), cur_iy = (int)floorf(s_my);
        for (int ty = cur_iy - 1; ty <= cur_iy + 1; ty++) {
            for (int tx = cur_ix - 1; tx <= cur_ix + 1; tx++) {
                if (tx < 0 || tx >= GRID_W || ty < 0 || ty >= GRID_H) continue;
                if (s_grid[ty][tx].type == TILE_VOID) continue;
                if (s_grid[ty][tx].type == TILE_VANISH && vanish_state(tx, ty) == 0) continue;
                float cx = fminf(fmaxf(s_mx, (float)tx), (float)(tx + 1));
                float cy = fminf(fmaxf(s_my, (float)ty), (float)(ty + 1));
                float dx = s_mx - cx, dy = s_my - cy;
                float d2 = dx * dx + dy * dy;
                if (d2 > 1e-7f && d2 < MARBLE_WR * MARBLE_WR) {
                    float edge_h = tile_surface_z(tx, ty, cx - (float)tx, cy - (float)ty);
                    if (edge_h > s_mz + 0.24f) {
                        float d = sqrtf(d2);
                        float nx = dx / d, ny = dy / d;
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

        // Steelie enemy collisions (can knock Steelie off cliff for +2000!)
        for (int i = 0; i < s_n_steelies; i++) {
            steelie_t *st = &s_steelies[i];
            if (st->knocked_off) continue;
            if (fabsf(s_mz - st->z) > 0.72f) continue;
            float dx = s_mx - st->x, dy = s_my - st->y;
            float min_d = MARBLE_WR + STEELIE_WR;
            float d2 = dx * dx + dy * dy;
            if (d2 < min_d * min_d && d2 > 1e-6f) {
                float d = sqrtf(d2);
                float nx = dx / d, ny = dy / d;
                float rvx = s_mvx - st->vx, rvy = s_mvy - st->vy;
                float vn = rvx * nx + rvy * ny;
                // High-speed ram near an edge knocks the Steelie into the abyss!
                float pspd = sqrtf(s_mvx * s_mvx + s_mvy * s_mvy);
                float probe_z = query_terrain(st->x - nx * 1.1f, st->y - ny * 1.1f, NULL, NULL, NULL);
                if (pspd > 4.8f && probe_z < st->z - 0.5f) {
                    st->knocked_off = true;
                    st->knock_vx = -nx * 5.2f;
                    st->knock_vy = -ny * 5.2f;
                    st->knock_vz = 2.8f;
                    s_score += 2000;
                    show_banner("STEELIE KO +2000!", gfx_rgb(255, 224, 80), 1.2f);
                    audio_play_sfx(SFX_BONUS_DING, 1.2f, 0.80f);
                    continue;
                }
                s_mx = st->x + nx * min_d;
                s_my = st->y + ny * min_d;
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

        // Hopping Marble Munchers ("Stuffed Olives") — swallow on contact!
        for (int i = 0; i < s_n_munchers; i++) {
            const muncher_t *m = &s_munchers[i];
            float mz = m->z + m->hop_z;
            if (fabsf(s_mz - mz) > 0.65f) continue;
            float dx = s_mx - m->x, dy = s_my - m->y;
            if (dx * dx + dy * dy < 0.48f * 0.48f) {
                s_state = STATE_SHATTER;
                s_state_t = 0.0f;
                s_shake = 6.5f;
                spawn_shatter(s_mx, s_my, s_mz, true);
                show_banner("MUNCHED!", gfx_rgb(130, 255, 95), 1.1f);
                audio_play_sfx(SFX_HOLE, 1.1f, 0.82f);
                return;
            }
        }

        // Pounding Mechanical Hammers — crush when slammed down!
        for (int i = 0; i < s_n_hammers; i++) {
            const hammer_t *hm = &s_hammers[i];
            if (!hm->slammed) continue;
            if (fabsf(s_mz - hm->z) > 0.8f) continue;
            float dx = s_mx - hm->x, dy = s_my - hm->y;
            if (dx * dx + dy * dy < 0.62f * 0.62f) {
                s_state = STATE_SHATTER;
                s_state_t = 0.0f;
                s_shake = 7.5f;
                spawn_shatter(s_mx, s_my, s_mz, false);
                show_banner("SQUASHED!", gfx_rgb(255, 110, 95), 1.1f);
                audio_play_sfx(SFX_BUMPER, 0.55f, 0.88f);
                return;
            }
        }

        // Sweeping Acid Birds (Silly Race)
        for (int i = 0; i < s_n_birds; i++) {
            const bird_t *bd = &s_birds[i];
            if (fabsf(s_mz - bd->z) > 0.85f) continue;
            float dx = s_mx - bd->x, dy = s_my - bd->y;
            if (dx * dx + dy * dy < 0.50f * 0.50f) {
                s_state = STATE_SHATTER;
                s_state_t = 0.0f;
                s_shake = 6.0f;
                spawn_shatter(s_mx, s_my, s_mz, true);
                show_banner("ACID BIRD!", gfx_rgb(140, 255, 110), 1.1f);
                audio_play_sfx(SFX_HOLE, 1.35f, 0.80f);
                return;
            }
        }

        // Magic Wand / Fairy (+5s normal OR -5s mischievous on Silly Race!)
        for (int i = 0; i < s_n_wands; i++) {
            wand_t *w = &s_wands[i];
            if (w->collected) continue;
            if (fabsf(s_mz - w->z) > 1.0f) continue;
            float dx = s_mx - w->x, dy = s_my - w->y;
            if (dx * dx + dy * dy < 0.60f * 0.60f) {
                w->collected = true;
                if (w->mischievous) {
                    s_time_left = fmaxf(1.0f, s_time_left - 5.0f);
                    show_banner("SILLY WAND -5S!", gfx_rgb(255, 105, 175), 1.5f);
                    audio_play_sfx(SFX_TILT, 1.25f, 0.72f);
                } else {
                    s_time_left = fminf(99.0f, s_time_left + 5.0f);
                    s_score += 1000;
                    show_banner("MAGIC WAND +5S!", gfx_rgb(255, 240, 110), 1.5f);
                    audio_play_sfx(SFX_WIN, 1.25f, 0.78f);
                }
            }
        }

        // Oscillating Neon Bumper Blocks
        for (int i = 0; i < s_n_bumpers; i++) {
            bumper_block_t *bm = &s_bumpers[i];
            if (s_mz > bm->z + bm->height || s_mz < bm->z - 0.35f) continue;
            float cx = fminf(fmaxf(s_mx, bm->x - bm->half_w), bm->x + bm->half_w);
            float cy = fminf(fmaxf(s_my, bm->y - bm->half_w), bm->y + bm->half_w);
            float dx = s_mx - cx, dy = s_my - cy;
            float d2 = dx * dx + dy * dy;
            if (d2 < MARBLE_WR * MARBLE_WR) {
                float nx = 0.0f, ny = 1.0f;
                if (d2 > 1e-6f) { float d = sqrtf(d2); nx = dx / d; ny = dy / d; }
                s_mx = cx + nx * MARBLE_WR;
                s_my = cy + ny * MARBLE_WR;
                float vn = s_mvx * nx + s_mvy * ny;
                if (vn < 0.0f) {
                    s_mvx -= 1.9f * vn * nx;
                    s_mvy -= 1.9f * vn * ny;
                }
                s_mvx += nx * 4.0f; s_mvy += ny * 4.0f;
                bm->hit_flash = 1.0f;
                s_shake = 5.0f;
                if (s_sfx_cd <= 0.0f) {
                    audio_play_sfx(SFX_BUMPER, 1.3f, 0.75f);
                    s_sfx_cd = 0.07f;
                }
            }
        }

        // Re-evaluate ground height
        gh = query_terrain(s_mx, s_my, &ttype, &slp_x, &slp_y);
        if (s_grounded) {
            if (s_mz > gh + 0.09f) {
                s_grounded = false;
                s_air_peak_z = s_mz;
                if (s_mvz > 5.0f) s_mvz = 5.0f;
            } else {
                s_mz = gh;
                float slope_vz = -(s_mvx * slp_x + s_mvy * slp_y);
                s_mvz = slope_vz > 0.0f ? slope_vz * 0.68f : slope_vz * 0.25f;
            }
        } else {
            s_mvz -= GRAV_Z * sdt;
            s_mz += s_mvz * sdt;
            if (s_mz > s_air_peak_z) s_air_peak_z = s_mz;
            if (gh > 0.0f && s_mz <= gh) {
                float impact = -s_mvz;
                float drop_h = s_air_peak_z - gh;
                s_mz = gh;
                if (impact > 3.1f) {
                    s_mvz = impact * 0.40f;
                    s_air_peak_z = gh;
                    if (drop_h > 0.6f) s_shake = fminf(5.5f, drop_h * 1.4f);
                    if (s_sfx_cd <= 0.0f) {
                        audio_play_sfx(SFX_WALL, fmaxf(0.62f, 1.15f - drop_h * 0.12f),
                                       fminf(0.85f, 0.22f + drop_h * 0.22f));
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

        // Fall into Void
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

        // Practice Half-Pipe Bonus Pads (+3000 / +5000!)
        if ((ttype == TILE_BONUS_3K || ttype == TILE_BONUS_5K) && s_grounded) {
            int bix = (int)floorf(s_mx), biy = (int)floorf(s_my);
            if (s_grid[biy][bix].phase == 0) {
                s_grid[biy][bix].phase = 1;
                int pts = (ttype == TILE_BONUS_5K) ? 5000 : 3000;
                s_score += pts;
                show_banner((ttype == TILE_BONUS_5K) ? "HALF-PIPE +5000!" : "HALF-PIPE +3000!",
                            gfx_rgb(255, 234, 88), 1.4f);
                audio_play_sfx(SFX_BONUS_DING, (ttype == TILE_BONUS_5K) ? 1.35f : 1.12f, 0.80f);
            }
        }

        // Checkpoint Activation
        if (ttype == TILE_CHECKPOINT && s_grounded) {
            int cix = (int)floorf(s_mx), ciy = (int)floorf(s_my);
            if (cix != s_cp_ix || ciy != s_cp_iy) {
                s_cp_ix = cix; s_cp_iy = ciy;
                s_cp_x = (float)cix + 0.5f;
                s_cp_y = (float)ciy + 0.5f;
                s_cp_z = (float)s_grid[ciy][cix].h;
                s_score += 250;
                show_banner("CHECKPOINT +250", gfx_rgb(255, 232, 95), 1.1f);
                audio_play_sfx(SFX_CLICK, 1.65f, 0.65f);
            }
        }

        // Checkered Goal Finish!
        if (ttype == TILE_GOAL && s_grounded) {
            s_last_bonus = (s_course + 1) * 1000 + (int)(s_time_left * 100.0f);
            s_score += s_last_bonus;
            s_state_t = 0.0f;
            s_state = (s_course + 1 < NUM_COURSES) ? STATE_COURSE_CLEAR : STATE_GRAND_WIN;
            audio_play_sfx(SFX_WIN, 1.0f, 0.88f);
            return;
        }
    }
}

// ============================================================================
// Isometric Rendering Engine
// ============================================================================

static void draw_tile(uint16_t *fb, int ix, int iy, int orig_x, int orig_y, const course_theme_t *th) {
    const tile_t *t = &s_grid[iy][ix];
    if (t->type == TILE_VOID || t->h == 0) return;

    int v_st = 2;
    if (t->type == TILE_VANISH) {
        v_st = vanish_state(ix, iy);
        if (v_st == 0) return; // Vanished into abyss!
    }

    int z00, z10, z11, z01;
    tile_corners_z(ix, iy, t, &z00, &z10, &z11, &z01);

    int wave_dy = 0;
    if (t->type == TILE_WAVE) {
        wave_dy = (int)lroundf(-wave_offset_z(ix, iy) * (float)TILE_ZH);
    }

    int x00 = orig_x + (ix - iy) * TILE_HW;
    int y00 = orig_y + (ix + iy) * TILE_HH - z00 * TILE_ZH + wave_dy;
    int x10 = x00 + TILE_HW;
    int y10 = orig_y + (ix + 1 + iy) * TILE_HH - z10 * TILE_ZH + wave_dy;
    int x11 = x00;
    int y11 = orig_y + (ix + 1 + iy + 1) * TILE_HH - z11 * TILE_ZH + wave_dy;
    int x01 = x00 - TILE_HW;
    int y01 = orig_y + (ix + iy + 1) * TILE_HH - z01 * TILE_ZH + wave_dy;

    int y_bot_max = orig_y + (ix + iy + 2) * TILE_HH;
    int y_top_min = y00 < y10 ? y00 : y10;
    if (y01 < y_top_min) y_top_min = y01;
    if (y11 < y_top_min) y_top_min = y11;
    if (x10 <= 0 || x01 >= LCD_W || y_bot_max <= 0 || y_top_min >= LCD_H) return;

    // Exposed South cliff face
    int s_b0 = 0, s_b1 = 0;
    bool has_s_cliff = false;
    if (iy + 1 < GRID_H && s_grid[iy + 1][ix].type != TILE_VOID &&
        !(s_grid[iy + 1][ix].type == TILE_VANISH && vanish_state(ix, iy + 1) == 0)) {
        int nz00, nz10, nz11, nz01;
        tile_corners_z(ix, iy + 1, &s_grid[iy + 1][ix], &nz00, &nz10, &nz11, &nz01);
        s_b0 = nz00; s_b1 = nz10;
        if (s_grid[iy + 1][ix].type == TILE_WAVE) {
            if (s_b0 > 0) s_b0--;
            if (s_b1 > 0) s_b1--;
        }
    }
    if (z01 > s_b0 || z11 > s_b1 || t->type == TILE_WAVE) {
        has_s_cliff = true;
        if (t->type == TILE_WAVE) {
            int wmin = (z01 < z11 ? z01 : z11) - 1;
            if (wmin < 0) wmin = 0;
            if (s_b0 > wmin) s_b0 = wmin;
            if (s_b1 > wmin) s_b1 = wmin;
        }
        if (s_b0 > z01) s_b0 = z01;
        if (s_b1 > z11) s_b1 = z11;
        int yb01 = orig_y + (ix + iy + 1) * TILE_HH - s_b0 * TILE_ZH;
        int yb11 = orig_y + (ix + 1 + iy + 1) * TILE_HH - s_b1 * TILE_ZH;
        int shade = 92 + (int)t->h * 2;
        uint16_t c_left = (v_st == 1) ? gfx_rgb(170, 95, 25)
                                      : rgb_scale(th->left_r, th->left_g, th->left_b, shade, 100);
        fill_quad(fb, x01, y01, x11, y11, x11, yb11, x01, yb01, c_left);
        uint16_t c_strata = rgb_scale(th->left_r, th->left_g, th->left_b, shade - 18, 100);
        int z_lo = s_b0 > s_b1 ? s_b0 : s_b1;
        int z_hi = z01 < z11 ? z01 : z11;
        for (int zs = (z_lo + 2) & ~1; zs < z_hi; zs += 2) {
            int yl = orig_y + (ix + iy + 1) * TILE_HH - zs * TILE_ZH;
            int yr = orig_y + (ix + 1 + iy + 1) * TILE_HH - zs * TILE_ZH;
            line_circ(fb, x01, yl, x11, yr, c_strata);
        }
    }

    // Exposed East cliff face
    int e_b0 = 0, e_b1 = 0;
    bool has_e_cliff = false;
    if (ix + 1 < GRID_W && s_grid[iy][ix + 1].type != TILE_VOID &&
        !(s_grid[iy][ix + 1].type == TILE_VANISH && vanish_state(ix + 1, iy) == 0)) {
        int nz00, nz10, nz11, nz01;
        tile_corners_z(ix + 1, iy, &s_grid[iy][ix + 1], &nz00, &nz10, &nz11, &nz01);
        e_b0 = nz00; e_b1 = nz01;
        if (s_grid[iy][ix + 1].type == TILE_WAVE) {
            if (e_b0 > 0) e_b0--;
            if (e_b1 > 0) e_b1--;
        }
    }
    if (z10 > e_b0 || z11 > e_b1 || t->type == TILE_WAVE) {
        has_e_cliff = true;
        if (t->type == TILE_WAVE) {
            int wmin = (z10 < z11 ? z10 : z11) - 1;
            if (wmin < 0) wmin = 0;
            if (e_b0 > wmin) e_b0 = wmin;
            if (e_b1 > wmin) e_b1 = wmin;
        }
        if (e_b0 > z10) e_b0 = z10;
        if (e_b1 > z11) e_b1 = z11;
        int yb10 = orig_y + (ix + 1 + iy) * TILE_HH - e_b0 * TILE_ZH;
        int yb11 = orig_y + (ix + 1 + iy + 1) * TILE_HH - e_b1 * TILE_ZH;
        int shade = 90 + (int)t->h * 2;
        uint16_t c_right = (v_st == 1) ? gfx_rgb(115, 58, 14)
                                       : rgb_scale(th->right_r, th->right_g, th->right_b, shade, 100);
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

    if (has_s_cliff && has_e_cliff) {
        int cb = s_b1 < e_b1 ? s_b1 : e_b1;
        int yb11 = orig_y + (ix + 1 + iy + 1) * TILE_HH - cb * TILE_ZH;
        line_circ(fb, x11, y11, x11, yb11, rgb_scale(th->right_r, th->right_g, th->right_b, 62, 100));
    }

    int checker = (ix + iy) & 1;
    int h_lift = 84 + (int)t->h * 2;

    if (t->type == TILE_GOAL) {
        int mx01 = (x00 + x10) >> 1, my01 = (y00 + y10) >> 1;
        int mx12 = (x10 + x11) >> 1, my12 = (y10 + y11) >> 1;
        int mx23 = (x11 + x01) >> 1, my23 = (y11 + y01) >> 1;
        int mx30 = (x01 + x00) >> 1, my30 = (y01 + y00) >> 1;
        int mcx  = (x00 + x11) >> 1, mcy  = (y00 + y11) >> 1;
        uint16_t cw = gfx_rgb(248, 252, 255), cb = gfx_rgb(16, 22, 30);
        fill_quad(fb, x00, y00, mx01, my01, mcx, mcy, mx30, my30, cw);
        fill_quad(fb, mx01, my01, x10, y10, mx12, my12, mcx, mcy, cb);
        fill_quad(fb, mcx, mcy, mx12, my12, x11, y11, mx23, my23, cw);
        fill_quad(fb, mx30, my30, mcx, mcy, mx23, my23, x01, y01, cb);
        return;
    }

    if (t->type == TILE_ICE) {
        fill_quad(fb, x00, y00, x10, y10, x11, y11, x01, y01,
                  checker ? gfx_rgb(162, 240, 255) : gfx_rgb(126, 218, 248));
        line_circ(fb, x00 - 4, y00 + 8, x00 + 10, y00 + 15, gfx_rgb(235, 252, 255));
        return;
    }

    if (t->type == TILE_ACID) {
        fill_quad(fb, x00, y00, x10, y10, x11, y11, x01, y01,
                  checker ? gfx_rgb(22, 184, 58) : gfx_rgb(14, 152, 44));
        int cx = (x00 + x11) >> 1, cy = (y00 + y11) >> 1;
        float ph = fmodf(s_anim * 2.4f + (float)((ix * 7 + iy * 13) & 15) * 0.2f, 1.0f);
        int bx = cx + ((ix & 1) ? 5 : -5);
        int by = cy + ((iy & 1) ? 2 : -2) - (int)(ph * 4.0f);
        gfx_draw_circle(fb, bx, by, 2 + (int)(ph * 4.0f),
                        ph < 0.7f ? gfx_rgb(148, 255, 80) : gfx_rgb(220, 255, 160));
        return;
    }

    if (t->type == TILE_CATAPULT_E || t->type == TILE_CATAPULT_S) {
        fill_quad(fb, x00, y00, x10, y10, x11, y11, x01, y01, gfx_rgb(24, 48, 86));
        int cx = (x00 + x11) >> 1, cy = (y00 + y11) >> 1;
        bool blink = ((int)(s_anim * 6.0f) & 1) == 0;
        uint16_t cc = blink ? gfx_rgb(255, 224, 64) : gfx_rgb(88, 246, 255);
        gfx_draw_circle(fb, cx, cy, 8, cc);
        gfx_fill_circle(fb, cx, cy, 4, gfx_rgb(255, 248, 180));
        int dx = (t->type == TILE_CATAPULT_E) ? 11 : -11;
        line_circ(fb, cx, cy, cx + dx, cy + 5, cc);
        return;
    }

    if (t->type == TILE_BOOST_E || t->type == TILE_BOOST_W ||
        t->type == TILE_BOOST_S || t->type == TILE_BOOST_N) {
        fill_quad(fb, x00, y00, x10, y10, x11, y11, x01, y01, gfx_rgb(22, 34, 58));
        float phase = fmodf(s_anim * 4.5f, 1.0f);
        int cx = (x00 + x11) >> 1, cy = (y00 + y11) >> 1;
        int dx = (t->type == TILE_BOOST_E || t->type == TILE_BOOST_N) ? 12 : -12;
        int dy = (t->type == TILE_BOOST_E || t->type == TILE_BOOST_S) ? 6 : -6;
        int px = -dy / 2, py = dx / 2;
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

    int top_num = h_lift + (checker ? 7 : -8);
    if (t->type == TILE_SLOPE_W || t->type == TILE_SLOPE_N) top_num += 18;
    else if (t->type == TILE_SLOPE_E) top_num -= 10;
    else if (t->type == TILE_SLOPE_S) top_num -= 4;
    else if (t->type == TILE_WAVE) top_num += (int)(-wave_dy * 3);

    uint16_t c_top;
    if (v_st == 1) {
        // Flashing amber telegraph before tile vanishes!
        bool flash = ((int)(s_anim * 14.0f) & 1) == 0;
        c_top = flash ? gfx_rgb(255, 198, 64) : gfx_rgb(138, 62, 24);
    } else if (t->type == TILE_BONUS_3K || t->type == TILE_BONUS_5K) {
        c_top = (t->phase == 0) ? gfx_rgb(245, 196, 48)
                                : rgb_scale(th->top_r, th->top_g, th->top_b, top_num, 100);
    } else {
        c_top = rgb_scale(th->top_r, th->top_g, th->top_b, top_num, 100);
    }
    fill_quad(fb, x00, y00, x10, y10, x11, y11, x01, y01, c_top);

    if (z01 > s_b0 || z11 > s_b1 || z10 > e_b0 || z11 > e_b1) {
        uint16_t c_bev = gfx_rgb(th->bevel_r, th->bevel_g, th->bevel_b);
        if (z01 > s_b0 || z11 > s_b1) line_circ(fb, x01, y01, x11, y11, c_bev);
        if (z10 > e_b0 || z11 > e_b1) line_circ(fb, x11, y11, x10, y10, c_bev);
    }

    if (t->type == TILE_SLOPE_E || t->type == TILE_SLOPE_W) {
        uint16_t c_str = rgb_scale(th->top_r, th->top_g, th->top_b, top_num - 18, 100);
        line_circ(fb, (x00 + x10) >> 1, (y00 + y10) >> 1, (x01 + x11) >> 1, (y01 + y11) >> 1, c_str);
    } else if (t->type == TILE_SLOPE_S || t->type == TILE_SLOPE_N) {
        uint16_t c_str = rgb_scale(th->top_r, th->top_g, th->top_b, top_num - 18, 100);
        line_circ(fb, (x00 + x01) >> 1, (y00 + y01) >> 1, (x10 + x11) >> 1, (y10 + y11) >> 1, c_str);
    }

    if ((t->type == TILE_BONUS_3K || t->type == TILE_BONUS_5K) && t->phase == 0) {
        int cx = (x00 + x11) >> 1, cy = (y00 + y11) >> 1;
        gfx_text_centered(fb, cx, cy - 3, (t->type == TILE_BONUS_5K) ? "5K" : "3K", 1, gfx_rgb(20, 14, 6));
    }

    if (t->type == TILE_CHECKPOINT) {
        bool active = (ix == s_cp_ix && iy == s_cp_iy);
        uint16_t c_cp = active ? gfx_rgb(255, 238, 110) : gfx_rgb(220, 172, 48);
        int cx = (x00 + x11) >> 1, cy = (y00 + y11) >> 1;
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
    float x0 = bm->x - bm->half_w, x1 = bm->x + bm->half_w;
    float y0 = bm->y - bm->half_w, y1 = bm->y + bm->half_w;
    float zb = bm->z, zt = bm->z + bm->height;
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

static void draw_muncher(uint16_t *fb, const muncher_t *m, int orig_x, int orig_y) {
    int sx = orig_x + (int)lroundf((m->x - m->y) * (float)TILE_HW);
    int gy = orig_y + (int)lroundf((m->x + m->y) * (float)TILE_HH - m->z * (float)TILE_ZH);
    draw_shadow_ellipse(fb, sx, gy, 10, 5);
    int sy = gy - (int)lroundf(m->hop_z * (float)TILE_ZH) - 10;
    // Iconic Atari green "Stuffed Olive" slinky body + red pimento mouth!
    gfx_draw_sphere(fb, sx, sy + 5, 9, 46, 198, 68);
    gfx_draw_sphere(fb, sx, sy - 3, 11, 74, 238, 92);
    gfx_fill_circle(fb, sx, sy - 2, 4, gfx_rgb(235, 36, 48));
    gfx_fill_circle(fb, sx - 4, sy - 7, 2, gfx_rgb(255, 255, 255));
    gfx_fill_circle(fb, sx + 4, sy - 7, 2, gfx_rgb(255, 255, 255));
}

static void draw_hammer(uint16_t *fb, const hammer_t *hm, int orig_x, int orig_y) {
    int sx = orig_x + (int)lroundf((hm->x - hm->y) * (float)TILE_HW);
    int gy = orig_y + (int)lroundf((hm->x + hm->y) * (float)TILE_HH - hm->z * (float)TILE_ZH);
    draw_shadow_ellipse(fb, sx, gy, (int)(14 - hm->lift * 5), (int)(7 - hm->lift * 2));
    int hy = gy - (int)(hm->lift * 46.0f);
    // Steel piston shaft + heavy crimson hammer head
    gfx_fill_rect(fb, sx - 3, hy - 44, 6, 32, gfx_rgb(175, 185, 204));
    uint16_t head_c = hm->slammed ? gfx_rgb(255, 88, 72) : gfx_rgb(212, 46, 54);
    gfx_fill_round_rect(fb, sx - 13, hy - 14, 26, 14, 4, head_c);
    gfx_fill_rect(fb, sx - 11, hy - 12, 22, 3, gfx_rgb(255, 165, 155));
}

static void draw_vacuum(uint16_t *fb, const vacuum_t *vc, int orig_x, int orig_y) {
    int sx = orig_x + (int)lroundf((vc->x - vc->y) * (float)TILE_HW);
    int sy = orig_y + (int)lroundf((vc->x + vc->y) * (float)TILE_HH - vc->z * (float)TILE_ZH);
    // Swirling purple/cyan vortex rings pulling inward
    for (int k = 0; k < 3; k++) {
        float ph = fmodf(1.0f - fmodf(s_anim * 1.6f + (float)k * 0.333f, 1.0f), 1.0f);
        int r = 4 + (int)(ph * 18.0f);
        uint16_t c = (k & 1) ? gfx_rgb(185, 92, 255) : gfx_rgb(90, 232, 255);
        gfx_draw_circle(fb, sx, sy, r, c);
    }
    gfx_fill_circle(fb, sx, sy, 5, gfx_rgb(12, 6, 24));
    gfx_draw_circle(fb, sx, sy, 6, gfx_rgb(220, 150, 255));
}

static void draw_bird(uint16_t *fb, const bird_t *bd, int orig_x, int orig_y) {
    int sx = orig_x + (int)lroundf((bd->x - bd->y) * (float)TILE_HW);
    int sy = orig_y + (int)lroundf((bd->x + bd->y) * (float)TILE_HH - bd->z * (float)TILE_ZH) - 10;
    int flap = (int)(sinf(s_anim * 16.0f + bd->phase) * 7.0f);
    uint16_t c_wing = gfx_rgb(120, 255, 90);
    uint16_t c_body = gfx_rgb(255, 72, 118);
    line_circ(fb, sx - 13, sy - flap, sx, sy, c_wing);
    line_circ(fb, sx - 13, sy - flap + 1, sx, sy + 1, c_wing);
    line_circ(fb, sx + 13, sy - flap, sx, sy, c_wing);
    line_circ(fb, sx + 13, sy - flap + 1, sx, sy + 1, c_wing);
    gfx_fill_circle(fb, sx, sy, 4, c_body);
}

static void draw_wand(uint16_t *fb, const wand_t *w, int orig_x, int orig_y) {
    if (w->collected) return;
    int sx = orig_x + (int)lroundf((w->x - w->y) * (float)TILE_HW);
    int sy = orig_y + (int)lroundf((w->x + w->y) * (float)TILE_HH - w->z * (float)TILE_ZH)
             - 16 - (int)(sinf(s_anim * 5.0f) * 5.0f);
    uint16_t c_star = w->mischievous ? gfx_rgb(255, 115, 210) : gfx_rgb(255, 236, 92);
    line_circ(fb, sx - 6, sy + 8, sx + 4, sy - 4, gfx_rgb(235, 225, 200));
    gfx_fill_circle(fb, sx + 4, sy - 4, 5, c_star);
    gfx_draw_circle(fb, sx + 4, sy - 4, 9 + ((int)(s_anim * 8.0f) & 1), gfx_rgb(255, 255, 210));
}

static void draw_foreground_occluders(uint16_t *fb, float ex, float ey, float ez,
                                      int orig_x, int orig_y, const course_theme_t *th) {
    int eix = (int)floorf(ex), eiy = (int)floorf(ey);
    for (int dy = 0; dy <= 2; dy++) {
        for (int dx = 0; dx <= 2; dx++) {
            if ((dx == 0 && dy == 0) || dx + dy > 3) continue;
            int tx = eix + dx, ty = eiy + dy;
            if (tx < 0 || tx >= GRID_W || ty < 0 || ty >= GRID_H) continue;
            const tile_t *t = &s_grid[ty][tx];
            if (t->type == TILE_VOID) continue;
            if ((float)t->h > ez + 0.35f) draw_tile(fb, tx, ty, orig_x, orig_y, th);
        }
    }
}

static void draw_goal_arrow(uint16_t *fb, int orig_x, int orig_y) {
    int gx = orig_x + (int)lroundf((s_goal_x - s_goal_y) * (float)TILE_HW);
    int gy = orig_y + (int)lroundf((s_goal_x + s_goal_y) * (float)TILE_HH - 1.0f * (float)TILE_ZH);
    float dx = (float)(gx - LCD_CX), dy = (float)(gy - LCD_CY);
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist < 195.0f) return;
    float nx = dx / dist, ny = dy / dist;
    float pulse = 204.0f + sinf(s_anim * 7.0f) * 3.5f;
    int cx = LCD_CX + (int)(nx * pulse), cy = LCD_CY + (int)(ny * pulse);
    gfx_fill_circle(fb, cx, cy, 11, gfx_rgb(10, 16, 26));
    int tip_x = cx + (int)(nx * 8.0f), tip_y = cy + (int)(ny * 8.0f);
    int bx = cx - (int)(nx * 5.0f), by = cy - (int)(ny * 5.0f);
    int px = (int)(-ny * 6.0f), py = (int)(nx * 6.0f);
    fill_quad(fb, tip_x, tip_y, bx - px, by - py, bx, by, bx + px, by + py, gfx_rgb(90, 255, 160));
}

static void madness_render(uint16_t *fb) {
    init_luts();
    gfx_clear(fb, 0);

    const course_theme_t *th = &kThemes[s_course];
    int shake_x = s_shake > 0.2f ? (int)(sinf(s_anim * 65.0f) * s_shake) : 0;
    int shake_y = s_shake > 0.2f ? (int)(cosf(s_anim * 78.0f) * s_shake) : 0;
    int orig_x = LCD_CX - (int)lroundf((s_cam_x - s_cam_y) * (float)TILE_HW) + shake_x;
    int orig_y = LCD_CY - (int)lroundf((s_cam_x + s_cam_y) * (float)TILE_HH - s_cam_z * (float)TILE_ZH) + shake_y;

    // Drifting parallax starfield
    int star_ox = (orig_x / 6) % LCD_W, star_oy = (orig_y / 6) % LCD_H;
    for (int i = 0; i < NUM_STARS; i++) {
        int sx = (s_stars[i].x + star_ox + LCD_W * 4) % LCD_W;
        int sy = (s_stars[i].y + star_oy + LCD_H * 4) % LCD_H;
        if (sx >= s_circ_x0[sy] && sx < s_circ_x1[sy]) fb[sy * LCD_W + sx] = s_stars[i].c;
    }

    // Back-to-front isometric heightmap tile pass
    for (int iy = 0; iy < GRID_H; iy++) {
        for (int ix = 0; ix < GRID_W; ix++) draw_tile(fb, ix, iy, orig_x, orig_y, th);
    }

    // Floor-level Vacuum Hoovers
    for (int i = 0; i < s_n_vacuums; i++) draw_vacuum(fb, &s_vacuums[i], orig_x, orig_y);

    // Dynamic ground shadows
    for (int i = 0; i < s_n_steelies; i++) {
        if (s_steelies[i].knocked_off) continue;
        int shx = orig_x + (int)lroundf((s_steelies[i].x - s_steelies[i].y) * (float)TILE_HW);
        int shy = orig_y + (int)lroundf((s_steelies[i].x + s_steelies[i].y) * (float)TILE_HH - s_steelies[i].z * (float)TILE_ZH);
        draw_shadow_ellipse(fb, shx, shy, 11, 5);
    }
    if (s_state != STATE_SHATTER) {
        float gh = query_terrain(s_mx, s_my, NULL, NULL, NULL);
        if (gh > 0.0f) {
            float alt = fmaxf(0.0f, s_mz - gh);
            int sh_rx = (int)fmaxf(4.0f, 12.0f - alt * 2.0f);
            int shx = orig_x + (int)lroundf((s_mx - s_my) * (float)TILE_HW);
            int shy = orig_y + (int)lroundf((s_mx + s_my) * (float)TILE_HH - gh * (float)TILE_ZH);
            draw_shadow_ellipse(fb, shx, shy, sh_rx, sh_rx / 2 > 2 ? sh_rx / 2 : 2);
        }
    }

    // Depth-sorted entities (Player, Steelies, Bumpers, Munchers, Hammers)
    typedef struct { int kind, idx; float depth; } ent_ref_t;
    ent_ref_t ents[1 + MAX_STEELIES + MAX_BUMPERS + MAX_MUNCHERS + MAX_HAMMERS];
    int n_ents = 0;
    if (s_state != STATE_SHATTER) {
        ents[n_ents++] = (ent_ref_t){0, 0, s_mx + s_my};
    }
    for (int i = 0; i < s_n_steelies; i++) {
        if (s_steelies[i].z > -3.0f) ents[n_ents++] = (ent_ref_t){1, i, s_steelies[i].x + s_steelies[i].y};
    }
    for (int i = 0; i < s_n_bumpers; i++) {
        ents[n_ents++] = (ent_ref_t){2, i, s_bumpers[i].x + s_bumpers[i].y};
    }
    for (int i = 0; i < s_n_munchers; i++) {
        ents[n_ents++] = (ent_ref_t){3, i, s_munchers[i].x + s_munchers[i].y};
    }
    for (int i = 0; i < s_n_hammers; i++) {
        ents[n_ents++] = (ent_ref_t){4, i, s_hammers[i].x + s_hammers[i].y};
    }
    for (int i = 1; i < n_ents; i++) {
        ent_ref_t key = ents[i];
        int j = i - 1;
        while (j >= 0 && ents[j].depth > key.depth) { ents[j + 1] = ents[j]; j--; }
        ents[j + 1] = key;
    }

    for (int i = 0; i < n_ents; i++) {
        int k = ents[i].kind, idx = ents[i].idx;
        if (k == 0) {
            int r = MARBLE_SR;
            if (s_state == STATE_FALLING) r = (int)((float)MARBLE_SR * fmaxf(0.25f, 1.0f - s_state_t * 1.15f));
            if (r >= 3) {
                int sx = orig_x + (int)lroundf((s_mx - s_my) * (float)TILE_HW);
                int sy = orig_y + (int)lroundf((s_mx + s_my) * (float)TILE_HH - s_mz * (float)TILE_ZH) - r + 2;
                gfx_draw_sphere(fb, sx, sy, r, 58, 178, 255);
                draw_foreground_occluders(fb, s_mx, s_my, s_mz, orig_x, orig_y, th);
            }
        } else if (k == 1) {
            const steelie_t *st = &s_steelies[idx];
            int sx = orig_x + (int)lroundf((st->x - st->y) * (float)TILE_HW);
            int sy = orig_y + (int)lroundf((st->x + st->y) * (float)TILE_HH - st->z * (float)TILE_ZH) - STEELIE_SR + 2;
            gfx_draw_sphere(fb, sx, sy, STEELIE_SR,
                            (uint8_t)(48 + st->hit_flash * 190),
                            (uint8_t)(52 + st->hit_flash * 40),
                            (uint8_t)(66 + st->hit_flash * 30));
            draw_foreground_occluders(fb, st->x, st->y, st->z, orig_x, orig_y, th);
        } else if (k == 2) {
            draw_bumper_block(fb, &s_bumpers[idx], orig_x, orig_y);
            draw_foreground_occluders(fb, s_bumpers[idx].x, s_bumpers[idx].y, s_bumpers[idx].z, orig_x, orig_y, th);
        } else if (k == 3) {
            draw_muncher(fb, &s_munchers[idx], orig_x, orig_y);
        } else if (k == 4) {
            draw_hammer(fb, &s_hammers[idx], orig_x, orig_y);
        }
    }

    // Overhead Sweeping Acid Birds & Magic Wands
    for (int i = 0; i < s_n_birds; i++) draw_bird(fb, &s_birds[i], orig_x, orig_y);
    for (int i = 0; i < s_n_wands; i++) draw_wand(fb, &s_wands[i], orig_x, orig_y);

    // 3D Shatter Shards
    for (int i = 0; i < s_n_shards; i++) {
        if (s_shards[i].life <= 0.0f) continue;
        int sx = orig_x + (int)lroundf((s_shards[i].x - s_shards[i].y) * (float)TILE_HW);
        int sy = orig_y + (int)lroundf((s_shards[i].x + s_shards[i].y) * (float)TILE_HH - s_shards[i].z * (float)TILE_ZH);
        gfx_fill_circle(fb, sx, sy, s_shards[i].life > 0.35f ? 3 : 2, s_shards[i].color);
    }

    if (s_state == STATE_PLAY) draw_goal_arrow(fb, orig_x, orig_y);

    // Compact Top-of-Circle Arcade HUD
    gfx_fill_round_rect(fb, LCD_CX - 104, 16, 208, 58, 16, gfx_rgb(10, 14, 24));
    gfx_text_centered(fb, LCD_CX, 22, th->hud_label, 1, gfx_rgb(120, 220, 255));
    char buf[32];
    uint16_t clk_col = (s_time_left <= 10.0f && ((int)(s_anim * 6.0f) & 1))
                           ? gfx_rgb(255, 72, 72) : gfx_rgb(255, 224, 76);
    snprintf(buf, sizeof(buf), "%.1FS", s_time_left);
    gfx_text_centered(fb, LCD_CX, 35, buf, 2, clk_col);
    snprintf(buf, sizeof(buf), "PTS %05d", s_score);
    gfx_text_centered(fb, LCD_CX, 57, buf, 1, gfx_rgb(190, 215, 240));

    if (s_banner_t > 0.0f && s_state == STATE_PLAY) {
        gfx_fill_round_rect(fb, LCD_CX - 86, 82, 172, 24, 10, gfx_rgb(18, 22, 34));
        gfx_text_centered(fb, LCD_CX, 90, s_banner_txt, 1, s_banner_col);
    }

    // State Banners
    if (s_state == STATE_READY) {
        gfx_fill_round_rect(fb, LCD_CX - 142, LCD_CY - 44, 284, 88, 18, gfx_rgb(10, 18, 32));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 30, th->title, 2, gfx_rgb(105, 245, 235));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 4, th->hint, 1, gfx_rgb(255, 200, 110));
        gfx_text_centered(fb, LCD_CX, LCD_CY + 14, "GET READY!", 2, gfx_rgb(255, 232, 90));
    } else if (s_state == STATE_COURSE_CLEAR) {
        gfx_fill_round_rect(fb, LCD_CX - 136, LCD_CY - 48, 272, 96, 18, gfx_rgb(10, 38, 26));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 32, "COURSE CLEAR!", 2, gfx_rgb(90, 255, 165));
        snprintf(buf, sizeof(buf), "BONUS +%d", s_last_bonus);
        gfx_text_centered(fb, LCD_CX, LCD_CY - 2, buf, 2, gfx_rgb(255, 234, 96));
        snprintf(buf, sizeof(buf), "SCORE %05d", s_score);
        gfx_text_centered(fb, LCD_CX, LCD_CY + 24, buf, 1, gfx_rgb(210, 245, 225));
    } else if (s_state == STATE_GRAND_WIN) {
        gfx_fill_round_rect(fb, LCD_CX - 148, LCD_CY - 54, 296, 108, 18, gfx_rgb(24, 18, 48));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 38, "MADNESS MASTER!", 2, gfx_rgb(255, 224, 72));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 14, "ALL 6 RACES CLEARED!", 1, gfx_rgb(150, 250, 180));
        snprintf(buf, sizeof(buf), "FINAL %05d", s_score);
        gfx_text_centered(fb, LCD_CX, LCD_CY + 4, buf, 2, gfx_rgb(110, 248, 255));
        gfx_text_centered(fb, LCD_CX, LCD_CY + 30, "TAP TO PLAY AGAIN", 1, gfx_rgb(205, 195, 240));
    } else if (s_state == STATE_TIME_UP) {
        gfx_fill_round_rect(fb, LCD_CX - 124, LCD_CY - 44, 248, 88, 18, gfx_rgb(44, 12, 18));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 28, "TIME UP!", 3, gfx_rgb(255, 86, 92));
        snprintf(buf, sizeof(buf), "SCORE %05d", s_score);
        gfx_text_centered(fb, LCD_CX, LCD_CY + 14, buf, 2, gfx_rgb(255, 215, 215));
    }
}

#ifdef MADNESS_HOST_TEST
void madness_test_set_course(int idx, float anim_t, float cam_x, float cam_y) {
    init_luts();
    load_course(idx, false, 0.0f);
    s_state = STATE_PLAY;
    s_anim = anim_t;
    update_hazards(0.016f);
    if (cam_x > 0.0f && cam_y > 0.0f) {
        s_mx = cam_x; s_my = cam_y;
        float gz = query_terrain(s_mx, s_my, NULL, NULL, NULL);
        if (gz > 0.0f) s_mz = gz;
        s_cam_x = s_mx; s_cam_y = s_my; s_cam_z = s_mz;
    }
}
bool madness_test_verify_catapult(int course_idx, float cx, float cy) {
    load_course(course_idx, false, 0.0f);
    s_state = STATE_PLAY;
    s_mx = cx; s_my = cy;
    s_mz = query_terrain(cx, cy, NULL, NULL, NULL);
    s_grounded = true;
    board_input_t in = {0}; audio_analysis_t aud = {0};
    bool left_ground = false, landed = false;
    for (int f = 0; f < 120; f++) {
        madness_update(&in, &aud, 1.0f / 60.0f, false, false);
        if (s_state == STATE_FALLING || s_state == STATE_SHATTER) return false;
        if (!s_grounded) left_ground = true;
        if (left_ground && s_grounded) { landed = true; break; }
    }
    return left_ground && landed;
}
bool madness_test_verify_bfs_path(int course_idx) {
    load_course(course_idx, false, 0.0f);
    s_anim = 0.0f; // All vanishing tiles solid at t=0
    bool vis[GRID_H][GRID_W] = {{0}};
    int qx[GRID_W * GRID_H], qy[GRID_W * GRID_H], qh = 0, qt = 0;
    int sx = (int)floorf(s_mx), sy = (int)floorf(s_my);
    if (s_grid[sy][sx].type == TILE_VOID) return false;
    vis[sy][sx] = true; qx[qt] = sx; qy[qt] = sy; qt++;
    while (qh < qt) {
        int x = qx[qh], y = qy[qh]; qh++;
        tile_type_t tt = (tile_type_t)s_grid[y][x].type;
        if (tt == TILE_GOAL) return true;
        // Catapult jump edge (+5..+6 tiles across chasm!)
        if (tt == TILE_CATAPULT_E) {
            for (int jump = 4; jump <= 7; jump++) {
                int nx = x + jump, ny = y;
                if (nx < GRID_W && s_grid[ny][nx].type != TILE_VOID && !vis[ny][nx]) {
                    vis[ny][nx] = true; qx[qt] = nx; qy[qt] = ny; qt++;
                }
            }
        }
        if (tt == TILE_CATAPULT_S) {
            for (int jump = 4; jump <= 7; jump++) {
                int nx = x, ny = y + jump;
                if (ny < GRID_H && s_grid[ny][nx].type != TILE_VOID && !vis[ny][nx]) {
                    vis[ny][nx] = true; qx[qt] = nx; qy[qt] = ny; qt++;
                }
            }
        }
        static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
        for (int d = 0; d < 4; d++) {
            int nx = x + dx[d], ny = y + dy[d];
            if (nx < 0 || nx >= GRID_W || ny < 0 || ny >= GRID_H || vis[ny][nx]) continue;
            tile_type_t nt = (tile_type_t)s_grid[ny][nx].type;
            if (nt == TILE_VOID || nt == TILE_ACID) continue;
            // Can step across flat, slopes, or drop down 1 terrace!
            int dh = (int)s_grid[ny][nx].h - (int)s_grid[y][x].h;
            if (dh <= 1) {
                vis[ny][nx] = true; qx[qt] = nx; qy[qt] = ny; qt++;
            }
        }
    }
    return false;
}
#endif

const playground_app_t app_madness = {
    .name = "MARBLE MADNESS",
    .subtitle = "6 RACES + 2X TAP NEXT",
    .mute_sfx = false,
    .init = madness_init,
    .enter = madness_enter,
    .update = madness_update,
    .render = madness_render,
};
