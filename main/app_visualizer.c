#include "apps.h"
#include "gfx.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// Sound-reactive Music Visualizer (ES7210 Dual Mics -> 64-band FFT / Oscilloscope / Analog VU)
static int s_style = 0; // 0 = Radial Aurora, 1 = Dual-Mic Scope, 2 = Retro Analog VU
static float s_peaks[AUDIO_BANDS];
static float s_hue_base = 185.0f;
static float s_vu_needle = 0.0f;
static float s_vu_vel = 0.0f;
static float s_vu_peak_hold = 0.0f;
static float s_vu_peak_t = 0.0f;
static audio_analysis_t s_last_aud;
static float s_t = 0.0f;

static void vis_init(void) {
    memset(s_peaks, 0, sizeof(s_peaks));
    memset(&s_last_aud, 0, sizeof(s_last_aud));
}

static void vis_enter(void) {
    memset(s_peaks, 0, sizeof(s_peaks));
}

static void vis_update(const board_input_t *in, const audio_analysis_t *aud, float dt,
                       bool double_tap, bool single_tap) {
    (void)in;
    s_t += dt;
    s_last_aud = *aud;

    if (single_tap || double_tap) {
        s_style = (s_style + 1) % 3;
    }

    s_hue_base = fmodf(s_hue_base + dt * (14.0f + aud->beat * 140.0f), 360.0f);

    for (int i = 0; i < AUDIO_BANDS; i++) {
        float v = aud->bands[i];
        if (v > s_peaks[i]) s_peaks[i] = v;
        else s_peaks[i] = fmaxf(0.0f, s_peaks[i] - dt * 0.65f);
    }

    // Realistic ballistic VU needle physics (mapped from -52 dB .. -6 dB -> 0..1)
    float target = (aud->db + 54.0f) / 46.0f;
    if (target < 0.0f) target = 0.0f;
    if (target > 1.05f) target = 1.05f;
    float force = (target - s_vu_needle) * 145.0f - s_vu_vel * 16.0f;
    s_vu_vel += force * dt;
    s_vu_needle += s_vu_vel * dt;
    if (s_vu_needle < 0.0f) { s_vu_needle = 0.0f; s_vu_vel = 0.0f; }
    if (s_vu_needle > 1.08f) { s_vu_needle = 1.08f; s_vu_vel *= -0.2f; }

    if (target > s_vu_peak_hold) { s_vu_peak_hold = target; s_vu_peak_t = 1.0f; }
    else {
        s_vu_peak_t -= dt;
        if (s_vu_peak_t <= 0.0f) s_vu_peak_hold = fmaxf(0.0f, s_vu_peak_hold - dt * 0.45f);
    }
}

static void render_radial_aurora(uint16_t *fb) {
    gfx_clear(fb, 0);
    const float bass = s_last_aud.bass;
    const float beat = s_last_aud.beat;

    // Beat-pulsing center core
    int core_r = 56 + (int)(bass * 24.0f + beat * 16.0f);
    gfx_fill_circle(fb, LCD_CX, LCD_CY, core_r + 12, gfx_hsv(s_hue_base + 30.0f, 0.9f, 0.16f + beat * 0.25f));
    gfx_fill_circle(fb, LCD_CX, LCD_CY, core_r, gfx_hsv(s_hue_base, 0.85f, 0.28f + bass * 0.35f));
    gfx_fill_circle(fb, LCD_CX, LCD_CY, core_r - 12, gfx_rgb(4, 6, 12));
    gfx_draw_circle(fb, LCD_CX, LCD_CY, core_r, gfx_hsv(s_hue_base, 0.6f, 0.95f));

    // 64 radiating logarithmic spectrum bars around the 360-degree circle
    const float r_base = (float)(core_r + 8);
    const float max_len = 224.0f - r_base;
    for (int i = 0; i < AUDIO_BANDS; i++) {
        // Mirror low frequencies symmetrically at top & bottom for balanced visual symmetry
        int b = (i < 32) ? (i * 2) : ((63 - i) * 2 + 1);
        float ang = ((float)i / AUDIO_BANDS) * 2.0f * (float)M_PI - (float)M_PI * 0.5f;
        float ca = cosf(ang), sa = sinf(ang);
        float mag = s_last_aud.bands[b];
        float len = 6.0f + mag * max_len;
        int x0 = (int)(LCD_CX + ca * r_base);
        int y0 = (int)(LCD_CY + sa * r_base);
        int x1 = (int)(LCD_CX + ca * (r_base + len));
        int y1 = (int)(LCD_CY + sa * (r_base + len));
        float hue = s_hue_base + (float)b * 2.6f;
        uint16_t bar_c = gfx_hsv(hue, 0.92f, 0.45f + mag * 0.55f);
        gfx_thick_line(fb, x0, y0, x1, y1, 2, bar_c);

        // Floating peak-hold spark
        float plen = 8.0f + s_peaks[b] * max_len;
        int px = (int)(LCD_CX + ca * (r_base + plen + 4.0f));
        int py = (int)(LCD_CY + sa * (r_base + plen + 4.0f));
        gfx_fill_circle(fb, px, py, 2, gfx_rgb(245, 250, 255));
    }

    char db_txt[16];
    snprintf(db_txt, sizeof(db_txt), "%.0f DB", s_last_aud.db);
    gfx_text_centered(fb, LCD_CX, LCD_CY - 7, db_txt, 2, gfx_rgb(175, 220, 255));
}

static void render_oscilloscope(uint16_t *fb) {
    gfx_clear(fb, 0);
    // Subtle CRT phosphor reticle
    gfx_draw_ring(fb, LCD_CX, LCD_CY, 222, 226, gfx_rgb(14, 58, 48));
    gfx_draw_circle(fb, LCD_CX, LCD_CY, 160, gfx_rgb(10, 34, 28));
    gfx_draw_circle(fb, LCD_CX, LCD_CY, 90, gfx_rgb(10, 34, 28));
    gfx_line(fb, 20, LCD_CY, LCD_W - 20, LCD_CY, gfx_rgb(12, 42, 34));
    gfx_line(fb, LCD_CX, 20, LCD_CX, LCD_H - 20, gfx_rgb(12, 42, 34));

    // Auto-scale waveform gain for visibility
    float rms = 0.5f * (s_last_aud.rms_l + s_last_aud.rms_r);
    float gain = 1.0f / fmaxf(0.015f, rms * 2.8f);
    if (gain > 18.0f) gain = 18.0f;

    // Draw Left (cyan) and Right (emerald) live mic waveforms
    int px_l = 24, py_l = LCD_CY;
    int px_r = 24, py_r = LCD_CY;
    uint16_t c_l = gfx_rgb(45, 225, 255);
    uint16_t c_r = gfx_rgb(65, 255, 165);
    for (int i = 0; i < AUDIO_WAVE_N; i += 2) {
        int x = 24 + (i * (LCD_W - 48)) / AUDIO_WAVE_N;
        float yl = s_last_aud.wave_l[i] * gain * 115.0f;
        float yr = s_last_aud.wave_r[i] * gain * 115.0f;
        if (yl > 165.f) yl = 165.f; else if (yl < -165.f) yl = -165.f;
        if (yr > 165.f) yr = 165.f; else if (yr < -165.f) yr = -165.f;
        int cy_l = LCD_CY - (int)yl;
        int cy_r = LCD_CY - (int)yr;
        if (i > 0) {
            gfx_thick_line(fb, px_r, py_r, x, cy_r, 1, c_r);
            gfx_thick_line(fb, px_l, py_l, x, cy_l, 2, c_l);
        }
        px_l = x; py_l = cy_l;
        px_r = x; py_r = cy_r;
    }

    // Mini bass ring at center
    int br = 18 + (int)(s_last_aud.bass * 45.0f);
    gfx_draw_circle(fb, LCD_CX, LCD_CY, br, gfx_rgb(160, 255, 240));
    gfx_text_centered(fb, LCD_CX, 46, "STEREO SCOPE", 2, gfx_rgb(80, 225, 195));
}

static void render_analog_vu(uint16_t *fb) {
    gfx_clear(fb, 0);
    // Warm vintage amber glow bezel
    gfx_draw_ring(fb, LCD_CX, LCD_CY, 220, 228, gfx_rgb(95, 62, 24));
    gfx_fill_circle(fb, LCD_CX, LCD_CY, 219, gfx_rgb(16, 11, 5));

    // Pivot sits near bottom of circle
    const int piv_x = LCD_CX;
    const int piv_y = 372;
    const float ang_min = -2.35f; // -135 deg (top-left)
    const float ang_max = -0.79f; // -45 deg (top-right)

    // Draw curved scale ticks (-20 dB .. +3 dB)
    for (int i = 0; i <= 24; i++) {
        float u = (float)i / 24.0f;
        float a = ang_min + u * (ang_max - ang_min);
        float ca = cosf(a), sa = sinf(a);
        bool major = (i % 4) == 0;
        bool red = (u >= 0.72f);
        float r0 = major ? 218.0f : 230.0f;
        float r1 = 248.0f;
        uint16_t tc = red ? gfx_rgb(255, 62, 48) : gfx_rgb(255, 196, 88);
        gfx_thick_line(fb,
            (int)(piv_x + ca * r0), (int)(piv_y + sa * r0),
            (int)(piv_x + ca * r1), (int)(piv_y + sa * r1),
            major ? 2 : 1, tc);
    }

    // Red zone arc
    for (int i = 0; i < 16; i++) {
        float u0 = 0.72f + (0.28f * i / 16.0f);
        float u1 = 0.72f + (0.28f * (i + 1) / 16.0f);
        float a0 = ang_min + u0 * (ang_max - ang_min);
        float a1 = ang_min + u1 * (ang_max - ang_min);
        gfx_thick_line(fb,
            (int)(piv_x + cosf(a0) * 252), (int)(piv_y + sinf(a0) * 252),
            (int)(piv_x + cosf(a1) * 252), (int)(piv_y + sinf(a1) * 252),
            3, gfx_rgb(255, 50, 40));
    }

    gfx_text_centered(fb, LCD_CX, 212, "VU", 4, gfx_rgb(255, 190, 90));
    char db_txt[20];
    snprintf(db_txt, sizeof(db_txt), "%.0f DB", s_last_aud.db);
    gfx_text_centered(fb, LCD_CX, 260, db_txt, 2, gfx_rgb(200, 145, 70));

    // Peak LED
    bool hot = s_vu_peak_hold > 0.78f;
    gfx_fill_circle(fb, LCD_CX + 86, 232, 9, hot ? gfx_rgb(255, 45, 35) : gfx_rgb(55, 16, 12));
    gfx_draw_circle(fb, LCD_CX + 86, 232, 9, gfx_rgb(160, 70, 50));

    // Peak-hold ghost needle
    float pa = ang_min + fminf(1.05f, s_vu_peak_hold) * (ang_max - ang_min);
    gfx_line(fb, (int)(piv_x + cosf(pa) * 185), (int)(piv_y + sinf(pa) * 185),
             (int)(piv_x + cosf(pa) * 244), (int)(piv_y + sinf(pa) * 244), gfx_rgb(255, 80, 60));

    // Glowing VU needle
    float na = ang_min + s_vu_needle * (ang_max - ang_min);
    int nx = (int)(piv_x + cosf(na) * 242);
    int ny = (int)(piv_y + sinf(na) * 242);
    gfx_thick_line(fb, piv_x + 4, piv_y + 2, nx + 4, ny + 2, 2, gfx_rgb(10, 6, 2)); // shadow
    gfx_thick_line(fb, piv_x, piv_y, nx, ny, 3, gfx_rgb(255, 110, 45));
    gfx_line(fb, piv_x, piv_y, nx, ny, gfx_rgb(255, 240, 195));

    // Brass pivot cap
    gfx_draw_sphere(fb, piv_x, piv_y, 26, 215, 165, 85);
}

static void vis_render(uint16_t *fb) {
    if (s_style == 0) render_radial_aurora(fb);
    else if (s_style == 1) render_oscilloscope(fb);
    else render_analog_vu(fb);
}

const playground_app_t app_visualizer = {
    .name = "VISUALIZER",
    .subtitle = "TAP TO CYCLE 3 MIC STYLES",
    .mute_sfx = true,
    .init = vis_init,
    .enter = vis_enter,
    .update = vis_update,
    .render = vis_render,
};
