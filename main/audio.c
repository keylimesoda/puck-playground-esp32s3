#include "audio.h"
#include "board.h"

#include <math.h>
#include <string.h>
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "audio";

#define SAMPLE_RATE 16000
#define FFT_N 256
#define SPK_FRAMES 160 // 10 ms
#define MAX_VOICES 8
#define CMD_Q_LEN 16

typedef struct {
    sfx_kind_t kind;
    float pitch;
    float gain;
} sfx_cmd_t;

typedef struct {
    bool active;
    sfx_kind_t kind;
    float phase;
    float freq;
    float freq_end;
    float env;
    float decay;
    float gain;
    int step;
    int step_samples;
} voice_t;

static esp_codec_dev_handle_t s_mic, s_spk;
static audio_analysis_t s_ana;
static portMUX_TYPE s_ana_mux = portMUX_INITIALIZER_UNLOCKED;

static sfx_cmd_t s_cmd_q[CMD_Q_LEN];
static volatile uint32_t s_cmd_head = 0, s_cmd_tail = 0;
static portMUX_TYPE s_vox_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_sfx_enabled = true;
static volatile int  s_music_track = 0;   // 0 = off, 1..6 = built-in FM tracks, >=10 = custom music cb
static volatile bool s_music_hurry = false;
static audio_music_cb_t volatile s_custom_music_cb = NULL;

static float s_hann[FFT_N];
static float s_fft_re[FFT_N], s_fft_im[FFT_N];
static float s_band_lo[AUDIO_BANDS], s_band_hi[AUDIO_BANDS];
static float s_band_smooth[AUDIO_BANDS];
static float s_agc_peak = 0.08f;
static float s_bass_avg = 0.05f;
static float s_beat_env = 0.0f;
static uint32_t s_rng = 0x12345678u;

static inline float fast_noise(void) {
    s_rng = s_rng * 1664525u + 1013904223u;
    return ((int32_t)(s_rng >> 16) - 32768) / 32768.0f;
}

static void fft_init_tables(void) {
    for (int i = 0; i < FFT_N; i++) {
        s_hann[i] = 0.5f * (1.0f - cosf(2.0f * (float)M_PI * i / (FFT_N - 1)));
    }
    // Map 64 logarithmic bands across bins 1..126 (~62 Hz .. 7875 Hz)
    const float fmin = 1.0f, fmax = 126.0f;
    for (int b = 0; b < AUDIO_BANDS; b++) {
        float t0 = (float)b / AUDIO_BANDS;
        float t1 = (float)(b + 1) / AUDIO_BANDS;
        s_band_lo[b] = fmin * powf(fmax / fmin, t0);
        s_band_hi[b] = fmin * powf(fmax / fmin, t1);
        if (s_band_hi[b] < s_band_lo[b] + 0.5f) s_band_hi[b] = s_band_lo[b] + 0.5f;
    }
}

static void fft256(float *re, float *im) {
    // Bit-reversal permutation
    for (int i = 1, j = 0; i < FFT_N; i++) {
        int bit = FFT_N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = re[i]; re[i] = re[j]; re[j] = tr;
            float ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }
    for (int len = 2; len <= FFT_N; len <<= 1) {
        float ang = -2.0f * (float)M_PI / (float)len;
        float wlen_r = cosf(ang), wlen_i = sinf(ang);
        for (int i = 0; i < FFT_N; i += len) {
            float wr = 1.0f, wi = 0.0f;
            int half = len >> 1;
            for (int j = 0; j < half; j++) {
                int u = i + j, v = u + half;
                float vr = re[v] * wr - im[v] * wi;
                float vi = re[v] * wi + im[v] * wr;
                re[v] = re[u] - vr;
                im[v] = im[u] - vi;
                re[u] += vr;
                im[u] += vi;
                float nwr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = nwr;
            }
        }
    }
}

static void mic_task(void *arg) {
    static int16_t raw[FFT_N * 2];
    static audio_analysis_t tmp;
    for (;;) {
        if (esp_codec_dev_read(s_mic, raw, sizeof(raw)) != ESP_CODEC_DEV_OK) {
            vTaskDelay(pdMS_TO_TICKS(16));
            continue;
        }
        float sum_l = 0, sum_r = 0, mean = 0;
        for (int i = 0; i < FFT_N; i++) {
            float l = raw[2 * i] / 32768.0f;
            float r = raw[2 * i + 1] / 32768.0f;
            tmp.wave_l[i] = l;
            tmp.wave_r[i] = r;
            sum_l += l * l;
            sum_r += r * r;
            mean += 0.5f * (l + r);
        }
        mean /= FFT_N;
        float rms_l = sqrtf(sum_l / FFT_N);
        float rms_r = sqrtf(sum_r / FFT_N);
        float rms = 0.5f * (rms_l + rms_r);
        tmp.rms_l = rms_l;
        tmp.rms_r = rms_r;
        tmp.db = 20.0f * log10f(rms > 1e-6f ? rms : 1e-6f);

        for (int i = 0; i < FFT_N; i++) {
            float m = 0.5f * (tmp.wave_l[i] + tmp.wave_r[i]) - mean;
            s_fft_re[i] = m * s_hann[i];
            s_fft_im[i] = 0.0f;
        }
        fft256(s_fft_re, s_fft_im);

        float frame_max = 0.004f;
        float raw_bands[AUDIO_BANDS];
        for (int b = 0; b < AUDIO_BANDS; b++) {
            int k0 = (int)floorf(s_band_lo[b]);
            int k1 = (int)ceilf(s_band_hi[b]);
            if (k0 < 1) k0 = 1;
            if (k1 > FFT_N / 2 - 1) k1 = FFT_N / 2 - 1;
            float acc = 0.0f;
            int cnt = 0;
            for (int k = k0; k <= k1; k++) {
                float mag = sqrtf(s_fft_re[k] * s_fft_re[k] + s_fft_im[k] * s_fft_im[k]) / (FFT_N * 0.25f);
                // Slight treble tilt so highs look as lively as bass
                mag *= (0.75f + 0.018f * (float)k);
                acc += mag;
                cnt++;
            }
            float val = (cnt > 0) ? (acc / cnt) : 0.0f;
            raw_bands[b] = val;
            if (val > frame_max) frame_max = val;
        }

        // Fast-attack, gentle-release AGC
        if (frame_max > s_agc_peak) s_agc_peak = s_agc_peak * 0.65f + frame_max * 0.35f;
        else s_agc_peak = s_agc_peak * 0.992f + frame_max * 0.008f;
        if (s_agc_peak < 0.015f) s_agc_peak = 0.015f;

        float bass_sum = 0.0f;
        for (int b = 0; b < AUDIO_BANDS; b++) {
            float norm = raw_bands[b] / s_agc_peak;
            // Perceptual compression
            norm = powf(fminf(norm, 1.3f), 0.72f);
            if (norm > 1.0f) norm = 1.0f;
            if (norm > s_band_smooth[b]) s_band_smooth[b] = s_band_smooth[b] * 0.35f + norm * 0.65f;
            else s_band_smooth[b] = s_band_smooth[b] * 0.78f + norm * 0.22f;
            tmp.bands[b] = s_band_smooth[b];
            if (b < 10) bass_sum += norm;
        }
        float bass = bass_sum / 10.0f;
        s_bass_avg = s_bass_avg * 0.92f + bass * 0.08f;
        float flux = bass - s_bass_avg * 1.25f;
        if (flux > 0.14f && s_beat_env < 0.6f) {
            s_beat_env = fminf(1.0f, flux * 3.0f);
        } else {
            s_beat_env *= 0.84f;
        }
        tmp.bass = bass;
        tmp.beat = s_beat_env;
        tmp.seq = s_ana.seq + 1;

        taskENTER_CRITICAL(&s_ana_mux);
        s_ana = tmp;
        taskEXIT_CRITICAL(&s_ana_mux);
    }
}

void audio_get_analysis(audio_analysis_t *out) {
    taskENTER_CRITICAL(&s_ana_mux);
    *out = s_ana;
    taskEXIT_CRITICAL(&s_ana_mux);
}

void audio_set_sfx_enabled(bool en) { s_sfx_enabled = en; }

void audio_set_music(int track_id, bool hurry) {
    if (track_id < 0 || (track_id > 6 && track_id < 10) || track_id > 32) {
        track_id = 0;
    }
    s_music_track = track_id;
    s_music_hurry = hurry;
}

void audio_set_custom_music_cb(audio_music_cb_t cb) {
    s_custom_music_cb = cb;
}

// ---- 4-channel YM2151-inspired FM Arcade Sequencer (for Marble Madness) ----
typedef struct {
    float p_car, p_mod;
    float f_car, f_mod;
    float env, mod_env;
    float decay, mod_decay;
    float mod_idx;
} fm_chan_t;

typedef struct {
    int track;
    int step;
    int samp_in_step;
    fm_chan_t lead;
    fm_chan_t bass;
    fm_chan_t arp;
    float kick_p, kick_f, kick_env;
    float hat_env, snr_env;
} fm_seq_t;

// 32-step looping arcade tracks (MIDI note numbers; 0 = rest, 255 = hold)
// Drums bitmask: 1=kick, 2=snare/rim, 4=hi-hat
typedef struct {
    int bpm;
    uint8_t lead[32];
    uint8_t bass[32];
    uint8_t arp[32];
    uint8_t drum[32];
} fm_track_t;

static const fm_track_t kTracks[6] = {
    // Track 1: Practice Race — upbeat, bouncy F-major/Lydian FM marimba romp
    {
        .bpm = 136,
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
    // Track 2: Beginner Race — driving D-minor syncopated FM groove
    {
        .bpm = 144,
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
    // Track 3: Silly Race — quirky, whimsical G-major/chromatic arcade caper
    {
        .bpm = 152,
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
    // Track 4: Clockwork Theatre — Main Stage (theatrical Victorian D-minor clockwork waltz-pulse)
    {
        .bpm = 128,
        .lead = {
            74, 0, 77, 81, 86, 0, 85, 81,  79, 0, 77, 76, 74, 0, 69, 0,
            70, 0, 74, 77, 82, 0, 81, 79,  76, 0, 79, 81, 85, 0, 81, 0,
        },
        .bass = {
            50, 0, 57, 0, 50, 0, 57, 53,  46, 0, 53, 0, 50, 0, 45, 0,
            46, 0, 53, 0, 48, 0, 55, 0,   45, 0, 52, 0, 45, 49, 52, 57,
        },
        .arp = {
            62, 65, 69, 74, 69, 65, 62, 69,  58, 62, 65, 70, 65, 62, 57, 64,
            58, 62, 65, 70, 60, 64, 67, 72,  57, 61, 64, 69, 64, 61, 57, 64,
        },
        .drum = {
            1, 4, 0, 4, 2, 4, 0, 4,  1, 4, 1, 4, 2, 4, 4, 0,
            1, 4, 0, 4, 2, 4, 0, 4,  1, 4, 2, 4, 1, 4, 2, 4,
        },
    },
    // Track 5: Clockwork Theatre — Illusion Act (mysterious driving E-Phrygian / chromatic suspense)
    {
        .bpm = 144,
        .lead = {
            76, 77, 76, 0, 79, 0, 77, 76,  72, 0, 74, 76, 77, 76, 74, 0,
            83, 0, 84, 83, 81, 0, 79, 77,  76, 79, 83, 88, 87, 0, 83, 0,
        },
        .bass = {
            52, 52, 0, 53, 52, 0, 55, 53,  48, 48, 0, 50, 52, 0, 47, 50,
            52, 52, 0, 55, 57, 0, 55, 53,  52, 0, 55, 57, 59, 59, 54, 59,
        },
        .arp = {
            64, 65, 68, 71, 64, 65, 68, 71,  60, 64, 67, 72, 59, 63, 66, 71,
            64, 67, 71, 76, 65, 69, 72, 77,  64, 68, 71, 76, 63, 66, 71, 75,
        },
        .drum = {
            1, 4, 1, 4, 2, 4, 4, 1,  1, 4, 4, 1, 2, 4, 2, 4,
            1, 4, 1, 4, 2, 4, 1, 4,  1, 4, 2, 1, 2, 4, 2, 2,
        },
    },
    // Track 6: Clockwork Theatre — Multiball / Big Bang Wizard Climax (heroic A-minor overdrive!)
    {
        .bpm = 158,
        .lead = {
            81, 0, 84, 88, 93, 0, 91, 88,  86, 88, 84, 0, 83, 84, 88, 0,
            89, 0, 88, 86, 84, 0, 88, 91,  93, 91, 88, 84, 88, 0, 93, 0,
        },
        .bass = {
            45, 57, 45, 57, 48, 60, 48, 60,  50, 62, 50, 62, 52, 64, 52, 59,
            53, 65, 53, 65, 55, 67, 55, 67,  45, 57, 48, 60, 52, 64, 57, 52,
        },
        .arp = {
            69, 72, 76, 81, 72, 76, 79, 84,  74, 77, 81, 86, 76, 80, 83, 88,
            77, 81, 84, 89, 79, 83, 86, 91,  69, 72, 76, 81, 76, 80, 83, 88,
        },
        .drum = {
            1, 4, 1, 2, 1, 4, 2, 4,  1, 4, 1, 2, 2, 1, 2, 4,
            1, 4, 1, 2, 1, 4, 2, 1,  1, 2, 1, 2, 1, 2, 2, 2,
        },
    },
};

static inline float midi_to_hz(uint8_t note) {
    return 440.0f * powf(2.0f, ((float)note - 69.0f) / 12.0f);
}

static void fm_trigger(fm_chan_t *ch, uint8_t note, float mod_ratio, float mod_idx, float decay, float mod_decay) {
    if (note == 0 || note == 255) {
        return;
    }
    ch->f_car = midi_to_hz(note);
    ch->f_mod = ch->f_car * mod_ratio;
    ch->p_car = 0.0f;
    ch->p_mod = 0.0f;
    ch->env = 1.0f;
    ch->mod_env = 1.0f;
    ch->mod_idx = mod_idx;
    ch->decay = decay;
    ch->mod_decay = mod_decay;
}

static inline float fm_sample(fm_chan_t *ch, float inv_sr) {
    if (ch->env < 0.002f) {
        return 0.0f;
    }
    ch->p_car += ch->f_car * inv_sr;
    if (ch->p_car >= 1.0f) ch->p_car -= 1.0f;
    ch->p_mod += ch->f_mod * inv_sr;
    if (ch->p_mod >= 1.0f) ch->p_mod -= 1.0f;
    float mod = sinf(6.2831853f * ch->p_mod) * (ch->mod_idx * ch->mod_env);
    float out = sinf(6.2831853f * ch->p_car + mod) * ch->env;
    ch->env *= ch->decay;
    ch->mod_env *= ch->mod_decay;
    return out;
}

static float music_next_sample(fm_seq_t *seq, int want_track, bool hurry, float inv_sr) {
    if (want_track <= 0 || want_track > 6) {
        seq->track = 0;
        return 0.0f;
    }
    if (seq->track != want_track) {
        memset(seq, 0, sizeof(*seq));
        seq->track = want_track;
        seq->step = -1;
        seq->samp_in_step = 0;
    }
    const fm_track_t *tr = &kTracks[want_track - 1];
    float bpm = (float)tr->bpm * (hurry ? 1.18f : 1.0f);
    // 16th note duration in samples
    int step_len = (int)((float)SAMPLE_RATE * 60.0f / (bpm * 4.0f));
    if (step_len < 600) {
        step_len = 600;
    }
    if (seq->samp_in_step <= 0) {
        seq->step = (seq->step + 1) & 31;
        seq->samp_in_step = step_len;
        fm_trigger(&seq->lead, tr->lead[seq->step], 2.0f, 2.4f, 0.9991f, 0.9975f);
        fm_trigger(&seq->bass, tr->bass[seq->step], 1.0f, 1.8f, 0.9988f, 0.9968f);
        fm_trigger(&seq->arp,  tr->arp[seq->step],  3.0f, 1.1f, 0.9978f, 0.9950f);
        uint8_t d = tr->drum[seq->step];
        if (d & 1) {
            seq->kick_p = 0.0f;
            seq->kick_f = 155.0f;
            seq->kick_env = 1.0f;
        }
        if (d & 2) {
            seq->snr_env = 0.85f;
        }
        if (d & 4) {
            seq->hat_env = 0.45f;
        }
    }
    seq->samp_in_step--;

    float mix = 0.0f;
    mix += fm_sample(&seq->lead, inv_sr) * 0.36f;
    mix += fm_sample(&seq->bass, inv_sr) * 0.34f;
    mix += fm_sample(&seq->arp,  inv_sr) * 0.16f;

    if (seq->kick_env > 0.004f) {
        seq->kick_p += seq->kick_f * inv_sr;
        if (seq->kick_p >= 1.0f) seq->kick_p -= 1.0f;
        mix += sinf(6.2831853f * seq->kick_p) * seq->kick_env * 0.32f;
        seq->kick_f = 42.0f + (seq->kick_f - 42.0f) * 0.994f;
        seq->kick_env *= 0.9965f;
    }
    if (seq->snr_env > 0.004f) {
        mix += fast_noise() * seq->snr_env * 0.18f;
        seq->snr_env *= 0.993f;
    }
    if (seq->hat_env > 0.004f) {
        mix += fast_noise() * seq->hat_env * 0.09f;
        seq->hat_env *= 0.982f;
    }
    return mix * 0.42f;
}

void audio_play_sfx(sfx_kind_t kind, float pitch, float gain) {
    if (!s_sfx_enabled || !s_spk) return;
    if (gain < 0.04f) return;
    if (gain > 1.0f) gain = 1.0f;
    taskENTER_CRITICAL(&s_vox_mux);
    if ((s_cmd_head - s_cmd_tail) < CMD_Q_LEN) {
        s_cmd_q[s_cmd_head % CMD_Q_LEN] = (sfx_cmd_t){.kind = kind, .pitch = pitch, .gain = gain};
        s_cmd_head++;
    }
    taskEXIT_CRITICAL(&s_vox_mux);
}

static void spawn_voice(voice_t *voices, const sfx_cmd_t *cmd) {
    int slot = 0;
    float lowest_env = 2.0f;
    for (int i = 0; i < MAX_VOICES; i++) {
        if (!voices[i].active) { slot = i; break; }
        if (voices[i].env < lowest_env) { lowest_env = voices[i].env; slot = i; }
    }
    voice_t *v = &voices[slot];
    memset(v, 0, sizeof(*v));
    v->active = true;
    v->kind = cmd->kind;
    v->gain = cmd->gain;
    v->env = 1.0f;
    switch (cmd->kind) {
        case SFX_CLACK:
            v->freq = 1650.0f * cmd->pitch;
            v->freq_end = 1050.0f * cmd->pitch;
            v->decay = 0.992f;
            break;
        case SFX_WALL:
            v->freq = 360.0f * cmd->pitch;
            v->freq_end = 160.0f * cmd->pitch;
            v->decay = 0.994f;
            break;
        case SFX_BUMPER:
            v->freq = 880.0f * cmd->pitch;
            v->freq_end = 1320.0f * cmd->pitch;
            v->decay = 0.9982f;
            break;
        case SFX_HOLE:
            v->freq = 540.0f;
            v->freq_end = 90.0f;
            v->decay = 0.9990f;
            break;
        case SFX_WIN:
            v->freq = 523.25f;
            v->decay = 0.9992f;
            break;
        case SFX_CLICK:
            v->freq = 1900.0f * cmd->pitch;
            v->freq_end = 1200.0f * cmd->pitch;
            v->decay = 0.985f;
            break;
        case SFX_SAND:
            v->freq = 2200.0f;
            v->decay = 0.990f;
            break;
        case SFX_FLIPPER:
            v->freq = 540.0f * cmd->pitch;
            v->freq_end = 135.0f * cmd->pitch;
            v->decay = 0.9915f;
            break;
        case SFX_SLING:
            v->freq = 620.0f * cmd->pitch;
            v->freq_end = 1180.0f * cmd->pitch;
            v->decay = 0.9962f;
            break;
        case SFX_PLUNGER:
            v->freq = 190.0f * cmd->pitch;
            v->freq_end = 420.0f * cmd->pitch;
            v->decay = 0.9978f;
            break;
        case SFX_TRUNK:
            v->freq = 280.0f * cmd->pitch;
            v->freq_end = 150.0f * cmd->pitch;
            v->decay = 0.9985f;
            break;
        case SFX_MAGNET:
            v->freq = 440.0f * cmd->pitch;
            v->freq_end = 1040.0f * cmd->pitch;
            v->decay = 0.9991f;
            break;
        case SFX_DROP:
            v->freq = 920.0f * cmd->pitch;
            v->freq_end = 260.0f * cmd->pitch;
            v->decay = 0.9942f;
            break;
        case SFX_SPINNER:
            v->freq = 2400.0f * cmd->pitch;
            v->freq_end = 1700.0f * cmd->pitch;
            v->decay = 0.980f;
            break;
        case SFX_RAMP:
            v->freq = 320.0f * cmd->pitch;
            v->freq_end = 1120.0f * cmd->pitch;
            v->decay = 0.9988f;
            break;
        case SFX_KICKBACK:
            v->freq = 220.0f * cmd->pitch;
            v->freq_end = 860.0f * cmd->pitch;
            v->decay = 0.9968f;
            break;
        case SFX_TILT:
            v->freq = 125.0f * cmd->pitch;
            v->freq_end = 82.0f * cmd->pitch;
            v->decay = 0.9994f;
            break;
        case SFX_BONUS_TICK:
            v->freq = 1180.0f * cmd->pitch;
            v->freq_end = 1480.0f * cmd->pitch;
            v->decay = 0.986f;
            break;
        case SFX_BONUS_DING:
            v->freq = 1046.5f * cmd->pitch;
            v->freq_end = 1568.0f * cmd->pitch;
            v->decay = 0.9991f;
            break;
        case SFX_KNOCKER:
            // Classic loud wooden pinball cabinet replay solenoid KNOCK!
            v->freq = 380.0f * cmd->pitch;
            v->freq_end = 88.0f * cmd->pitch;
            v->decay = 0.9960f;
            break;
    }
}

static void speaker_task(void *arg) {
    static int16_t stereo[SPK_FRAMES * 2];
    static voice_t voices[MAX_VOICES];
    static fm_seq_t seq;
    static const float win_notes[4] = {523.25f, 659.25f, 783.99f, 1046.50f};
    const float inv_sr = 1.0f / (float)SAMPLE_RATE;
    memset(voices, 0, sizeof(voices));
    memset(&seq, 0, sizeof(seq));

    for (;;) {
        if (!s_sfx_enabled) {
            memset(voices, 0, sizeof(voices));
            memset(&seq, 0, sizeof(seq));
            memset(stereo, 0, sizeof(stereo));
            taskENTER_CRITICAL(&s_vox_mux);
            s_cmd_tail = s_cmd_head;
            taskEXIT_CRITICAL(&s_vox_mux);
            esp_codec_dev_write(s_spk, stereo, sizeof(stereo));
            continue;
        }

        // Drain pending SFX commands into our task-owned voice table
        for (;;) {
            sfx_cmd_t cmd;
            bool got = false;
            taskENTER_CRITICAL(&s_vox_mux);
            if (s_cmd_tail != s_cmd_head) {
                cmd = s_cmd_q[s_cmd_tail % CMD_Q_LEN];
                s_cmd_tail++;
                got = true;
            }
            taskEXIT_CRITICAL(&s_vox_mux);
            if (!got) break;
            spawn_voice(voices, &cmd);
        }

        int mtrack = s_music_track;
        bool mhurry = s_music_hurry;
        bool any = (mtrack > 0);
        if (!any) {
            for (int i = 0; i < MAX_VOICES; i++) {
                if (voices[i].active) { any = true; break; }
            }
        }

        if (!any) {
            seq.track = 0;
            memset(stereo, 0, sizeof(stereo));
        } else {
            audio_music_cb_t mcb = s_custom_music_cb;
            for (int n = 0; n < SPK_FRAMES; n++) {
                float mix = 0.0f;
                if (mtrack >= 10 && mcb != NULL) {
                    mix = mcb(mtrack, mhurry, inv_sr);
                } else if (mtrack > 0 && mtrack <= 6) {
                    mix = music_next_sample(&seq, mtrack, mhurry, inv_sr);
                }
                for (int i = 0; i < MAX_VOICES; i++) {
                    voice_t *v = &voices[i];
                    if (!v->active) continue;
                    float s = 0.0f;
                    if (v->kind == SFX_SAND) {
                        s = fast_noise() * v->env * 0.22f;
                    } else if (v->kind == SFX_WIN) {
                        int idx = v->step < 4 ? v->step : 3;
                        v->phase += win_notes[idx] * inv_sr;
                        if (v->phase >= 1.0f) v->phase -= 1.0f;
                        s = (sinf(2.0f * (float)M_PI * v->phase) + 0.3f * sinf(4.0f * (float)M_PI * v->phase)) * v->env;
                        if (++v->step_samples >= 1400 && v->step < 3) {
                            v->step++;
                            v->step_samples = 0;
                            v->env = 0.95f;
                        }
                    } else {
                        float f = v->freq_end + (v->freq - v->freq_end) * v->env;
                        v->phase += f * inv_sr;
                        if (v->phase >= 1.0f) v->phase -= 1.0f;
                        float base = sinf(2.0f * (float)M_PI * v->phase);
                        if (v->kind == SFX_CLACK) {
                            float overtone = sinf(2.0f * (float)M_PI * v->phase * 2.76f);
                            s = (0.65f * base + 0.35f * overtone) * v->env;
                        } else if (v->kind == SFX_BUMPER) {
                            float bell = sinf(2.0f * (float)M_PI * v->phase * 2.41f);
                            s = (0.62f * base + 0.25f * sinf(4.0f * (float)M_PI * v->phase) + 0.13f * bell) * v->env;
                        } else if (v->kind == SFX_FLIPPER) {
                            // Punchy mechanical solenoid click + coil thwack
                            float snap = (v->env > 0.72f) ? fast_noise() * 0.45f : 0.0f;
                            s = (0.72f * base + 0.28f * sinf(6.0f * (float)M_PI * v->phase) + snap) * v->env;
                        } else if (v->kind == SFX_SLING) {
                            float thump = (v->env > 0.78f) ? fast_noise() * 0.28f : 0.0f;
                            s = (0.68f * base + 0.32f * sinf(3.0f * (float)M_PI * v->phase) + thump) * v->env;
                        } else if (v->kind == SFX_PLUNGER) {
                            // Metallic spring boing with harmonic shimmer
                            float coil = sinf(2.0f * (float)M_PI * v->phase * 3.12f);
                            s = (0.60f * base + 0.40f * coil) * v->env;
                        } else if (v->kind == SFX_TRUNK) {
                            // Mechanical brass gear ratchet + resonant hollow box thud
                            float ratchet = (sinf(2.0f * (float)M_PI * v->phase * 0.25f) > 0.0f) ? 1.0f : 0.45f;
                            float gear = sinf(2.0f * (float)M_PI * v->phase * 3.7f) * 0.38f;
                            float click = (v->env > 0.80f) ? fast_noise() * 0.35f : 0.0f;
                            s = ((0.55f * base + gear) * ratchet + click) * v->env;
                        } else if (v->kind == SFX_MAGNET) {
                            // Electromagnetic rising shimmer with harmonic detune
                            float shimmer = sinf(2.0f * (float)M_PI * v->phase * 2.02f);
                            float hum = sinf(2.0f * (float)M_PI * v->phase * 0.5f);
                            s = (0.50f * base + 0.32f * shimmer + 0.18f * hum) * v->env;
                        } else if (v->kind == SFX_DROP) {
                            float snap = (v->env > 0.70f) ? fast_noise() * 0.42f : 0.0f;
                            s = (0.62f * base + 0.38f * sinf(2.0f * (float)M_PI * v->phase * 2.3f) + snap) * v->env;
                        } else if (v->kind == SFX_SPINNER) {
                            s = (0.55f * base + 0.45f * sinf(2.0f * (float)M_PI * v->phase * 3.1f)) * v->env;
                        } else if (v->kind == SFX_RAMP) {
                            float whoosh = fast_noise() * 0.22f * v->env;
                            s = (0.58f * base + 0.28f * sinf(2.0f * (float)M_PI * v->phase * 1.5f) + whoosh) * v->env;
                        } else if (v->kind == SFX_KICKBACK) {
                            float punch = (v->env > 0.65f) ? fast_noise() * 0.50f : 0.0f;
                            s = (0.68f * base + 0.32f * sinf(4.0f * (float)M_PI * v->phase) + punch) * v->env;
                        } else if (v->kind == SFX_KNOCKER) {
                            // Visceral pinball replay solenoid crack + hollow wood box resonance!
                            float crack = (v->env > 0.62f) ? fast_noise() * 0.85f : 0.0f;
                            float wood  = 0.65f * base + 0.35f * sinf(2.0f * (float)M_PI * v->phase * 2.18f);
                            s = (wood + crack) * v->env;
                        } else if (v->kind == SFX_TILT) {
                            float buzz = (base > 0.0f ? 0.65f : -0.65f) + 0.35f * sinf(2.0f * (float)M_PI * v->phase * 1.41f);
                            s = buzz * v->env * 0.75f;
                        } else if (v->kind == SFX_BONUS_TICK || v->kind == SFX_BONUS_DING) {
                            float chime = sinf(2.0f * (float)M_PI * v->phase * 2.0f);
                            s = (0.64f * base + 0.36f * chime) * v->env;
                        } else {
                            s = base * v->env;
                        }
                    }
                    mix += s * v->gain;
                    v->env *= v->decay;
                    if (v->env < 0.005f) v->active = false;
                }
                if (mix > 1.0f) mix = 1.0f;
                if (mix < -1.0f) mix = -1.0f;
                int16_t pcm = (int16_t)(mix * 11000.0f);
                stereo[2 * n] = pcm;
                stereo[2 * n + 1] = pcm;
            }
        }

        esp_codec_dev_write(s_spk, stereo, sizeof(stereo));
    }
}

static esp_codec_dev_handle_t open_dev(esp_codec_dev_type_t type, const audio_codec_if_t *codec,
                                       const audio_codec_data_if_t *data_if) {
    if (!codec) return NULL;
    esp_codec_dev_sample_info_t fs = {.sample_rate = SAMPLE_RATE, .channel = 2, .bits_per_sample = 16};
    esp_codec_dev_cfg_t cfg = {.dev_type = type, .codec_if = codec, .data_if = data_if};
    esp_codec_dev_handle_t dev = esp_codec_dev_new(&cfg);
    if (dev && esp_codec_dev_open(dev, &fs) != ESP_CODEC_DEV_OK) {
        esp_codec_dev_delete(dev);
        return NULL;
    }
    return dev;
}

esp_err_t audio_init(i2c_master_bus_handle_t bus) {
    fft_init_tables();

    i2s_chan_handle_t tx = NULL, rx = NULL;
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan, &tx, &rx), TAG, "i2s chan");
    const i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = PIN_I2S_MCLK,
            .bclk = PIN_I2S_BCLK,
            .ws = PIN_I2S_WS,
            .dout = PIN_I2S_DOUT,
            .din = PIN_I2S_DIN,
        },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &std), TAG, "i2s tx");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(rx, &std), TAG, "i2s rx");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx), TAG, "tx en");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(rx), TAG, "rx en");

    audio_codec_i2s_cfg_t i2s_cfg = {.port = I2S_NUM_0, .rx_handle = rx, .tx_handle = tx};
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    if (!data_if) return ESP_FAIL;

    audio_codec_i2c_cfg_t mic_i2c = {.port = I2C_NUM_0, .addr = ES7210_CODEC_DEFAULT_ADDR, .bus_handle = bus};
    const audio_codec_ctrl_if_t *mic_ctrl = audio_codec_new_i2c_ctrl(&mic_i2c);
    es7210_codec_cfg_t es7210 = {.ctrl_if = mic_ctrl};
    s_mic = open_dev(ESP_CODEC_DEV_TYPE_IN, mic_ctrl ? es7210_codec_new(&es7210) : NULL, data_if);
    if (s_mic) {
        esp_codec_dev_set_in_gain(s_mic, 33.0f);
        xTaskCreatePinnedToCore(mic_task, "mic_fft", 4096, NULL, 4, NULL, 0);
    }

    audio_codec_i2c_cfg_t spk_i2c = {.port = I2C_NUM_0, .addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = bus};
    const audio_codec_ctrl_if_t *spk_ctrl = audio_codec_new_i2c_ctrl(&spk_i2c);
    es8311_codec_cfg_t es8311 = {
        .ctrl_if = spk_ctrl,
        .gpio_if = audio_codec_new_gpio(),
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = PIN_SPK_PA,
        .use_mclk = true,
        .hw_gain = {.pa_voltage = 5.0f, .codec_dac_voltage = 3.3f},
    };
    s_spk = open_dev(ESP_CODEC_DEV_TYPE_OUT, spk_ctrl ? es8311_codec_new(&es8311) : NULL, data_if);
    if (s_spk) {
        esp_codec_dev_set_out_vol(s_spk, 58);
        xTaskCreatePinnedToCore(speaker_task, "sfx", 4096, NULL, 5, NULL, 0);
    }

    ESP_LOGI(TAG, "Audio ready: mic=%d spk=%d", s_mic != NULL, s_spk != NULL);
    return ESP_OK;
}
