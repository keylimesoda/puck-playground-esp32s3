#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "apps.h"
#include "audio.h"
#include "board.h"
#include "gfx.h"

// Minimal host stubs for audio & board functions called by playground apps
void audio_play_sfx(sfx_kind_t kind, float pitch, float gain) { (void)kind; (void)pitch; (void)gain; }
void audio_set_music(int track_id, bool hurry) { (void)track_id; (void)hurry; }
void audio_set_custom_music_cb(audio_music_cb_t cb) { (void)cb; }
void audio_set_sfx_enabled(bool en) { (void)en; }
void board_imu_calibrate_flat(void) {}
void board_imu_reset_calibration(void) {}

static void write_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v);
}

static void write_chunk(FILE *f, const char type[4], const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    write_be32(hdr, len);
    memcpy(hdr + 4, type, 4);
    fwrite(hdr, 1, 8, f);
    if (len > 0) fwrite(data, 1, len, f);
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, (const Bytef *)type, 4);
    if (len > 0) crc = crc32(crc, data, len);
    uint8_t crc_b[4];
    write_be32(crc_b, (uint32_t)crc);
    fwrite(crc_b, 1, 4, f);
}

static void save_png(const char *path, const uint16_t *fb) {
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13] = {0};
    write_be32(ihdr + 0, LCD_W);
    write_be32(ihdr + 4, LCD_H);
    ihdr[8] = 8;
    ihdr[9] = 2;
    write_chunk(f, "IHDR", ihdr, 13);

    size_t raw_len = (size_t)LCD_H * (1 + LCD_W * 3);
    uint8_t *raw = (uint8_t *)malloc(raw_len);
    assert(raw != NULL);
    for (int y = 0; y < LCD_H; y++) {
        uint8_t *row = raw + (size_t)y * (1 + LCD_W * 3);
        row[0] = 0;
        for (int x = 0; x < LCD_W; x++) {
            int dx = x - LCD_CX, dy = y - LCD_CY;
            if (dx * dx + dy * dy > LCD_R * LCD_R) {
                row[1 + x * 3 + 0] = 0;
                row[1 + x * 3 + 1] = 0;
                row[1 + x * 3 + 2] = 0;
                continue;
            }
            uint16_t sw = fb[y * LCD_W + x];
            uint16_t c = (uint16_t)((sw >> 8) | (sw << 8));
            row[1 + x * 3 + 0] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
            row[1 + x * 3 + 1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
            row[1 + x * 3 + 2] = (uint8_t)((c & 31) * 255 / 31);
        }
    }
    uLong comp_len = compressBound((uLong)raw_len);
    uint8_t *comp = (uint8_t *)malloc(comp_len);
    assert(compress2(comp, &comp_len, raw, (uLong)raw_len, 6) == Z_OK);
    write_chunk(f, "IDAT", comp, (uint32_t)comp_len);
    write_chunk(f, "IEND", NULL, 0);
    free(comp);
    free(raw);
    fclose(f);
}

static void build_synth_audio(audio_analysis_t *aud, float t) {
    memset(aud, 0, sizeof(*aud));
    aud->rms_l = 0.72f;
    aud->rms_r = 0.68f;
    aud->db = -14.0f;
    aud->bass = 0.85f;
    aud->beat = 0.78f;
    aud->seq = (uint32_t)(t * 60.0f);
    for (int i = 0; i < AUDIO_BANDS; i++) {
        float u = (float)i / (float)AUDIO_BANDS;
        float env = expf(-u * 1.4f) * (0.45f + 0.55f * (0.5f + 0.5f * sinf(u * 18.0f + t * 5.0f)));
        float pk = 0.35f * expf(-powf((u - 0.25f) * 9.0f, 2.0f)) +
                   0.30f * expf(-powf((u - 0.58f) * 11.0f, 2.0f));
        float v = env + pk;
        if (v > 1.0f) v = 1.0f;
        aud->bands[i] = v;
    }
    for (int i = 0; i < AUDIO_WAVE_N; i++) {
        float u = (float)i / (float)AUDIO_WAVE_N;
        aud->wave_l[i] = 0.65f * sinf(u * 25.13f + t * 8.0f) + 0.25f * sinf(u * 62.8f - t * 4.0f);
        aud->wave_r[i] = 0.60f * cosf(u * 25.13f + t * 7.5f) + 0.28f * sinf(u * 50.2f + t * 6.0f);
    }
}

int main(void) {
    static uint16_t fb[LCD_W * LCD_H];
    board_input_t in;
    audio_analysis_t aud;
    const float dt = 1.0f / 60.0f;

    // 1. Marbles
    app_marbles.init();
    app_marbles.enter();
    memset(&in, 0, sizeof(in));
    in.imu_ok = true; in.az = 0.9f;
    for (int f = 0; f < 95; f++) {
        in.ax = 0.42f * sinf((float)f * 0.06f);
        in.ay = 0.38f * cosf((float)f * 0.05f);
        build_synth_audio(&aud, (float)f * dt);
        app_marbles.update(&in, &aud, dt, false, false);
    }
    app_marbles.render(fb);
    save_png("docs/media/mode_01_marbles.png", fb);

    // 2. Liquid
    app_liquid.init();
    app_liquid.enter();
    for (int f = 0; f < 110; f++) {
        in.ax = 0.45f * sinf((float)f * 0.07f);
        in.ay = 0.55f;
        app_liquid.update(&in, &aud, dt, false, false);
    }
    app_liquid.render(fb);
    save_png("docs/media/mode_02_liquid.png", fb);

    // 3. Sand
    app_sand.init();
    app_sand.enter();
    for (int f = 0; f < 140; f++) {
        in.ax = 0.25f * sinf((float)f * 0.04f);
        in.ay = 0.72f;
        app_sand.update(&in, &aud, dt, false, false);
    }
    app_sand.render(fb);
    save_png("docs/media/mode_03_sand.png", fb);

    // 4. Wooden BRIO Labyrinth Maze
    app_labyrinth.init();
    app_labyrinth.enter();
    for (int f = 0; f < 65; f++) {
        in.ax = 0.18f;
        in.ay = 0.14f;
        app_labyrinth.update(&in, &aud, dt, false, false);
    }
    app_labyrinth.render(fb);
    save_png("docs/media/mode_04_wooden_maze.png", fb);

    // 5. Isometric Marble Madness
    app_madness.init();
    app_madness.enter();
    for (int f = 0; f < 85; f++) {
        in.ax = 0.22f;
        in.ay = 0.28f;
        app_madness.update(&in, &aud, dt, false, false);
    }
    app_madness.render(fb);
    save_png("docs/media/mode_05_marble_madness.png", fb);

    // 6. Dual-Mic Music Visualizer
    app_visualizer.init();
    app_visualizer.enter();
    memset(&in, 0, sizeof(in));
    for (int f = 0; f < 55; f++) {
        build_synth_audio(&aud, (float)f * dt);
        app_visualizer.update(&in, &aud, dt, false, false);
    }
    app_visualizer.render(fb);
    save_png("docs/media/mode_06_music_visualizer.png", fb);

    printf("Rendered all 6 bonus Playground mode screenshots cleanly!\n");
    return 0;
}
