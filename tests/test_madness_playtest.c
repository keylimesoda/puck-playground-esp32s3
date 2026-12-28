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
#include "madness_music.h"

// Host test hooks exposed by app_madness.c under -DMADNESS_HOST_TEST
extern void madness_test_set_course(int idx, float anim_t, float cam_x, float cam_y);
extern bool madness_test_verify_catapult(int course_idx, float cx, float cy);
extern bool madness_test_verify_bfs_path(int course_idx);

// Minimal host stubs for audio & board functions
static int s_last_music_track = -1;
static audio_music_cb_t s_music_cb = NULL;

void audio_play_sfx(sfx_kind_t kind, float pitch, float gain) {
    (void)kind; (void)pitch; (void)gain;
}
void audio_set_music(int track_id, bool hurry) {
    s_last_music_track = track_id;
    (void)hurry;
}
void audio_set_custom_music_cb(audio_music_cb_t cb) {
    s_music_cb = cb;
}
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

static void test_music_tracks(void) {
    printf("=== 1. Testing 6 Brad Fuller-Inspired FM Music Tracks ===\n");
    const float sr = 22050.0f;
    const float inv_sr = 1.0f / sr;
    const int n_samples = 22050 * 2; // 2 full seconds per track

    // Track 0 must be exact silence
    madness_music_reset();
    float max0 = 0.0f;
    for (int i = 0; i < 4096; i++) {
        float s = fabsf(madness_music_next_sample(0, false, inv_sr));
        if (s > max0) max0 = s;
    }
    printf("  Track 0 (Silence): peak=%.5f\n", max0);
    assert(max0 == 0.0f);

    float hashes[6] = {0};
    for (int r = 0; r < 6; r++) {
        int tid = MM_TRACK_BASE + r;
        madness_music_reset();
        double sum_sq = 0.0;
        float peak = 0.0f;
        double acc = 0.0;
        for (int i = 0; i < n_samples; i++) {
            float s = madness_music_next_sample(tid, false, inv_sr);
            assert(isfinite(s));
            sum_sq += (double)s * (double)s;
            float a = fabsf(s);
            if (a > peak) peak = a;
            if ((i & 63) == 0) acc += (double)s * (double)((i / 64) % 17 + 1);
        }
        float rms = (float)sqrt(sum_sq / (double)n_samples);
        hashes[r] = (float)acc;

        // Also test hurry-up mode
        madness_music_reset();
        double sum_sq_h = 0.0;
        for (int i = 0; i < n_samples / 2; i++) {
            float s = madness_music_next_sample(tid, true, inv_sr);
            assert(isfinite(s));
            sum_sq_h += (double)s * (double)s;
        }
        float rms_h = (float)sqrt(sum_sq_h / (double)(n_samples / 2));

        printf("  Track %d (Race %d): rms=%.4f peak=%.4f hurry_rms=%.4f\n",
               tid, r + 1, rms, peak, rms_h);
        assert(rms > 0.02f);
        assert(rms_h > 0.02f);
        assert(peak <= 1.05f);
    }

    // Ensure all 6 tracks are musically distinct!
    for (int i = 0; i < 6; i++) {
        for (int j = i + 1; j < 6; j++) {
            assert(fabsf(hashes[i] - hashes[j]) > 1e-3f);
        }
    }
    printf("  [PASS] All 6 FM tracks distinct, finite, rich RMS, and track 0 silent.\n");
}

static void test_bfs_and_catapults(void) {
    printf("\n=== 2. Testing BFS Pathability (6/6 Races) ===\n");
    static const char *names[6] = {
        "Practice Race", "Beginner Race", "Intermediate Race",
        "Aerial Race", "Silly Race", "Ultimate Race"
    };
    for (int r = 0; r < 6; r++) {
        bool ok = madness_test_verify_bfs_path(r);
        printf("  Race %d (%s): BFS path -> %s\n", r + 1, names[r], ok ? "PASS" : "FAIL");
        assert(ok);
    }

    printf("\n=== 3. Testing Springboard Catapult Trajectories (All Pad Lanes) ===\n");
    struct { int race; float cx, cy; const char *label; } cats[7] = {
        { 3, 11.5f,  3.5f, "Race 4 Catapult #1 East lane N (over x=12..14 chasm)" },
        { 3, 11.5f,  4.5f, "Race 4 Catapult #1 East lane S (over x=12..14 chasm)" },
        { 3, 24.5f, 19.5f, "Race 4 Catapult #2 South lane W (over y=20..22 chasm)" },
        { 3, 25.5f, 19.5f, "Race 4 Catapult #2 South lane C (over y=20..22 chasm)" },
        { 3, 26.5f, 19.5f, "Race 4 Catapult #2 South lane E (over y=20..22 chasm)" },
        { 5, 22.5f,  8.5f, "Race 6 Catapult South lane W (over y=9..11 chasm)" },
        { 5, 23.5f,  8.5f, "Race 6 Catapult South lane C (over y=9..11 chasm)" },
    };
    for (int i = 0; i < 7; i++) {
        bool ok = madness_test_verify_catapult(cats[i].race, cats[i].cx, cats[i].cy);
        printf("  %s -> %s\n", cats[i].label, ok ? "PASS" : "FAIL");
        assert(ok);
    }
}

static void render_six_races(void) {
    printf("\n=== 4. Rendering 6 Race Showcase PNGs (466x466) ===\n");
    static uint16_t fb[LCD_W * LCD_H];

    app_madness.init();
    app_madness.enter();
    assert(s_music_cb == madness_music_next_sample);

    struct {
        int idx;
        float anim_t;
        float cx, cy;
        const char *path;
        const char *desc;
    } shots[6] = {
        { 0, 1.2f, 12.6f,  5.2f, "docs/media/madness_01_practice.png",
          "Practice Race (Half-Pipe + 3K/5K bonus pads)" },
        { 1, 1.4f, 21.8f, 19.2f, "docs/media/madness_02_beginner.png",
          "Beginner Race (Black Steelie + Hopping Marble Munchers)" },
        { 2, 1.6f, 22.8f, 13.0f, "docs/media/madness_03_intermediate.png",
          "Intermediate Race (Rolling Waves + Pounding Hammers + Acid + Wand)" },
        { 3, 1.8f, 22.5f, 15.8f, "docs/media/madness_04_aerial.png",
          "Aerial Race (Vacuum Hoovers + Catapult + Sky Chasm)" },
        { 4, 2.0f, 16.5f, 12.2f, "docs/media/madness_05_silly.png",
          "Silly Race (Magenta Square Rink + Steelies + Mischievous Wand)" },
        { 5, 2.6f, 17.5f,  4.4f, "docs/media/madness_06_ultimate.png",
          "Ultimate Race (Disappearing Floor Bridge + Ice + Catapult)" },
    };

    for (int i = 0; i < 6; i++) {
        madness_test_set_course(shots[i].idx, shots[i].anim_t, shots[i].cx, shots[i].cy);
        app_madness.render(fb);
        save_png(shots[i].path, fb);
        printf("  Saved %s  [%s]\n", shots[i].path, shots[i].desc);
    }

    // Also refresh the main mode_05_marble_madness.png hero screenshot with Intermediate Race action
    madness_test_set_course(2, 1.6f, 22.8f, 13.0f);
    app_madness.render(fb);
    save_png("docs/media/mode_05_marble_madness.png", fb);
    printf("  Updated docs/media/mode_05_marble_madness.png\n");
}

int main(void) {
    test_music_tracks();
    test_bfs_and_catapults();
    render_six_races();
    printf("\nALL MARBLE MADNESS 6-RACE PLAYTESTS PASSED!\n");
    return 0;
}
