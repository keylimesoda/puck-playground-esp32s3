#include "gfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

uint16_t gfx_hsv(float h, float s, float v) {
    h = fmodf(h, 360.0f);
    if (h < 0.0f) h += 360.0f;
    float c = v * s;
    float x = c * (1.0f - fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r = 0, g = 0, b = 0;
    if (h < 60)       { r = c; g = x; }
    else if (h < 120) { r = x; g = c; }
    else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; }
    else if (h < 300) { r = x; b = c; }
    else              { r = c; b = x; }
    return gfx_rgb((uint8_t)((r + m) * 255.0f), (uint8_t)((g + m) * 255.0f), (uint8_t)((b + m) * 255.0f));
}

uint16_t gfx_blend(uint16_t dst_sw, uint16_t src_sw, uint8_t a) {
    if (a == 0) return dst_sw;
    if (a == 255) return src_sw;
    uint16_t d = (uint16_t)((dst_sw >> 8) | (dst_sw << 8));
    uint16_t s = (uint16_t)((src_sw >> 8) | (src_sw << 8));
    uint32_t dr = (d >> 11) & 31, dg = (d >> 5) & 63, db = d & 31;
    uint32_t sr = (s >> 11) & 31, sg = (s >> 5) & 63, sb = s & 31;
    uint32_t ia = 255 - a;
    uint32_t r = (sr * a + dr * ia) >> 8;
    uint32_t g = (sg * a + dg * ia) >> 8;
    uint32_t b = (sb * a + db * ia) >> 8;
    uint16_t o = (uint16_t)((r << 11) | (g << 5) | b);
    return (uint16_t)((o >> 8) | (o << 8));
}

void gfx_clear(uint16_t *fb, uint16_t color) {
    if (color == 0) {
        memset(fb, 0, (size_t)LCD_W * LCD_H * 2);
        return;
    }
    uint32_t c32 = ((uint32_t)color << 16) | color;
    uint32_t *p = (uint32_t *)fb;
    int n = (LCD_W * LCD_H) / 2;
    for (int i = 0; i < n; i++) p[i] = c32;
}

void gfx_px(uint16_t *fb, int x, int y, uint16_t c) {
    if ((unsigned)x < LCD_W && (unsigned)y < LCD_H) fb[y * LCD_W + x] = c;
}

void gfx_fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t c) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > LCD_W ? LCD_W : x + w;
    int y1 = y + h > LCD_H ? LCD_H : y + h;
    for (int j = y0; j < y1; j++) {
        uint16_t *row = fb + j * LCD_W;
        for (int i = x0; i < x1; i++) row[i] = c;
    }
}

void gfx_fill_round_rect(uint16_t *fb, int x, int y, int w, int h, int r, uint16_t c) {
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    gfx_fill_rect(fb, x + r, y, w - 2 * r, h, c);
    gfx_fill_rect(fb, x, y + r, r, h - 2 * r, c);
    gfx_fill_rect(fb, x + w - r, y + r, r, h - 2 * r, c);
    gfx_fill_circle(fb, x + r, y + r, r, c);
    gfx_fill_circle(fb, x + w - r - 1, y + r, r, c);
    gfx_fill_circle(fb, x + r, y + h - r - 1, r, c);
    gfx_fill_circle(fb, x + w - r - 1, y + h - r - 1, r, c);
}

void gfx_fill_circle(uint16_t *fb, int cx, int cy, int r, uint16_t c) {
    if (r <= 0) return;
    int y0 = cy - r < 0 ? 0 : cy - r;
    int y1 = cy + r >= LCD_H ? LCD_H - 1 : cy + r;
    int r2 = r * r;
    for (int y = y0; y <= y1; y++) {
        int dy = y - cy;
        int dx = (int)sqrtf((float)(r2 - dy * dy));
        int x0 = cx - dx < 0 ? 0 : cx - dx;
        int x1 = cx + dx >= LCD_W ? LCD_W - 1 : cx + dx;
        uint16_t *row = fb + y * LCD_W;
        for (int x = x0; x <= x1; x++) row[x] = c;
    }
}

void gfx_draw_circle(uint16_t *fb, int cx, int cy, int r, uint16_t c) {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        gfx_px(fb, cx + x, cy + y, c); gfx_px(fb, cx + y, cy + x, c);
        gfx_px(fb, cx - y, cy + x, c); gfx_px(fb, cx - x, cy + y, c);
        gfx_px(fb, cx - x, cy - y, c); gfx_px(fb, cx - y, cy - x, c);
        gfx_px(fb, cx + y, cy - x, c); gfx_px(fb, cx + x, cy - y, c);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x + 1); }
    }
}

void gfx_draw_ring(uint16_t *fb, int cx, int cy, int r_in, int r_out, uint16_t c) {
    int y0 = cy - r_out < 0 ? 0 : cy - r_out;
    int y1 = cy + r_out >= LCD_H ? LCD_H - 1 : cy + r_out;
    int ri2 = r_in * r_in, ro2 = r_out * r_out;
    for (int y = y0; y <= y1; y++) {
        int dy = y - cy;
        int dy2 = dy * dy;
        int dx_out = (int)sqrtf((float)(ro2 - dy2));
        int x0 = cx - dx_out < 0 ? 0 : cx - dx_out;
        int x1 = cx + dx_out >= LCD_W ? LCD_W - 1 : cx + dx_out;
        uint16_t *row = fb + y * LCD_W;
        if (dy2 >= ri2) {
            for (int x = x0; x <= x1; x++) row[x] = c;
        } else {
            int dx_in = (int)sqrtf((float)(ri2 - dy2));
            int xl = cx - dx_in;
            int xr = cx + dx_in;
            for (int x = x0; x <= (xl < x1 ? xl : x1); x++) row[x] = c;
            for (int x = (xr > x0 ? xr : x0); x <= x1; x++) row[x] = c;
        }
    }
}

// Fast 3D specular glossy sphere for marbles & labyrinth ball
void gfx_draw_sphere(uint16_t *fb, int cx, int cy, int r, uint8_t cr, uint8_t cg, uint8_t cb) {
    if (r <= 1) return;
    int y0 = cy - r < 0 ? 0 : cy - r;
    int y1 = cy + r >= LCD_H ? LCD_H - 1 : cy + r;
    int r2 = r * r;
    float inv_r = 1.0f / (float)r;
    // Light from top-left (-0.42, -0.48, 0.77)
    for (int y = y0; y <= y1; y++) {
        int dy = y - cy;
        int rem = r2 - dy * dy;
        if (rem < 0) continue;
        int dx_max = (int)sqrtf((float)rem);
        int x0 = cx - dx_max < 0 ? 0 : cx - dx_max;
        int x1 = cx + dx_max >= LCD_W ? LCD_W - 1 : cx + dx_max;
        float ny = dy * inv_r;
        uint16_t *row = fb + y * LCD_W;
        for (int x = x0; x <= x1; x++) {
            float nx = (x - cx) * inv_r;
            float nz2 = 1.0f - nx * nx - ny * ny;
            float nz = nz2 > 0.0f ? sqrtf(nz2) : 0.0f;
            float diff = -0.40f * nx - 0.45f * ny + 0.79f * nz;
            if (diff < 0.14f) diff = 0.14f;
            // Rim bounce light at bottom-right
            float rim = (1.0f - nz) * (0.25f + 0.35f * fmaxf(0.0f, nx + ny));
            float lum = diff + rim * 0.45f;
            // Specular highlight
            float sx = nx + 0.36f, sy = ny + 0.38f;
            float s2 = sx * sx + sy * sy;
            float spec = (s2 < 0.14f) ? (1.0f - s2 / 0.14f) : 0.0f;
            spec = spec * spec * 0.92f;
            int rr = (int)(cr * lum + 255.0f * spec);
            int gg = (int)(cg * lum + 255.0f * spec);
            int bb = (int)(cb * lum + 255.0f * spec);
            if (rr > 255) rr = 255;
            if (gg > 255) gg = 255;
            if (bb > 255) bb = 255;
            row[x] = gfx_rgb((uint8_t)rr, (uint8_t)gg, (uint8_t)bb);
        }
    }
}

void gfx_line(uint16_t *fb, int x0, int y0, int x1, int y1, uint16_t c) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        gfx_px(fb, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void gfx_thick_line(uint16_t *fb, int x0, int y0, int x1, int y1, int half_w, uint16_t c) {
    if (half_w <= 0) { gfx_line(fb, x0, y0, x1, y1, c); return; }
    int minx = (x0 < x1 ? x0 : x1) - half_w;
    int maxx = (x0 > x1 ? x0 : x1) + half_w;
    int miny = (y0 < y1 ? y0 : y1) - half_w;
    int maxy = (y0 > y1 ? y0 : y1) + half_w;
    if (minx < 0) minx = 0;
    if (maxx >= LCD_W) maxx = LCD_W - 1;
    if (miny < 0) miny = 0;
    if (maxy >= LCD_H) maxy = LCD_H - 1;
    float vx = (float)(x1 - x0), vy = (float)(y1 - y0);
    float len2 = vx * vx + vy * vy;
    float r2 = (float)(half_w * half_w);
    for (int y = miny; y <= maxy; y++) {
        uint16_t *row = fb + y * LCD_W;
        for (int x = minx; x <= maxx; x++) {
            float wx = (float)(x - x0), wy = (float)(y - y0);
            float t = len2 > 0.5f ? (wx * vx + wy * vy) / len2 : 0.0f;
            if (t < 0.0f) t = 0.0f; else if (t > 1.0f) t = 1.0f;
            float dx = wx - t * vx, dy = wy - t * vy;
            if (dx * dx + dy * dy <= r2) row[x] = c;
        }
    }
}

// Compact 5x7 uppercase + digits + punctuation bitmap font
static const uint8_t *glyph_for(char ch) {
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    static const struct { char c; uint8_t col[5]; } font[] = {
        {' ', {0x00,0x00,0x00,0x00,0x00}},
        {'0', {0x3E,0x51,0x49,0x45,0x3E}}, {'1', {0x00,0x42,0x7F,0x40,0x00}},
        {'2', {0x42,0x61,0x51,0x49,0x46}}, {'3', {0x21,0x41,0x45,0x4B,0x31}},
        {'4', {0x18,0x14,0x12,0x7F,0x10}}, {'5', {0x27,0x45,0x45,0x45,0x39}},
        {'6', {0x3C,0x4A,0x49,0x49,0x30}}, {'7', {0x01,0x71,0x09,0x05,0x03}},
        {'8', {0x36,0x49,0x49,0x49,0x36}}, {'9', {0x06,0x49,0x49,0x29,0x1E}},
        {'A', {0x7E,0x11,0x11,0x11,0x7E}}, {'B', {0x7F,0x49,0x49,0x49,0x36}},
        {'C', {0x3E,0x41,0x41,0x41,0x22}}, {'D', {0x7F,0x41,0x41,0x22,0x1C}},
        {'E', {0x7F,0x49,0x49,0x49,0x41}}, {'F', {0x7F,0x09,0x09,0x09,0x01}},
        {'G', {0x3E,0x41,0x49,0x49,0x7A}}, {'H', {0x7F,0x08,0x08,0x08,0x7F}},
        {'I', {0x00,0x41,0x7F,0x41,0x00}}, {'J', {0x20,0x40,0x41,0x3F,0x01}},
        {'K', {0x7F,0x08,0x14,0x22,0x41}}, {'L', {0x7F,0x40,0x40,0x40,0x40}},
        {'M', {0x7F,0x02,0x0C,0x02,0x7F}}, {'N', {0x7F,0x04,0x08,0x10,0x7F}},
        {'O', {0x3E,0x41,0x41,0x41,0x3E}}, {'P', {0x7F,0x09,0x09,0x09,0x06}},
        {'Q', {0x3E,0x41,0x51,0x21,0x5E}}, {'R', {0x7F,0x09,0x19,0x29,0x46}},
        {'S', {0x46,0x49,0x49,0x49,0x31}}, {'T', {0x01,0x01,0x7F,0x01,0x01}},
        {'U', {0x3F,0x40,0x40,0x40,0x3F}}, {'V', {0x1F,0x20,0x40,0x20,0x1F}},
        {'W', {0x3F,0x40,0x38,0x40,0x3F}}, {'X', {0x63,0x14,0x08,0x14,0x63}},
        {'Y', {0x07,0x08,0x70,0x08,0x07}}, {'Z', {0x61,0x51,0x49,0x45,0x43}},
        {':', {0x00,0x36,0x36,0x00,0x00}}, {'.', {0x00,0x60,0x60,0x00,0x00}},
        {'-', {0x08,0x08,0x08,0x08,0x08}}, {'/', {0x20,0x10,0x08,0x04,0x02}},
        {'!', {0x00,0x00,0x5F,0x00,0x00}}, {'+', {0x08,0x08,0x3E,0x08,0x08}},
        {'%', {0x23,0x13,0x08,0x64,0x62}}, {'(', {0x00,0x1C,0x22,0x41,0x00}},
        {')', {0x00,0x41,0x22,0x1C,0x00}},
    };
    for (size_t i = 0; i < sizeof(font) / sizeof(font[0]); i++) {
        if (font[i].c == ch) return font[i].col;
    }
    return font[0].col;
}

int gfx_text_width(const char *s, int scale) {
    int n = (int)strlen(s);
    return n > 0 ? (n * 6 - 1) * scale : 0;
}

void gfx_text(uint16_t *fb, int x, int y, const char *s, int scale, uint16_t c) {
    for (; *s; s++, x += 6 * scale) {
        const uint8_t *col = glyph_for(*s);
        for (int cx = 0; cx < 5; cx++) {
            uint8_t bits = col[cx];
            for (int cy = 0; cy < 7; cy++) {
                if (bits & (1 << cy)) {
                    gfx_fill_rect(fb, x + cx * scale, y + cy * scale, scale, scale, c);
                }
            }
        }
    }
}

void gfx_text_centered(uint16_t *fb, int cx, int y, const char *s, int scale, uint16_t c) {
    gfx_text(fb, cx - gfx_text_width(s, scale) / 2, y, s, scale, c);
}
