#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "audio.h"
#include "board.h"

// ============================================================================
// THE CLOCKWORK THEATRE — Full-Width 512 x 840 Arcade Pinball Architecture
// Playfield fills the circular 466px display symmetrically (x = 34..432);
// Shooter lane (x = 435..467) pans smoothly into view on plunge & glides off!
// ============================================================================

#define PB_W                512
#define PB_H                840
#define PB_CAM_MAX          374.0f   // PB_H - LCD_H
#define PB_CAM_X_MAX         46.0f   // PB_W - LCD_W (horizontal pan for shooter lane)

#define PB_PLAYFIELD_LEFT    34.0f
#define PB_PLAYFIELD_RIGHT  432.0f
#define PB_PLAYFIELD_CX     233.0f   // Exact center of 466px circular screen!

#define PB_SHOOTER_LEFT     435.0f
#define PB_SHOOTER_RIGHT    467.0f
#define PB_SHOOTER_CX       451.0f
#define PB_SHOOTER_GATE_Y   208.0f

#define PB_ARCH_CX          250.5f
#define PB_ARCH_CY          226.0f
#define PB_ARCH_R           216.5f

#define PB_BALL_R           11.0f
#define PB_MAX_BALLS        4
#define PB_SUBSTEPS         12
#define PB_GRAVITY          560.0f
#define PB_MAX_SPEED        1680.0f

// Flipper constants — Williams/Bally "Italian Bottom" spec (1.26x ball-diameter center gap!)
#define PB_FLIP_L_X         148.0f
#define PB_FLIP_R_X         318.0f
#define PB_FLIP_Y           746.0f
#define PB_FLIP_LEN         71.8f
#define PB_FLIP_R0          9.0f
#define PB_FLIP_R1          5.5f
#define PB_FLIP_REST_RAD    0.4189f   // +24 deg (matches inlane slope for seamless catches)
#define PB_FLIP_UP_RAD     -0.5061f   // -29 deg (53 deg crisp stroke)
#define PB_FLIP_OMEGA_UP    28.5f
#define PB_FLIP_OMEGA_DN    20.0f

// Straight vertical right-side spring plunger (pans into view via cam_x)
#define PB_PLUNGER_X        451.0f
#define PB_PLUNGER_REST_Y   640.0f
#define PB_PLUNGER_MAX_Y    686.0f
#define PB_PLUNGER_BASE_Y   708.0f

// Centerpiece 4-sided Rotating Magic Trunk (dead center of round glass!)
#define PB_TRUNK_X          233.0f
#define PB_TRUNK_Y          398.0f
#define PB_TRUNK_HALF       28.0f

// Captive Silver Ball channel (tucked cleanly left of Left Ramp sightline!)
#define PB_CAPTIVE_X0       116.0f
#define PB_CAPTIVE_Y0       488.0f
#define PB_CAPTIVE_X1        92.0f
#define PB_CAPTIVE_Y1       424.0f
#define PB_CAPTIVE_R        10.5f

// Basement Trapdoor Scoop
#define PB_TRAPDOOR_X       368.0f
#define PB_TRAPDOOR_Y       488.0f
#define PB_TRAPDOOR_R       16.0f

// Left Orbit Spinner
#define PB_SPINNER_X        61.0f
#define PB_SPINNER_Y        286.0f

// Left Outlane Kickback (centered in 30px failure chute: x = 34..64)
#define PB_KICKBACK_X       49.0f
#define PB_KICKBACK_Y       688.0f

// Drain line
#define PB_DRAIN_Y          816.0f

// Music Track IDs (routed through audio_set_custom_music_cb when >= 10)
typedef enum {
    PB_TRACK_OFF       = 0,
    PB_TRACK_PLUNGER   = 10,
    PB_TRACK_STAGE     = 11,
    PB_TRACK_SHADOWS   = 12,
    PB_TRACK_RUSH      = 13,
    PB_TRACK_MULTIBALL = 14,
    PB_TRACK_WIZARD    = 15,
} pb_music_track_t;

typedef enum {
    PB_MODE_PLAY = 0,
    PB_MODE_BONUS_TALLY,
    PB_MODE_MATCH,
    PB_MODE_GAME_OVER,
} pb_game_mode_t;

typedef enum {
    PB_EPOCH_1895 = 0,   // Grand Opera (velvet, mahogany, brass, warm amber)
    PB_EPOCH_1969 = 1,   // Electric Mirror (burgundy, chrome, electric cyan)
    PB_EPOCH_2099 = 2,   // Neon Automata (obsidian, ultraviolet, cyber mint)
    PB_EPOCH_ASTRAL = 3, // Astral Singularity (deep starfield, blinding gold)
    PB_EPOCH_COUNT = 4,
} pb_epoch_t;

typedef enum {
    PB_ACT_NONE = 0,
    PB_ACT_VANISHING = 1,     // Act I: The Vanishing (Trunk magnet + 3 Shard shots)
    PB_ACT_SILVER_MIRROR = 2, // Act II: The Silver Mirror (Blinded flippers veil + 3x + Ramp shatter)
    PB_ACT_GEARWORKS = 3,     // Act III: Gearworks Storm (Arcing bumpers + spinning Trunk)
    PB_ACT_TIME_WARP = 4,     // Act IV: Time Warp (0.60x low-G dilation + 5x Ramp/Spinner)
    PB_ACT_HOCUS_POCUS = 5,   // Act V: Hocus Pocus (Electrified outlane rescue magnets + Frenzy)
    PB_ACT_MIDNIGHT = 6,      // Act VI: Midnight Madness (12:00 dark stage + live spotlights + 2-ball)
} pb_act_t;

typedef struct {
    bool active;
    float x, y;
    float vx, vy;
    int z_layer;            // 0 = playfield, 1 = elevated ramp/wireform
    bool in_shooter;        // currently resting/traveling inside vertical shooter lane
    bool left_shooter;      // has cleared the one-way shooter gate at least once
    int ramp_id;            // 0 = none, 1 = left ramp, 2 = right ramp
    float ramp_t;           // 0..1 progress along elevated ramp spline
    bool captured;          // held in Trunk Portal or Basement Trapdoor
    int capture_kind;       // 1 = Trunk Portal, 2 = Basement Trapdoor
    float capture_timer;
    float capture_cx, capture_cy;
    float stuck_timer;
    float trail_x[4], trail_y[4];
    int trail_n;
} pb_ball_t;

typedef struct {
    float x, y;
    float r;
    float flash;
    float base_pitch;
} pb_bumper_t;

typedef struct {
    float x, y;
    float nx, ny;
    bool dropped;
    float flash;
} pb_target_t;

typedef struct {
    float x, y;
    float vx, vy;
    float life;
    uint16_t color;
} pb_spark_t;

#define PB_MAX_SPARKS 48

typedef struct {
    float x0, y0, x1, y1;
    float restitution;
    bool one_way;           // if true, only collides when dot(v, normal) < 0
    float ow_nx, ow_ny;
    bool is_sling;
    int sling_side;         // 0 = left, 1 = right
} pb_wall_t;

#define PB_MAX_WALLS 64

typedef struct {
    float x, y;
    float r;
    float restitution;
} pb_post_t;

#define PB_MAX_POSTS 32

typedef struct {
    float x, y;
} pb_vec2_t;

// Complete Table & Game State
typedef struct {
    // Game mode & progression
    pb_game_mode_t mode;
    uint32_t score;
    uint32_t high_score;
    int ball_num;             // 1..3
    int total_balls;          // 3
    int bonus_mult;           // 1..6
    int ramps_this_ball;
    int illusions_this_ball;
    int total_ramps;
    int total_bumper_hits;
    int total_trunk_spins;
    int total_acts_started;
    int total_multiballs;

    // Bonus tally animation
    float bonus_timer;
    uint32_t bonus_base;
    uint32_t bonus_target;
    uint32_t bonus_counted;
    float bonus_tick_acc;
    bool bonus_done;

    // Epochs & Acts
    pb_epoch_t epoch;
    int epoch_energy;         // 0..4 crystals/hits to advance epoch
    pb_act_t active_act;
    float act_timer;
    float act_duration;
    int act_progress;
    int act_goal;
    uint8_t acts_played_mask; // bits 1..6 for Acts I..VI
    int next_act_queued;      // 1..6 queued at Trunk
    bool act_ready_at_trunk;

    // Multiball & Wizard Mode
    int trunk_locks;          // 0..3
    bool multiball_active;
    bool wizard_active;
    float wizard_timer;
    int jackpots_collected;

    // Trunk 4-sided centerpiece
    int trunk_face;           // 0,1,2 = brass bash faces, 3 = open Crystal Portal
    float trunk_angle;        // radians (0, pi/2, pi, 3pi/2)
    float trunk_target_angle;
    float trunk_flash;
    float trunk_portal_pulse;
    int trunk_hits;

    // Playfield features
    bool tom_lit[3];          // Top T-O-M rollovers
    float tom_flash[3];
    bool skill_shot_armed;
    int skill_shot_lane;      // 0..2 flashing target lane

    pb_bumper_t bumpers[3];

    pb_target_t time_drops[4];
    float time_reset_timer;

    pb_target_t magic_standups[5];
    bool trapdoor_open;
    float trapdoor_flash;
    int mystery_cursor;

    // Captive ball
    float captive_s;          // 0..PB_CAPTIVE_LEN along axis
    float captive_v;
    float captive_len;
    float captive_dx, captive_dy;
    float captive_crystal_flash;

    // Spinner
    float spinner_angle;
    float spinner_omega;
    float spinner_accum;

    // Slingshot flash
    float sling_flash[2];

    // Saves & Kickback
    bool kickback_lit;
    float kickback_flash;
    float ball_save_timer;
    float hocus_arc_flash;

    // Plunger
    float plunger_pull;       // 0..1
    float plunger_y;          // world y of striker tip
    float plunger_vy;
    bool plunger_dragging;
    int plunger_drag_y0;
    float plunger_release_flash;

    // Flippers
    bool flip_l_cmd;
    bool flip_r_cmd;
    bool flip_l_prev;
    bool flip_r_prev;
    float flip_l_ang;
    float flip_r_ang;
    float flip_l_omega;
    float flip_r_omega;

    // Balls
    pb_ball_t balls[PB_MAX_BALLS];

    // Camera (x in [0 .. PB_CAM_X_MAX], y in [0 .. PB_CAM_MAX])
    float cam_x;
    float cam_vx;
    float cam_y;
    float cam_vy;

    // Tilt / Nudge IMU
    float tilt_bob;           // 0..1
    float tilt_cooldown;
    int tilt_warnings;
    bool tilted;
    float nudge_shake_x;
    float nudge_shake_y;

    // End-of-Game Arcade Match Sequence (00..90 vs score last two digits -> Free Replay!)
    int   match_target;      // 0, 10, ..., 90
    int   match_display;     // currently highlighted decade on spinning wheel
    int   match_steps_left;  // remaining decelerating wheel clicks
    float match_tick_timer;  // countdown to next wheel step
    float match_hold_timer;  // post-result dramatic hold before Free Replay or Game Over
    bool  match_settled;
    bool  match_won;

    // DMD Callout & GI
    char dmd_title[28];
    char dmd_sub[32];
    float dmd_timer;
    float gi_flash;
    float time_sec;

    // Music tracking
    pb_music_track_t music_track;
    bool music_hurry;

    // Particles
    pb_spark_t sparks[PB_MAX_SPARKS];
    int spark_head;

    // Static collision tables (built once)
    pb_wall_t walls[PB_MAX_WALLS];
    int wall_count;
    pb_post_t posts[PB_MAX_POSTS];
    int post_count;

    // RNG
    uint32_t rng;

    // Visual re-bake flag
    int baked_epoch;
} pb_state_t;

// ============================================================================
// Module APIs
// ============================================================================

// pb_physics.c
void pb_physics_build_geometry(pb_state_t *st);
void pb_physics_spawn_ball_in_shooter(pb_state_t *st, int slot);
void pb_physics_spawn_auto_ball(pb_state_t *st, int slot);
void pb_physics_launch_plunger(pb_state_t *st, float pull01);
void pb_physics_step(pb_state_t *st, float dt);
void pb_physics_nudge(pb_state_t *st, float ax, float ay);
void pb_physics_eval_ramp(int ramp_id, float t, float *out_x, float *out_y);
int  pb_physics_active_ball_count(const pb_state_t *st);
bool pb_physics_ball_waiting_in_shooter(const pb_state_t *st);

// pb_rules.c
void pb_rules_init_game(pb_state_t *st);
void pb_rules_start_ball(pb_state_t *st);
void pb_rules_update(pb_state_t *st, float dt);
void pb_rules_dmd(pb_state_t *st, const char *title, const char *sub, float dur);
void pb_rules_add_score(pb_state_t *st, uint32_t pts);
void pb_rules_spawn_sparks(pb_state_t *st, float x, float y, int count, uint16_t color);
void pb_rules_on_tom_lane(pb_state_t *st, int lane);
void pb_rules_on_flipper_lane_shift(pb_state_t *st, int dir);
void pb_rules_on_bumper(pb_state_t *st, int idx, float bx, float by);
void pb_rules_on_sling(pb_state_t *st, int side, float bx, float by);
void pb_rules_on_trunk_bash(pb_state_t *st, float bx, float by);
void pb_rules_on_trunk_portal(pb_state_t *st, int ball_idx);
void pb_rules_on_ramp_complete(pb_state_t *st, int ramp_id);
void pb_rules_on_time_drop(pb_state_t *st, int idx);
void pb_rules_on_magic_standup(pb_state_t *st, int idx);
void pb_rules_on_trapdoor(pb_state_t *st, int ball_idx);
void pb_rules_on_captive_crystal(pb_state_t *st);
void pb_rules_on_spinner_rev(pb_state_t *st);
void pb_rules_on_kickback(pb_state_t *st);
void pb_rules_on_hocus_save(pb_state_t *st);
void pb_rules_on_ball_drain(pb_state_t *st, int ball_idx);
void pb_rules_start_act(pb_state_t *st, pb_act_t act);
void pb_rules_start_multiball(pb_state_t *st);
void pb_rules_start_wizard(pb_state_t *st);
void pb_rules_advance_epoch(pb_state_t *st);
void pb_rules_update_music(pb_state_t *st);
void pb_rules_load_highscore(pb_state_t *st);
void pb_rules_save_highscore(pb_state_t *st);

// pb_music.c
float pb_music_next_sample(int track_id, bool hurry, float inv_sr);
void  pb_music_reset(void);

// pb_render.c
void pb_render_init(pb_state_t *st);
void pb_render_bake_playfield(pb_state_t *st, pb_epoch_t epoch);
void pb_render_frame(pb_state_t *st, uint16_t *fb);

// Host test hooks
#ifdef PINBALL_HOST_TEST
pb_state_t *pb_get_state(void);
void pb_host_set_audio_hooks(void (*sfx_cb)(sfx_kind_t, float, float),
                             void (*music_cb)(int, bool));
#endif
