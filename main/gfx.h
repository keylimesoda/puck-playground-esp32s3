#pragma once

#include <stdint.h>
#include "board.h"

// CO5300 uses big-endian RGB565 (byte-swapped on little-endian ESP32-S3)
static inline uint16_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b) {
    uint16_t c = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    return (uint16_t)((c >> 8) | (c << 8));
}

uint16_t gfx_hsv(float h, float s, float v);
uint16_t gfx_blend(uint16_t dst, uint16_t src, uint8_t alpha);

void gfx_clear(uint16_t *fb, uint16_t color);
void gfx_px(uint16_t *fb, int x, int y, uint16_t c);
void gfx_fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t c);
void gfx_fill_round_rect(uint16_t *fb, int x, int y, int w, int h, int r, uint16_t c);
void gfx_fill_circle(uint16_t *fb, int cx, int cy, int r, uint16_t c);
void gfx_draw_circle(uint16_t *fb, int cx, int cy, int r, uint16_t c);
void gfx_draw_ring(uint16_t *fb, int cx, int cy, int r_in, int r_out, uint16_t c);
void gfx_draw_sphere(uint16_t *fb, int cx, int cy, int r, uint8_t cr, uint8_t cg, uint8_t cb);
void gfx_line(uint16_t *fb, int x0, int y0, int x1, int y1, uint16_t c);
void gfx_thick_line(uint16_t *fb, int x0, int y0, int x1, int y1, int half_w, uint16_t c);
void gfx_text(uint16_t *fb, int x, int y, const char *s, int scale, uint16_t c);
int  gfx_text_width(const char *s, int scale);
void gfx_text_centered(uint16_t *fb, int cx, int y, const char *s, int scale, uint16_t c);
