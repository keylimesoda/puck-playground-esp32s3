#include "pb_types.h"
#include "gfx.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static void add_wall(pb_state_t *st, float x0, float y0, float x1, float y1,
                     float rest, bool one_way, float ow_nx, float ow_ny,
                     bool is_sling, int sling_side) {
    if (st->wall_count >= PB_MAX_WALLS) return;
    pb_wall_t *w = &st->walls[st->wall_count++];
    w->x0 = x0; w->y0 = y0; w->x1 = x1; w->y1 = y1;
    w->restitution = rest;
    w->one_way = one_way;
    w->ow_nx = ow_nx; w->ow_ny = ow_ny;
    w->is_sling = is_sling;
    w->sling_side = sling_side;
}

static void add_post(pb_state_t *st, float x, float y, float r, float rest) {
    if (st->post_count >= PB_MAX_POSTS) return;
    pb_post_t *p = &st->posts[st->post_count++];
    p->x = x; p->y = y; p->r = r; p->restitution = rest;
}

void pb_physics_build_geometry(pb_state_t *st) {
    st->wall_count = 0;
    st->post_count = 0;

    // --- Outer Straight Cabinet Walls (smooth tangent join to top arch at y=PB_ARCH_CY) ---
    // Left outer wall (x = 34)
    add_wall(st, PB_PLAYFIELD_LEFT, PB_ARCH_CY, PB_PLAYFIELD_LEFT, 718.0f, 0.52f, false, 0, 0, false, 0);
    // Right shooter outer wall (x = 467)
    add_wall(st, PB_SHOOTER_RIGHT, PB_ARCH_CY, PB_SHOOTER_RIGHT, PB_PLUNGER_BASE_Y, 0.50f, false, 0, 0, false, 0);
    // Shooter lane bottom floor
    add_wall(st, PB_SHOOTER_LEFT, PB_PLUNGER_BASE_Y, PB_SHOOTER_RIGHT, PB_PLUNGER_BASE_Y, 0.30f, false, 0, 0, false, 0);

    // Inner divider between Playfield (right=432) and Shooter Lane (left=435)
    add_wall(st, 433.5f, 216.0f, 433.5f, 718.0f, 0.52f, false, 0, 0, false, 0);
    add_post(st, 433.5f, 216.0f, 3.5f, 0.55f);

    // Shooter lane one-way spring wire gate: passes UP (vy < 0), blocks DOWN (vy > 0)
    // Segment (433.5, 214) -> (466, 194), upward-left normal (-0.525, -0.851)
    add_wall(st, 433.5f, 214.0f, 466.0f, 194.0f, 0.55f, true, -0.525f, -0.851f, false, 0);

    // Top-Left One-Way Arch Deflector Gate:
    // Blocks plunger launches moving R->L with dead-rubber cushioning (e=0.04) so every hard
    // launch drops cleanly straight down into T-O-M rollovers & Bumper Cathedral!
    // Passes Left Orbit shots moving L->R completely freely!
    add_wall(st, 169.0f, 22.0f, 172.0f, 96.0f, 0.04f, true, 0.999f, 0.040f, false, 0);

    // --- Lower Cabinet Apron (drains cleanly to x=233, y=830; >=30px clear under flipper pivots!) ---
    add_wall(st, PB_PLAYFIELD_LEFT, 718.0f, 196.0f, 830.0f, 0.42f, false, 0, 0, false, 0);
    add_wall(st, PB_PLAYFIELD_RIGHT, 718.0f, 270.0f, 830.0f, 0.42f, false, 0, 0, false, 0);

    // --- Williams/Bally "Italian Bottom" Outlane Deflector Shields ---
    // Upper inward-kicking angled bumpers push wall-riders INWARD toward the Inlane (NOT funneled into outlane!)
    // Flat bottom ledge avoids guiding balls back outward into the failure chute.
    add_wall(st, PB_PLAYFIELD_LEFT, 516.0f, 56.0f, 542.0f, 0.60f, false, 0, 0, false, 0);
    add_wall(st, 56.0f, 542.0f, PB_PLAYFIELD_LEFT, 546.0f, 0.42f, false, 0, 0, false, 0);
    add_post(st, 56.0f, 542.0f, 4.0f, 0.72f);

    add_wall(st, PB_PLAYFIELD_RIGHT, 516.0f, 410.0f, 542.0f, 0.60f, false, 0, 0, false, 0);
    add_wall(st, 410.0f, 542.0f, PB_PLAYFIELD_RIGHT, 546.0f, 0.42f, false, 0, 0, false, 0);
    add_post(st, 410.0f, 542.0f, 4.0f, 0.72f);

    // --- Staggered Left & Right Inlane / Outlane Divider Rails ---
    // Divider post rises ABOVE the slingshot top (y=578 vs y=610) to shield cross-table bounces
    // cleanly into the inlane, while preserving a 26.2px clean throat (30px wall-to-wall) for direct hits!
    // Inlane guide angles at 24.8 deg into the flipper pivot — seamlessly matching the 24 deg flipper rest!
    add_wall(st, 64.0f, 578.0f, 64.0f, 698.0f, 0.45f, false, 0, 0, false, 0);
    add_wall(st, 64.0f, 698.0f, PB_FLIP_L_X, PB_FLIP_Y - PB_FLIP_R0, 0.28f, false, 0, 0, false, 0);
    add_post(st, 64.0f, 578.0f, 3.8f, 0.72f);

    add_wall(st, 402.0f, 578.0f, 402.0f, 698.0f, 0.45f, false, 0, 0, false, 0);
    add_wall(st, 402.0f, 698.0f, PB_FLIP_R_X, PB_FLIP_Y - PB_FLIP_R0, 0.28f, false, 0, 0, false, 0);
    add_post(st, 402.0f, 578.0f, 3.8f, 0.72f);

    // --- Williams/Bally 41.4-deg Slingshot Triangles (kicks UP-AND-ACROSS above opposite outlane!) ---
    // Left slingshot: (104,610), (104,672), (164,678) -> active face normal (+0.750, -0.662)
    add_wall(st, 104.0f, 610.0f, 104.0f, 672.0f, 0.50f, false, 0, 0, false, 0);
    add_wall(st, 104.0f, 672.0f, 164.0f, 678.0f, 0.50f, false, 0, 0, false, 0);
    add_wall(st, 104.0f, 610.0f, 164.0f, 678.0f, 0.85f, false, 0, 0, true, 0);
    add_post(st, 104.0f, 610.0f, 4.5f, 0.65f);
    add_post(st, 104.0f, 672.0f, 4.5f, 0.60f);
    add_post(st, 164.0f, 678.0f, 4.5f, 0.65f);

    // Right slingshot: (362,610), (362,672), (302,678) -> active face normal (-0.750, -0.662)
    add_wall(st, 362.0f, 610.0f, 362.0f, 672.0f, 0.50f, false, 0, 0, false, 0);
    add_wall(st, 362.0f, 672.0f, 302.0f, 678.0f, 0.50f, false, 0, 0, false, 0);
    add_wall(st, 362.0f, 610.0f, 302.0f, 678.0f, 0.85f, false, 0, 0, true, 1);
    add_post(st, 362.0f, 610.0f, 4.5f, 0.65f);
    add_post(st, 362.0f, 672.0f, 4.5f, 0.60f);
    add_post(st, 302.0f, 678.0f, 4.5f, 0.65f);

    // --- Top T-O-M Rollover Lane Fins (x = 168, 214, 260, 306; y = 96..148) ---
    static const float kFinX[4] = {168.0f, 214.0f, 260.0f, 306.0f};
    for (int i = 0; i < 4; i++) {
        add_wall(st, kFinX[i], 96.0f, kFinX[i], 148.0f, 0.45f, false, 0, 0, false, 0);
        add_post(st, kFinX[i], 96.0f, 4.5f, 0.55f);
        add_post(st, kFinX[i], 148.0f, 4.5f, 0.55f);
    }

    // --- Upper-Mid Orbit & Ramp Guide Walls (Symmetrical around PB_PLAYFIELD_CX = 233!) ---
    // Left Orbit / Left Ramp separator (Left Orbit: 34..88 = 54px)
    add_wall(st, 88.0f, 214.0f, 88.0f, 326.0f, 0.50f, false, 0, 0, false, 0);
    add_post(st, 88.0f, 214.0f, 4.5f, 0.58f);
    add_post(st, 88.0f, 326.0f, 4.5f, 0.62f);

    // Left Ramp inner right wall (Left Ramp mouth: 88..160 = 72px)
    add_wall(st, 160.0f, 290.0f, 160.0f, 336.0f, 0.50f, false, 0, 0, false, 0);
    add_post(st, 160.0f, 290.0f, 4.5f, 0.58f);
    add_post(st, 160.0f, 336.0f, 4.5f, 0.62f);

    // Right Ramp inner left wall (Right Ramp mouth: 306..378 = 72px)
    add_wall(st, 306.0f, 290.0f, 306.0f, 336.0f, 0.50f, false, 0, 0, false, 0);
    add_post(st, 306.0f, 290.0f, 4.5f, 0.58f);
    add_post(st, 306.0f, 336.0f, 4.5f, 0.62f);

    // Right Orbit / Right Ramp separator (Right Orbit: 378..432 = 54px)
    add_wall(st, 378.0f, 214.0f, 378.0f, 326.0f, 0.50f, false, 0, 0, false, 0);
    add_post(st, 378.0f, 214.0f, 4.5f, 0.58f);
    add_post(st, 378.0f, 326.0f, 4.5f, 0.62f);

    // --- Captive Ball Channel Side Guard Posts ---
    // Channel runs from front (116,488) to back (92,424).
    add_wall(st, 80.0f, 428.0f, 102.0f, 486.0f, 0.55f, false, 0, 0, false, 0);
    add_wall(st, 104.0f, 418.0f, 128.0f, 476.0f, 0.55f, false, 0, 0, false, 0);
    add_wall(st, 80.0f, 428.0f, 104.0f, 418.0f, 0.55f, false, 0, 0, false, 0);
    add_post(st, 102.0f, 486.0f, 4.0f, 0.62f);
    add_post(st, 128.0f, 476.0f, 4.0f, 0.62f);

    // --- Initialize 3-Bumper Cathedral Nest (centered under T-O-M!) ---
    st->bumpers[0] = (pb_bumper_t){ .x = 178.0f, .y = 208.0f, .r = 21.0f, .flash = 0.0f, .base_pitch = 0.92f };
    st->bumpers[1] = (pb_bumper_t){ .x = 296.0f, .y = 204.0f, .r = 21.0f, .flash = 0.0f, .base_pitch = 1.08f };
    st->bumpers[2] = (pb_bumper_t){ .x = 237.0f, .y = 280.0f, .r = 21.0f, .flash = 0.0f, .base_pitch = 1.24f };

    // --- Initialize Left 4-Bank T-I-M-E Drop Targets ---
    for (int i = 0; i < 4; i++) {
        st->time_drops[i].x = 44.0f + i * 2.0f;
        st->time_drops[i].y = 408.0f + i * 28.0f;
        st->time_drops[i].nx = 0.985f;
        st->time_drops[i].ny = -0.17f;
        st->time_drops[i].dropped = false;
        st->time_drops[i].flash = 0.0f;
    }

    // --- Initialize Right 5 M-A-G-I-C Standup Targets ---
    for (int i = 0; i < 5; i++) {
        st->magic_standups[i].x = 421.0f;
        st->magic_standups[i].y = 384.0f + i * 26.0f;
        st->magic_standups[i].nx = -0.985f;
        st->magic_standups[i].ny = -0.17f;
        st->magic_standups[i].dropped = false;
        st->magic_standups[i].flash = 0.0f;
    }

    // --- Captive Ball Axis ---
    float cdx = PB_CAPTIVE_X1 - PB_CAPTIVE_X0;
    float cdy = PB_CAPTIVE_Y1 - PB_CAPTIVE_Y0;
    st->captive_len = sqrtf(cdx * cdx + cdy * cdy);
    st->captive_dx = cdx / st->captive_len;
    st->captive_dy = cdy / st->captive_len;
    st->captive_s = 0.0f;
    st->captive_v = 0.0f;
}

// Smooth Catmull-Rom-like elevated ramp path (ramp_id 1 = Left Grand Balcony, 2 = Right Time Vortex)
void pb_physics_eval_ramp(int ramp_id, float t, float *out_x, float *out_y) {
    static const pb_vec2_t kLeftPts[8] = {
        {124.0f, 328.0f},
        {114.0f, 215.0f},
        {104.0f, 118.0f},
        { 72.0f, 112.0f},
        { 52.0f, 206.0f},
        { 54.0f, 360.0f},
        { 74.0f, 500.0f},
        { 84.0f, 624.0f},
    };
    static const pb_vec2_t kRightPts[8] = {
        {342.0f, 328.0f},
        {352.0f, 215.0f},
        {362.0f, 118.0f},
        {394.0f, 112.0f},
        {414.0f, 206.0f},
        {412.0f, 360.0f},
        {392.0f, 500.0f},
        {382.0f, 624.0f},
    };
    const pb_vec2_t *pts = (ramp_id == 1) ? kLeftPts : kRightPts;
    const int n = 8;
    t = clampf(t, 0.0f, 1.0f);
    float seg_f = t * (float)(n - 1);
    int i1 = (int)seg_f;
    if (i1 >= n - 1) i1 = n - 2;
    float u = seg_f - (float)i1;
    int i0 = i1 > 0 ? i1 - 1 : 0;
    int i2 = i1 + 1;
    int i3 = (i1 + 2 < n) ? i1 + 2 : n - 1;

    float u2 = u * u;
    float u3 = u2 * u;
    // Centripetal-style uniform Catmull-Rom
    float x = 0.5f * ((2.0f * pts[i1].x) +
                      (-pts[i0].x + pts[i2].x) * u +
                      (2.0f * pts[i0].x - 5.0f * pts[i1].x + 4.0f * pts[i2].x - pts[i3].x) * u2 +
                      (-pts[i0].x + 3.0f * pts[i1].x - 3.0f * pts[i2].x + pts[i3].x) * u3);
    float y = 0.5f * ((2.0f * pts[i1].y) +
                      (-pts[i0].y + pts[i2].y) * u +
                      (2.0f * pts[i0].y - 5.0f * pts[i1].y + 4.0f * pts[i2].y - pts[i3].y) * u2 +
                      (-pts[i0].y + 3.0f * pts[i1].y - 3.0f * pts[i2].y + pts[i3].y) * u3);
    *out_x = x;
    *out_y = y;
}

void pb_physics_spawn_ball_in_shooter(pb_state_t *st, int slot) {
    if (slot < 0 || slot >= PB_MAX_BALLS) return;
    pb_ball_t *b = &st->balls[slot];
    memset(b, 0, sizeof(*b));
    b->active = true;
    b->x = PB_PLUNGER_X;
    b->y = PB_PLUNGER_REST_Y - PB_BALL_R;
    b->vx = 0.0f;
    b->vy = 0.0f;
    b->in_shooter = true;
    b->left_shooter = false;
    st->plunger_pull = 0.0f;
    st->plunger_y = PB_PLUNGER_REST_Y;
    st->plunger_vy = 0.0f;
}

void pb_physics_spawn_auto_ball(pb_state_t *st, int slot) {
    pb_physics_spawn_ball_in_shooter(st, slot);
    // Crisp automatic plunger launch (~68% pull -> drops right into O/T rollover & Cathedral)
    pb_physics_launch_plunger(st, 0.68f);
}

void pb_physics_launch_plunger(pb_state_t *st, float pull01) {
    pull01 = clampf(pull01, 0.25f, 1.0f);
    bool launched = false;
    for (int i = 0; i < PB_MAX_BALLS; i++) {
        pb_ball_t *b = &st->balls[i];
        if (!b->active || !b->in_shooter) continue;
        if (b->y > 540.0f) {
            // Calibrated spring velocity for wider 216.5px arch:
            // 30% -> 1036 px/s (M rollover), 60% -> 1162 px/s (O rollover), 100% -> 1330 px/s (T rollover!)
            float v_launch = 910.0f + pull01 * 420.0f;
            b->vx = 0.0f;
            b->vy = -v_launch;
            b->y = PB_PLUNGER_REST_Y - PB_BALL_R - 1.0f;
            launched = true;
        }
    }
    st->plunger_pull = 0.0f;
    st->plunger_y = PB_PLUNGER_REST_Y;
    st->plunger_vy = -900.0f * pull01;
    st->plunger_release_flash = 1.0f;
    if (launched) {
        audio_play_sfx(SFX_PLUNGER, 0.85f + pull01 * 0.35f, 0.72f);
        if (st->ball_save_timer < 12.0f && !st->multiball_active && !st->wizard_active) {
            st->ball_save_timer = 12.0f;
        }
    }
}

int pb_physics_active_ball_count(const pb_state_t *st) {
    int c = 0;
    for (int i = 0; i < PB_MAX_BALLS; i++) {
        if (st->balls[i].active) c++;
    }
    return c;
}

bool pb_physics_ball_waiting_in_shooter(const pb_state_t *st) {
    for (int i = 0; i < PB_MAX_BALLS; i++) {
        const pb_ball_t *b = &st->balls[i];
        if (b->active && b->in_shooter && b->y > 540.0f && fabsf(b->vy) < 120.0f) {
            return true;
        }
    }
    return false;
}

void pb_physics_nudge(pb_state_t *st, float ax, float ay) {
    if (st->mode != PB_MODE_PLAY || st->tilted) return;
    float mag = sqrtf(ax * ax + ay * ay);
    if (mag < 0.01f) return;

    st->tilt_bob = clampf(st->tilt_bob + mag * 0.42f, 0.0f, 1.5f);
    st->nudge_shake_x = clampf(ax * 6.0f, -6.0f, 6.0f);
    st->nudge_shake_y = clampf(ay * 6.0f, -6.0f, 6.0f);

    if (st->tilt_bob >= 1.0f && st->tilt_cooldown <= 0.0f) {
        st->tilt_warnings++;
        st->tilt_bob = 0.55f;
        st->tilt_cooldown = 0.65f;
        if (st->tilt_warnings >= 3) {
            st->tilted = true;
            st->flip_l_cmd = false;
            st->flip_r_cmd = false;
            audio_play_sfx(SFX_TILT, 1.0f, 0.90f);
            pb_rules_dmd(st, "TILT!", "FLIPPERS DISABLED", 3.0f);
            return;
        } else {
            audio_play_sfx(SFX_TILT, 1.35f, 0.60f);
            pb_rules_dmd(st, "DANGER!", (st->tilt_warnings == 1) ? "WARNING 1 OF 2" : "FINAL WARNING!", 1.4f);
        }
    }

    // Apply physical nudge impulse to active playfield balls
    for (int i = 0; i < PB_MAX_BALLS; i++) {
        pb_ball_t *b = &st->balls[i];
        if (!b->active || b->in_shooter || b->captured || b->z_layer != 0) continue;
        b->vx += clampf(ax * 195.0f, -210.0f, 210.0f);
        b->vy += clampf(ay * 165.0f - 45.0f, -180.0f, 140.0f);
    }
}

// Collide ball against a single line segment (returns true if hit)
static bool collide_segment(pb_ball_t *b, float x0, float y0, float x1, float y1,
                            float rest, bool one_way, float ow_nx, float ow_ny,
                            float *out_nx, float *out_ny, float *out_vn) {
    float sx = x1 - x0, sy = y1 - y0;
    float len2 = sx * sx + sy * sy;
    if (len2 < 1e-4f) return false;
    float t = ((b->x - x0) * sx + (b->y - y0) * sy) / len2;
    t = clampf(t, 0.0f, 1.0f);
    float cx = x0 + t * sx;
    float cy = y0 + t * sy;
    float dx = b->x - cx;
    float dy = b->y - cy;
    float d2 = dx * dx + dy * dy;
    if (d2 >= PB_BALL_R * PB_BALL_R || d2 < 1e-8f) return false;

    float d = sqrtf(d2);
    float nx = dx / d;
    float ny = dy / d;

    if (one_way) {
        // Only collide if ball is approaching the blocking side (opposite ow_n)
        float vn_ow = b->vx * ow_nx + b->vy * ow_ny;
        if (vn_ow >= 0.0f) return false;
        // Force push-out along ow_n
        nx = ow_nx;
        ny = ow_ny;
    }

    float pen = PB_BALL_R - d;
    b->x += nx * pen;
    b->y += ny * pen;

    float vn = b->vx * nx + b->vy * ny;
    if (vn < 0.0f) {
        b->vx -= (1.0f + rest) * vn * nx;
        b->vy -= (1.0f + rest) * vn * ny;
        // Mild tangential friction
        float tx = -ny, ty = nx;
        float vt = b->vx * tx + b->vy * ty;
        b->vx -= vt * 0.012f * tx;
        b->vy -= vt * 0.012f * ty;
    }
    if (out_nx) *out_nx = nx;
    if (out_ny) *out_ny = ny;
    if (out_vn) *out_vn = vn;
    return true;
}

static void collide_flipper(pb_state_t *st, pb_ball_t *b, bool is_right, float sub_dt) {
    float px = is_right ? PB_FLIP_R_X : PB_FLIP_L_X;
    float py = PB_FLIP_Y;
    float ang = is_right ? st->flip_r_ang : st->flip_l_ang;
    float omega = is_right ? st->flip_r_omega : st->flip_l_omega;

    float ca = cosf(ang), sa = sinf(ang);
    float dir_x = is_right ? -ca : ca;
    float dir_y = sa;

    float dx = b->x - px;
    float dy = b->y - py;
    float s = clampf(dx * dir_x + dy * dir_y, 0.0f, PB_FLIP_LEN);
    float u = s / PB_FLIP_LEN;
    float r_flip = PB_FLIP_R0 + (PB_FLIP_R1 - PB_FLIP_R0) * u;

    float cx = px + s * dir_x;
    float cy = py + s * dir_y;
    float rx = b->x - cx;
    float ry = b->y - cy;
    float d2 = rx * rx + ry * ry;
    float min_r = PB_BALL_R + r_flip;
    if (d2 >= min_r * min_r || d2 < 1e-8f) return;

    float d = sqrtf(d2);
    float nx = rx / d;
    float ny = ry / d;

    // Push ball cleanly outside tapered capsule
    float pen = min_r - d;
    b->x += nx * pen;
    b->y += ny * pen;

    // Exact surface velocity at contact point s along rotating flipper:
    // Left:  pos(s) = (px + s*cos(a), py + s*sin(a)) => d/dt = (-s*sin(a)*w, +s*cos(a)*w)
    // Right: pos(s) = (px - s*cos(a), py + s*sin(a)) => d/dt = (+s*sin(a)*w, +s*cos(a)*w)
    float vs_x = (is_right ? (s * sa * omega) : (-s * sa * omega));
    float vs_y = s * ca * omega;

    float rvx = b->vx - vs_x;
    float rvy = b->vy - vs_y;
    float vn = rvx * nx + rvy * ny;

    if (vn < 0.0f) {
        bool swinging_up = (omega < -1.5f);
        float e = swinging_up ? 0.60f : 0.24f;
        float j = -(1.0f + e) * vn;
        b->vx += j * nx;
        b->vy += j * ny;

        if (swinging_up && ny < -0.15f) {
            // Crisp arcade solenoid transfer so upper ramps & orbits feel explosive and accurate
            float lever = 0.48f + 0.52f * u;
            float boost = 175.0f * lever;
            b->vx += nx * boost;
            b->vy += ny * boost;
        } else {
            // Proper time-scaled rolling friction (fixes 12-substep Velcro stickiness!)
            // Resting flipper rolls briskly & smoothly; raised inner pocket cradles cleanly.
            float tx = -ny, ty = nx;
            float vt = (b->vx - vs_x) * tx + (b->vy - vs_y) * ty;
            bool in_cradle = (ang < -0.05f && u < 0.55f && fabsf(vt) < 220.0f);
            float drag_rate = in_cradle ? 5.5f : 0.65f;
            float kill = clampf(drag_rate * sub_dt, 0.0f, 0.25f);
            b->vx -= vt * kill * tx;
            b->vy -= vt * kill * ty;
        }
    }
}

static void collide_trunk(pb_state_t *st, pb_ball_t *b, int ball_idx) {
    float dx = b->x - PB_TRUNK_X;
    float dy = b->y - PB_TRUNK_Y;
    float max_reach = PB_TRUNK_HALF * 1.42f + PB_BALL_R + 6.0f;
    if (dx * dx + dy * dy > max_reach * max_reach) return;

    // Transform into Trunk's local frame (rotated by -trunk_angle)
    float ca = cosf(st->trunk_angle);
    float sa = sinf(st->trunk_angle);
    float lx =  dx * ca + dy * sa;
    float ly = -dx * sa + dy * ca;

    float H = PB_TRUNK_HALF;
    float cx = clampf(lx, -H, H);
    float cy = clampf(ly, -H, H);
    float rlx = lx - cx;
    float rly = ly - cy;
    float d2 = rlx * rlx + rly * rly;
    if (d2 >= PB_BALL_R * PB_BALL_R) return;

    // Determine which local face was struck
    // Local -X face is the glowing Crystal Portal (faces straight DOWN toward flippers when trunk_face == 3!)
    bool hit_portal_face = (lx <= -H + 4.0f && fabsf(ly) <= H - 3.0f);

    if (hit_portal_face && !st->tilted) {
        // Magnetic Portal Capture!
        b->captured = true;
        b->capture_kind = 1;
        b->capture_timer = 0.46f;
        b->capture_cx = PB_TRUNK_X;
        b->capture_cy = PB_TRUNK_Y;
        b->vx = 0.0f;
        b->vy = 0.0f;
        pb_rules_on_trunk_portal(st, ball_idx);
        return;
    }

    // Solid brass/mahogany bash face bounce
    float lnx, lny, pen;
    if (d2 < 1e-6f) {
        // Inside box: push out along nearest axis
        float px = H - fabsf(lx);
        float py = H - fabsf(ly);
        if (px < py) {
            lnx = lx >= 0 ? 1.0f : -1.0f; lny = 0.0f; pen = px + PB_BALL_R;
        } else {
            lnx = 0.0f; lny = ly >= 0 ? 1.0f : -1.0f; pen = py + PB_BALL_R;
        }
    } else {
        float d = sqrtf(d2);
        lnx = rlx / d;
        lny = rly / d;
        pen = PB_BALL_R - d;
    }

    // Rotate normal back to world frame
    float wnx = lnx * ca - lny * sa;
    float wny = lnx * sa + lny * ca;

    b->x += wnx * pen;
    b->y += wny * pen;

    float vn = b->vx * wnx + b->vy * wny;
    if (vn < 0.0f) {
        b->vx -= 1.65f * vn * wnx;
        b->vy -= 1.65f * vn * wny;
        // Slight outward kick so the ball never clings to the rotating box
        b->vx += wnx * 140.0f;
        b->vy += wny * 140.0f;
        if (-vn > 90.0f && !st->tilted) {
            pb_rules_on_trunk_bash(st, b->x, b->y);
        }
    }
}

static void step_captive_ball(pb_state_t *st, float sub_dt, float grav_scale) {
    // Gravity component along channel axis (from back (110,420) down toward front (136,482))
    float g_axis = PB_GRAVITY * grav_scale * st->captive_dy; // dy < 0, so g_axis < 0 pulls back toward s=0
    st->captive_v += g_axis * sub_dt;
    st->captive_v *= (1.0f - 0.55f * sub_dt);
    st->captive_s += st->captive_v * sub_dt;

    if (st->captive_s < 0.0f) {
        st->captive_s = 0.0f;
        if (st->captive_v < 0.0f) st->captive_v = -st->captive_v * 0.25f;
    }
    if (st->captive_s > st->captive_len) {
        st->captive_s = st->captive_len;
        if (st->captive_v > 65.0f && !st->tilted) {
            pb_rules_on_captive_crystal(st);
        }
        if (st->captive_v > 0.0f) st->captive_v = -st->captive_v * 0.62f;
    }

    // Ball-to-captive-ball Newton's cradle collision
    float cx = PB_CAPTIVE_X0 + st->captive_dx * st->captive_s;
    float cy = PB_CAPTIVE_Y0 + st->captive_dy * st->captive_s;
    float min_r = PB_BALL_R + PB_CAPTIVE_R;

    for (int i = 0; i < PB_MAX_BALLS; i++) {
        pb_ball_t *b = &st->balls[i];
        if (!b->active || b->in_shooter || b->captured || b->z_layer != 0) continue;
        float dx = b->x - cx;
        float dy = b->y - cy;
        float d2 = dx * dx + dy * dy;
        if (d2 >= min_r * min_r || d2 < 1e-6f) continue;

        float d = sqrtf(d2);
        float nx = dx / d;
        float ny = dy / d;
        float pen = min_r - d;
        b->x += nx * pen;
        b->y += ny * pen;

        float cvx = st->captive_dx * st->captive_v;
        float cvy = st->captive_dy * st->captive_v;
        float rvx = b->vx - cvx;
        float rvy = b->vy - cvy;
        float vn = rvx * nx + rvy * ny;
        if (vn < 0.0f) {
            float e = 0.88f;
            float j = -(1.0f + e) * vn * 0.55f;
            b->vx += j * nx;
            b->vy += j * ny;
            // Transfer momentum onto captive channel axis
            float imp_axis = -(j * (nx * st->captive_dx + ny * st->captive_dy));
            st->captive_v += imp_axis * 1.45f;
            audio_play_sfx(SFX_CLACK, 1.15f, clampf(-vn / 550.0f, 0.25f, 0.85f));
        }
    }
}

static void step_camera(pb_state_t *st, float dt) {
    // Always prioritize the lowest active ball; lock strictly to bottom when in lower arena or shooter!
    bool lock_bottom = true;
    bool show_shooter = false;
    float lowest_y = -100.0f;
    float lowest_vy = 0.0f;
    bool any_active = false;

    for (int i = 0; i < PB_MAX_BALLS; i++) {
        const pb_ball_t *b = &st->balls[i];
        if (!b->active) continue;
        any_active = true;
        if (b->in_shooter) {
            show_shooter = true;
            if (b->y > 540.0f) {
                lock_bottom = true;
                lowest_y = PB_H;
                break;
            }
        }
        if (b->y > lowest_y) {
            lowest_y = b->y;
            lowest_vy = b->vy;
        }
    }

    float target_y = PB_CAM_MAX;
    if (any_active && lowest_y <= 460.0f) {
        lock_bottom = false;
        float lead = clampf(lowest_vy * 0.14f, -80.0f, 65.0f);
        target_y = clampf(lowest_y + lead - 210.0f, 0.0f, PB_CAM_MAX);
    } else if (lock_bottom) {
        target_y = PB_CAM_MAX;
    }

    // Critically damped vertical camera spring
    float wn = lock_bottom ? 15.0f : 11.5f;
    float err = target_y - st->cam_y;
    float acc = wn * wn * err - 2.0f * wn * st->cam_vy;
    st->cam_vy += acc * dt;
    st->cam_y += st->cam_vy * dt;
    if (st->cam_y < 0.0f) { st->cam_y = 0.0f; st->cam_vy = 0.0f; }
    if (st->cam_y > PB_CAM_MAX) { st->cam_y = PB_CAM_MAX; st->cam_vy = 0.0f; }

    // Smooth horizontal pan: pan right to reveal plunger tube on plunge, then glide to 0 (full-width playfield!)
    float target_x = (st->mode == PB_MODE_PLAY && (show_shooter || st->plunger_dragging)) ? PB_CAM_X_MAX : 0.0f;
    float wnx = 9.5f;
    float ex = target_x - st->cam_x;
    float ax = wnx * wnx * ex - 2.0f * wnx * st->cam_vx;
    st->cam_vx += ax * dt;
    st->cam_x += st->cam_vx * dt;
    if (st->cam_x < 0.0f) { st->cam_x = 0.0f; st->cam_vx = 0.0f; }
    if (st->cam_x > PB_CAM_X_MAX) { st->cam_x = PB_CAM_X_MAX; st->cam_vx = 0.0f; }
}

void pb_physics_step(pb_state_t *st, float dt) {
    if (st->mode != PB_MODE_PLAY) {
        step_camera(st, dt);
        return;
    }

    // Time Warp (Act IV) slows gravity & physics time cleanly to 0.60x!
    float grav_scale = (st->active_act == PB_ACT_TIME_WARP) ? 0.60f : 1.0f;
    float sub_dt = dt / (float)PB_SUBSTEPS;

    // Smoothly rotate Magic Trunk toward target angle
    float angle_err = st->trunk_target_angle - st->trunk_angle;
    if (fabsf(angle_err) > 0.002f) {
        float step_a = clampf(angle_err * 12.0f * dt, -8.5f * dt, 8.5f * dt);
        if (fabsf(step_a) >= fabsf(angle_err)) st->trunk_angle = st->trunk_target_angle;
        else st->trunk_angle += step_a;
    }

    // Update plunger visual spring recovery
    if (!st->plunger_dragging) {
        float py_err = PB_PLUNGER_REST_Y - st->plunger_y;
        st->plunger_vy += (py_err * 280.0f - st->plunger_vy * 18.0f) * dt;
        st->plunger_y += st->plunger_vy * dt;
        if (fabsf(py_err) < 0.5f && fabsf(st->plunger_vy) < 5.0f) {
            st->plunger_y = PB_PLUNGER_REST_Y;
            st->plunger_vy = 0.0f;
        }
    } else {
        st->plunger_y = PB_PLUNGER_REST_Y + st->plunger_pull * (PB_PLUNGER_MAX_Y - PB_PLUNGER_REST_Y);
        st->plunger_vy = 0.0f;
    }

    // Update spinner rotation & tick scoring
    if (fabsf(st->spinner_omega) > 0.2f) {
        float dtheta = st->spinner_omega * dt;
        st->spinner_angle += dtheta;
        st->spinner_accum += fabsf(dtheta);
        while (st->spinner_accum >= (float)M_PI) {
            st->spinner_accum -= (float)M_PI;
            if (!st->tilted) pb_rules_on_spinner_rev(st);
        }
        st->spinner_omega *= powf(0.28f, dt);
    } else {
        st->spinner_omega = 0.0f;
    }

    // Update flipper lane-change on rising edge
    if (!st->tilted) {
        if (st->flip_l_cmd && !st->flip_l_prev) {
            audio_play_sfx(SFX_FLIPPER, 0.96f, 0.58f);
            pb_rules_on_flipper_lane_shift(st, -1);
        }
        if (st->flip_r_cmd && !st->flip_r_prev) {
            audio_play_sfx(SFX_FLIPPER, 1.06f, 0.58f);
            pb_rules_on_flipper_lane_shift(st, +1);
        }
    }
    st->flip_l_prev = st->flip_l_cmd;
    st->flip_r_prev = st->flip_r_cmd;

    // Update tilt bob decay & screen nudge shake
    st->tilt_bob = fmaxf(0.0f, st->tilt_bob - 0.30f * dt);
    if (st->tilt_cooldown > 0.0f) st->tilt_cooldown -= dt;
    st->nudge_shake_x *= powf(0.002f, dt);
    st->nudge_shake_y *= powf(0.002f, dt);

    // Handle captured balls (Trunk Portal / Basement Trapdoor)
    for (int i = 0; i < PB_MAX_BALLS; i++) {
        pb_ball_t *b = &st->balls[i];
        if (!b->active || !b->captured) continue;
        b->capture_timer -= dt;
        // Spiral inward visually
        float ang = b->capture_timer * 18.0f;
        float rad = clampf(b->capture_timer * 24.0f, 0.0f, 12.0f);
        b->x = b->capture_cx + cosf(ang) * rad;
        b->y = b->capture_cy + sinf(ang) * rad;
        if (b->capture_timer <= 0.0f) {
            b->captured = false;
            if (b->capture_kind == 1) {
                // Trunk eject: aim safely toward Left or Right Flipper (NEVER SDTM!)
                float side = ((st->rng = st->rng * 1664525u + 1013904223u) & 0x10000u) ? 1.0f : -1.0f;
                b->x = PB_TRUNK_X + side * 12.0f;
                b->y = PB_TRUNK_Y + PB_TRUNK_HALF + PB_BALL_R + 5.0f;
                b->vx = side * 145.0f;
                b->vy = 320.0f;
                audio_play_sfx(SFX_KICKBACK, 1.15f, 0.65f);
            } else {
                // Basement Trapdoor eject: kick safely left-down toward Left Flipper
                b->x = PB_TRAPDOOR_X - 18.0f;
                b->y = PB_TRAPDOOR_Y + 12.0f;
                b->vx = -235.0f;
                b->vy = 240.0f;
                audio_play_sfx(SFX_KICKBACK, 1.05f, 0.65f);
            }
            b->capture_kind = 0;
        }
    }

    // 720 Hz Rigid-Body Substep Loop (12 substeps per 60 Hz frame)
    for (int sub = 0; sub < PB_SUBSTEPS; sub++) {
        // 1. Advance flippers smoothly
        bool l_up = st->flip_l_cmd && !st->tilted;
        bool r_up = st->flip_r_cmd && !st->tilted;

        float prev_la = st->flip_l_ang;
        if (l_up) {
            st->flip_l_ang -= PB_FLIP_OMEGA_UP * sub_dt;
            if (st->flip_l_ang < PB_FLIP_UP_RAD) st->flip_l_ang = PB_FLIP_UP_RAD;
        } else {
            st->flip_l_ang += PB_FLIP_OMEGA_DN * sub_dt;
            if (st->flip_l_ang > PB_FLIP_REST_RAD) st->flip_l_ang = PB_FLIP_REST_RAD;
        }
        st->flip_l_omega = (st->flip_l_ang - prev_la) / sub_dt;

        float prev_ra = st->flip_r_ang;
        if (r_up) {
            st->flip_r_ang -= PB_FLIP_OMEGA_UP * sub_dt;
            if (st->flip_r_ang < PB_FLIP_UP_RAD) st->flip_r_ang = PB_FLIP_UP_RAD;
        } else {
            st->flip_r_ang += PB_FLIP_OMEGA_DN * sub_dt;
            if (st->flip_r_ang > PB_FLIP_REST_RAD) st->flip_r_ang = PB_FLIP_REST_RAD;
        }
        st->flip_r_omega = (st->flip_r_ang - prev_ra) / sub_dt;

        // 2. Step Captive Ball
        step_captive_ball(st, sub_dt, grav_scale);

        // 3. Step every active pinball
        for (int i = 0; i < PB_MAX_BALLS; i++) {
            pb_ball_t *b = &st->balls[i];
            if (!b->active || b->captured) continue;

            // --- Elevated Ramp Spline Mode (z_layer == 1) ---
            if (b->z_layer == 1) {
                float ramp_dur = (st->active_act == PB_ACT_TIME_WARP) ? 1.85f : 1.32f;
                float prev_x = b->x, prev_y = b->y;
                b->ramp_t += sub_dt / ramp_dur;
                if (b->ramp_t >= 1.0f) {
                    // Clean wireform exit directly into Left or Right Inlane!
                    pb_physics_eval_ramp(b->ramp_id, 1.0f, &b->x, &b->y);
                    b->z_layer = 0;
                    b->vx = 0.0f;
                    b->vy = 215.0f;
                    int finished_ramp = b->ramp_id;
                    b->ramp_id = 0;
                    b->ramp_t = 0.0f;
                    pb_rules_on_ramp_complete(st, finished_ramp);
                } else {
                    pb_physics_eval_ramp(b->ramp_id, b->ramp_t, &b->x, &b->y);
                    b->vx = (b->x - prev_x) / sub_dt;
                    b->vy = (b->y - prev_y) / sub_dt;
                }
                continue;
            }

            // --- Playfield Ball Integration ---
            float prev_y = b->y;

            // Gravity & tiny rolling drag
            b->vy += PB_GRAVITY * grav_scale * sub_dt;
            float drag = b->in_shooter ? 0.05f : 0.08f;
            b->vx *= (1.0f - drag * sub_dt);
            b->vy *= (1.0f - drag * sub_dt);

            // Trunk Magnet assist when Portal is facing down (trunk_face == 3) or Act I Vanishing
            if (!b->in_shooter && !st->tilted &&
                (st->trunk_face == 3 || st->active_act == PB_ACT_VANISHING)) {
                float mdx = PB_TRUNK_X - b->x;
                float mdy = (PB_TRUNK_Y + 24.0f) - b->y;
                float md2 = mdx * mdx + mdy * mdy;
                if (md2 > 144.0f && md2 < 68.0f * 68.0f && b->y > PB_TRUNK_Y + 12.0f && b->vy < 80.0f) {
                    float md = sqrtf(md2);
                    float pull = (st->active_act == PB_ACT_VANISHING) ? 460.0f : 260.0f;
                    b->vx += (mdx / md) * pull * sub_dt;
                    b->vy += (mdy / md) * pull * sub_dt;
                }
            }

            // Clamp speed
            float spd2 = b->vx * b->vx + b->vy * b->vy;
            if (spd2 > PB_MAX_SPEED * PB_MAX_SPEED) {
                float s = PB_MAX_SPEED / sqrtf(spd2);
                b->vx *= s;
                b->vy *= s;
            }

            b->x += b->vx * sub_dt;
            b->y += b->vy * sub_dt;

            // --- Plunger resting contact inside shooter lane ---
            if (b->in_shooter) {
                // Keep ball strictly aligned inside vertical chute
                float min_sx = PB_SHOOTER_LEFT + PB_BALL_R;
                float max_sx = PB_SHOOTER_RIGHT - PB_BALL_R;
                if (b->x < min_sx) { b->x = min_sx; if (b->vx < 0) b->vx = -b->vx * 0.25f; }
                if (b->x > max_sx) { b->x = max_sx; if (b->vx > 0) b->vx = -b->vx * 0.25f; }

                float rest_y = st->plunger_y - PB_BALL_R;
                if (b->y >= rest_y && b->vy >= 0.0f) {
                    b->y = rest_y;
                    b->vy = 0.0f;
                    b->vx *= 0.5f;
                }
                if (b->y < PB_SHOOTER_GATE_Y - 12.0f) {
                    b->in_shooter = false;
                    b->left_shooter = true;
                }
            }

            // --- Analytical Smooth Top Parabolic/Circular Arch (y <= PB_ARCH_CY) ---
            if (b->y <= PB_ARCH_CY) {
                float adx = b->x - PB_ARCH_CX;
                float ady = b->y - PB_ARCH_CY;
                float ad = sqrtf(adx * adx + ady * ady);
                float max_r = PB_ARCH_R - PB_BALL_R;
                if (ad > max_r && ad > 1e-4f) {
                    float nx = -adx / ad;
                    float ny = -ady / ad;
                    b->x = PB_ARCH_CX - nx * max_r;
                    b->y = PB_ARCH_CY - ny * max_r;
                    float vn = b->vx * nx + b->vy * ny;
                    if (vn < 0.0f) {
                        // Low normal bounce so balls glide smoothly along the curved brass arch!
                        b->vx -= 1.28f * vn * nx;
                        b->vy -= 1.28f * vn * ny;
                    }
                }
            }

            // --- Static Walls & Slingshots ---
            for (int w = 0; w < st->wall_count; w++) {
                const pb_wall_t *wl = &st->walls[w];
                // Skip shooter one-way gate while ball is still exiting shooter upward
                if (wl->one_way && b->in_shooter && wl->x0 > 420.0f) continue;

                float nx = 0, ny = 0, vn = 0;
                if (collide_segment(b, wl->x0, wl->y0, wl->x1, wl->y1,
                                    wl->restitution, wl->one_way, wl->ow_nx, wl->ow_ny,
                                    &nx, &ny, &vn)) {
                    if (wl->is_sling && !st->tilted && -vn > 45.0f) {
                        // Williams/Bally 41.4-deg upward-and-across kick (lands ABOVE opposite outlane!)
                        float kx = (wl->sling_side == 0) ? 0.750f : -0.750f;
                        float ky = -0.662f;
                        // Only trigger kick on the active inner kicker face
                        if (nx * kx + ny * ky > 0.35f) {
                            b->vx = kx * 580.0f + (b->vx * 0.15f);
                            b->vy = ky * 580.0f;
                            pb_rules_on_sling(st, wl->sling_side, b->x, b->y);
                        }
                    }
                }
            }

            // --- Rounded Rubber Posts ---
            for (int p = 0; p < st->post_count; p++) {
                const pb_post_t *pt = &st->posts[p];
                float dx = b->x - pt->x;
                float dy = b->y - pt->y;
                float mr = PB_BALL_R + pt->r;
                float d2 = dx * dx + dy * dy;
                if (d2 < mr * mr && d2 > 1e-6f) {
                    float d = sqrtf(d2);
                    float nx = dx / d, ny = dy / d;
                    b->x += nx * (mr - d);
                    b->y += ny * (mr - d);
                    float vn = b->vx * nx + b->vy * ny;
                    if (vn < 0.0f) {
                        b->vx -= (1.0f + pt->restitution) * vn * nx;
                        b->vy -= (1.0f + pt->restitution) * vn * ny;
                    }
                }
            }

            // --- 3-Bumper Cathedral Nest ---
            for (int bi = 0; bi < 3; bi++) {
                pb_bumper_t *bm = &st->bumpers[bi];
                float dx = b->x - bm->x;
                float dy = b->y - bm->y;
                float mr = PB_BALL_R + bm->r;
                float d2 = dx * dx + dy * dy;
                if (d2 < mr * mr && d2 > 1e-6f) {
                    float d = sqrtf(d2);
                    float nx = dx / d, ny = dy / d;
                    b->x += nx * (mr - d);
                    b->y += ny * (mr - d);
                    float vn = b->vx * nx + b->vy * ny;
                    if (vn < 0.0f) {
                        if (!st->tilted) {
                            float kick = (st->active_act == PB_ACT_GEARWORKS) ? 640.0f : 520.0f;
                            b->vx = b->vx - 1.5f * vn * nx + nx * kick * 0.58f;
                            b->vy = b->vy - 1.5f * vn * ny + ny * kick * 0.58f;
                            float sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
                            if (sp < kick) {
                                b->vx = nx * kick;
                                b->vy = ny * kick;
                            }
                            pb_rules_on_bumper(st, bi, b->x, b->y);
                        } else {
                            b->vx -= 1.4f * vn * nx;
                            b->vy -= 1.4f * vn * ny;
                        }
                    }
                }
            }

            // --- Centerpiece 4-Sided Rotating Magic Trunk ---
            collide_trunk(st, b, i);
            if (b->captured) continue;

            // --- Left Wall 4-Bank T-I-M-E Drop Targets ---
            for (int ti = 0; ti < 4; ti++) {
                pb_target_t *tg = &st->time_drops[ti];
                if (tg->dropped) continue;
                float x0 = tg->x - 2.0f, y0 = tg->y - 11.0f;
                float x1 = tg->x + 2.0f, y1 = tg->y + 11.0f;
                float nx = 0, ny = 0, vn = 0;
                if (collide_segment(b, x0, y0, x1, y1, 0.72f, false, 0, 0, &nx, &ny, &vn)) {
                    if (!st->tilted && -vn > 40.0f) {
                        pb_rules_on_time_drop(st, ti);
                    }
                }
            }

            // --- Right Wall 5 M-A-G-I-C Standup Targets ---
            for (int mi = 0; mi < 5; mi++) {
                pb_target_t *tg = &st->magic_standups[mi];
                float x0 = tg->x, y0 = tg->y - 10.0f;
                float x1 = tg->x, y1 = tg->y + 10.0f;
                float nx = 0, ny = 0, vn = 0;
                if (collide_segment(b, x0, y0, x1, y1, 0.75f, false, 0, 0, &nx, &ny, &vn)) {
                    if (!st->tilted && -vn > 40.0f && tg->flash < 0.65f) {
                        pb_rules_on_magic_standup(st, mi);
                    }
                }
            }

            // --- Flippers ---
            if (b->y > 680.0f) {
                collide_flipper(st, b, false, sub_dt);
                collide_flipper(st, b, true, sub_dt);
            }

            // --- Triggers & Sensors (Playfield Level) ---
            if (!b->in_shooter && !st->tilted) {
                // 1. Top T-O-M Rollover Lanes (x = 168..214..260..306, y crossing 122)
                if ((prev_y < 122.0f && b->y >= 122.0f) || (prev_y > 122.0f && b->y <= 122.0f)) {
                    if (b->x > 168.0f && b->x < 214.0f) pb_rules_on_tom_lane(st, 0);
                    else if (b->x >= 214.0f && b->x < 260.0f) pb_rules_on_tom_lane(st, 1);
                    else if (b->x >= 260.0f && b->x < 306.0f) pb_rules_on_tom_lane(st, 2);
                }

                // 2. Left Orbit High-Speed Brass Spinner (x in [35..87], y crossing 286)
                if (b->x > 35.0f && b->x < 87.0f) {
                    if ((prev_y < PB_SPINNER_Y && b->y >= PB_SPINNER_Y) ||
                        (prev_y > PB_SPINNER_Y && b->y <= PB_SPINNER_Y)) {
                        float sp_kick = fabsf(b->vy) * 0.085f;
                        if (sp_kick < 14.0f) sp_kick = 14.0f;
                        st->spinner_omega += (b->vy < 0 ? sp_kick : -sp_kick);
                        audio_play_sfx(SFX_SPINNER, 1.05f, 0.55f);
                    }
                }

                // 3. Elevated Sweeping Ramps Entry Gates (moving briskly UPWARD!)
                if (b->vy < -220.0f && prev_y >= 328.0f && b->y < 328.0f) {
                    if (b->x >= 92.0f && b->x <= 156.0f) {
                        // Enter Left Grand Balcony Ramp!
                        b->z_layer = 1;
                        b->ramp_id = 1;
                        b->ramp_t = 0.0f;
                        audio_play_sfx(SFX_RAMP, 0.96f, 0.65f);
                        continue;
                    } else if (b->x >= 310.0f && b->x <= 374.0f) {
                        // Enter Right Time Vortex Ramp!
                        b->z_layer = 1;
                        b->ramp_id = 2;
                        b->ramp_t = 0.0f;
                        audio_play_sfx(SFX_RAMP, 1.08f, 0.65f);
                        continue;
                    }
                }

                // 4. Hidden Basement Trapdoor Scoop (when open)
                if (st->trapdoor_open) {
                    float tdx = b->x - PB_TRAPDOOR_X;
                    float tdy = b->y - PB_TRAPDOOR_Y;
                    if (tdx * tdx + tdy * tdy < (PB_TRAPDOOR_R + 2.0f) * (PB_TRAPDOOR_R + 2.0f)) {
                        float sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
                        if (sp < 780.0f) {
                            b->captured = true;
                            b->capture_kind = 2;
                            b->capture_timer = 0.62f;
                            b->capture_cx = PB_TRAPDOOR_X;
                            b->capture_cy = PB_TRAPDOOR_Y;
                            b->vx = 0.0f;
                            b->vy = 0.0f;
                            pb_rules_on_trapdoor(st, i);
                            continue;
                        }
                    }
                }

                // 5. Left Outlane Kickback Solenoid (x in [34..64], y >= 680)
                if (b->x < 64.0f && b->y >= 680.0f && b->vy > 0.0f) {
                    if (st->kickback_lit) {
                        b->y = 678.0f;
                        b->vx = 65.0f;
                        b->vy = -960.0f;
                        pb_rules_on_kickback(st);
                    } else if (st->active_act == PB_ACT_HOCUS_POCUS || st->wizard_active) {
                        // Electrified Hocus Pocus Left Rescue Magnet!
                        b->y = 676.0f;
                        b->vx = 185.0f;
                        b->vy = -720.0f;
                        pb_rules_on_hocus_save(st);
                    }
                }

                // 6. Right Outlane Hocus Pocus Rescue Magnet (x in [402..432], y >= 680)
                if (b->x > 402.0f && b->x < 433.0f && b->y >= 680.0f && b->vy > 0.0f) {
                    if (st->active_act == PB_ACT_HOCUS_POCUS || st->wizard_active) {
                        b->y = 676.0f;
                        b->vx = -185.0f;
                        b->vy = -720.0f;
                        pb_rules_on_hocus_save(st);
                    }
                }
            }

            // --- Hard Safety Cabinet Clamp (never allow tunneling outside cabinet!) ---
            if (b->x < PB_PLAYFIELD_LEFT + PB_BALL_R) {
                b->x = PB_PLAYFIELD_LEFT + PB_BALL_R;
                if (b->vx < 0) b->vx = -b->vx * 0.4f;
            }
            if (b->x > PB_SHOOTER_RIGHT - PB_BALL_R) {
                b->x = PB_SHOOTER_RIGHT - PB_BALL_R;
                if (b->vx > 0) b->vx = -b->vx * 0.4f;
            }
            if (b->y < PB_ARCH_CY - PB_ARCH_R + PB_BALL_R) {
                b->y = PB_ARCH_CY - PB_ARCH_R + PB_BALL_R;
                if (b->vy < 0) b->vy = -b->vy * 0.4f;
            }

            // --- Drain Check ---
            if (!b->in_shooter && b->y > PB_DRAIN_Y) {
                b->active = false;
                pb_rules_on_ball_drain(st, i);
            }
        }

        // 4. Ball-to-Ball Collisions (Multiball / Wizard Mode)
        for (int i = 0; i < PB_MAX_BALLS; i++) {
            pb_ball_t *a = &st->balls[i];
            if (!a->active || a->captured || a->in_shooter || a->z_layer != 0) continue;
            for (int j = i + 1; j < PB_MAX_BALLS; j++) {
                pb_ball_t *b = &st->balls[j];
                if (!b->active || b->captured || b->in_shooter || b->z_layer != 0) continue;
                float dx = b->x - a->x;
                float dy = b->y - a->y;
                float mr = 2.0f * PB_BALL_R;
                float d2 = dx * dx + dy * dy;
                if (d2 < mr * mr && d2 > 1e-6f) {
                    float d = sqrtf(d2);
                    float nx = dx / d, ny = dy / d;
                    float pen = (mr - d) * 0.5f;
                    a->x -= nx * pen; a->y -= ny * pen;
                    b->x += nx * pen; b->y += ny * pen;
                    float rvx = b->vx - a->vx;
                    float rvy = b->vy - a->vy;
                    float vn = rvx * nx + rvy * ny;
                    if (vn < 0.0f) {
                        float jimp = -0.92f * vn;
                        a->vx -= jimp * nx; a->vy -= jimp * ny;
                        b->vx += jimp * nx; b->vy += jimp * ny;
                        if (-vn > 120.0f) {
                            audio_play_sfx(SFX_CLACK, 1.0f, clampf(-vn / 600.0f, 0.2f, 0.7f));
                        }
                    }
                }
            }
        }
    }

    // Anti-stuck safeguard & motion trails (per frame)
    for (int i = 0; i < PB_MAX_BALLS; i++) {
        pb_ball_t *b = &st->balls[i];
        if (!b->active) continue;
        // Shift trail
        for (int k = 3; k > 0; k--) {
            b->trail_x[k] = b->trail_x[k - 1];
            b->trail_y[k] = b->trail_y[k - 1];
        }
        b->trail_x[0] = b->x;
        b->trail_y[0] = b->y;
        if (b->trail_n < 4) b->trail_n++;

        // Stuck check (exclude shooter waiting, captured, or player cradling on raised flipper)
        bool cradling = (b->y > 700.0f && (st->flip_l_cmd || st->flip_r_cmd));
        float sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
        if (!b->in_shooter && !b->captured && b->z_layer == 0 && !cradling && sp < 8.0f) {
            b->stuck_timer += dt;
            if (b->stuck_timer > 1.8f) {
                // Gentle solenoid rescue kick if ever balanced on a post top
                b->vx = (b->x < PB_PLAYFIELD_CX) ? 140.0f : -140.0f;
                b->vy = -160.0f;
                b->stuck_timer = 0.0f;
            }
        } else {
            b->stuck_timer = 0.0f;
        }
    }

    // Update smooth intelligent arcade camera
    step_camera(st, dt);
}
