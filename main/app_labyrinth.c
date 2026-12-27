#include "apps.h"
#include "gfx.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"

// 60 FPS Classic Vintage BRIO Wooden Marble Labyrinth
// Pre-baked oak woodgrain + bevelled walnut walls + drilled holes + brass cup in PSRAM,
// with double-buffered dirty-rect rendering (~60x60 px, ~0.3 ms SPI push -> locked 60.0 FPS).

#define BALL_R      14
#define BALL_RF     14.0f
#define SP_SZ       (2 * BALL_R + 1)
#define SHAD_R      15
#define SHAD_SZ     (2 * SHAD_R + 1)
#define COURSE_R    212.0f
#define WALL_HW     6.5f
#define CUP_R       20.0f
#define FB_SENTINEL 0x5A5Au

typedef struct { float x0, y0, x1, y1; } wall_t;
typedef struct { float x, y, r; } hole_t;
typedef struct { float x, y; } pt_t;

typedef struct {
    const char *tag;
    const char *title;
    float sx, sy;
    float gx, gy;
    int n_walls;
    wall_t walls[14];
    int n_holes;
    hole_t holes[9];
    int n_path;
    pt_t path[14];
} brio_level_t;

static const brio_level_t kLevels[] = {
    // Course 1: Classic warm-up BRIO S-bend
    {
        .tag = "NO.1",
        .title = "OAK LANE",
        .sx = -125, .sy = -100,
        .gx =  125, .gy =  100,
        .n_walls = 2,
        .walls = {
            {-186, -35,   72, -35},
            { -72,  38,  186,  38},
        },
        .n_holes = 4,
        .holes = {
            { -10, -138, 16},
            { 162,  -62, 16},
            {-162,   62, 16},
            {  10,  138, 16},
        },
        .n_path = 6,
        .path = {
            {-125, -100}, {108, -100}, {108, 2}, {-108, 2}, {-108, 100}, {125, 100},
        },
    },
    // Course 2: Twin wooden bridges between drilled holes
    {
        .tag = "NO.2",
        .title = "TWIN BRIDGES",
        .sx = 0, .sy = -162,
        .gx = 0, .gy =  162,
        .n_walls = 5,
        .walls = {
            {-186, -75, -48, -75},
            {  48, -75, 186, -75},
            { -92,   0,  92,   0},
            {-186,  75, -48,  75},
            {  48,  75, 186,  75},
        },
        .n_holes = 6,
        .holes = {
            { -84, -122, 16},
            {  84, -122, 16},
            {-164,  -36, 16},
            { 164,   36, 16},
            { -84,  122, 16},
            {  84,  122, 16},
        },
        .n_path = 6,
        .path = {
            {0, -162}, {0, -40}, {-128, -40}, {-128, 40}, {0, 40}, {0, 162},
        },
    },
    // Course 3: Vertical switchback hairpins
    {
        .tag = "NO.3",
        .title = "HAIRPIN RIDGE",
        .sx = -152, .sy = -58,
        .gx =  152, .gy =  58,
        .n_walls = 3,
        .walls = {
            {-86, -186, -86,  82},
            {  0,  -95,   0, 195},
            { 86, -186,  86,  82},
        },
        .n_holes = 6,
        .holes = {
            {-146,  126, 16},
            { -43, -148, 15},
            {  43, -148, 15},
            { 146,  126, 16},
            { -43,  148, 15},
            {  43,  148, 15},
        },
        .n_path = 8,
        .path = {
            {-152, -58}, {-132, 96}, {-43, 108}, {-43, -114},
            {  43, -114}, { 43, 108}, {132, 96}, {152, 58},
        },
    },
    // Course 4: Four-quadrant guarded crossing
    {
        .tag = "NO.4",
        .title = "THE CROSSING",
        .sx = -145, .sy = -105,
        .gx =  138, .gy = -112,
        .n_walls = 5,
        .walls = {
            {   0, -194,   0, 112},
            {-194,  -35, -78, -35},
            {-125,   42,   0,  42},
            {   0,   35, 118,  35},
            {  78,  -48, 194, -48},
        },
        .n_holes = 7,
        .holes = {
            { -52, -144, 16},
            {-168,   92, 16},
            { -55,  154, 16},
            {  55,  154, 16},
            { 166,   92, 16},
            { 164,  -10, 15},
            {  52, -144, 16},
        },
        .n_path = 13,
        .path = {
            {-145, -105}, {-39, -90}, {-39, 4}, {-146, 4},
            {-146, 52}, {-118, 118}, {0, 148}, {118, 118},
            {142, 42}, {134, -4}, {39, -4}, {39, -112}, {138, -112},
        },
    },
    // Course 5: Classic octagonal wooden spiral to center brass cup
    {
        .tag = "NO.5",
        .title = "SPIRAL VAULT",
        .sx = 0, .sy = -172,
        .gx = 0, .gy =    0,
        .n_walls = 12,
        .walls = {
            // Outer octagonal ring (R1 = 128, opening at top-left)
            { -53, -128,   53, -128},
            {  53, -128,  128,  -53},
            { 128,  -53,  128,   53},
            { 128,   53,   53,  128},
            {  53,  128,  -53,  128},
            { -53,  128, -128,   53},
            {-128,   53, -128,  -53},
            // Inner octagonal ring (R2 = 60, opening on left into center cup)
            { -25,  -60,   25,  -60},
            {  25,  -60,   60,  -25},
            {  60,  -25,   60,   25},
            {  60,   25,   25,   60},
            {  25,   60,  -25,   60},
        },
        .n_holes = 6,
        .holes = {
            { 102, -162, 14},
            { 192,    0, 14},
            {   0,  192, 14},
            {-192,    0, 14},
            {-154, -118, 15},
            { -88,  -22, 14},
        },
        .n_path = 13,
        .path = {
            {0, -172}, {136, -102}, {160, 0}, {132, 122},
            {0, 158}, {-132, 122}, {-158, -15}, {-94, -94},
            {0, -94}, {94, 0}, {0, 94}, {-52, 42}, {0, 0},
        },
    },
    // Course 6: Grand Master winding gauntlet
    {
        .tag = "NO.6",
        .title = "GRAND MASTER",
        .sx = -148, .sy = -102,
        .gx =  142, .gy =  108,
        .n_walls = 6,
        .walls = {
            {-186,  -38,  -42,  -38},
            { -42,  -38,  -42, -115},
            {  38, -198,   38,   42},
            {-118,   42,   38,   42},
            {-118,   42, -118,  112},
            {  38,  118,  176,   28},
        },
        .n_holes = 7,
        .holes = {
            {-105, -148, 15},
            {-168,  -12, 14},
            {-184,   62, 14},
            { -62,  162, 15},
            {   8,  180, 14},
            {  88,  158, 14},
            { 176,   70, 14},
        },
        .n_path = 10,
        .path = {
            {-148, -102}, {-42, -158}, {-2, -150}, {-2, 2},
            {-154, 18}, {-154, 138}, {-60, 132}, {38, 148}, {108, 124}, {142, 108},
        },
    },
};

#define NUM_LEVELS ((int)(sizeof(kLevels) / sizeof(kLevels[0])))

typedef enum { LAB_PLAY, LAB_FALLING, LAB_WIN } lab_state_t;

typedef struct {
    uint16_t *ptr;
    bool valid;
    bool has_prev;
    int prev_x0, prev_y0, prev_x1, prev_y1;
} fb_track_t;

static uint16_t *s_bg = NULL;
static uint16_t s_ball_rgb[SP_SZ * SP_SZ];
static uint8_t  s_ball_a[SP_SZ * SP_SZ];
static uint8_t  s_shad_a[SHAD_SZ * SHAD_SZ];

static fb_track_t s_fbt[2];
static bool s_panel_has_prev = false;
static int  s_panel_x0, s_panel_y0, s_panel_x1, s_panel_y1;
static bool s_dirty_full = true;
static int  s_dirty_x, s_dirty_y, s_dirty_w, s_dirty_h;
static uint32_t s_render_seq = 0;
static uint32_t s_dirty_queried_seq = 0;

static int s_lvl = 0;
static lab_state_t s_state = LAB_PLAY;
static float s_bx, s_by, s_bvx, s_bvy;
static float s_state_t = 0.0f;
static float s_hole_x, s_hole_y, s_hole_r;
static float s_timer = 0.0f;
static float s_anim = 0.0f;
static float s_sfx_cd = 0.0f;
static float s_tilt_x = 0.0f, s_tilt_y = 0.0f;

static inline uint8_t clamp_u8(int v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

static inline float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline uint32_t hash2d(int x, int y) {
    uint32_t h = (uint32_t)(x * 374761393 + y * 668265263);
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static void invalidate_fbs(void) {
    s_fbt[0].valid = false;
    s_fbt[0].has_prev = false;
    s_fbt[1].valid = false;
    s_fbt[1].has_prev = false;
    s_panel_has_prev = false;
    s_dirty_full = true;
}

static fb_track_t *track_for_fb(uint16_t *fb) {
    for (int i = 0; i < 2; i++) {
        if (s_fbt[i].ptr == fb) return &s_fbt[i];
    }
    for (int i = 0; i < 2; i++) {
        if (s_fbt[i].ptr == NULL) {
            s_fbt[i].ptr = fb;
            s_fbt[i].valid = false;
            s_fbt[i].has_prev = false;
            return &s_fbt[i];
        }
    }
    s_fbt[0].ptr = fb;
    s_fbt[0].valid = false;
    s_fbt[0].has_prev = false;
    return &s_fbt[0];
}

// ------------------------------------------------------------------ Pre-baked Steel Ball & Shadow
static void bake_steel_ball(void) {
    const float inv_r = 1.0f / BALL_RF;
    for (int dy = -BALL_R; dy <= BALL_R; dy++) {
        for (int dx = -BALL_R; dx <= BALL_R; dx++) {
            const int idx = (dy + BALL_R) * SP_SZ + (dx + BALL_R);
            const float dist = sqrtf((float)(dx * dx + dy * dy));
            if (dist > BALL_RF + 0.55f) {
                s_ball_a[idx] = 0;
                s_ball_rgb[idx] = 0;
                continue;
            }
            float cov = clampf((BALL_RF + 0.55f - dist) / 1.1f, 0.0f, 1.0f);
            s_ball_a[idx] = (uint8_t)(cov * 255.0f);

            float nx = clampf(dx * inv_r, -1.0f, 1.0f);
            float ny = clampf(dy * inv_r, -1.0f, 1.0f);
            float n2 = nx * nx + ny * ny;
            if (n2 > 0.995f) {
                float s = sqrtf(0.995f / n2);
                nx *= s;
                ny *= s;
                n2 = 0.995f;
            }
            float nz = sqrtf(1.0f - n2);

            // Chrome reflection vector for overhead view (0, 0, 1)
            float ry = 2.0f * nz * ny;
            float rx = 2.0f * nz * nx;

            float r, g, b;
            if (ry < -0.06f) {
                // Upper studio skylight chrome reflection
                float u = clampf((-ry - 0.06f) / 0.85f, 0.0f, 1.0f);
                r = 148.0f + u * 96.0f;
                g = 156.0f + u * 94.0f;
                b = 172.0f + u * 83.0f;
            } else if (ry < 0.16f) {
                // Crisp dark metallic horizon band (classic chrome signature!)
                float u = (ry + 0.06f) / 0.22f;
                float dip = sinf(u * 3.1415926f);
                r = 128.0f - dip * 72.0f + u * 35.0f;
                g = 126.0f - dip * 72.0f + u * 22.0f;
                b = 132.0f - dip * 76.0f - u * 18.0f;
            } else {
                // Lower hemisphere: warm honey-oak wood bounce reflection!
                float u = clampf((ry - 0.16f) / 0.78f, 0.0f, 1.0f);
                r = 148.0f + u * 72.0f;
                g = 114.0f + u * 54.0f;
                b =  76.0f + u * 30.0f;
            }

            // Subtle directional shading + dark chrome Fresnel edge contact
            float key = clampf(-0.36f * nx - 0.42f * ny + 0.83f * nz, 0.0f, 1.0f);
            float fresnel = 0.58f + 0.42f * nz;
            r = r * (0.76f + 0.28f * key) * fresnel;
            g = g * (0.76f + 0.28f * key) * fresnel;
            b = b * (0.76f + 0.28f * key) * fresnel;

            // Sharp top-left overhead specular pinpoint
            float sx = nx + 0.36f;
            float sy = ny + 0.40f;
            float s2 = sx * sx + sy * sy;
            if (s2 < 0.13f) {
                float sp = 1.0f - s2 / 0.13f;
                sp = sp * sp * sp;
                r += 255.0f * sp;
                g += 255.0f * sp;
                b += 255.0f * sp;
            }
            // Subtle warm secondary glint on bottom-right rim
            float bx2 = (nx - 0.46f) * (nx - 0.46f) + (ny - 0.46f) * (ny - 0.46f);
            if (bx2 < 0.14f) {
                float bp = (1.0f - bx2 / 0.14f);
                bp = bp * bp * 0.42f;
                r += 235.0f * bp;
                g += 192.0f * bp;
                b += 126.0f * bp;
            }

            // Slight left-right studio roll-off
            float side = 1.0f - 0.08f * rx * rx;
            s_ball_rgb[idx] = gfx_rgb(clamp_u8((int)(r * side)),
                                      clamp_u8((int)(g * side)),
                                      clamp_u8((int)(b * side)));
        }
    }

    // Soft radial drop shadow alpha table
    for (int dy = -SHAD_R; dy <= SHAD_R; dy++) {
        for (int dx = -SHAD_R; dx <= SHAD_R; dx++) {
            float d = sqrtf((float)(dx * dx + dy * dy)) / (float)SHAD_R;
            uint8_t a = 0;
            if (d < 1.0f) {
                float w = 1.0f - d * d;
                a = (uint8_t)(w * w * 138.0f);
            }
            s_shad_a[(dy + SHAD_R) * SHAD_SZ + (dx + SHAD_R)] = a;
        }
    }
}

// ------------------------------------------------------------------ Procedural BRIO Board Baking
static void blend_px(uint16_t *buf, int x, int y, uint16_t col, uint8_t alpha) {
    if ((unsigned)x >= LCD_W || (unsigned)y >= LCD_H || alpha == 0) return;
    int idx = y * LCD_W + x;
    buf[idx] = gfx_blend(buf[idx], col, alpha);
}

static void draw_painted_segment(uint16_t *buf, float x0, float y0, float x1, float y1) {
    float vx = x1 - x0, vy = y1 - y0;
    float len = sqrtf(vx * vx + vy * vy);
    if (len < 1.0f) return;
    int minx = (int)fminf(x0, x1) - 6;
    int maxx = (int)fmaxf(x0, x1) + 6;
    int miny = (int)fminf(y0, y1) - 6;
    int maxy = (int)fmaxf(y0, y1) + 6;
    if (minx < 0) minx = 0;
    if (maxx >= LCD_W) maxx = LCD_W - 1;
    if (miny < 0) miny = 0;
    if (maxy >= LCD_H) maxy = LCD_H - 1;

    const float len2 = len * len;
    const uint16_t cream = gfx_rgb(244, 232, 202);
    const uint16_t ink   = gfx_rgb(56, 38, 24);

    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            float wx = (float)x - x0, wy = (float)y - y0;
            float t = clampf((wx * vx + wy * vy) / len2, 0.0f, 1.0f);
            float dx = wx - t * vx, dy = wy - t * vy;
            float d = sqrtf(dx * dx + dy * dy);
            if (d <= 4.4f) {
                float along = t * len;
                if (d <= 1.35f) {
                    // Classic dark painted center dashes
                    int dash = ((int)(along / 7.5f)) & 1;
                    if (dash == 0) {
                        blend_px(buf, x, y, ink, 150);
                    } else {
                        blend_px(buf, x, y, cream, 125);
                    }
                } else {
                    // Warm vintage cream track stripe
                    uint8_t a = (uint8_t)(clampf((4.4f - d) / 1.6f, 0.0f, 1.0f) * 110.0f);
                    blend_px(buf, x, y, cream, a);
                }
            }
        }
    }
}

static void draw_painted_chevron(uint16_t *buf, float cx, float cy, float dx, float dy) {
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) return;
    float ux = dx / len, uy = dy / len;
    float px = -uy, py = ux;
    // Two angled arms pointing along (ux, uy)
    float tip_x = cx + ux * 6.0f, tip_y = cy + uy * 6.0f;
    float l_x = cx - ux * 4.0f + px * 8.0f, l_y = cy - uy * 4.0f + py * 8.0f;
    float r_x = cx - ux * 4.0f - px * 8.0f, r_y = cy - uy * 4.0f - py * 8.0f;
    const uint16_t ink = gfx_rgb(66, 44, 28);
    for (int s = 0; s <= 16; s++) {
        float t = (float)s / 16.0f;
        int ax = (int)(l_x + (tip_x - l_x) * t);
        int ay = (int)(l_y + (tip_y - l_y) * t);
        int bx = (int)(r_x + (tip_x - r_x) * t);
        int by = (int)(r_y + (tip_y - r_y) * t);
        for (int oy = -1; oy <= 1; oy++) {
            for (int ox = -1; ox <= 1; ox++) {
                blend_px(buf, ax + ox, ay + oy, ink, 125);
                blend_px(buf, bx + ox, by + oy, ink, 125);
            }
        }
    }
}

static void draw_wall_pass(uint16_t *buf, const wall_t *w, int pass) {
    const float x0 = LCD_CX + w->x0, y0 = LCD_CY + w->y0;
    const float x1 = LCD_CX + w->x1, y1 = LCD_CY + w->y1;
    const float ox = (pass == 0) ? 4.5f : 0.0f;
    const float oy = (pass == 0) ? 5.5f : 0.0f;
    const float pad = (pass == 0) ? (WALL_HW + 3.0f) : (WALL_HW + 1.5f);

    int minx = (int)fminf(x0, x1) - (int)pad + (int)ox;
    int maxx = (int)fmaxf(x0, x1) + (int)pad + (int)ox;
    int miny = (int)fminf(y0, y1) - (int)pad + (int)oy;
    int maxy = (int)fmaxf(y0, y1) + (int)pad + (int)oy;
    if (minx < 0) minx = 0;
    if (maxx >= LCD_W) maxx = LCD_W - 1;
    if (miny < 0) miny = 0;
    if (maxy >= LCD_H) maxy = LCD_H - 1;

    const float vx = x1 - x0, vy = y1 - y0;
    const float len2 = vx * vx + vy * vy;
    const float len = sqrtf(fmaxf(1.0f, len2));
    const uint16_t shad_c = gfx_rgb(24, 14, 7);

    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            // Keep inside outer circular rim
            float cdx = (float)(x - LCD_CX), cdy = (float)(y - LCD_CY);
            if (cdx * cdx + cdy * cdy > (COURSE_R + 2.0f) * (COURSE_R + 2.0f)) continue;

            float wx = (float)x - (x0 + ox), wy = (float)y - (y0 + oy);
            float t = (len2 > 0.5f) ? clampf((wx * vx + wy * vy) / len2, 0.0f, 1.0f) : 0.0f;
            float dx = wx - t * vx, dy = wy - t * vy;
            float d = sqrtf(dx * dx + dy * dy);

            if (pass == 0) {
                // Soft cast drop shadow onto the oak board
                if (d < WALL_HW + 2.6f) {
                    float f = clampf((WALL_HW + 2.6f - d) / 4.2f, 0.0f, 1.0f);
                    blend_px(buf, x, y, shad_c, (uint8_t)(f * 112.0f));
                }
            } else if (pass == 1) {
                // Bevelled mahogany / walnut wooden strip
                if (d <= WALL_HW + 0.6f) {
                    float cov = clampf((WALL_HW + 0.6f - d) / 1.1f, 0.0f, 1.0f);
                    float along = t * len;
                    float grain = sinf(along * 0.14f + d * 0.9f) * 8.0f + sinf(along * 0.43f) * 3.5f;

                    // Directional bevel lighting from top-left (-0.707, -0.707)
                    float bevel = 0.0f;
                    if (d > WALL_HW - 2.6f && d > 0.01f) {
                        float nx = dx / d, ny = dy / d;
                        bevel = (-nx * 0.707f - ny * 0.707f);
                    }

                    int r, g, b;
                    if (d > WALL_HW - 2.2f) {
                        // Outer chamfered wooden bevel
                        r = (int)(112.0f + bevel * 58.0f + grain * 0.7f);
                        g = (int)( 62.0f + bevel * 40.0f + grain * 0.5f);
                        b = (int)( 30.0f + bevel * 24.0f + grain * 0.3f);
                    } else {
                        // Satin walnut top crown
                        float crown = (1.0f - d / (WALL_HW - 2.2f)) * 12.0f;
                        r = (int)(136.0f + crown + grain);
                        g = (int)( 78.0f + crown * 0.75f + grain * 0.65f);
                        b = (int)( 39.0f + crown * 0.45f + grain * 0.35f);
                    }
                    uint16_t wc = gfx_rgb(clamp_u8(r), clamp_u8(g), clamp_u8(b));
                    if (cov >= 0.98f) {
                        buf[y * LCD_W + x] = wc;
                    } else {
                        blend_px(buf, x, y, wc, (uint8_t)(cov * 255.0f));
                    }
                }
            }
        }
    }
}

static void bake_level_bg(void) {
    if (!s_bg) return;
    const brio_level_t *L = &kLevels[s_lvl];

    // Two organic knot centers per level so every board has unique natural woodgrain
    const float k1x = -88.0f + (float)((s_lvl * 53) % 130);
    const float k1y = -95.0f + (float)((s_lvl * 71) % 150);
    const float k2x =  65.0f - (float)((s_lvl * 41) % 110);
    const float k2y =  75.0f - (float)((s_lvl * 37) % 130);
    const float phase = (float)s_lvl * 1.15f;

    // 1. Procedural honey-oak / birch playing field + turned walnut circular outer frame
    for (int y = 0; y < LCD_H; y++) {
        uint16_t *row = s_bg + y * LCD_W;
        const float dy = (float)(y - LCD_CY);
        const float dy2 = dy * dy;

        for (int x = 0; x < LCD_W; x++) {
            const float dx = (float)(x - LCD_CX);
            const float r2 = dx * dx + dy2;

            if (r2 > (float)(LCD_R * LCD_R)) {
                row[x] = 0;
                continue;
            }

            const float r = sqrtf(r2);

            if (r <= COURSE_R) {
                // Slightly tilted woodgrain coordinates
                float u = dx * 0.992f + dy * 0.125f;
                float v = -dx * 0.125f + dy * 0.992f;

                // Subtle knot deflection
                float d1x = dx - k1x, d1y = dy - k1y;
                float d1 = d1x * d1x + d1y * d1y;
                if (d1 < 2200.0f) {
                    v += 8.5f * (1.0f - d1 / 2200.0f) * (d1y > 0.0f ? 1.0f : -1.0f);
                }
                float d2x = dx - k2x, d2y = dy - k2y;
                float d2 = d2x * d2x + d2y * d2y;
                if (d2 < 1800.0f) {
                    v += 6.5f * (1.0f - d2 / 1800.0f) * (d2y > 0.0f ? 1.0f : -1.0f);
                }

                // Multi-octave honey-oak woodgrain
                float warp = 2.6f * sinf(u * 0.011f + phase) + 0.9f * sinf(u * 0.029f - phase * 0.6f);
                float wave = sinf(v * 0.175f + warp);
                float ring = 0.5f + 0.5f * wave;
                // Sharpen dark latewood streaks slightly for authentic oak texture
                float grain = ring * ring * 0.65f + ring * 0.35f;
                float pores = 0.06f * sinf(v * 0.92f + u * 0.06f);
                float micro = ((float)(hash2d(x, y) & 15) - 7.5f) * 0.0045f;

                // Subtle broad plank shading + radial vignette
                float plank = 0.97f + 0.03f * sinf(v * 0.032f + phase);
                float vig = 1.0f;
                if (r > 172.0f) {
                    float t = (r - 172.0f) / (COURSE_R - 172.0f);
                    vig -= t * t * 0.16f;
                }
                // Cast inner shadow from top-left wooden rim
                if (r > 192.0f) {
                    float inv_r = 1.0f / fmaxf(1.0f, r);
                    float sun = (-dx * 0.707f - dy * 0.707f) * inv_r;
                    if (sun > 0.0f) {
                        float edge = (r - 192.0f) / (COURSE_R - 192.0f);
                        vig *= (1.0f - sun * edge * edge * 0.34f);
                    }
                }

                float gval = clampf(grain + pores + micro, 0.0f, 1.0f);
                float cr = (182.0f + gval * 54.0f) * plank * vig;
                float cg = (136.0f + gval * 62.0f) * plank * vig;
                float cb = ( 80.0f + gval * 60.0f) * plank * vig;

                row[x] = gfx_rgb(clamp_u8((int)cr), clamp_u8((int)cg), clamp_u8((int)cb));
            } else {
                // Turned dark walnut circular wooden frame (COURSE_R .. LCD_R)
                float t = (r - COURSE_R) / ((float)LCD_R - COURSE_R); // 0..1
                float inv_r = 1.0f / fmaxf(1.0f, r);
                float light = (-dx * 0.707f - dy * 0.707f) * inv_r; // +1 at top-left, -1 at bottom-right
                float wood_ring = sinf(r * 1.45f + atan2f(dy, dx) * 2.0f) * 8.0f;

                float shade;
                if (t < 0.22f) {
                    // Inner vertical lip: bottom-right catches light, top-left is in shadow
                    shade = 0.62f - light * 0.32f;
                } else if (t < 0.84f) {
                    // Rounded polished walnut crown
                    float u = (t - 0.22f) / 0.62f;
                    float arch = sinf(u * 3.1415926f);
                    shade = 0.62f + arch * 0.38f + light * (0.28f * arch);
                } else {
                    // Outer dark chamfer into pure black bezel
                    float u = (t - 0.84f) / 0.16f;
                    shade = (1.0f - u * 0.78f) * (0.72f + light * 0.18f);
                }

                int rr = (int)((116.0f + wood_ring) * shade);
                int gg = (int)(( 66.0f + wood_ring * 0.6f) * shade);
                int bb = (int)(( 32.0f + wood_ring * 0.35f) * shade);
                row[x] = gfx_rgb(clamp_u8(rr), clamp_u8(gg), clamp_u8(bb));
            }
        }
    }

    // 2. Classic vintage BRIO painted winding guide track + start ring + finish chevrons
    for (int i = 0; i + 1 < L->n_path; i++) {
        draw_painted_segment(s_bg,
                             LCD_CX + L->path[i].x,     LCD_CY + L->path[i].y,
                             LCD_CX + L->path[i + 1].x, LCD_CY + L->path[i + 1].y);
    }
    // Painted start ring
    {
        int sx = (int)(LCD_CX + L->sx), sy = (int)(LCD_CY + L->sy);
        uint16_t cream = gfx_rgb(245, 234, 206);
        uint16_t ink = gfx_rgb(68, 46, 28);
        for (int dy = -18; dy <= 18; dy++) {
            for (int dx = -18; dx <= 18; dx++) {
                float d = sqrtf((float)(dx * dx + dy * dy));
                if (d >= 13.0f && d <= 16.5f) {
                    blend_px(s_bg, sx + dx, sy + dy, cream, 130);
                } else if (d >= 11.5f && d < 13.0f) {
                    blend_px(s_bg, sx + dx, sy + dy, ink, 140);
                }
            }
        }
        // Start chevron along first path segment
        if (L->n_path >= 2) {
            float dx = L->path[1].x - L->path[0].x;
            float dy = L->path[1].y - L->path[0].y;
            float len = sqrtf(dx * dx + dy * dy);
            if (len > 28.0f) {
                draw_painted_chevron(s_bg,
                                     LCD_CX + L->sx + (dx / len) * 26.0f,
                                     LCD_CY + L->sy + (dy / len) * 26.0f,
                                     dx, dy);
            }
        }
        // Finish chevron pointing into brass cup
        if (L->n_path >= 2) {
            float dx = L->gx - L->path[L->n_path - 2].x;
            float dy = L->gy - L->path[L->n_path - 2].y;
            float len = sqrtf(dx * dx + dy * dy);
            if (len > 28.0f) {
                draw_painted_chevron(s_bg,
                                     LCD_CX + L->gx - (dx / len) * 32.0f,
                                     LCD_CY + L->gy - (dy / len) * 32.0f,
                                     dx, dy);
            }
        }
    }

    // Subtle wood-burned course mark near top rim
    gfx_text_centered(s_bg, LCD_CX, 28, L->tag, 1, gfx_rgb(92, 56, 28));

    // 3. Drilled dark wooden holes (recessed chamfer bevel + deep dark bore)
    for (int i = 0; i < L->n_holes; i++) {
        const float hx = LCD_CX + L->holes[i].x;
        const float hy = LCD_CY + L->holes[i].y;
        const float hr = L->holes[i].r;
        const int rad = (int)(hr + 5.0f);
        for (int dy = -rad; dy <= rad; dy++) {
            for (int dx = -rad; dx <= rad; dx++) {
                int px = (int)hx + dx, py = (int)hy + dy;
                if ((unsigned)px >= LCD_W || (unsigned)py >= LCD_H) continue;
                float d = sqrtf((float)(dx * dx + dy * dy));
                if (d > hr + 4.5f) continue;

                float inv_d = (d > 0.01f) ? (1.0f / d) : 0.0f;
                // Concave hole wall faces inward: bottom-right catches top-left light
                float light = (dx * 0.707f + dy * 0.707f) * inv_d;

                if (d >= hr) {
                    // Chamfered oak rim recess
                    float t = 1.0f - (d - hr) / 4.5f;
                    if (light < 0.0f) {
                        blend_px(s_bg, px, py, gfx_rgb(48, 28, 12), (uint8_t)(t * (-light) * 165.0f));
                    } else {
                        blend_px(s_bg, px, py, gfx_rgb(246, 218, 166), (uint8_t)(t * light * 120.0f));
                    }
                } else if (d >= hr - 3.6f) {
                    // Inner cylindrical wooden bore wall
                    float depth = (hr - d) / 3.6f; // 0 at lip -> 1 deeper
                    float lit = (1.0f - depth * 0.72f) * (0.45f + 0.55f * clampf(light, -0.4f, 1.0f));
                    int rr = (int)(92.0f * lit);
                    int gg = (int)(54.0f * lit);
                    int bb = (int)(26.0f * lit);
                    s_bg[py * LCD_W + px] = gfx_rgb(clamp_u8(rr), clamp_u8(gg), clamp_u8(bb));
                } else {
                    // Deep drilled cavity
                    float glow = clampf(light, 0.0f, 1.0f) * (d / fmaxf(1.0f, hr - 3.6f));
                    int rr = (int)(7.0f + glow * 14.0f);
                    int gg = (int)(5.0f + glow * 8.0f);
                    int bb = (int)(4.0f + glow * 4.0f);
                    s_bg[py * LCD_W + px] = gfx_rgb(clamp_u8(rr), clamp_u8(gg), clamp_u8(bb));
                }
            }
        }
    }

    // 4. Brass / copper recessed finish cup
    {
        const float gx = LCD_CX + L->gx;
        const float gy = LCD_CY + L->gy;
        const int rad = (int)(CUP_R + 4.0f);
        for (int dy = -rad; dy <= rad; dy++) {
            for (int dx = -rad; dx <= rad; dx++) {
                int px = (int)gx + dx, py = (int)gy + dy;
                if ((unsigned)px >= LCD_W || (unsigned)py >= LCD_H) continue;
                float d = sqrtf((float)(dx * dx + dy * dy));
                if (d > CUP_R + 3.0f) continue;

                float inv_d = (d > 0.01f) ? (1.0f / d) : 0.0f;
                float light = (-dx * 0.707f - dy * 0.707f) * inv_d;
                float ang = atan2f((float)dy, (float)dx);
                float brushed = 0.5f + 0.5f * cosf(ang * 2.0f + 1.4f);

                if (d >= CUP_R - 4.5f && d <= CUP_R + 2.5f) {
                    // Raised antique brass flange ring
                    float u = (d - (CUP_R - 4.5f)) / 7.0f;
                    float arch = sinf(u * 3.1415926f);
                    float sheen = 0.62f + 0.28f * arch + 0.28f * light + 0.18f * brushed;
                    int rr = (int)(198.0f * sheen);
                    int gg = (int)(146.0f * sheen);
                    int bb = (int)( 62.0f * sheen);
                    s_bg[py * LCD_W + px] = gfx_rgb(clamp_u8(rr), clamp_u8(gg), clamp_u8(bb));
                } else if (d < CUP_R - 4.5f) {
                    // Deep burnished copper cup interior (concave lighting)
                    float conc = -light;
                    float radial = d / (CUP_R - 4.5f);
                    float sheen = 0.34f + 0.34f * radial * clampf(conc + 0.35f, 0.0f, 1.3f) + 0.12f * brushed;
                    if (d < 4.5f) sheen += 0.38f * (1.0f - d / 4.5f); // brass center rivet
                    int rr = (int)(152.0f * sheen);
                    int gg = (int)( 96.0f * sheen);
                    int bb = (int)( 38.0f * sheen);
                    s_bg[py * LCD_W + px] = gfx_rgb(clamp_u8(rr), clamp_u8(gg), clamp_u8(bb));
                }
            }
        }
    }

    // 5. Raised bevelled walnut/mahogany wooden walls (shadows first, then wall bodies)
    for (int i = 0; i < L->n_walls; i++) {
        draw_wall_pass(s_bg, &L->walls[i], 0);
    }
    for (int i = 0; i < L->n_walls; i++) {
        draw_wall_pass(s_bg, &L->walls[i], 1);
    }
}

// ------------------------------------------------------------------ Dirty-Rect Blitters
static void restore_rect_from_bg(uint16_t *fb, int x0, int y0, int x1, int y1) {
    if (!s_bg) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > LCD_W) x1 = LCD_W;
    if (y1 > LCD_H) y1 = LCD_H;
    int w = x1 - x0;
    if (w <= 0 || y1 <= y0) return;
    const size_t bytes = (size_t)w * 2;
    for (int y = y0; y < y1; y++) {
        memcpy(fb + y * LCD_W + x0, s_bg + y * LCD_W + x0, bytes);
    }
}

static void blit_shadow(uint16_t *fb, int cx, int cy) {
    const uint16_t shad_c = gfx_rgb(20, 11, 5);
    int y0 = cy - SHAD_R, y1 = cy + SHAD_R;
    int x0 = cx - SHAD_R, x1 = cx + SHAD_R;
    for (int y = (y0 < 0 ? 0 : y0); y <= (y1 >= LCD_H ? LCD_H - 1 : y1); y++) {
        uint16_t *row = fb + y * LCD_W;
        const uint8_t *arow = s_shad_a + (y - y0) * SHAD_SZ;
        for (int x = (x0 < 0 ? 0 : x0); x <= (x1 >= LCD_W ? LCD_W - 1 : x1); x++) {
            uint8_t a = arow[x - x0];
            if (a) row[x] = gfx_blend(row[x], shad_c, a);
        }
    }
}

static void blit_steel_ball(uint16_t *fb, int cx, int cy) {
    int y0 = cy - BALL_R, y1 = cy + BALL_R;
    int x0 = cx - BALL_R, x1 = cx + BALL_R;
    for (int y = (y0 < 0 ? 0 : y0); y <= (y1 >= LCD_H ? LCD_H - 1 : y1); y++) {
        uint16_t *row = fb + y * LCD_W;
        const int sy = (y - y0) * SP_SZ;
        const uint16_t *srow = s_ball_rgb + sy;
        const uint8_t  *arow = s_ball_a + sy;
        for (int x = (x0 < 0 ? 0 : x0); x <= (x1 >= LCD_W ? LCD_W - 1 : x1); x++) {
            int sx = x - x0;
            uint8_t a = arow[sx];
            if (a == 255) {
                row[x] = srow[sx];
            } else if (a > 0) {
                row[x] = gfx_blend(row[x], srow[sx], a);
            }
        }
    }
}

static void blit_falling_ball(uint16_t *fb, int cx, int cy, float scale) {
    int r = (int)(BALL_RF * scale);
    if (r < 2) return;
    const float hx = s_hole_x, hy = s_hole_y;
    const float hr2 = (s_hole_r - 1.5f) * (s_hole_r - 1.5f);
    const float inv_s = 1.0f / fmaxf(0.12f, scale);

    for (int dy = -r; dy <= r; dy++) {
        int py = cy + dy;
        if ((unsigned)py >= LCD_H) continue;
        uint16_t *row = fb + py * LCD_W;
        int sy = (int)(dy * inv_s) + BALL_R;
        if ((unsigned)sy >= SP_SZ) continue;
        for (int dx = -r; dx <= r; dx++) {
            int px = cx + dx;
            if ((unsigned)px >= LCD_W) continue;
            // Clip cleanly to the drilled hole interior as it drops down
            float hdx = (float)px - hx, hdy = (float)py - hy;
            if (hdx * hdx + hdy * hdy > hr2) continue;
            int sx = (int)(dx * inv_s) + BALL_R;
            if ((unsigned)sx >= SP_SZ) continue;
            uint8_t a = s_ball_a[sy * SP_SZ + sx];
            if (a > 64) {
                // Darken smoothly as the steel ball falls deeper into the hole
                uint16_t c = gfx_blend(s_ball_rgb[sy * SP_SZ + sx], gfx_rgb(6, 4, 3),
                                       (uint8_t)(clampf(1.0f - scale, 0.0f, 0.85f) * 255.0f));
                row[px] = c;
            }
        }
    }
}

static void draw_cup_glint(uint16_t *fb, int gx, int gy) {
    float ang = s_anim * 2.4f;
    int px = gx + (int)(cosf(ang) * (CUP_R - 1.0f));
    int py = gy + (int)(sinf(ang) * (CUP_R - 1.0f));
    uint16_t gold = gfx_rgb(255, 244, 185);
    uint16_t warm = gfx_rgb(245, 205, 110);
    gfx_px(fb, px, py, gold);
    blend_px(fb, px - 1, py, warm, 180);
    blend_px(fb, px + 1, py, warm, 180);
    blend_px(fb, px, py - 1, warm, 180);
    blend_px(fb, px, py + 1, warm, 180);
    blend_px(fb, px - 2, py, warm, 90);
    blend_px(fb, px + 2, py, warm, 90);
    blend_px(fb, px, py - 2, warm, 90);
    blend_px(fb, px, py + 2, warm, 90);
}

// ------------------------------------------------------------------ Lifecycle & Physics
static void load_level(int idx) {
    s_lvl = (idx + NUM_LEVELS) % NUM_LEVELS;
    const brio_level_t *L = &kLevels[s_lvl];
    s_bx = LCD_CX + L->sx;
    s_by = LCD_CY + L->sy;
    s_bvx = 0.0f;
    s_bvy = 0.0f;
    s_state = LAB_PLAY;
    s_state_t = 0.0f;
    s_timer = 0.0f;
    bake_level_bg();
    invalidate_fbs();
}

static void lab_init(void) {
    s_bg = heap_caps_calloc(LCD_W * LCD_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    bake_steel_ball();
    load_level(0);
}

static void lab_enter(void) {
    const brio_level_t *L = &kLevels[s_lvl];
    s_bx = LCD_CX + L->sx;
    s_by = LCD_CY + L->sy;
    s_bvx = 0.0f;
    s_bvy = 0.0f;
    s_state = LAB_PLAY;
    s_state_t = 0.0f;
    s_timer = 0.0f;
    invalidate_fbs();
}

static void lab_update(const board_input_t *in, const audio_analysis_t *aud, float dt,
                       bool double_tap, bool single_tap) {
    (void)aud;
    (void)single_tap;
    if (dt > 0.035f) dt = 0.035f;
    s_anim += dt;
    if (s_sfx_cd > 0.0f) s_sfx_cd -= dt;

    if (double_tap) {
        load_level((s_lvl + 1) % NUM_LEVELS);
        audio_play_sfx(SFX_CLICK, 1.25f, 0.55f);
        return;
    }

    const brio_level_t *L = &kLevels[s_lvl];

    if (s_state == LAB_FALLING) {
        s_state_t += dt;
        s_bx += (s_hole_x - s_bx) * fminf(1.0f, dt * 13.0f);
        s_by += (s_hole_y - s_by) * fminf(1.0f, dt * 13.0f);
        if (s_state_t > 0.62f) {
            s_bx = LCD_CX + L->sx;
            s_by = LCD_CY + L->sy;
            s_bvx = 0.0f;
            s_bvy = 0.0f;
            s_state = LAB_PLAY;
            s_state_t = 0.0f;
            s_timer = 0.0f;
        }
        return;
    }

    if (s_state == LAB_WIN) {
        s_state_t += dt;
        s_bx += (LCD_CX + L->gx - s_bx) * fminf(1.0f, dt * 10.0f);
        s_by += (LCD_CY + L->gy - s_by) * fminf(1.0f, dt * 10.0f);
        if (s_state_t > 1.75f) {
            load_level((s_lvl + 1) % NUM_LEVELS);
        }
        return;
    }

    s_timer += dt;

    float gx = in->imu_ok ? in->ax : 0.0f;
    float gy = in->imu_ok ? in->ay : 0.0f;
    s_tilt_x = s_tilt_x * 0.82f + gx * 0.18f;
    s_tilt_y = s_tilt_y * 0.82f + gy * 0.18f;

    if (fabsf(gx) < 0.015f) gx = 0.0f;
    if (fabsf(gy) < 0.015f) gy = 0.0f;

    const int sub = 6;
    const float sdt = dt / (float)sub;
    const float restitution = 0.42f; // Solid wood clunk
    const float bounce_k = 1.0f + restitution;
    const float min_w = BALL_RF + WALL_HW;
    const float rim_lim = COURSE_R - BALL_RF;

    for (int s = 0; s < sub; s++) {
        // Silky low-friction rolling acceleration
        s_bvx += gx * 1450.0f * sdt;
        s_bvy += gy * 1450.0f * sdt;

        // Realistic drilled hole-lip pull
        for (int i = 0; i < L->n_holes; i++) {
            float hx = LCD_CX + L->holes[i].x;
            float hy = LCD_CY + L->holes[i].y;
            float hr = L->holes[i].r;
            float dx = hx - s_bx, dy = hy - s_by;
            float d2 = dx * dx + dy * dy;
            float lip_r = hr + 5.5f;
            if (d2 < lip_r * lip_r && d2 > 0.01f) {
                float d = sqrtf(d2);
                if (d < hr * 0.72f) {
                    s_state = LAB_FALLING;
                    s_state_t = 0.0f;
                    s_hole_x = hx;
                    s_hole_y = hy;
                    s_hole_r = hr;
                    s_bvx = 0.0f;
                    s_bvy = 0.0f;
                    audio_play_sfx(SFX_HOLE, 0.95f, 0.78f);
                    return;
                }
                float pull = (1.0f - d / lip_r) * 820.0f;
                s_bvx += (dx / d) * pull * sdt;
                s_bvy += (dy / d) * pull * sdt;
            }
        }

        // Brass finish cup rim pull (gentle settle into the cup)
        {
            float gcx = LCD_CX + L->gx, gcy = LCD_CY + L->gy;
            float dx = gcx - s_bx, dy = gcy - s_by;
            float d2 = dx * dx + dy * dy;
            if (d2 < 24.0f * 24.0f && d2 > 0.01f) {
                float d = sqrtf(d2);
                if (d < 13.0f) {
                    s_state = LAB_WIN;
                    s_state_t = 0.0f;
                    s_bvx = 0.0f;
                    s_bvy = 0.0f;
                    invalidate_fbs();
                    audio_play_sfx(SFX_WIN, 1.0f, 0.85f);
                    return;
                }
                float pull = (1.0f - d / 24.0f) * 650.0f;
                s_bvx += (dx / d) * pull * sdt;
                s_bvy += (dy / d) * pull * sdt;
            }
        }

        s_bvx *= 0.9985f;
        s_bvy *= 0.9985f;

        // Speed clamp to guarantee zero wall tunneling
        float spd2 = s_bvx * s_bvx + s_bvy * s_bvy;
        if (spd2 > 720.0f * 720.0f) {
            float sc = 720.0f / sqrtf(spd2);
            s_bvx *= sc;
            s_bvy *= sc;
        }

        s_bx += s_bvx * sdt;
        s_by += s_bvy * sdt;

        // Outer circular turned walnut rim
        float rx = s_bx - LCD_CX, ry = s_by - LCD_CY;
        float dist = sqrtf(rx * rx + ry * ry);
        if (dist > rim_lim && dist > 0.01f) {
            float nx = rx / dist, ny = ry / dist;
            s_bx = LCD_CX + nx * rim_lim;
            s_by = LCD_CY + ny * rim_lim;
            float vn = s_bvx * nx + s_bvy * ny;
            if (vn > 0.0f) {
                s_bvx -= bounce_k * vn * nx;
                s_bvy -= bounce_k * vn * ny;
                if (vn > 65.0f && s_sfx_cd <= 0.0f) {
                    float pitch = 0.82f + clampf(vn / 520.0f, 0.0f, 0.35f);
                    audio_play_sfx(SFX_WALL, pitch, fminf(0.72f, vn / 420.0f));
                    s_sfx_cd = 0.048f;
                }
            }
        }

        // Bevelled wooden interior walls
        for (int i = 0; i < L->n_walls; i++) {
            float x0 = LCD_CX + L->walls[i].x0, y0 = LCD_CY + L->walls[i].y0;
            float x1 = LCD_CX + L->walls[i].x1, y1 = LCD_CY + L->walls[i].y1;
            float vx = x1 - x0, vy = y1 - y0;
            float len2 = vx * vx + vy * vy;
            float t = (len2 > 0.1f) ? clampf(((s_bx - x0) * vx + (s_by - y0) * vy) / len2, 0.0f, 1.0f) : 0.0f;
            float cx = x0 + t * vx, cy = y0 + t * vy;
            float dx = s_bx - cx, dy = s_by - cy;
            float d2 = dx * dx + dy * dy;
            if (d2 < min_w * min_w && d2 > 0.001f) {
                float d = sqrtf(d2);
                float nx = dx / d, ny = dy / d;
                s_bx = cx + nx * min_w;
                s_by = cy + ny * min_w;
                float vn = s_bvx * nx + s_bvy * ny;
                if (vn < 0.0f) {
                    s_bvx -= bounce_k * vn * nx;
                    s_bvy -= bounce_k * vn * ny;
                    if (-vn > 62.0f && s_sfx_cd <= 0.0f) {
                        float pitch = 0.92f + clampf(-vn / 480.0f, 0.0f, 0.38f);
                        audio_play_sfx(SFX_WALL, pitch, fminf(0.68f, -vn / 400.0f));
                        s_sfx_cd = 0.045f;
                    }
                }
            }
        }
    }
}

// ------------------------------------------------------------------ 60 FPS Dirty-Rect Render
static void lab_render(uint16_t *fb) {
    if (!s_bg) return;

    // If previous frame's get_dirty_rect was skipped (toast/overlay was drawn on top),
    // invalidate both framebuffers so old overlay pixels are cleanly wiped.
    if (s_render_seq != s_dirty_queried_seq) {
        invalidate_fbs();
    }
    s_render_seq++;

    fb_track_t *t = track_for_fb(fb);

    // Detect if launcher or another full-screen pass cleared this framebuffer
    if (t->valid && fb[0] != FB_SENTINEL) {
        t->valid = false;
        t->has_prev = false;
    }

    bool full = (!t->valid) || (s_state == LAB_WIN);

    if (full) {
        memcpy(fb, s_bg, (size_t)LCD_W * LCD_H * sizeof(uint16_t));
        fb[0] = FB_SENTINEL;
        t->valid = (s_state != LAB_WIN);
        t->has_prev = false;
    } else if (t->has_prev) {
        restore_rect_from_bg(fb, t->prev_x0, t->prev_y0, t->prev_x1, t->prev_y1);
    }

    const brio_level_t *L = &kLevels[s_lvl];
    const int bx = (int)roundf(s_bx);
    const int by = (int)roundf(s_by);
    const int shx = (int)roundf(s_bx + 4.5f - s_tilt_x * 6.0f);
    const int shy = (int)roundf(s_by + 5.5f - s_tilt_y * 6.0f);

    // Bounding box of dynamic sprites drawn on THIS frame
    int cx0 = bx - BALL_R - 2;
    int cy0 = by - BALL_R - 2;
    int cx1 = bx + BALL_R + 3;
    int cy1 = by + BALL_R + 3;

    if (s_state == LAB_PLAY) {
        if (shx - SHAD_R - 2 < cx0) cx0 = shx - SHAD_R - 2;
        if (shy - SHAD_R - 2 < cy0) cy0 = shy - SHAD_R - 2;
        if (shx + SHAD_R + 3 > cx1) cx1 = shx + SHAD_R + 3;
        if (shy + SHAD_R + 3 > cy1) cy1 = shy + SHAD_R + 3;

        blit_shadow(fb, shx, shy);
        blit_steel_ball(fb, bx, by);

        // Animate subtle golden brass glint when approaching the finish cup
        // (keeps dirty rect compact ~60x60 during normal play, sparkling on approach!)
        int gx = (int)(LCD_CX + L->gx), gy = (int)(LCD_CY + L->gy);
        int gdx = bx - gx, gdy = by - gy;
        if (gdx * gdx + gdy * gdy < 92 * 92) {
            draw_cup_glint(fb, gx, gy);
            int rx0 = gx - (int)CUP_R - 4, ry0 = gy - (int)CUP_R - 4;
            int rx1 = gx + (int)CUP_R + 5, ry1 = gy + (int)CUP_R + 5;
            if (rx0 < cx0) cx0 = rx0;
            if (ry0 < cy0) cy0 = ry0;
            if (rx1 > cx1) cx1 = rx1;
            if (ry1 > cy1) cy1 = ry1;
        }
    } else if (s_state == LAB_FALLING) {
        float scale = clampf(1.0f - s_state_t * 1.45f, 0.12f, 1.0f);
        blit_falling_ball(fb, bx, by, scale);
    } else {
        // LAB_WIN: steel ball resting in brass cup + classic wooden win card
        int gx = (int)(LCD_CX + L->gx), gy = (int)(LCD_CY + L->gy);
        blit_steel_ball(fb, bx, by);
        draw_cup_glint(fb, gx, gy);

        gfx_fill_round_rect(fb, LCD_CX - 118, LCD_CY - 44, 236, 88, 20, gfx_rgb(48, 26, 12));
        gfx_fill_round_rect(fb, LCD_CX - 114, LCD_CY - 40, 228, 80, 17, gfx_rgb(76, 44, 22));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 28, "COURSE CLEAR!", 2, gfx_rgb(252, 224, 148));
        gfx_text_centered(fb, LCD_CX, LCD_CY - 6, L->title, 1, gfx_rgb(225, 188, 132));
        char tbuf[24];
        snprintf(tbuf, sizeof(tbuf), "TIME %.2FS", s_timer);
        gfx_text_centered(fb, LCD_CX, LCD_CY + 12, tbuf, 2, gfx_rgb(250, 242, 222));
    }

    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > LCD_W) cx1 = LCD_W;
    if (cy1 > LCD_H) cy1 = LCD_H;

    t->prev_x0 = cx0;
    t->prev_y0 = cy0;
    t->prev_x1 = cx1;
    t->prev_y1 = cy1;
    t->has_prev = true;

    if (full || !s_panel_has_prev) {
        s_dirty_full = true;
    } else {
        int ux0 = (cx0 < s_panel_x0) ? cx0 : s_panel_x0;
        int uy0 = (cy0 < s_panel_y0) ? cy0 : s_panel_y0;
        int ux1 = (cx1 > s_panel_x1) ? cx1 : s_panel_x1;
        int uy1 = (cy1 > s_panel_y1) ? cy1 : s_panel_y1;
        s_dirty_x = ux0;
        s_dirty_y = uy0;
        s_dirty_w = ux1 - ux0;
        s_dirty_h = uy1 - uy0;
        s_dirty_full = false;
    }

    s_panel_x0 = cx0;
    s_panel_y0 = cy0;
    s_panel_x1 = cx1;
    s_panel_y1 = cy1;
    s_panel_has_prev = (s_state != LAB_WIN);
}

static bool lab_get_dirty_rect(int *x, int *y, int *w, int *h) {
    s_dirty_queried_seq = s_render_seq;
    if (s_dirty_full) return false;
    *x = s_dirty_x;
    *y = s_dirty_y;
    *w = s_dirty_w;
    *h = s_dirty_h;
    return true;
}

const playground_app_t app_labyrinth = {
    .name = "WOODEN MAZE",
    .subtitle = "TILT TO CUP - 2X TAP NEXT",
    .mute_sfx = false,
    .init = lab_init,
    .enter = lab_enter,
    .update = lab_update,
    .render = lab_render,
    .get_dirty_rect = lab_get_dirty_rect,
};
