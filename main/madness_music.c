#include "madness_music.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ============================================================================
// 6 Distinct Brad Fuller-Inspired 4-Voice FM + Percussion Tracks (16 kHz)
// One unique musical identity for each of the 6 Atari Marble Madness races!
// ============================================================================

typedef struct {
    int bpm;
    float fm_ratio;
    float fm_index;
    uint8_t lead[32];
    uint8_t bass[32];
    uint8_t arp[32];
    uint8_t drum[32]; // 1=kick, 2=snare, 4=hihat
} mm_track_t;

static const mm_track_t kMMTracks[6] = {
    // Race 1: PRACTICE RACE — cheerful F-major / Lydian bouncy marimba romp
    {
        .bpm = 136, .fm_ratio = 2.0f, .fm_index = 1.6f,
        .lead = {
            77, 0, 81, 0, 84, 86, 84, 0,  81, 0, 77, 79, 81, 0, 74, 0,
            79, 0, 83, 0, 86, 88, 86, 0,  84, 81, 79, 76, 77, 0, 84, 0,
        },
        .bass = {
            53, 0, 65, 0, 57, 0, 60, 0,  50, 0, 62, 0, 55, 0, 58, 0,
            55, 0, 67, 0, 59, 0, 62, 0,  60, 0, 55, 0, 53, 57, 60, 0,
        },
        .arp = {
            65, 69, 72, 69, 65, 69, 72, 69,  62, 65, 69, 65, 62, 67, 70, 67,
            67, 71, 74, 71, 67, 71, 74, 71,  64, 67, 72, 67, 65, 69, 72, 69,
        },
        .drum = {
            1, 4, 4, 4, 2, 4, 1, 4,  1, 4, 4, 4, 2, 4, 4, 2,
            1, 4, 4, 4, 2, 4, 1, 4,  1, 4, 2, 4, 2, 1, 2, 4,
        },
    },
    // Race 2: BEGINNER RACE — iconic D-minor syncopated FM arcade drive
    {
        .bpm = 144, .fm_ratio = 3.0f, .fm_index = 2.0f,
        .lead = {
            74, 0, 77, 81, 0, 79, 77, 76,  74, 0, 69, 0, 72, 74, 76, 0,
            77, 0, 81, 86, 0, 84, 81, 79,  81, 0, 79, 76, 74, 0, 0, 0,
        },
        .bass = {
            50, 50, 0, 50, 57, 0, 55, 53,  50, 50, 0, 50, 53, 0, 55, 57,
            58, 58, 0, 58, 57, 0, 55, 53,  55, 55, 0, 57, 50, 0, 45, 48,
        },
        .arp = {
            62, 65, 69, 65, 62, 65, 69, 72,  62, 65, 69, 65, 60, 64, 67, 64,
            58, 62, 65, 62, 60, 64, 67, 64,  61, 64, 69, 64, 62, 65, 69, 0,
        },
        .drum = {
            1, 4, 1, 4, 2, 4, 4, 1,  1, 4, 4, 1, 2, 4, 2, 4,
            1, 4, 1, 4, 2, 4, 4, 1,  1, 4, 2, 1, 2, 2, 4, 4,
        },
    },
    // Race 3: INTERMEDIATE RACE — tense E-Phrygian / acid-wave groove
    {
        .bpm = 148, .fm_ratio = 1.5f, .fm_index = 2.4f,
        .lead = {
            76, 77, 76, 0, 79, 0, 81, 79,  77, 0, 76, 74, 76, 0, 71, 0,
            83, 0, 84, 83, 81, 0, 79, 77,  76, 79, 83, 86, 83, 0, 76, 0,
        },
        .bass = {
            52, 0, 52, 53, 52, 0, 55, 0,   48, 0, 50, 52, 47, 0, 52, 55,
            52, 0, 55, 57, 55, 0, 53, 52,  50, 0, 53, 55, 52, 47, 52, 0,
        },
        .arp = {
            64, 65, 67, 71, 64, 65, 67, 71,  60, 64, 67, 72, 59, 64, 67, 71,
            64, 67, 71, 76, 65, 69, 72, 76,  62, 65, 69, 74, 64, 67, 71, 76,
        },
        .drum = {
            1, 4, 0, 1, 2, 4, 1, 4,  1, 4, 1, 4, 2, 4, 4, 2,
            1, 4, 0, 1, 2, 4, 1, 4,  1, 2, 4, 1, 2, 1, 2, 4,
        },
    },
    // Race 4: AERIAL RACE — airy, floating C-Lydian crystalline synth arpeggios
    {
        .bpm = 140, .fm_ratio = 4.0f, .fm_index = 1.4f,
        .lead = {
            84, 0, 88, 0, 90, 88, 84, 0,   86, 0, 83, 0, 79, 83, 86, 0,
            88, 0, 91, 90, 88, 0, 84, 83,  86, 84, 83, 79, 84, 0, 91, 0,
        },
        .bass = {
            48, 0, 60, 0, 55, 0, 60, 0,    50, 0, 62, 0, 55, 0, 59, 0,
            52, 0, 64, 0, 57, 0, 60, 0,    55, 0, 59, 62, 48, 55, 60, 0,
        },
        .arp = {
            72, 76, 79, 83, 79, 76, 72, 76,  74, 78, 81, 86, 81, 78, 74, 78,
            76, 79, 83, 88, 83, 79, 76, 79,  71, 74, 79, 83, 72, 76, 79, 84,
        },
        .drum = {
            1, 0, 4, 4, 2, 0, 4, 1,  1, 0, 4, 4, 2, 4, 4, 0,
            1, 0, 4, 4, 2, 0, 4, 1,  1, 4, 2, 0, 1, 4, 2, 4,
        },
    },
    // Race 5: SILLY RACE — quirky, whimsical G-major / chromatic arcade caper
    {
        .bpm = 152, .fm_ratio = 2.5f, .fm_index = 1.9f,
        .lead = {
            79, 83, 86, 0, 85, 86, 83, 0,  81, 84, 88, 0, 86, 84, 83, 0,
            86, 0, 84, 83, 81, 0, 79, 78,  79, 83, 86, 91, 86, 0, 79, 0,
        },
        .bass = {
            55, 0, 62, 0, 59, 0, 62, 58,  57, 0, 60, 0, 50, 0, 54, 57,
            55, 0, 59, 0, 60, 0, 61, 0,   62, 0, 50, 54, 55, 59, 62, 0,
        },
        .arp = {
            67, 71, 74, 71, 67, 70, 74, 70,  69, 72, 76, 72, 66, 69, 74, 69,
            67, 71, 74, 79, 72, 76, 73, 76,  74, 78, 81, 78, 67, 71, 74, 71,
        },
        .drum = {
            1, 4, 2, 4, 1, 4, 2, 4,  1, 4, 2, 4, 1, 1, 2, 4,
            1, 4, 2, 4, 1, 4, 2, 1,  1, 2, 4, 1, 2, 1, 2, 2,
        },
    },
    // Race 6: ULTIMATE RACE — relentless high-stakes A-minor / harmonic gauntlet!
    {
        .bpm = 160, .fm_ratio = 3.5f, .fm_index = 2.6f,
        .lead = {
            81, 84, 88, 0, 87, 88, 84, 81,  79, 83, 86, 0, 84, 83, 80, 0,
            81, 84, 88, 93, 92, 0, 88, 84,  86, 84, 83, 80, 81, 0, 93, 0,
        },
        .bass = {
            45, 45, 57, 45, 48, 0, 52, 48,  43, 43, 55, 43, 44, 0, 52, 44,
            45, 45, 57, 52, 53, 53, 52, 50, 48, 0, 47, 44, 45, 52, 57, 0,
        },
        .arp = {
            69, 72, 76, 81, 76, 72, 69, 76,  67, 71, 74, 79, 68, 71, 76, 80,
            69, 72, 76, 81, 65, 69, 72, 77,  64, 68, 71, 76, 69, 72, 76, 81,
        },
        .drum = {
            1, 4, 1, 2, 1, 4, 2, 1,  1, 4, 1, 4, 2, 1, 2, 4,
            1, 4, 1, 2, 1, 4, 2, 1,  1, 2, 1, 2, 2, 1, 2, 2,
        },
    },
};

static struct {
    int track;
    int step;
    float step_t;
    float p_lead, p_lead_m;
    float p_bass;
    float p_arp;
    float p_kick;
    float f_lead, f_bass, f_arp;
    float e_lead, e_bass, e_arp, e_kick, e_snare, e_hat;
    uint32_t rng;
} s_seq;

static float midi_hz(uint8_t m) {
    if (m == 0) return 0.0f;
    return 440.0f * powf(2.0f, ((float)m - 69.0f) / 12.0f);
}

void madness_music_reset(void) {
    memset(&s_seq, 0, sizeof(s_seq));
    s_seq.rng = 0x1984BEEFu;
    s_seq.step = -1;
}

float madness_music_next_sample(int track_id, bool hurry, float inv_sr) {
    int idx = track_id - MM_TRACK_BASE;
    if (idx < 0 || idx >= 6) return 0.0f;
    const mm_track_t *tr = &kMMTracks[idx];

    if (s_seq.track != track_id) {
        madness_music_reset();
        s_seq.track = track_id;
    }

    float bpm = (float)tr->bpm * (hurry ? 1.24f : 1.0f);
    float step_dur = 60.0f / (bpm * 4.0f); // 16th-note resolution

    s_seq.step_t -= inv_sr;
    if (s_seq.step_t <= 0.0f) {
        s_seq.step = (s_seq.step + 1) & 31;
        s_seq.step_t += step_dur;

        uint8_t nl = tr->lead[s_seq.step];
        if (nl > 0) { s_seq.f_lead = midi_hz(nl); s_seq.e_lead = 1.0f; }

        uint8_t nb = tr->bass[s_seq.step];
        if (nb > 0) { s_seq.f_bass = midi_hz(nb); s_seq.e_bass = 1.0f; }

        uint8_t na = tr->arp[s_seq.step];
        if (na > 0) { s_seq.f_arp = midi_hz(na); s_seq.e_arp = 0.72f; }

        uint8_t dr = tr->drum[s_seq.step];
        if (dr & 1) { s_seq.e_kick = 1.0f; s_seq.p_kick = 0.0f; }
        if (dr & 2) { s_seq.e_snare = 0.90f; }
        if (dr & 4) { s_seq.e_hat = 0.45f; }
    }

    float out = 0.0f;
    // 1. 2-operator FM Lead
    if (s_seq.e_lead > 0.002f && s_seq.f_lead > 20.0f) {
        s_seq.p_lead   += 6.2831853f * s_seq.f_lead * inv_sr;
        s_seq.p_lead_m += 6.2831853f * s_seq.f_lead * tr->fm_ratio * inv_sr;
        if (s_seq.p_lead   > 6.2831853f) s_seq.p_lead   -= 6.2831853f;
        if (s_seq.p_lead_m > 6.2831853f) s_seq.p_lead_m -= 6.2831853f;
        float mod = sinf(s_seq.p_lead_m) * tr->fm_index * s_seq.e_lead;
        out += sinf(s_seq.p_lead + mod) * s_seq.e_lead * 0.22f;
        s_seq.e_lead *= (1.0f - 7.5f * inv_sr);
    }

    // 2. Punchy FM/Triangle Bass
    if (s_seq.e_bass > 0.002f && s_seq.f_bass > 20.0f) {
        s_seq.p_bass += 6.2831853f * s_seq.f_bass * inv_sr;
        if (s_seq.p_bass > 6.2831853f) s_seq.p_bass -= 6.2831853f;
        float b = sinf(s_seq.p_bass) + 0.35f * sinf(s_seq.p_bass * 2.0f);
        out += b * s_seq.e_bass * 0.20f;
        s_seq.e_bass *= (1.0f - 9.0f * inv_sr);
    }

    // 3. Crystalline Arpeggio
    if (s_seq.e_arp > 0.002f && s_seq.f_arp > 20.0f) {
        s_seq.p_arp += 6.2831853f * s_seq.f_arp * inv_sr;
        if (s_seq.p_arp > 6.2831853f) s_seq.p_arp -= 6.2831853f;
        out += sinf(s_seq.p_arp) * s_seq.e_arp * 0.11f;
        s_seq.e_arp *= (1.0f - 13.0f * inv_sr);
    }

    // 4. Arcade Percussion
    s_seq.rng = s_seq.rng * 1664525u + 1013904223u;
    float wn = (float)((int32_t)s_seq.rng) / 2147483648.0f;

    if (s_seq.e_kick > 0.004f) {
        float fk = 48.0f + 135.0f * s_seq.e_kick * s_seq.e_kick;
        s_seq.p_kick += 6.2831853f * fk * inv_sr;
        out += sinf(s_seq.p_kick) * s_seq.e_kick * 0.24f;
        s_seq.e_kick *= (1.0f - 22.0f * inv_sr);
    }
    if (s_seq.e_snare > 0.004f) {
        out += wn * s_seq.e_snare * 0.14f;
        s_seq.e_snare *= (1.0f - 32.0f * inv_sr);
    }
    if (s_seq.e_hat > 0.004f) {
        out += wn * s_seq.e_hat * 0.07f;
        s_seq.e_hat *= (1.0f - 65.0f * inv_sr);
    }

    return out * 0.62f;
}
