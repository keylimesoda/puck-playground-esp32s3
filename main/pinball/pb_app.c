#include "apps.h"
#include "audio.h"
#include "board.h"
#include "pb_types.h"

#include <math.h>
#include <string.h>

static pb_state_t s_st;
static bool s_inited = false;
static float s_imu_nudge_cd = 0.0f;

#ifdef PINBALL_HOST_TEST
static void (*s_host_sfx_cb)(sfx_kind_t, float, float) = NULL;
static void (*s_host_music_cb)(int, bool) = NULL;

pb_state_t *pb_get_state(void) {
    return &s_st;
}

void pb_host_set_audio_hooks(void (*sfx_cb)(sfx_kind_t, float, float),
                             void (*music_cb)(int, bool)) {
    s_host_sfx_cb = sfx_cb;
    s_host_music_cb = music_cb;
}

void audio_play_sfx(sfx_kind_t kind, float pitch, float gain) {
    if (s_host_sfx_cb) s_host_sfx_cb(kind, pitch, gain);
}

void audio_set_music(int track_id, bool hurry) {
    if (s_host_music_cb) s_host_music_cb(track_id, hurry);
}

void audio_set_custom_music_cb(audio_music_cb_t cb) {
    (void)cb;
}
#endif

static void pb_init(void) {
    if (s_inited) return;
    s_inited = true;
    memset(&s_st, 0, sizeof(s_st));
    pb_rules_init_game(&s_st);
    pb_render_init(&s_st);
}

static void pb_enter(void) {
    if (!s_inited) pb_init();
    audio_set_custom_music_cb(pb_music_next_sample);
    pb_music_reset();
    if (s_st.mode == PB_MODE_GAME_OVER) {
        pb_rules_init_game(&s_st);
    }
    s_st.music_track = PB_TRACK_OFF;
    pb_rules_update_music(&s_st);
}

static void pb_update(const board_input_t *in, const audio_analysis_t *aud,
                      float dt, bool double_tap, bool single_tap) {
    (void)aud;
    (void)double_tap;
    if (!s_inited) pb_init();

    // Clamp dt for stable physics
    if (dt < 0.001f) dt = 0.001f;
    if (dt > 0.05f) dt = 0.05f;

    if (s_st.mode == PB_MODE_GAME_OVER) {
        s_st.flip_l_cmd = false;
        s_st.flip_r_cmd = false;
        if (single_tap || double_tap || (in && in->touching && s_st.time_sec > 0.6f)) {
            pb_rules_init_game(&s_st);
        } else {
            pb_rules_update(&s_st, dt);
        }
        return;
    }

    if (s_st.mode == PB_MODE_MATCH) {
        s_st.flip_l_cmd = false;
        s_st.flip_r_cmd = false;
        if (single_tap && !s_st.match_settled) {
            // Tap to snap match wheel to its final result immediately
            s_st.match_steps_left = 1;
            s_st.match_display = (s_st.match_target + 90) % 100;
            s_st.match_tick_timer = 0.0f;
        }
        pb_rules_update(&s_st, dt);
        return;
    }

    if (s_st.mode == PB_MODE_BONUS_TALLY) {
        s_st.flip_l_cmd = false;
        s_st.flip_r_cmd = false;
        if (in && in->touching && !s_st.bonus_done) {
            // Fast-forward tally on touch
            uint32_t rem = s_st.bonus_target - s_st.bonus_counted;
            s_st.bonus_counted = s_st.bonus_target;
            s_st.score += rem;
            if (s_st.score > s_st.high_score) s_st.high_score = s_st.score;
            s_st.bonus_done = true;
            s_st.bonus_timer = 0.55f;
            audio_play_sfx(SFX_BONUS_DING, 1.25f, 0.78f);
        }
        pb_rules_update(&s_st, dt);
        return;
    }

    // --- Active Play Touch Routing (2-Finger Multi-Touch + Right-Side Plunger) ---
    bool waiting_shooter = pb_physics_ball_waiting_in_shooter(&s_st);
    bool left_down = false;
    bool right_down = false;
    bool plunger_touch_now = false;
    int plunger_ty = 0;

    if (in && in->touching) {
        int n = in->touch_count;
        if (n < 1) n = 1;
        if (n > 2) n = 2;
        for (int i = 0; i < n; i++) {
            int tx = (i == 0 && in->touch_count == 0) ? in->x : in->tx[i];
            int ty = (i == 0 && in->touch_count == 0) ? in->y : in->ty[i];
            if (waiting_shooter && tx > 310) {
                plunger_touch_now = true;
                plunger_ty = ty;
            } else if (tx < LCD_CX) {
                left_down = true;
            } else {
                right_down = true;
            }
        }
    }

    // Plunger drag & spring release
    if (waiting_shooter) {
        if (plunger_touch_now) {
            if (!s_st.plunger_dragging) {
                s_st.plunger_dragging = true;
                s_st.plunger_drag_y0 = plunger_ty;
                s_st.plunger_pull = 0.25f;
                audio_play_sfx(SFX_CLICK, 0.90f, 0.35f);
            } else {
                float dy = (float)(plunger_ty - s_st.plunger_drag_y0);
                float pull = 0.25f + (dy / 96.0f) * 0.75f;
                if (pull < 0.25f) pull = 0.25f;
                if (pull > 1.0f) pull = 1.0f;
                s_st.plunger_pull = pull;
            }
        } else if (s_st.plunger_dragging) {
            s_st.plunger_dragging = false;
            float launch_pull = (s_st.plunger_pull < 0.32f) ? 0.65f : s_st.plunger_pull;
            pb_physics_launch_plunger(&s_st, launch_pull);
        }
    } else {
        s_st.plunger_dragging = false;
        s_st.plunger_pull = 0.0f;
    }

    s_st.flip_l_cmd = left_down;
    s_st.flip_r_cmd = right_down;

    // --- QMI8658 IMU Nudge & Mechanical Tilt ---
    if (s_imu_nudge_cd > 0.0f) s_imu_nudge_cd -= dt;
    if (in && in->imu_ok && in->shake > 0.72f && s_imu_nudge_cd <= 0.0f && !waiting_shooter) {
        s_imu_nudge_cd = 0.28f;
        pb_physics_nudge(&s_st, in->ax, in->ay);
    }

    // Step 720 Hz physics & rules
    pb_physics_step(&s_st, dt);
    pb_rules_update(&s_st, dt);
}

static void pb_render(uint16_t *fb) {
    if (!s_inited) pb_init();
    pb_render_frame(&s_st, fb);
}

const playground_app_t app_pinball = {
    .name = "CLOCKWORK THEATRE",
    .subtitle = "ARCADE PINBALL",
    .mute_sfx = false,
    .no_long_press_calib = true,
    .init = pb_init,
    .enter = pb_enter,
    .update = pb_update,
    .render = pb_render,
    .get_dirty_rect = NULL,
};
