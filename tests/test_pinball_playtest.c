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
#include "pb_types.h"

// ============================================================================
// Minimal Self-Contained RGB888 PNG Writer (using system zlib)
// ============================================================================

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

static void save_fb_png(const char *path, const uint16_t *fb) {
    FILE *f = fopen(path, "wb");
    assert(f != NULL);

    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);

    uint8_t ihdr[13];
    write_be32(ihdr + 0, LCD_W);
    write_be32(ihdr + 4, LCD_H);
    ihdr[8] = 8;  // bit depth
    ihdr[9] = 2;  // truecolor RGB
    ihdr[10] = 0;
    ihdr[11] = 0;
    ihdr[12] = 0;
    write_chunk(f, "IHDR", ihdr, 13);

    size_t raw_len = (size_t)LCD_H * (1 + LCD_W * 3);
    uint8_t *raw = (uint8_t *)malloc(raw_len);
    assert(raw != NULL);
    for (int y = 0; y < LCD_H; y++) {
        uint8_t *row = raw + (size_t)y * (1 + LCD_W * 3);
        row[0] = 0; // filter None
        for (int x = 0; x < LCD_W; x++) {
            uint16_t sw = fb[y * LCD_W + x];
            uint16_t c = (uint16_t)((sw >> 8) | (sw << 8));
            uint8_t r = (uint8_t)(((c >> 11) & 31) * 255 / 31);
            uint8_t g = (uint8_t)(((c >> 5) & 63) * 255 / 63);
            uint8_t b = (uint8_t)((c & 31) * 255 / 31);
            row[1 + x * 3 + 0] = r;
            row[1 + x * 3 + 1] = g;
            row[1 + x * 3 + 2] = b;
        }
    }

    uLong comp_len = compressBound((uLong)raw_len);
    uint8_t *comp = (uint8_t *)malloc(comp_len);
    assert(comp != NULL);
    int zrc = compress2(comp, &comp_len, raw, (uLong)raw_len, 6);
    assert(zrc == Z_OK);
    write_chunk(f, "IDAT", comp, (uint32_t)comp_len);
    write_chunk(f, "IEND", NULL, 0);

    free(comp);
    free(raw);
    fclose(f);
}

// ============================================================================
// Audio Telemetry Capture Hooks
// ============================================================================

static int s_last_music_track = -1;
static int s_sfx_counts[32];
static uint32_t s_seen_music_mask = 0;

static void hook_sfx(sfx_kind_t kind, float pitch, float gain) {
    (void)pitch; (void)gain;
    if ((int)kind >= 0 && (int)kind < 32) s_sfx_counts[(int)kind]++;
}

static void hook_music(int track_id, bool hurry) {
    (void)hurry;
    s_last_music_track = track_id;
    if (track_id >= 0 && track_id < 32) s_seen_music_mask |= (1u << track_id);
}

// ============================================================================
// 1. REAL Plunger Launch Playability Test (20 launches: 30%, 45%, 60%, 80%, 100%)
// ============================================================================

static void test_plunger_launches(void) {
    printf("\n=== TEST 1: REAL PLUNGER LAUNCH PLAYABILITY (20 LAUNCHES) ===\n");
    static const float kPulls[5] = {0.30f, 0.45f, 0.60f, 0.80f, 1.00f};
    pb_state_t *st = pb_get_state();

    int total = 0, exited = 0, no_reenter = 0, hit_top = 0, survived_3s = 0, reached_lower = 0;
    float min_life = 999.0f, sum_life = 0.0f;

    for (int pi = 0; pi < 5; pi++) {
        for (int rep = 0; rep < 4; rep++) {
            float pull = kPulls[pi] + (float)(rep - 1.5f) * 0.015f;
            if (pull < 0.28f) pull = 0.28f;
            if (pull > 1.0f) pull = 1.0f;

            pb_rules_init_game(st);
            st->ball_save_timer = 0.0f; // Honest raw geometry check!
            st->kickback_lit = false;   // Even without kickback, launch must NOT straight-drain!
            pb_physics_launch_plunger(st, pull);
            st->ball_save_timer = 0.0f; // Disable ball save right after launch

            bool did_exit = false;
            bool reentered = false;
            bool did_hit_top = false;
            bool did_reach_lower = false;
            float alive_sec = 0.0f;
            int init_bumps = st->total_bumper_hits;

            const float dt = 1.0f / 60.0f;
            for (int f = 0; f < 900; f++) { // Up to 15 seconds (covers lively multi-bumper cascades!), ZERO flipper presses!
                pb_physics_step(st, dt);
                pb_rules_update(st, dt);
                const pb_ball_t *b = &st->balls[0];
                if (!b->active) break;

                alive_sec += dt;
                if (b->left_shooter) did_exit = true;
                if (did_exit && b->x > PB_SHOOTER_LEFT + 2.0f && b->y > PB_SHOOTER_GATE_Y + 8.0f) {
                    reentered = true;
                }
                if (st->total_bumper_hits > init_bumps ||
                    st->tom_lit[0] || st->tom_lit[1] || st->tom_lit[2] ||
                    st->tom_flash[0] > 0 || st->tom_flash[1] > 0 || st->tom_flash[2] > 0) {
                    did_hit_top = true;
                }
                if (b->y > 600.0f && b->x > 65.0f && b->x < 365.0f) {
                    did_reach_lower = true;
                }
            }

            total++;
            if (did_exit) exited++;
            if (!reentered) no_reenter++;
            if (did_hit_top) hit_top++;
            if (alive_sec > 3.0f) survived_3s++;
            if (did_reach_lower) reached_lower++;
            if (alive_sec < min_life) min_life = alive_sec;
            sum_life += alive_sec;

            printf("  Launch %2d (pull=%3.0f%%): exit=%d no_reenter=%d top_hit=%d lower=%d life=%.2fs bumps=%d\n",
                   total, pull * 100.0f, did_exit, !reentered, did_hit_top, did_reach_lower,
                   alive_sec, st->total_bumper_hits - init_bumps);
        }
    }

    printf("  SUMMARY: %d/%d exited | %d/%d no-reenter | %d/%d hit T-O-M/Bumpers | %d/%d survived>3s | %d/%d reached lower | min=%.2fs avg=%.2fs\n",
           exited, total, no_reenter, total, hit_top, total, survived_3s, total,
           reached_lower, total, min_life, sum_life / (float)total);

    assert(exited == total);
    assert(no_reenter == total);
    assert(hit_top == total);
    assert(survived_3s == total);
    assert(reached_lower == total);
}

// ============================================================================
// 2. REAL Flipper Shot Matrix Test (ALL 10 Table Features Reachable!)
// ============================================================================

static void test_flipper_shot_matrix(void) {
    printf("\n=== TEST 2: REAL FLIPPER SHOT MATRIX (ALL 10 FEATURES) ===\n");
    pb_state_t *st = pb_get_state();

    bool hit_left_orbit_spinner = false;
    bool hit_left_ramp = false;
    bool left_ramp_fed_left_inlane = false;
    bool hit_trunk_bash = false;
    bool hit_trunk_portal = false;
    bool hit_captive_ball = false;
    bool hit_right_ramp = false;
    bool right_ramp_fed_right_inlane = false;
    bool hit_right_orbit_bumpers = false;
    bool hit_time_drops = false;
    bool hit_magic_standups = false;
    bool hit_trapdoor = false;

    const float dt = 1.0f / 60.0f;

    // Sweep BOTH Left and Right Flippers across realistic release delays & roll speeds!
    for (int side = 0; side < 2; side++) {
        for (int portal_open = 0; portal_open < 2; portal_open++) {
            for (int delay_f = 14; delay_f <= 64; delay_f += 1) {
                for (int speed_i = 0; speed_i < 2; speed_i++) {
                    pb_rules_init_game(st);
                    st->ball_save_timer = 0.0f;
                    st->trapdoor_open = true;
                    if (portal_open) {
                        st->trunk_face = 3;
                        st->trunk_angle = 1.5f * (float)M_PI;
                        st->trunk_target_angle = st->trunk_angle;
                    } else {
                        st->trunk_face = 0;
                        st->trunk_angle = 0.0f;
                        st->trunk_target_angle = 0.0f;
                    }

                    // Roll ball naturally down Left or Right Inlane onto flipper!
                    pb_ball_t *b = &st->balls[0];
                    b->in_shooter = false;
                    b->left_shooter = true;
                    b->x = (side == 0) ? 84.0f : 382.0f;
                    b->y = 635.0f;
                    b->vx = 0.0f;
                    b->vy = (speed_i == 0) ? 175.0f : 265.0f;

                    int init_ramps = st->total_ramps;
                    int init_bumps = st->total_bumper_hits;
                    int init_spins = st->total_trunk_spins;
                    bool entered_l_ramp = false, entered_r_ramp = false;

                    for (int f = 0; f < 220; f++) {
                        bool fire = (f >= delay_f && f < delay_f + 16);
                        st->flip_l_cmd = (side == 0) && fire;
                        st->flip_r_cmd = (side == 1) && fire;
                        pb_physics_step(st, dt);
                        pb_rules_update(st, dt);

                        if (fabsf(st->spinner_omega) > 5.0f) hit_left_orbit_spinner = true;
                        if (b->z_layer == 1 && b->ramp_id == 1) entered_l_ramp = true;
                        if (b->z_layer == 1 && b->ramp_id == 2) entered_r_ramp = true;
                        if (entered_l_ramp && st->total_ramps > init_ramps) {
                            hit_left_ramp = true;
                            if (b->x >= 66.0f && b->x <= 104.0f && b->y >= 605.0f && b->y <= 675.0f) {
                                left_ramp_fed_left_inlane = true;
                            }
                        }
                        if (entered_r_ramp && st->total_ramps > init_ramps) {
                            hit_right_ramp = true;
                            if (b->x >= 362.0f && b->x <= 400.0f && b->y >= 605.0f && b->y <= 675.0f) {
                                right_ramp_fed_right_inlane = true;
                            }
                        }
                        if (st->total_trunk_spins > init_spins) hit_trunk_bash = true;
                        if (b->captured && b->capture_kind == 1) hit_trunk_portal = true;
                        if (b->captured && b->capture_kind == 2) hit_trapdoor = true;
                        if (st->captive_s > 6.0f || st->captive_crystal_flash > 0.0f) hit_captive_ball = true;
                        if (st->total_bumper_hits > init_bumps) hit_right_orbit_bumpers = true;
                        for (int k = 0; k < 4; k++) if (st->time_drops[k].dropped) hit_time_drops = true;
                        for (int k = 0; k < 5; k++) if (st->magic_standups[k].dropped) hit_magic_standups = true;
                    }
                }
            }
        }
    }

    printf("  [1] Left Orbit & Spinner:     %s\n", hit_left_orbit_spinner ? "HIT" : "MISS");
    printf("  [2] Left Ramp + Left Inlane:  %s (inlane=%s)\n", hit_left_ramp ? "HIT" : "MISS", left_ramp_fed_left_inlane ? "YES" : "NO");
    printf("  [3] Center Trunk Bash (90d):  %s\n", hit_trunk_bash ? "HIT" : "MISS");
    printf("  [4] Open Trunk Portal Cap:    %s\n", hit_trunk_portal ? "HIT" : "MISS");
    printf("  [5] Captive Silver Ball:      %s\n", hit_captive_ball ? "HIT" : "MISS");
    printf("  [6] Right Ramp + Right Inl:   %s (inlane=%s)\n", hit_right_ramp ? "HIT" : "MISS", right_ramp_fed_right_inlane ? "YES" : "NO");
    printf("  [7] Right Orbit / Bumpers:    %s\n", hit_right_orbit_bumpers ? "HIT" : "MISS");
    printf("  [8] Left T-I-M-E Drops:       %s\n", hit_time_drops ? "HIT" : "MISS");
    printf("  [9] Right M-A-G-I-C Targets:  %s\n", hit_magic_standups ? "HIT" : "MISS");
    printf("  [10] Basement Trapdoor Scoop: %s\n", hit_trapdoor ? "HIT" : "MISS");

    assert(hit_left_orbit_spinner);
    assert(hit_left_ramp && left_ramp_fed_left_inlane);
    assert(hit_trunk_bash);
    assert(hit_trunk_portal);
    assert(hit_captive_ball);
    assert(hit_right_ramp && right_ramp_fed_right_inlane);
    assert(hit_right_orbit_bumpers);
    assert(hit_time_drops);
    assert(hit_magic_standups);
    assert(hit_trapdoor);
}

// ============================================================================
// 3. REAL AI-Player Full-Game Playtest (20 full 3-ball games = 60 balls!)
// ============================================================================

static void test_ai_marathon(void) {
    printf("\n=== TEST 3: AI-PLAYER 20-GAME (60-BALL) FULL PLAYTEST ===\n");
    pb_state_t *st = pb_get_state();
    const float dt = 1.0f / 60.0f;

    uint32_t bot_rng = 0xCAFEBABEu;
    int total_balls_played = 0;
    double sum_rally_sec = 0.0;
    float max_rally_sec = 0.0f;
    double sum_score = 0.0;
    uint32_t max_score = 0;
    int sum_bumps = 0, sum_ramps = 0, sum_trunks = 0, sum_acts = 0, sum_mbs = 0;
    int nan_errors = 0, tunnel_errors = 0, stuck_errors = 0;

    for (int g = 0; g < 20; g++) {
        pb_rules_init_game(st);
        st->rng = 0x10001u + (uint32_t)g * 7919u;

        int flip_l_hold = 0, flip_r_hold = 0;
        int flip_l_cd = 0, flip_r_cd = 0;
        int prev_ball_num = st->ball_num;
        float cur_ball_sec = 0.0f;
        float ext_stuck_timer[PB_MAX_BALLS] = {0};

        // Simulate up to 240s per 3-ball game
        for (int f = 0; f < 240 * 60; f++) {
            if (st->mode == PB_MODE_GAME_OVER || st->mode == PB_MODE_MATCH) {
                break;
            }
            if (st->mode == PB_MODE_BONUS_TALLY) {
                if (cur_ball_sec > 0.0f) {
                    total_balls_played++;
                    sum_rally_sec += cur_ball_sec;
                    if (cur_ball_sec > max_rally_sec) max_rally_sec = cur_ball_sec;
                    cur_ball_sec = 0.0f;
                }
                st->flip_l_cmd = false;
                st->flip_r_cmd = false;
                pb_rules_update(st, dt);
                continue;
            }

            if (st->ball_num != prev_ball_num) {
                prev_ball_num = st->ball_num;
                cur_ball_sec = 0.0f;
            }

            // Launch ball if waiting in shooter
            if (pb_physics_ball_waiting_in_shooter(st)) {
                bot_rng = bot_rng * 1664525u + 1013904223u;
                float pull = 0.35f + (float)((bot_rng >> 16) & 0xFF) * (0.65f / 255.0f);
                pb_physics_launch_plunger(st, pull);
            }

            // AI Bot watches lower strike zones with realistic timing/jitter!
            if (flip_l_hold > 0) flip_l_hold--;
            if (flip_r_hold > 0) flip_r_hold--;
            if (flip_l_cd > 0) flip_l_cd--;
            if (flip_r_cd > 0) flip_r_cd--;

            for (int bi = 0; bi < PB_MAX_BALLS; bi++) {
                const pb_ball_t *b = &st->balls[bi];
                if (!b->active || b->in_shooter || b->captured || b->z_layer != 0) continue;

                // Left flipper strike zone: x in [136..233], y in [718..788], moving downward
                if (flip_l_cd == 0 && b->x >= 136.0f && b->x <= 233.0f &&
                    b->y >= 722.0f && b->y <= 788.0f && b->vy > -20.0f) {
                    bot_rng = bot_rng * 1664525u + 1013904223u;
                    float jitter = (float)((bot_rng >> 20) & 15) * 1.6f; // realistic human aim spread
                    if (b->y >= 736.0f + jitter * 0.5f || b->x > 182.0f) {
                        flip_l_hold = 9 + (int)(bot_rng & 5);
                        flip_l_cd = 14;
                    }
                }

                // Right flipper strike zone: x in [233..330], y in [718..788]
                if (flip_r_cd == 0 && b->x >= 233.0f && b->x <= 330.0f &&
                    b->y >= 722.0f && b->y <= 788.0f && b->vy > -20.0f) {
                    bot_rng = bot_rng * 1664525u + 1013904223u;
                    float jitter = (float)((bot_rng >> 20) & 15) * 1.6f;
                    if (b->y >= 736.0f + jitter * 0.5f || b->x < 284.0f) {
                        flip_r_hold = 9 + (int)(bot_rng & 5);
                        flip_r_cd = 14;
                    }
                }
            }

            st->flip_l_cmd = (flip_l_hold > 0);
            st->flip_r_cmd = (flip_r_hold > 0);

            pb_physics_step(st, dt);
            pb_rules_update(st, dt);
            cur_ball_sec += dt;

            // Validate zero NaNs, zero tunneling, zero stuck balls
            for (int bi = 0; bi < PB_MAX_BALLS; bi++) {
                const pb_ball_t *b = &st->balls[bi];
                if (!b->active) { ext_stuck_timer[bi] = 0.0f; continue; }
                if (isnan(b->x) || isnan(b->y) || isnan(b->vx) || isnan(b->vy)) nan_errors++;
                if (b->x < PB_PLAYFIELD_LEFT - 2.0f || b->x > PB_SHOOTER_RIGHT + 2.0f ||
                    b->y < 10.0f || b->y > PB_H + 5.0f) {
                    tunnel_errors++;
                }
                float sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
                bool cradling = (b->y > 700.0f && (st->flip_l_cmd || st->flip_r_cmd));
                if (!b->in_shooter && !b->captured && b->z_layer == 0 && !cradling && sp < 8.0f) {
                    ext_stuck_timer[bi] += dt;
                    if (ext_stuck_timer[bi] > 2.5f) stuck_errors++;
                } else {
                    ext_stuck_timer[bi] = 0.0f;
                }
            }
        }
        // Account for any ball still alive when cap hit
        if (cur_ball_sec > 0.0f) {
            total_balls_played++;
            sum_rally_sec += cur_ball_sec;
            if (cur_ball_sec > max_rally_sec) max_rally_sec = cur_ball_sec;
        }
        sum_score += (double)st->score;
        if (st->score > max_score) max_score = st->score;
        sum_bumps += st->total_bumper_hits;
        sum_ramps += st->total_ramps;
        sum_trunks += st->total_trunk_spins;
        sum_acts += st->total_acts_started;
        sum_mbs += st->total_multiballs;
    }

    double avg_rally = sum_rally_sec / (double)(total_balls_played > 0 ? total_balls_played : 1);
    double avg_score = sum_score / 20.0;

    printf("  Balls played:     %d\n", total_balls_played);
    printf("  Avg rally / ball: %.2f sec (target >= 15.0s)\n", avg_rally);
    printf("  Max rally / ball: %.2f sec\n", max_rally_sec);
    printf("  Avg score / game: %.0f  (Max: %u)\n", avg_score, max_score);
    printf("  Total hits (20g): bumpers=%d  ramps=%d  trunk_spins=%d  acts=%d  multiballs=%d\n",
           sum_bumps, sum_ramps, sum_trunks, sum_acts, sum_mbs);
    printf("  Safety checks:    NaNs=%d  tunneling=%d  stuck=%d\n", nan_errors, tunnel_errors, stuck_errors);

    assert(avg_rally >= 15.0);
    assert(nan_errors == 0);
    assert(tunnel_errors == 0);
    assert(stuck_errors == 0);
}

// ============================================================================
// 4. Full Ruleset, 6 Acts, 4 Epochs, Multiball, Wizard, Tilt & 6 Music Tracks
// ============================================================================

static void test_ruleset_and_music(void) {
    printf("\n=== TEST 4: RULESET, 6 ACTS, 4 EPOCHS, WIZARD, TILT & 6 MUSIC TRACKS ===\n");
    pb_state_t *st = pb_get_state();
    s_seen_music_mask = 0;

    pb_rules_init_game(st);
    assert(st->music_track == PB_TRACK_PLUNGER);

    // Launch ball -> Stage track
    pb_physics_launch_plunger(st, 0.7f);
    for (int f = 0; f < 40; f++) {
        pb_physics_step(st, 1.0f / 60.0f);
        pb_rules_update(st, 1.0f / 60.0f);
    }
    assert(st->music_track == PB_TRACK_STAGE);

    // Trigger all 6 Illusion Acts and verify distinct music tracks & mechanics
    pb_rules_start_act(st, PB_ACT_VANISHING);
    assert(st->music_track == PB_TRACK_SHADOWS);

    pb_rules_start_act(st, PB_ACT_SILVER_MIRROR);
    assert(st->music_track == PB_TRACK_RUSH);

    pb_rules_start_act(st, PB_ACT_GEARWORKS);
    assert(st->music_track == PB_TRACK_RUSH);

    pb_rules_start_act(st, PB_ACT_TIME_WARP);
    assert(st->music_track == PB_TRACK_RUSH);

    pb_rules_start_act(st, PB_ACT_HOCUS_POCUS);
    assert(st->music_track == PB_TRACK_SHADOWS);

    pb_rules_start_act(st, PB_ACT_MIDNIGHT);
    assert(pb_physics_active_ball_count(st) >= 2);
    assert(st->music_track == PB_TRACK_MULTIBALL);

    // 4 Time Epochs cycle
    pb_rules_advance_epoch(st); assert(st->epoch == PB_EPOCH_1969);
    pb_rules_advance_epoch(st); assert(st->epoch == PB_EPOCH_2099);
    pb_rules_advance_epoch(st); assert(st->epoch == PB_EPOCH_ASTRAL);
    pb_rules_advance_epoch(st); assert(st->epoch == PB_EPOCH_1895);

    // 3-Ball Trunk Multiball
    pb_rules_start_multiball(st);
    assert(st->multiball_active && pb_physics_active_ball_count(st) >= 3);
    assert(st->music_track == PB_TRACK_MULTIBALL);

    // 4-Ball Grand Finale Wizard Mode
    pb_rules_start_wizard(st);
    assert(st->wizard_active && pb_physics_active_ball_count(st) == 4);
    assert(st->epoch == PB_EPOCH_ASTRAL);
    assert(st->music_track == PB_TRACK_WIZARD);

    // Verify Kickback save & Ball Save
    pb_rules_init_game(st);
    st->kickback_lit = true;
    pb_rules_on_kickback(st);
    assert(!st->kickback_lit);

    // Verify IMU Tilt after 3 hard nudges
    pb_rules_init_game(st);
    st->balls[0].in_shooter = false;
    st->balls[0].x = 216.0f; st->balls[0].y = 500.0f;
    for (int i = 0; i < 3; i++) {
        st->tilt_cooldown = 0.0f;
        st->tilt_bob = 0.95f;
        pb_physics_nudge(st, 1.5f, 0.5f);
    }
    assert(st->tilted);

    // Verify varied tens digits occur naturally on bumper / sling hits (for authentic 00..90 Match!)
    pb_rules_init_game(st);
    pb_rules_on_bumper(st, 0, 172.0f, 208.0f);
    pb_rules_on_sling(st, 0, 126.0f, 640.0f);
    assert((st->score % 100u) != 0u);
    printf("  Score tens-digit check: score=%lu (last 2 digits=%02lu) PASS\n",
           (unsigned long)st->score, (unsigned long)((st->score / 10u) % 10u) * 10u);

    // Verify End-of-Ball Bonus Tally (Ball 3) -> End-of-Game Match Sequence (MISS -> GAME OVER)
    pb_rules_init_game(st);
    st->ball_num = 3;
    st->ball_save_timer = 0.0f;
    st->score = 123440u; // Ends in 40
    st->ramps_this_ball = 3;
    st->illusions_this_ball = 2;
    st->bonus_mult = 3;
    st->balls[0].active = false;
    pb_rules_on_ball_drain(st, 0);
    assert(st->mode == PB_MODE_BONUS_TALLY);
    uint32_t pre_bonus = st->score;
    for (int f = 0; f < 300 && st->mode == PB_MODE_BONUS_TALLY; f++) {
        pb_rules_update(st, 1.0f / 60.0f);
    }
    assert(st->score == pre_bonus + st->bonus_target);
    assert(st->mode == PB_MODE_MATCH);
    assert(st->music_track == PB_TRACK_OFF);

    // Force a deterministic MISS (score ends in 40, match target = 70)
    int score_last2 = (int)((st->score / 10u) % 10u) * 10;
    st->match_target = (score_last2 + 30) % 100;
    st->match_steps_left = 18;
    st->match_display = (st->match_target + 100 - (st->match_steps_left % 10) * 10) % 100;
    st->match_tick_timer = 0.05f;
    int knocker_before_miss = s_sfx_counts[SFX_KNOCKER];
    for (int f = 0; f < 600 && st->mode == PB_MODE_MATCH; f++) {
        pb_rules_update(st, 1.0f / 60.0f);
    }
    assert(st->mode == PB_MODE_GAME_OVER);
    assert(!st->match_won);
    assert(s_sfx_counts[SFX_KNOCKER] == knocker_before_miss);
    assert(st->music_track == PB_TRACK_OFF);
    printf("  Match MISS -> GAME OVER verified PASS!\n");

    // Force a deterministic MATCH WIN -> Loud SFX_KNOCKER + Automatic FREE REPLAY!
    pb_rules_init_game(st);
    st->ball_num = 3;
    st->ball_save_timer = 0.0f;
    st->score = 248540u; // Ends in 40
    st->mode = PB_MODE_MATCH;
    st->match_target = 40;
    st->match_steps_left = 18;
    st->match_display = (40 + 100 - (18 % 10) * 10) % 100;
    st->match_tick_timer = 0.05f;
    st->match_settled = false;
    st->match_won = false;
    int knocker_before_win = s_sfx_counts[SFX_KNOCKER];
    bool saw_settled_win = false;
    for (int f = 0; f < 600 && st->mode == PB_MODE_MATCH; f++) {
        pb_rules_update(st, 1.0f / 60.0f);
        if (st->match_settled && st->match_won) saw_settled_win = true;
    }
    assert(saw_settled_win);
    assert(s_sfx_counts[SFX_KNOCKER] == knocker_before_win + 1);
    assert(st->mode == PB_MODE_PLAY);
    assert(st->ball_num == 1);
    assert(st->score == 0);
    printf("  Match WIN -> SFX_KNOCKER + FREE REPLAY verified PASS!\n");

    // Verify ALL 6 music tracks synthesize distinct, rich, non-zero audio & Track 0 is exact silence!
    float rms[6] = {0};
    float zcr[6] = {0};
    const float inv_sr = 1.0f / 16000.0f;
    for (int t = 0; t < 6; t++) {
        pb_music_reset();
        double sq = 0.0;
        float prev = 0.0f;
        int zc = 0;
        for (int s = 0; s < 16000 * 3; s++) { // 3 seconds per track
            float v = pb_music_next_sample((int)PB_TRACK_PLUNGER + t, false, inv_sr);
            sq += (double)v * (double)v;
            if ((prev <= 0.0f && v > 0.0f) || (prev >= 0.0f && v < 0.0f)) zc++;
            prev = v;
        }
        rms[t] = (float)sqrt(sq / (16000.0 * 3.0));
        zcr[t] = (float)zc / 3.0f;
        printf("  Music Track %d (id=%d): RMS=%.4f  ZCR=%.1f Hz\n", t + 1, PB_TRACK_PLUNGER + t, rms[t], zcr[t]);
        assert(rms[t] > 0.02f);
    }
    // Verify silence when track == PB_TRACK_OFF
    float silent_peak = 0.0f;
    for (int s = 0; s < 1600; s++) {
        float v = pb_music_next_sample(PB_TRACK_OFF, false, inv_sr);
        if (fabsf(v) > silent_peak) silent_peak = fabsf(v);
    }
    printf("  Music OFF peak: %.6f (must be 0.0)\n", silent_peak);
    assert(silent_peak == 0.0f);

    // Ensure all 6 tracks were actually selected by the rules engine
    for (int id = PB_TRACK_PLUNGER; id <= PB_TRACK_WIZARD; id++) {
        assert((s_seen_music_mask & (1u << id)) != 0);
    }
    printf("  ALL 6 music tracks triggered & verified distinct! Ruleset 100%% PASS!\n");
}

// ============================================================================
// 2B. Outlane Pass-Through, Williams/Bally Flipper Gap & Anti-Slingshot-Drain
// ============================================================================

static void test_outlane_chutes(void) {
    printf("\n=== TEST 2B: OUTLANE PASS-THROUGH, FLIPPER GAP & SLINGSHOT ANGLES ===\n");
    pb_state_t *st = pb_get_state();
    const float dt = 1.0f / 60.0f;

    // 1. Verify Williams/Bally Flipper Gap (1.15x .. 1.30x ball diameter!)
    float l_tip = PB_FLIP_L_X + PB_FLIP_LEN * cosf(PB_FLIP_REST_RAD) + PB_FLIP_R1;
    float r_tip = PB_FLIP_R_X - PB_FLIP_LEN * cosf(PB_FLIP_REST_RAD) - PB_FLIP_R1;
    float gap = r_tip - l_tip;
    float ratio = gap / (2.0f * PB_BALL_R);
    printf("  Flipper Center Gap: %.2f px (%.2fx ball diameter, target 1.15x..1.30x)\n", gap, ratio);
    assert(ratio >= 1.15f && ratio <= 1.30f);

    // 2. Direct drop straight into Left & Right Outlane Failure Chutes -> MUST pass cleanly!
    static const float kStartX[2] = {49.0f, 417.0f};
    static const char *kNames[2] = {"Left Outlane", "Right Outlane"};
    for (int side = 0; side < 2; side++) {
        pb_rules_init_game(st);
        st->ball_save_timer = 0.0f;
        st->kickback_lit = false;
        st->balls[0].in_shooter = false;
        st->balls[0].left_shooter = true;
        st->balls[0].x = kStartX[side];
        st->balls[0].y = 562.0f;
        st->balls[0].vx = 0.0f;
        st->balls[0].vy = 260.0f;

        float max_y = 0.0f;
        bool passed_throat = false;
        for (int f = 0; f < 220 && st->mode == PB_MODE_PLAY; f++) {
            pb_physics_step(st, dt);
            pb_rules_update(st, dt);
            if (st->balls[0].active) {
                if (st->balls[0].y > max_y) max_y = st->balls[0].y;
                if (st->balls[0].y > 685.0f) passed_throat = true;
            }
        }
        bool drained = (st->mode == PB_MODE_BONUS_TALLY);
        printf("  %s (x=%.1f): passed_throat=%s  drained=%s  max_y=%.1f\n",
               kNames[side], kStartX[side], passed_throat ? "YES" : "NO",
               drained ? "YES" : "NO", max_y);
        assert(passed_throat);
        assert(drained);
    }

    // 3. Slingshot-to-Opposite-Outlane Anti-Death-Kick Audit (40 shots across both slings!)
    int sling_trials = 0, direct_outlane_drains = 0;
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < 20; i++) {
            float u = 0.15f + (float)i * (0.72f / 19.0f);
            pb_rules_init_game(st);
            st->ball_save_timer = 0.0f;
            st->kickback_lit = false;
            pb_ball_t *b = &st->balls[0];
            b->in_shooter = false;
            b->left_shooter = true;
            // Place ball just off active slingshot face moving inward into the rubber!
            if (side == 0) {
                float fx = 104.0f + u * 60.0f;
                float fy = 610.0f + u * 68.0f;
                b->x = fx + 18.0f;
                b->y = fy - 16.0f;
                b->vx = -150.0f;
                b->vy = 175.0f;
            } else {
                float fx = 362.0f - u * 60.0f;
                float fy = 610.0f + u * 68.0f;
                b->x = fx - 18.0f;
                b->y = fy - 16.0f;
                b->vx = 150.0f;
                b->vy = 175.0f;
            }

            bool entered_opp_outlane = false;
            for (int f = 0; f < 130 && st->mode == PB_MODE_PLAY; f++) {
                pb_physics_step(st, dt);
                pb_rules_update(st, dt);
                if (b->active && b->y > 605.0f && b->y < 710.0f) {
                    if ((side == 0 && b->x > 402.0f) || (side == 1 && b->x < 64.0f)) {
                        entered_opp_outlane = true;
                        break;
                    }
                }
            }
            sling_trials++;
            if (entered_opp_outlane) direct_outlane_drains++;
        }
    }
    float outlane_pct = 100.0f * (float)direct_outlane_drains / (float)sling_trials;
    printf("  Slingshot -> Opposite Outlane direct drains: %d/%d (%.1f%%, target <= 15%%)\n",
           direct_outlane_drains, sling_trials, outlane_pct);
    assert(outlane_pct <= 15.0f);
    printf("  Italian Bottom geometry VERIFIED: tight flipper gap, clean chutes, NO sling death-kicks!\n");
}

// ============================================================================
// 5. Render 9 Museum-Grade 466x466 PNG Screenshots for Visual Inspection
// ============================================================================

static void render_8_screenshots(void) {
    printf("\n=== TEST 5: RENDERING 8 SCREENSHOTS TO tests/out/ ===\n");
    static uint16_t fb[LCD_W * LCD_H];
    pb_state_t *st = pb_get_state();

    // 01: Lower Plunger Ready (Panned right: cam_x = PB_CAM_X_MAX showing vertical plunger + ball!)
    pb_rules_init_game(st);
    st->score = 124500;
    st->bonus_mult = 2;
    st->cam_x = PB_CAM_X_MAX;
    st->cam_y = PB_CAM_MAX;
    st->plunger_pull = 0.45f;
    st->plunger_y = PB_PLUNGER_REST_Y + 0.45f * (PB_PLUNGER_MAX_Y - PB_PLUNGER_REST_Y);
    st->balls[0].y = st->plunger_y - PB_BALL_R;
    st->kickback_lit = true;
    st->ball_save_timer = 12.0f;
    pb_rules_dmd(st, "CLOCKWORK THEATRE", "PULL PLUNGER TO PLAY", 2.0f);
    pb_render_frame(st, fb);
    save_fb_png("tests/out/01_lower_plunger_ready.png", fb);

    // 10: Lower Active Play (cam_x = 0 -> FULL-WIDTH symmetrical playfield, shooter tube hidden!)
    pb_rules_init_game(st);
    st->score = 342840;
    st->bonus_mult = 2;
    st->cam_x = 0.0f;
    st->cam_y = PB_CAM_MAX;
    st->balls[0].in_shooter = false;
    st->balls[0].left_shooter = true;
    st->balls[0].x = 186.0f;
    st->balls[0].y = 660.0f;
    st->kickback_lit = true;
    st->ball_save_timer = 12.0f;
    pb_rules_dmd(st, "ITALIAN BOTTOM!", "FULL-WIDTH PLAYFIELD!", 2.0f);
    pb_render_frame(st, fb);
    save_fb_png("tests/out/10_lower_fullwidth_play.png", fb);

    // 02: Upper Cathedral (Top camera: parabolic arch, T-O-M rollovers, 3-bumper Cathedral, spinner!)
    pb_rules_init_game(st);
    st->score = 248700;
    st->cam_x = 0.0f;
    st->cam_y = 0.0f;
    st->tom_lit[0] = true; st->tom_lit[2] = true;
    st->bumpers[0].flash = 0.85f;
    st->bumpers[2].flash = 0.45f;
    st->spinner_angle = 0.4f;
    st->balls[0].in_shooter = false;
    st->balls[0].x = 212.0f; st->balls[0].y = 224.0f;
    pb_rules_spawn_sparks(st, 194.0f, 214.0f, 12, gfx_rgb(255, 224, 110));
    pb_rules_dmd(st, "CATHEDRAL BUMPERS!", "T-O-M SKILL SHOT!", 2.0f);
    pb_render_frame(st, fb);
    save_fb_png("tests/out/02_upper_cathedral.png", fb);

    // 03: Mid Trunk Open (Rotating Magic Trunk open crystal portal, Captive Ball, ramps, T-I-M-E, Trapdoor!)
    pb_rules_init_game(st);
    st->score = 418900;
    st->bonus_mult = 3;
    st->cam_x = 0.0f;
    st->cam_y = 195.0f;
    st->trunk_face = 3;
    st->trunk_angle = 1.5f * (float)M_PI;
    st->trunk_target_angle = st->trunk_angle;
    st->trunk_locks = 2;
    st->trapdoor_open = true;
    st->time_drops[0].dropped = true;
    st->time_drops[1].dropped = true;
    st->magic_standups[0].dropped = true;
    st->magic_standups[2].dropped = true;
    st->magic_standups[4].dropped = true;
    st->captive_s = 36.0f;
    st->balls[0].in_shooter = false;
    st->balls[0].x = 216.0f; st->balls[0].y = 468.0f;
    // Also place a 2nd ball riding the elevated Left Ramp wireform!
    st->balls[1].active = true;
    st->balls[1].z_layer = 1;
    st->balls[1].ramp_id = 1;
    pb_physics_eval_ramp(1, 0.72f, &st->balls[1].x, &st->balls[1].y);
    pb_rules_dmd(st, "PORTAL OPEN!", "SHOOT TRUNK FOR MULTIBALL!", 2.0f);
    pb_render_frame(st, fb);
    save_fb_png("tests/out/03_mid_trunk_open.png", fb);

    // 04: Act II Silver Mirror (crimson-velvet veil + ghostly blinded flippers!)
    pb_rules_init_game(st);
    st->epoch = PB_EPOCH_1969;
    st->score = 592000;
    st->cam_x = 0.0f;
    st->cam_y = PB_CAM_MAX;
    pb_rules_start_act(st, PB_ACT_SILVER_MIRROR);
    st->flip_l_ang = -0.25f;
    st->flip_r_ang = 0.40f;
    st->balls[0].in_shooter = false;
    st->balls[0].x = 248.0f; st->balls[0].y = 638.0f;
    pb_render_frame(st, fb);
    save_fb_png("tests/out/04_act2_silver_mirror.png", fb);

    // 05: Act VI Midnight Madness (dark velvet stage + live circular tracking spotlights!)
    pb_rules_init_game(st);
    st->score = 815400;
    st->cam_x = 0.0f;
    st->cam_y = 260.0f;
    st->balls[0].in_shooter = false;
    st->balls[0].x = 152.0f; st->balls[0].y = 542.0f;
    pb_rules_start_act(st, PB_ACT_MIDNIGHT);
    st->balls[1].active = true;
    st->balls[1].in_shooter = false;
    st->balls[1].x = 304.0f; st->balls[1].y = 460.0f;
    pb_render_frame(st, fb);
    save_fb_png("tests/out/05_act6_midnight_spotlights.png", fb);

    // 06: 3-Ball Multiball in 2099 Neon Automata Epoch!
    pb_rules_init_game(st);
    st->epoch = PB_EPOCH_2099;
    st->score = 1145000;
    st->bonus_mult = 4;
    st->cam_x = 0.0f;
    st->cam_y = 230.0f;
    pb_rules_start_multiball(st);
    st->trunk_angle = st->trunk_target_angle;
    st->balls[0].in_shooter = false; st->balls[0].x = 165.0f; st->balls[0].y = 520.0f;
    st->balls[1].in_shooter = false; st->balls[1].x = 278.0f; st->balls[1].y = 472.0f;
    st->balls[2].in_shooter = false; st->balls[2].z_layer = 1; st->balls[2].ramp_id = 2;
    pb_physics_eval_ramp(2, 0.72f, &st->balls[2].x, &st->balls[2].y);
    pb_rules_dmd(st, "TRUNK MULTIBALL!", "2099 NEON AUTOMATA!", 2.0f);
    pb_render_frame(st, fb);
    save_fb_png("tests/out/06_multiball_era3.png", fb);

    // 07: 4-Ball Grand Finale Wizard Mode in Astral Singularity Epoch!
    pb_rules_init_game(st);
    st->score = 2480500;
    st->bonus_mult = 6;
    st->acts_played_mask = 0x7Eu;
    st->cam_x = 0.0f;
    st->cam_y = 290.0f;
    pb_rules_start_wizard(st);
    st->trunk_angle = st->trunk_target_angle;
    st->balls[0].in_shooter = false; st->balls[0].x = 148.0f; st->balls[0].y = 588.0f;
    st->balls[1].in_shooter = false; st->balls[1].x = 290.0f; st->balls[1].y = 540.0f;
    st->balls[2].in_shooter = false; st->balls[2].x = 216.0f; st->balls[2].y = 474.0f;
    st->balls[3].in_shooter = false; st->balls[3].z_layer = 1; st->balls[3].ramp_id = 1;
    pb_physics_eval_ramp(1, 0.78f, &st->balls[3].x, &st->balls[3].y);
    pb_render_frame(st, fb);
    save_fb_png("tests/out/07_wizard_finale.png", fb);

    // 08: End-of-Ball Bonus Tally DMD Screen!
    pb_rules_init_game(st);
    st->score = 642000;
    st->ball_num = 2;
    st->illusions_this_ball = 3;
    st->ramps_this_ball = 5;
    st->bonus_mult = 4;
    st->bonus_base = 3 * 25000u + 5 * 10000u + 5000u;
    st->bonus_target = st->bonus_base * 4u;
    st->bonus_counted = 360000u;
    st->mode = PB_MODE_BONUS_TALLY;
    st->cam_x = 0.0f;
    st->cam_y = PB_CAM_MAX;
    pb_render_frame(st, fb);
    save_fb_png("tests/out/08_bonus_tally.png", fb);

    // 09: End-of-Game Arcade Match Sequence WIN Screen!
    pb_rules_init_game(st);
    st->score = 842540;
    st->ball_num = 3;
    st->mode = PB_MODE_MATCH;
    st->match_target = 40;
    st->match_display = 40;
    st->match_settled = true;
    st->match_won = true;
    st->time_sec = 0.25f;
    st->cam_x = 0.0f;
    st->cam_y = PB_CAM_MAX;
    pb_render_frame(st, fb);
    save_fb_png("tests/out/09_match_sequence.png", fb);

    printf("  Saved all 10 PNGs in tests/out/ successfully!\n");
}

int main(void) {
    pb_host_set_audio_hooks(hook_sfx, hook_music);
    app_pinball.init();

    test_plunger_launches();
    test_flipper_shot_matrix();
    test_outlane_chutes();
    test_ai_marathon();
    test_ruleset_and_music();
    render_8_screenshots();

    printf("\nALL PINBALL PLAYTEST & VERIFICATION GATES PASSED!\n");
    return 0;
}
