#include "pb_types.h"
#include "gfx.h"
#include "nvs.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static inline uint32_t next_rng(pb_state_t *st) {
    st->rng = st->rng * 1664525u + 1013904223u;
    return st->rng;
}

static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static const char *kEpochNames[PB_EPOCH_COUNT] = {
    "1895 GRAND OPERA",
    "1969 ELECTRIC MIRROR",
    "2099 NEON AUTOMATA",
    "ASTRAL SINGULARITY",
};

static const char *kActNames[7] = {
    "",
    "ACT I: VANISHING",
    "ACT II: MIRROR",
    "ACT III: GEARWORKS",
    "ACT IV: TIME WARP",
    "ACT V: HOCUS POCUS",
    "ACT VI: MIDNIGHT",
};

void pb_rules_load_highscore(pb_state_t *st) {
    nvs_handle_t h = 0;
    uint32_t v = 0;
    if (nvs_open("pg", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u32(h, "pb_hi", &v) == ESP_OK && v > st->high_score) {
            st->high_score = v;
        }
        nvs_close(h);
    }
}

void pb_rules_save_highscore(pb_state_t *st) {
    nvs_handle_t h = 0;
    if (nvs_open("pg", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, "pb_hi", st->high_score);
        nvs_commit(h);
        nvs_close(h);
    }
}

void pb_rules_dmd(pb_state_t *st, const char *title, const char *sub, float dur) {
    snprintf(st->dmd_title, sizeof(st->dmd_title), "%s", title ? title : "");
    snprintf(st->dmd_sub, sizeof(st->dmd_sub), "%s", sub ? sub : "");
    st->dmd_timer = dur;
}

void pb_rules_spawn_sparks(pb_state_t *st, float x, float y, int count, uint16_t color) {
    for (int i = 0; i < count; i++) {
        pb_spark_t *sp = &st->sparks[st->spark_head % PB_MAX_SPARKS];
        st->spark_head++;
        float ang = (float)(next_rng(st) & 0xFFFF) * (6.2831853f / 65536.0f);
        float spd = 80.0f + (float)(next_rng(st) & 0xFF) * 0.9f;
        sp->x = x;
        sp->y = y;
        sp->vx = cosf(ang) * spd;
        sp->vy = sinf(ang) * spd;
        sp->life = 0.28f + (float)(next_rng(st) & 0xFF) * (0.28f / 255.0f);
        sp->color = color;
    }
}

void pb_rules_add_score(pb_state_t *st, uint32_t pts) {
    if (st->tilted) return;
    uint32_t mult = 1;
    if (st->active_act == PB_ACT_SILVER_MIRROR) mult = 3;
    else if (st->active_act == PB_ACT_HOCUS_POCUS) mult = 2;
    if (st->wizard_active) mult *= 2;
    st->score += pts * mult;
    if (st->score > st->high_score) {
        st->high_score = st->score;
    }
}

void pb_rules_update_music(pb_state_t *st) {
    pb_music_track_t want = PB_TRACK_OFF;
    bool hurry = false;

    if (st->mode == PB_MODE_GAME_OVER || st->mode == PB_MODE_MATCH) {
        want = PB_TRACK_OFF;
    } else if (st->mode == PB_MODE_BONUS_TALLY) {
        want = PB_TRACK_OFF;
    } else if (st->tilted) {
        want = PB_TRACK_OFF;
    } else if (st->wizard_active) {
        want = PB_TRACK_WIZARD;
        hurry = (st->wizard_timer < 12.0f);
    } else if (st->multiball_active) {
        want = PB_TRACK_MULTIBALL;
        hurry = false;
    } else if (st->active_act == PB_ACT_MIDNIGHT) {
        want = PB_TRACK_MULTIBALL;
        hurry = (st->act_timer < 10.0f);
    } else if (st->active_act == PB_ACT_SILVER_MIRROR ||
               st->active_act == PB_ACT_GEARWORKS ||
               st->active_act == PB_ACT_TIME_WARP) {
        want = PB_TRACK_RUSH;
        hurry = (st->act_timer < 10.0f);
    } else if (st->active_act == PB_ACT_VANISHING ||
               st->active_act == PB_ACT_HOCUS_POCUS) {
        want = PB_TRACK_SHADOWS;
        hurry = (st->act_timer < 10.0f);
    } else if (pb_physics_ball_waiting_in_shooter(st) && pb_physics_active_ball_count(st) == 1) {
        want = PB_TRACK_PLUNGER;
    } else {
        want = PB_TRACK_STAGE;
    }

    if (want != st->music_track || hurry != st->music_hurry) {
        st->music_track = want;
        st->music_hurry = hurry;
        audio_set_music((int)want, hurry);
    }
}

void pb_rules_advance_epoch(pb_state_t *st) {
    st->epoch = (pb_epoch_t)((st->epoch + 1) % PB_EPOCH_COUNT);
    st->epoch_energy = 0;
    st->gi_flash = 1.0f;
    pb_rules_add_score(st, 50000);
    audio_play_sfx(SFX_WIN, 1.05f, 0.78f);
    pb_rules_dmd(st, "TIME SHIFT!", kEpochNames[st->epoch], 2.4f);
}

static void rotate_trunk_to(pb_state_t *st, int face) {
    st->trunk_face = face & 3;
    // Always advance smoothly forward (positive angle) so it visually spins
    float base = floorf(st->trunk_target_angle / (2.0f * (float)M_PI)) * (2.0f * (float)M_PI);
    float cand = base + (float)st->trunk_face * ((float)M_PI * 0.5f);
    if (cand <= st->trunk_target_angle + 0.01f) {
        cand += 2.0f * (float)M_PI;
    }
    st->trunk_target_angle = cand;
}

void pb_rules_start_act(pb_state_t *st, pb_act_t act) {
    if (act < PB_ACT_VANISHING || act > PB_ACT_MIDNIGHT) return;
    st->active_act = act;
    st->act_duration = 35.0f;
    st->act_timer = 35.0f;
    st->act_progress = 0;
    st->acts_played_mask |= (uint8_t)(1u << (int)act);
    st->illusions_this_ball++;
    st->total_acts_started++;
    st->act_ready_at_trunk = false;
    st->gi_flash = 0.85f;
    audio_play_sfx(SFX_MAGNET, 1.1f, 0.75f);

    switch (act) {
        case PB_ACT_VANISHING:
            st->act_goal = 3;
            rotate_trunk_to(st, 3);
            pb_rules_dmd(st, "ACT I: VANISHING", "SHOOT 3 SHARD SHOTS!", 2.4f);
            break;
        case PB_ACT_SILVER_MIRROR:
            st->act_goal = 2;
            pb_rules_dmd(st, "ACT II: MIRROR", "BLIND 3X! RAMP TO SHATTER", 2.6f);
            break;
        case PB_ACT_GEARWORKS:
            st->act_goal = 4;
            pb_rules_dmd(st, "ACT III: GEARWORKS", "4 TRUNK BASHES -> EPOCH!", 2.5f);
            break;
        case PB_ACT_TIME_WARP:
            st->act_goal = 4;
            pb_rules_dmd(st, "ACT IV: TIME WARP", "0.6X TIME! 5X RAMPS/SPIN", 2.5f);
            break;
        case PB_ACT_HOCUS_POCUS:
            st->act_goal = 10;
            st->hocus_arc_flash = 1.0f;
            pb_rules_dmd(st, "ACT V: HOCUS POCUS", "OUTLANE MAGNETS + FRENZY", 2.5f);
            break;
        case PB_ACT_MIDNIGHT:
            st->act_goal = 3;
            if (pb_physics_active_ball_count(st) < 2) {
                for (int i = 0; i < PB_MAX_BALLS; i++) {
                    if (!st->balls[i].active) {
                        pb_physics_spawn_auto_ball(st, i);
                        break;
                    }
                }
            }
            st->ball_save_timer = fmaxf(st->ball_save_timer, 12.0f);
            pb_rules_dmd(st, "ACT VI: MIDNIGHT", "12:00 SPOTLIGHT 2-BALL!", 2.6f);
            break;
        default:
            break;
    }

    // Queue next unplayed act
    int next = ((int)act % 6) + 1;
    st->next_act_queued = next;
    pb_rules_update_music(st);
}

void pb_rules_start_multiball(pb_state_t *st) {
    st->multiball_active = true;
    st->trunk_locks = 0;
    st->total_multiballs++;
    st->ball_save_timer = fmaxf(st->ball_save_timer, 15.0f);
    st->gi_flash = 1.0f;
    rotate_trunk_to(st, 3); // Keep Portal open for Super Jackpots!

    int active = pb_physics_active_ball_count(st);
    for (int i = 0; i < PB_MAX_BALLS && active < 3; i++) {
        if (!st->balls[i].active) {
            pb_physics_spawn_auto_ball(st, i);
            active++;
        }
    }
    audio_play_sfx(SFX_WIN, 1.0f, 0.85f);
    pb_rules_dmd(st, "TRUNK MULTIBALL!", "RAMPS = JACKPOT!", 2.8f);
    pb_rules_update_music(st);
}

void pb_rules_start_wizard(pb_state_t *st) {
    st->wizard_active = true;
    st->wizard_timer = 45.0f;
    st->multiball_active = true;
    st->epoch = PB_EPOCH_ASTRAL;
    st->ball_save_timer = 15.0f;
    st->hocus_arc_flash = 1.0f;
    st->gi_flash = 1.0f;
    rotate_trunk_to(st, 3);

    int active = pb_physics_active_ball_count(st);
    for (int i = 0; i < PB_MAX_BALLS && active < 4; i++) {
        if (!st->balls[i].active) {
            pb_physics_spawn_auto_ball(st, i);
            active++;
        }
    }
    audio_play_sfx(SFX_WIN, 1.15f, 0.90f);
    pb_rules_dmd(st, "GRAND FINALE!", "4-BALL ASTRAL WIZARD!", 3.2f);
    pb_rules_update_music(st);
}

static bool all_six_acts_played(const pb_state_t *st) {
    return (st->acts_played_mask & 0x7Eu) == 0x7Eu;
}

static void complete_active_act(pb_state_t *st) {
    uint32_t reward = 75000;
    pb_rules_add_score(st, reward);
    st->gi_flash = 0.95f;
    audio_play_sfx(SFX_WIN, 1.12f, 0.82f);

    pb_act_t finished = st->active_act;
    st->active_act = PB_ACT_NONE;
    st->act_timer = 0.0f;

    if (finished == PB_ACT_GEARWORKS) {
        pb_rules_advance_epoch(st);
    } else if (finished == PB_ACT_SILVER_MIRROR) {
        pb_rules_dmd(st, "MIRROR SHATTERED!", "+75,000 ILLUSION CLEAR", 2.2f);
    } else {
        pb_rules_dmd(st, "ILLUSION COMPLETE!", "+75,000 BONUS", 2.2f);
    }

    if (all_six_acts_played(st) && !st->wizard_active) {
        pb_rules_start_wizard(st);
    }
    pb_rules_update_music(st);
}

void pb_rules_init_game(pb_state_t *st) {
    uint32_t saved_hi = st->high_score;
    int saved_baked = st->baked_epoch;
    memset(st, 0, sizeof(*st));
    st->high_score = saved_hi;
    st->baked_epoch = saved_baked;
    st->rng = 0xC0FFEE42u;

    pb_physics_build_geometry(st);
    pb_rules_load_highscore(st);

    st->mode = PB_MODE_PLAY;
    st->ball_num = 1;
    st->total_balls = 3;
    st->epoch = PB_EPOCH_1895;
    st->next_act_queued = 1;
    st->act_ready_at_trunk = false;
    st->kickback_lit = true; // Start Ball 1 with Left Kickback lit for player joy!
    st->cam_x = PB_CAM_X_MAX;
    st->cam_vx = 0.0f;
    st->cam_y = PB_CAM_MAX;
    st->flip_l_ang = PB_FLIP_REST_RAD;
    st->flip_r_ang = PB_FLIP_REST_RAD;

    pb_rules_start_ball(st);
    pb_rules_dmd(st, "CLOCKWORK THEATRE", "PULL PLUNGER TO PLAY", 2.6f);
}

void pb_rules_start_ball(pb_state_t *st) {
    st->mode = PB_MODE_PLAY;
    st->bonus_mult = 1;
    st->ramps_this_ball = 0;
    st->illusions_this_ball = 0;
    st->tilted = false;
    st->tilt_warnings = 0;
    st->tilt_bob = 0.0f;
    st->multiball_active = false;
    st->wizard_active = false;
    st->active_act = PB_ACT_NONE;
    st->act_timer = 0.0f;
    st->skill_shot_armed = true;
    st->skill_shot_lane = (int)(next_rng(st) % 3);
    st->ball_save_timer = 12.0f;

    for (int i = 0; i < PB_MAX_BALLS; i++) st->balls[i].active = false;
    for (int i = 0; i < 3; i++) st->tom_lit[i] = false;
    for (int i = 0; i < 4; i++) st->time_drops[i].dropped = false;
    st->time_reset_timer = 0.0f;

    pb_physics_spawn_ball_in_shooter(st, 0);
    st->cam_x = PB_CAM_X_MAX;
    st->cam_vx = 0.0f;
    st->cam_y = PB_CAM_MAX;
    st->cam_vy = 0.0f;
    pb_rules_update_music(st);
}

void pb_rules_on_flipper_lane_shift(pb_state_t *st, int dir) {
    if (st->tilted) return;
    if (dir < 0) {
        bool tmp = st->tom_lit[0];
        st->tom_lit[0] = st->tom_lit[1];
        st->tom_lit[1] = st->tom_lit[2];
        st->tom_lit[2] = tmp;
        if (st->skill_shot_armed) st->skill_shot_lane = (st->skill_shot_lane + 2) % 3;
    } else {
        bool tmp = st->tom_lit[2];
        st->tom_lit[2] = st->tom_lit[1];
        st->tom_lit[1] = st->tom_lit[0];
        st->tom_lit[0] = tmp;
        if (st->skill_shot_armed) st->skill_shot_lane = (st->skill_shot_lane + 1) % 3;
    }
}

void pb_rules_on_tom_lane(pb_state_t *st, int lane) {
    if (lane < 0 || lane > 2) return;
    st->tom_flash[lane] = 1.0f;
    float lx = 191.0f + lane * 46.0f;
    pb_rules_spawn_sparks(st, lx, 122.0f, 5, gfx_rgb(255, 224, 110));

    if (st->skill_shot_armed) {
        st->skill_shot_armed = false;
        if (lane == st->skill_shot_lane) {
            pb_rules_add_score(st, 25000);
            audio_play_sfx(SFX_WIN, 1.2f, 0.72f);
            pb_rules_dmd(st, "SKILL SHOT!", "+25,000 BULLSEYE!", 1.8f);
        } else {
            pb_rules_add_score(st, 5000);
            audio_play_sfx(SFX_CLICK, 1.3f, 0.55f);
        }
    } else {
        pb_rules_add_score(st, 2510);
        audio_play_sfx(SFX_CLICK, 1.15f + lane * 0.14f, 0.45f);
    }

    st->tom_lit[lane] = true;
    if (st->tom_lit[0] && st->tom_lit[1] && st->tom_lit[2]) {
        st->tom_lit[0] = st->tom_lit[1] = st->tom_lit[2] = false;
        if (st->bonus_mult < 6) st->bonus_mult++;
        pb_rules_add_score(st, 15000);
        audio_play_sfx(SFX_BONUS_DING, 1.05f, 0.72f);
        char sub[32];
        snprintf(sub, sizeof(sub), "BONUS MULT NOW %dX!", st->bonus_mult);
        pb_rules_dmd(st, "T-O-M COMPLETE!", sub, 1.8f);
    }
}

void pb_rules_on_bumper(pb_state_t *st, int idx, float bx, float by) {
    if (idx < 0 || idx > 2) return;
    st->bumpers[idx].flash = 1.0f;
    st->total_bumper_hits++;
    st->skill_shot_armed = false;

    uint32_t pts = (st->active_act == PB_ACT_GEARWORKS) ? 6030 : (uint32_t)(2510 + idx * 20);
    if (st->active_act == PB_ACT_HOCUS_POCUS) pts += 4000;
    pb_rules_add_score(st, pts);

    audio_play_sfx(SFX_BUMPER, st->bumpers[idx].base_pitch, 0.68f);
    uint16_t col = (st->active_act == PB_ACT_GEARWORKS) ? gfx_rgb(90, 240, 255) : gfx_rgb(255, 200, 95);
    pb_rules_spawn_sparks(st, bx, by, 6, col);

    if (st->active_act == PB_ACT_HOCUS_POCUS) {
        st->act_progress++;
        if (st->act_progress >= st->act_goal) complete_active_act(st);
    }
}

void pb_rules_on_sling(pb_state_t *st, int side, float bx, float by) {
    if (side < 0 || side > 1) return;
    st->sling_flash[side] = 1.0f;
    pb_rules_add_score(st, (st->active_act == PB_ACT_HOCUS_POCUS) ? 5030 : 1230);
    audio_play_sfx(SFX_SLING, side == 0 ? 0.96f : 1.08f, 0.62f);
    pb_rules_spawn_sparks(st, bx, by, 5, gfx_rgb(255, 228, 150));
}

void pb_rules_on_trunk_bash(pb_state_t *st, float bx, float by) {
    st->trunk_flash = 1.0f;
    st->trunk_hits++;
    st->total_trunk_spins++;
    st->skill_shot_armed = false;

    // Rotate 90 degrees smoothly on every bash!
    rotate_trunk_to(st, (st->trunk_face + 1) & 3);
    pb_rules_add_score(st, 15000);
    audio_play_sfx(SFX_TRUNK, 0.95f + (float)(st->trunk_face) * 0.08f, 0.78f);
    pb_rules_spawn_sparks(st, bx, by, 9, gfx_rgb(255, 200, 90));

    if (st->active_act == PB_ACT_GEARWORKS) {
        st->act_progress++;
        char sub[32];
        snprintf(sub, sizeof(sub), "GEAR BASH %d / %d", st->act_progress, st->act_goal);
        pb_rules_dmd(st, "GEARWORKS STORM!", sub, 1.3f);
        if (st->act_progress >= st->act_goal) {
            complete_active_act(st);
        }
    } else if (st->trunk_face == 3) {
        pb_rules_dmd(st, "PORTAL OPEN!", "SHOOT TRUNK TO LOCK!", 1.8f);
    } else {
        char sub[32];
        snprintf(sub, sizeof(sub), "BASHES: %d  PORTAL SOON", st->trunk_hits);
        pb_rules_dmd(st, "MAGIC TRUNK!", sub, 1.1f);
    }
}

void pb_rules_on_trunk_portal(pb_state_t *st, int ball_idx) {
    (void)ball_idx;
    st->trunk_flash = 1.0f;
    st->gi_flash = 0.75f;
    audio_play_sfx(SFX_MAGNET, 1.18f, 0.80f);
    pb_rules_spawn_sparks(st, PB_TRUNK_X, PB_TRUNK_Y + 20.0f, 14, gfx_rgb(90, 245, 255));

    if (st->wizard_active) {
        st->jackpots_collected++;
        uint32_t jp = 150000u + (uint32_t)st->jackpots_collected * 50000u;
        pb_rules_add_score(st, jp);
        char sub[32];
        snprintf(sub, sizeof(sub), "+%lu ASTRAL SUPER!", (unsigned long)jp);
        pb_rules_dmd(st, "WIZARD JACKPOT!", sub, 2.0f);
        return;
    }

    if (st->multiball_active) {
        st->jackpots_collected++;
        pb_rules_add_score(st, 150000);
        audio_play_sfx(SFX_WIN, 1.25f, 0.85f);
        pb_rules_dmd(st, "SUPER JACKPOT!", "+150,000 TRUNK PORTAL!", 2.2f);
        return;
    }

    if (st->active_act == PB_ACT_VANISHING || st->active_act == PB_ACT_MIDNIGHT) {
        st->act_progress++;
        pb_rules_add_score(st, 35000);
        if (st->act_progress >= st->act_goal) {
            complete_active_act(st);
        } else {
            char sub[32];
            snprintf(sub, sizeof(sub), "SHARD %d/%d CAPTURED", st->act_progress & 7, st->act_goal & 7);
            pb_rules_dmd(st, kActNames[st->active_act], sub, 1.6f);
        }
        return;
    }

    // If an Illusion Act is queued and ready, start it!
    if (st->act_ready_at_trunk && st->active_act == PB_ACT_NONE) {
        pb_act_t next = (pb_act_t)((st->next_act_queued >= 1 && st->next_act_queued <= 6)
                                   ? st->next_act_queued : 1);
        pb_rules_start_act(st, next);
        return;
    }

    // Otherwise Lock ball toward 3-Ball Trunk Multiball!
    st->trunk_locks++;
    pb_rules_add_score(st, 30000);
    if (st->trunk_locks >= 3) {
        pb_rules_start_multiball(st);
    } else {
        char title[28];
        snprintf(title, sizeof(title), "BALL %d LOCKED!", st->trunk_locks);
        pb_rules_dmd(st, title, (st->trunk_locks == 2) ? "1 MORE FOR MULTIBALL!" : "SHOOT TRUNK AGAIN!", 2.0f);
        rotate_trunk_to(st, 0); // Close trunk so player bashes to reopen
    }
}

void pb_rules_on_ramp_complete(pb_state_t *st, int ramp_id) {
    st->ramps_this_ball++;
    st->total_ramps++;
    uint32_t pts = (st->active_act == PB_ACT_TIME_WARP) ? 100000 : 20000;
    pb_rules_add_score(st, pts);
    audio_play_sfx(SFX_BONUS_DING, ramp_id == 1 ? 1.0f : 1.18f, 0.72f);

    if (st->multiball_active || st->wizard_active) {
        st->jackpots_collected++;
        pb_rules_add_score(st, 100000);
        audio_play_sfx(SFX_WIN, 1.1f, 0.80f);
        pb_rules_dmd(st, "RAMP JACKPOT!", "+100,000! SHOOT TRUNK!", 2.0f);
        return;
    }

    if (st->active_act == PB_ACT_SILVER_MIRROR) {
        st->act_progress++;
        if (st->act_progress >= st->act_goal) {
            complete_active_act(st);
        } else {
            pb_rules_dmd(st, "MIRROR CRACKED!", "1 MORE RAMP TO SHATTER!", 1.8f);
        }
        return;
    }

    if (st->active_act == PB_ACT_VANISHING ||
        st->active_act == PB_ACT_TIME_WARP ||
        st->active_act == PB_ACT_MIDNIGHT) {
        st->act_progress++;
        if (st->act_progress >= st->act_goal) {
            complete_active_act(st);
            return;
        }
    }

    pb_rules_dmd(st, (ramp_id == 1) ? "GRAND BALCONY!" : "TIME VORTEX!",
                 (st->active_act == PB_ACT_TIME_WARP) ? "+100,000 5X WARP!" : "+20,000 WIREFORM", 1.5f);
}

void pb_rules_on_time_drop(pb_state_t *st, int idx) {
    if (idx < 0 || idx >= 4 || st->time_drops[idx].dropped) return;
    st->time_drops[idx].dropped = true;
    st->time_drops[idx].flash = 1.0f;
    pb_rules_add_score(st, 12000);
    audio_play_sfx(SFX_DROP, 0.92f + idx * 0.10f, 0.72f);
    pb_rules_spawn_sparks(st, st->time_drops[idx].x + 6.0f, st->time_drops[idx].y, 7, gfx_rgb(255, 215, 110));

    bool all_down = true;
    for (int i = 0; i < 4; i++) {
        if (!st->time_drops[i].dropped) all_down = false;
    }
    if (all_down) {
        st->time_reset_timer = 0.85f;
        st->kickback_lit = true;
        st->act_ready_at_trunk = true;
        rotate_trunk_to(st, 3); // Swing Portal open to invite Act Start!
        pb_rules_add_score(st, 50000);
        audio_play_sfx(SFX_WIN, 1.08f, 0.78f);
        pb_rules_dmd(st, "T-I-M-E CLEARED!", "KICKBACK + ACT AT TRUNK!", 2.2f);
    }
}

void pb_rules_on_magic_standup(pb_state_t *st, int idx) {
    if (idx < 0 || idx >= 5) return;
    st->magic_standups[idx].dropped = true; // used as "lit" state for standups
    st->magic_standups[idx].flash = 1.0f;
    pb_rules_add_score(st, 8000);
    audio_play_sfx(SFX_CLACK, 1.0f + idx * 0.08f, 0.65f);
    pb_rules_spawn_sparks(st, st->magic_standups[idx].x - 6.0f, st->magic_standups[idx].y, 6, gfx_rgb(255, 115, 145));

    bool all_lit = true;
    for (int i = 0; i < 5; i++) {
        if (!st->magic_standups[i].dropped) all_lit = false;
    }
    if (all_lit) {
        for (int i = 0; i < 5; i++) st->magic_standups[i].dropped = false;
        st->trapdoor_open = true;
        st->trapdoor_flash = 1.0f;
        pb_rules_add_score(st, 35000);
        audio_play_sfx(SFX_TRUNK, 1.25f, 0.75f);
        pb_rules_dmd(st, "TRAPDOOR OPEN!", "SHOOT BASEMENT MYSTERY!", 2.2f);
    }
}

void pb_rules_on_trapdoor(pb_state_t *st, int ball_idx) {
    (void)ball_idx;
    st->trapdoor_open = false;
    st->trapdoor_flash = 1.0f;
    audio_play_sfx(SFX_HOLE, 1.0f, 0.75f);
    pb_rules_spawn_sparks(st, PB_TRAPDOOR_X, PB_TRAPDOOR_Y, 12, gfx_rgb(255, 175, 65));

    // Cycle Mystery Awards cleanly so every visit feels exciting!
    int award = (st->mystery_cursor++) % 4;
    if (award == 0 && st->active_act == PB_ACT_NONE) {
        pb_act_t next = (pb_act_t)((st->next_act_queued >= 1 && st->next_act_queued <= 6)
                                   ? st->next_act_queued : 1);
        pb_rules_start_act(st, next);
    } else if (award == 1) {
        st->trunk_locks++;
        pb_rules_add_score(st, 50000);
        if (st->trunk_locks >= 3) {
            pb_rules_start_multiball(st);
        } else {
            pb_rules_dmd(st, "BASEMENT MYSTERY!", "INSTANT TRUNK LOCK!", 2.0f);
        }
    } else if (award == 2) {
        pb_rules_add_score(st, 100000);
        audio_play_sfx(SFX_WIN, 1.15f, 0.78f);
        pb_rules_dmd(st, "BASEMENT MYSTERY!", "+100,000 JACKPOT!", 2.0f);
    } else {
        st->ball_save_timer = fmaxf(st->ball_save_timer, 15.0f);
        st->kickback_lit = true;
        pb_rules_add_score(st, 25000);
        pb_rules_dmd(st, "BASEMENT MYSTERY!", "15S BALL SAVE + KICKBACK!", 2.0f);
    }
}

void pb_rules_on_captive_crystal(pb_state_t *st) {
    st->captive_crystal_flash = 1.0f;
    st->epoch_energy++;
    pb_rules_add_score(st, 25000);
    audio_play_sfx(SFX_BONUS_DING, 1.32f, 0.75f);
    pb_rules_spawn_sparks(st, PB_CAPTIVE_X1, PB_CAPTIVE_Y1, 10, gfx_rgb(100, 245, 255));

    if (st->epoch_energy >= 3) {
        pb_rules_advance_epoch(st);
    } else {
        char sub[32];
        snprintf(sub, sizeof(sub), "EPOCH CHARGE %d / 3", st->epoch_energy);
        pb_rules_dmd(st, "TIME CRYSTAL!", sub, 1.4f);
    }
}

void pb_rules_on_spinner_rev(pb_state_t *st) {
    uint32_t pts = (st->active_act == PB_ACT_TIME_WARP) ? 5030 : 1030;
    pb_rules_add_score(st, pts);
    audio_play_sfx(SFX_SPINNER, 1.0f + clampf(fabsf(st->spinner_omega) * 0.015f, 0.0f, 0.6f), 0.36f);
    if (st->active_act == PB_ACT_TIME_WARP && st->act_progress < st->act_goal) {
        // Count every 8th rev toward warp goal
        if ((st->score / 5000u) % 4u == 0u) {
            st->act_progress++;
            if (st->act_progress >= st->act_goal) complete_active_act(st);
        }
    }
}

void pb_rules_on_kickback(pb_state_t *st) {
    st->kickback_lit = false;
    st->kickback_flash = 1.0f;
    pb_rules_add_score(st, 10000);
    audio_play_sfx(SFX_KICKBACK, 1.0f, 0.85f);
    pb_rules_spawn_sparks(st, PB_KICKBACK_X, PB_KICKBACK_Y, 12, gfx_rgb(255, 200, 75));
    pb_rules_dmd(st, "KICKBACK SAVE!", "COMPLETE T-I-M-E TO RELIGHT", 1.8f);
}

void pb_rules_on_hocus_save(pb_state_t *st) {
    st->hocus_arc_flash = 1.0f;
    pb_rules_add_score(st, 15000);
    audio_play_sfx(SFX_MAGNET, 1.35f, 0.78f);
    pb_rules_dmd(st, "HOCUS POCUS!", "MAGNET OUTLANE SAVE!", 1.4f);
}

void pb_rules_on_ball_drain(pb_state_t *st, int ball_idx) {
    int remaining = pb_physics_active_ball_count(st);

    // Ball Save active? Immediately auto-serve replacement ball!
    if (st->ball_save_timer > 0.0f && !st->tilted) {
        pb_physics_spawn_auto_ball(st, ball_idx);
        audio_play_sfx(SFX_MAGNET, 1.25f, 0.75f);
        pb_rules_dmd(st, "BALL SAVED!", "AUTO-LAUNCHING!", 1.6f);
        return;
    }

    // End Multiball / Wizard when dropping back to 1 ball
    if (remaining == 1 && (st->multiball_active || st->wizard_active)) {
        st->multiball_active = false;
        st->wizard_active = false;
        pb_rules_update_music(st);
    }

    if (remaining > 0) {
        return;
    }

    // Last ball drained!
    st->multiball_active = false;
    st->wizard_active = false;
    st->active_act = PB_ACT_NONE;

    if (st->tilted) {
        // Tilt forfeits end-of-ball bonus!
        st->bonus_base = 0;
        st->bonus_target = 0;
        st->bonus_counted = 0;
        st->bonus_done = true;
        st->bonus_timer = 1.6f;
    } else {
        st->bonus_base = (uint32_t)st->illusions_this_ball * 25000u +
                         (uint32_t)st->ramps_this_ball * 10000u + 5000u;
        st->bonus_target = st->bonus_base * (uint32_t)st->bonus_mult;
        st->bonus_counted = 0;
        st->bonus_tick_acc = 0.0f;
        st->bonus_done = false;
        st->bonus_timer = 2.6f;
    }

    st->mode = PB_MODE_BONUS_TALLY;
    audio_play_sfx(SFX_HOLE, 0.85f, 0.72f);
    pb_rules_save_highscore(st);
    pb_rules_update_music(st);
}

void pb_rules_update(pb_state_t *st, float dt) {
    st->time_sec += dt;

    // Decay visual flashes
    if (st->dmd_timer > 0.0f) st->dmd_timer = fmaxf(0.0f, st->dmd_timer - dt);
    if (st->gi_flash > 0.0f) st->gi_flash = fmaxf(0.0f, st->gi_flash - dt * 2.2f);
    if (st->trunk_flash > 0.0f) st->trunk_flash = fmaxf(0.0f, st->trunk_flash - dt * 3.0f);
    if (st->trapdoor_flash > 0.0f) st->trapdoor_flash = fmaxf(0.0f, st->trapdoor_flash - dt * 2.5f);
    if (st->captive_crystal_flash > 0.0f) st->captive_crystal_flash = fmaxf(0.0f, st->captive_crystal_flash - dt * 2.5f);
    if (st->kickback_flash > 0.0f) st->kickback_flash = fmaxf(0.0f, st->kickback_flash - dt * 2.5f);
    if (st->hocus_arc_flash > 0.0f) st->hocus_arc_flash = fmaxf(0.0f, st->hocus_arc_flash - dt * 1.8f);
    if (st->plunger_release_flash > 0.0f) st->plunger_release_flash = fmaxf(0.0f, st->plunger_release_flash - dt * 3.5f);
    st->trunk_portal_pulse += dt * 4.5f;

    for (int i = 0; i < 3; i++) {
        if (st->bumpers[i].flash > 0.0f) st->bumpers[i].flash = fmaxf(0.0f, st->bumpers[i].flash - dt * 4.5f);
        if (st->tom_flash[i] > 0.0f) st->tom_flash[i] = fmaxf(0.0f, st->tom_flash[i] - dt * 3.5f);
    }
    for (int i = 0; i < 2; i++) {
        if (st->sling_flash[i] > 0.0f) st->sling_flash[i] = fmaxf(0.0f, st->sling_flash[i] - dt * 5.0f);
    }
    for (int i = 0; i < 4; i++) {
        if (st->time_drops[i].flash > 0.0f) st->time_drops[i].flash = fmaxf(0.0f, st->time_drops[i].flash - dt * 3.5f);
    }
    for (int i = 0; i < 5; i++) {
        if (st->magic_standups[i].flash > 0.0f) st->magic_standups[i].flash = fmaxf(0.0f, st->magic_standups[i].flash - dt * 3.5f);
    }

    // Update particles
    for (int i = 0; i < PB_MAX_SPARKS; i++) {
        pb_spark_t *sp = &st->sparks[i];
        if (sp->life <= 0.0f) continue;
        sp->life -= dt;
        sp->x += sp->vx * dt;
        sp->y += sp->vy * dt;
        sp->vy += 240.0f * dt;
    }

    // Reset 4-bank T-I-M-E drop targets after short flash
    if (st->time_reset_timer > 0.0f) {
        st->time_reset_timer -= dt;
        if (st->time_reset_timer <= 0.0f) {
            for (int i = 0; i < 4; i++) st->time_drops[i].dropped = false;
            audio_play_sfx(SFX_TRUNK, 1.4f, 0.45f);
        }
    }

    if (st->mode == PB_MODE_PLAY) {
        // Only tick down Ball Save once a ball has actually left the shooter lane!
        if (st->ball_save_timer > 0.0f && !pb_physics_ball_waiting_in_shooter(st)) {
            st->ball_save_timer = fmaxf(0.0f, st->ball_save_timer - dt);
        }

        // Active Illusion Act timer
        if (st->active_act != PB_ACT_NONE) {
            st->act_timer -= dt;
            if (st->act_timer <= 0.0f) {
                st->active_act = PB_ACT_NONE;
                st->act_timer = 0.0f;
                pb_rules_dmd(st, "ILLUSION ENDED", "SHOOT T-I-M-E FOR NEXT ACT", 1.8f);
            }
        }

        // Wizard Mode timer
        if (st->wizard_active) {
            st->wizard_timer -= dt;
            if (st->wizard_timer <= 0.0f) {
                st->wizard_active = false;
                st->acts_played_mask = 0; // Allow looping the full Grand Finale!
                pb_rules_dmd(st, "FINALE COMPLETE!", "MASTER OF TIME!", 2.5f);
            }
        }

        pb_rules_update_music(st);
    } else if (st->mode == PB_MODE_BONUS_TALLY) {
        if (!st->bonus_done) {
            st->bonus_tick_acc += dt;
            uint32_t step = st->bonus_target / 14u;
            if (step < 1000u) step = 1000u;
            if (st->bonus_tick_acc >= 0.085f) {
                st->bonus_tick_acc = 0.0f;
                if (st->bonus_counted + step >= st->bonus_target) {
                    uint32_t rem = st->bonus_target - st->bonus_counted;
                    st->bonus_counted = st->bonus_target;
                    st->score += rem;
                    if (st->score > st->high_score) st->high_score = st->score;
                    st->bonus_done = true;
                    st->bonus_timer = 1.15f;
                    audio_play_sfx(SFX_BONUS_DING, 1.25f, 0.80f);
                } else {
                    st->bonus_counted += step;
                    st->score += step;
                    if (st->score > st->high_score) st->high_score = st->score;
                    float ratio = (float)st->bonus_counted / (float)(st->bonus_target ? st->bonus_target : 1u);
                    audio_play_sfx(SFX_BONUS_TICK, 0.85f + ratio * 0.55f, 0.52f);
                }
            }
        } else {
            st->bonus_timer -= dt;
            if (st->bonus_timer <= 0.0f) {
                pb_rules_save_highscore(st);
                if (st->ball_num < st->total_balls) {
                    st->ball_num++;
                    pb_rules_start_ball(st);
                    char title[28];
                    snprintf(title, sizeof(title), "BALL %d READY", st->ball_num);
                    pb_rules_dmd(st, title, "PULL PLUNGER FOR SKILL SHOT", 2.0f);
                } else {
                    // Enter classic End-of-Game Arcade Match Sequence (00..90 vs last 2 score digits)!
                    st->mode = PB_MODE_MATCH;
                    uint32_t r = next_rng(st) ^ (st->score / 10u) ^ (uint32_t)(st->time_sec * 1000.0f);
                    st->match_target = (int)(r % 10u) * 10;
                    st->match_steps_left = 18;
                    st->match_display = (st->match_target + 100 - (st->match_steps_left % 10) * 10) % 100;
                    st->match_tick_timer = 0.08f;
                    st->match_hold_timer = 0.0f;
                    st->match_settled = false;
                    st->match_won = false;
                    pb_rules_update_music(st);
                }
            }
        }
    } else if (st->mode == PB_MODE_MATCH) {
        if (!st->match_settled) {
            st->match_tick_timer -= dt;
            if (st->match_tick_timer <= 0.0f) {
                st->match_display = (st->match_display + 10) % 100;
                st->match_steps_left--;
                if (st->match_steps_left <= 0) {
                    st->match_display = st->match_target;
                    st->match_settled = true;
                    int score_last2 = (int)((st->score / 10u) % 10u) * 10;
                    st->match_won = (st->match_display == score_last2);
                    if (st->match_won) {
                        st->match_hold_timer = 2.6f;
                        st->gi_flash = 1.0f;
                        audio_play_sfx(SFX_KNOCKER, 1.0f, 0.98f);
                        audio_play_sfx(SFX_WIN, 1.15f, 0.85f);
                        pb_rules_spawn_sparks(st, LCD_CX, 232.0f + st->cam_y, 24, gfx_rgb(255, 224, 92));
                    } else {
                        st->match_hold_timer = 1.65f;
                        audio_play_sfx(SFX_BONUS_TICK, 0.62f, 0.55f);
                    }
                } else {
                    // Decelerating clockwork wheel: 0.055s -> 0.42s per ratchet click!
                    float prog = 1.0f - ((float)st->match_steps_left / 18.0f);
                    st->match_tick_timer = 0.055f + prog * prog * 0.36f;
                    audio_play_sfx(SFX_CLICK, 0.92f + prog * 0.48f, 0.48f);
                }
            }
        } else {
            st->match_hold_timer -= dt;
            if (st->match_hold_timer <= 0.0f) {
                if (st->match_won) {
                    // FREE REPLAY! Start a fresh game automatically!
                    pb_rules_init_game(st);
                    pb_rules_dmd(st, "FREE REPLAY!", "MATCH WON - PULL PLUNGER!", 3.0f);
                    audio_play_sfx(SFX_BONUS_DING, 1.2f, 0.78f);
                } else {
                    st->mode = PB_MODE_GAME_OVER;
                    pb_rules_update_music(st);
                }
            }
        }
    }
}
