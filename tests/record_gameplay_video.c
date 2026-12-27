// ============================================================================
// Headless Real-Engine Gameplay Video & Audio Recorder for Clockwork Theatre
// Renders raw RGB24 frames (466x466 @ 30fps) + real 16kHz PCM audio from
// pb_music_next_sample() so ffmpeg muxes an authentic arcade highlight reel!
// ============================================================================

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apps.h"
#include "audio.h"
#include "board.h"
#include "gfx.h"
#include "pb_types.h"

// Minimal host audio synth (real pb_music + crisp SFX blips for video audio!)
static int   s_cur_track = PB_TRACK_OFF;
static bool  s_cur_hurry = false;

typedef struct {
    sfx_kind_t kind;
    float t;
    float dur;
    float pitch;
    float gain;
    bool active;
} vid_sfx_t;

#define MAX_VID_SFX 12
static vid_sfx_t s_vsfx[MAX_VID_SFX];
static uint32_t  s_noise = 0x12345678u;

static void vid_hook_sfx(sfx_kind_t kind, float pitch, float gain) {
    for (int i = 0; i < MAX_VID_SFX; i++) {
        if (!s_vsfx[i].active) {
            s_vsfx[i].active = true;
            s_vsfx[i].kind = kind;
            s_vsfx[i].t = 0.0f;
            s_vsfx[i].pitch = pitch > 0.1f ? pitch : 1.0f;
            s_vsfx[i].gain = gain;
            s_vsfx[i].dur = (kind == SFX_WIN || kind == SFX_KNOCKER) ? 0.36f :
                            (kind == SFX_BUMPER || kind == SFX_SLING || kind == SFX_TRUNK) ? 0.14f : 0.09f;
            return;
        }
    }
}

static void vid_hook_music(int track_id, bool hurry) {
    s_cur_track = track_id;
    s_cur_hurry = hurry;
}

static float synth_sfx_sample(float dt) {
    float out = 0.0f;
    for (int i = 0; i < MAX_VID_SFX; i++) {
        vid_sfx_t *s = &s_vsfx[i];
        if (!s->active) continue;
        float t = s->t;
        s->t += dt;
        if (s->t >= s->dur) { s->active = false; continue; }
        float env = 1.0f - (t / s->dur);
        env *= env;
        s_noise = s_noise * 1664525u + 1013904223u;
        float wn = ((float)((int32_t)s_noise) / 2147483648.0f);
        float v = 0.0f;
        switch (s->kind) {
            case SFX_BUMPER:
                v = sinf(6.28318f * (160.0f * s->pitch + 420.0f * env) * t) * env + wn * 0.25f * env * env;
                break;
            case SFX_FLIPPER:
                v = sinf(6.28318f * (110.0f + 180.0f * env) * t) * env + wn * 0.35f * env * env;
                break;
            case SFX_SLING:
                v = sinf(6.28318f * (220.0f * s->pitch + 300.0f * env) * t) * env;
                break;
            case SFX_KNOCKER:
                v = (wn * 0.8f * expf(-t * 42.0f) + sinf(6.28318f * 135.0f * t) * expf(-t * 14.0f)) * 1.4f;
                break;
            case SFX_WIN:
                v = (sinf(6.28318f * 523.25f * s->pitch * t) +
                     0.7f * sinf(6.28318f * 659.25f * s->pitch * t) +
                     0.6f * sinf(6.28318f * 783.99f * s->pitch * t)) * 0.45f * env;
                break;
            case SFX_BONUS_DING:
            case SFX_RAMP:
                v = sinf(6.28318f * (680.0f * s->pitch + 240.0f * t) * t) * env;
                break;
            default:
                v = sinf(6.28318f * (420.0f * s->pitch) * t) * env * 0.7f;
                break;
        }
        out += v * s->gain * 0.45f;
    }
    return out;
}

static FILE *s_vid_f = NULL;
static FILE *s_aud_f = NULL;
static uint16_t s_fb[LCD_W * LCD_H];
static uint8_t  s_rgb[LCD_W * LCD_H * 3];

static void write_video_frame(pb_state_t *st) {
    pb_render_frame(st, s_fb);
    for (int i = 0; i < LCD_W * LCD_H; i++) {
        uint16_t sw = s_fb[i];
        uint16_t c = (uint16_t)((sw >> 8) | (sw << 8));
        s_rgb[i * 3 + 0] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
        s_rgb[i * 3 + 1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
        s_rgb[i * 3 + 2] = (uint8_t)((c & 31) * 255 / 31);
    }
    fwrite(s_rgb, 1, sizeof(s_rgb), s_vid_f);
}

static void write_audio_chunk(int num_samples) {
    const float inv_sr = 1.0f / 16000.0f;
    int16_t pcm[1024];
    int left = num_samples;
    while (left > 0) {
        int n = left > 1024 ? 1024 : left;
        for (int i = 0; i < n; i++) {
            float m = pb_music_next_sample(s_cur_track, s_cur_hurry, inv_sr) * 1.35f;
            float s = synth_sfx_sample(inv_sr);
            float v = m + s;
            if (v > 0.95f) v = 0.95f;
            if (v < -0.95f) v = -0.95f;
            pcm[i] = (int16_t)(v * 30000.0f);
        }
        fwrite(pcm, sizeof(int16_t), (size_t)n, s_aud_f);
        left -= n;
    }
}

static uint32_t s_ai_rng = 0x5150FACEu;
static int s_fl_hold = 0, s_fr_hold = 0, s_fl_cd = 0, s_fr_cd = 0;

static void step_sim_frame(pb_state_t *st, bool ai_flippers, bool emit_frame) {
    // 2 physics ticks at 60Hz per 30fps video frame!
    const float dt = 1.0f / 60.0f;
    for (int sub = 0; sub < 2; sub++) {
        if (ai_flippers && st->mode == PB_MODE_PLAY) {
            if (s_fl_hold > 0) s_fl_hold--;
            if (s_fr_hold > 0) s_fr_hold--;
            if (s_fl_cd > 0) s_fl_cd--;
            if (s_fr_cd > 0) s_fr_cd--;
            for (int bi = 0; bi < PB_MAX_BALLS; bi++) {
                const pb_ball_t *b = &st->balls[bi];
                if (!b->active || b->in_shooter || b->captured || b->z_layer != 0) continue;
                if (s_fl_cd == 0 && b->x >= 136.0f && b->x <= 233.0f &&
                    b->y >= 722.0f && b->y <= 788.0f && b->vy > -20.0f) {
                    s_ai_rng = s_ai_rng * 1664525u + 1013904223u;
                    if (b->y >= 738.0f || b->x > 184.0f) {
                        s_fl_hold = 9 + (int)(s_ai_rng & 3);
                        s_fl_cd = 13;
                    }
                }
                if (s_fr_cd == 0 && b->x >= 233.0f && b->x <= 330.0f &&
                    b->y >= 722.0f && b->y <= 788.0f && b->vy > -20.0f) {
                    s_ai_rng = s_ai_rng * 1664525u + 1013904223u;
                    if (b->y >= 738.0f || b->x < 282.0f) {
                        s_fr_hold = 9 + (int)(s_ai_rng & 3);
                        s_fr_cd = 13;
                    }
                }
            }
            st->flip_l_cmd = (s_fl_hold > 0);
            st->flip_r_cmd = (s_fr_hold > 0);
        } else {
            st->flip_l_cmd = false;
            st->flip_r_cmd = false;
        }
        pb_physics_step(st, dt);
        pb_rules_update(st, dt);
    }
    if (emit_frame) {
        write_video_frame(st);
        // 16000 / 30 = 533.333 samples/frame (exact 16000 every 3 frames)
        static int s_fidx = 0;
        write_audio_chunk((s_fidx % 3 == 0) ? 534 : 533);
        s_fidx++;
    }
}

int main(void) {
    pb_host_set_audio_hooks(vid_hook_sfx, vid_hook_music);
    app_pinball.init();
    pb_state_t *st = pb_get_state();

    s_vid_f = fopen("/tmp/pb_video.rgb", "wb");
    s_aud_f = fopen("/tmp/pb_audio.pcm", "wb");
    if (!s_vid_f || !s_aud_f) {
        fprintf(stderr, "Failed to open /tmp output files\n");
        return 1;
    }

    // === SCENE 1 (0.0s - 1.5s): Plunger Pull & Spring Launch + Smooth Horizontal Pan ===
    pb_rules_init_game(st);
    st->rng = 0x2026CAFEu;
    pb_music_reset();
    for (int f = 0; f < 30; f++) { // 1.0s smooth spring pull
        st->plunger_dragging = true;
        st->plunger_pull = 0.25f + 0.62f * ((float)f / 29.0f);
        step_sim_frame(st, false, true);
    }
    st->plunger_dragging = false;
    pb_physics_launch_plunger(st, 0.87f);

    // === SCENE 2 (1.0s - 6.5s): Full-Width Active Play — T-O-M, Cathedral, Flippers & Trunk! ===
    for (int f = 0; f < 165; f++) {
        step_sim_frame(st, true, true);
    }

    // === SCENE 3 (6.5s - 11.0s): 2099 Epoch + 3-Ball TRUNK MULTIBALL Madness! ===
    st->epoch = PB_EPOCH_2099;
    pb_rules_start_multiball(st);
    for (int f = 0; f < 135; f++) {
        if (st->mode != PB_MODE_PLAY) break;
        step_sim_frame(st, true, true);
    }

    // === SCENE 4 (11.0s - 13.8s): Act VI Midnight Madness — Live Tracking Spotlights! ===
    st->epoch = PB_EPOCH_1895;
    st->multiball_active = false;
    st->ball_save_timer = 12.0f;
    pb_rules_start_act(st, PB_ACT_MIDNIGHT);
    for (int f = 0; f < 84; f++) {
        if (st->mode != PB_MODE_PLAY) break;
        step_sim_frame(st, true, true);
    }

    // === SCENE 5 (13.8s - 17.5s): End-of-Game Arcade Match Sequence -> MATCH! FREE REPLAY! ===
    st->active_act = PB_ACT_NONE;
    st->ball_num = 3;
    st->score = (st->score / 100u) * 100u + 40u;
    if (st->score < 1200000u) st->score = 1842540u;
    st->mode = PB_MODE_MATCH;
    st->match_target = 40;
    st->match_steps_left = 14;
    st->match_display = (40 + 100 - (14 % 10) * 10) % 100;
    st->match_tick_timer = 0.06f;
    st->match_settled = false;
    st->match_won = false;
    pb_rules_update_music(st);
    for (int f = 0; f < 115; f++) {
        step_sim_frame(st, false, true);
        if (st->mode == PB_MODE_PLAY) break; // Stop right after Free Replay trigger!
    }
    // Hold 0.4s on fresh Free Replay splash
    for (int f = 0; f < 12; f++) {
        step_sim_frame(st, false, true);
    }

    fclose(s_vid_f);
    fclose(s_aud_f);
    printf("Recorded raw gameplay video & audio successfully!\n");
    return 0;
}
