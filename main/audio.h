#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

#define AUDIO_BANDS 64
#define AUDIO_WAVE_N 256

typedef struct {
    float bands[AUDIO_BANDS];      // 0..1 normalized logarithmic spectrum
    float wave_l[AUDIO_WAVE_N];    // -1..1 left mic waveform
    float wave_r[AUDIO_WAVE_N];    // -1..1 right mic waveform
    float rms_l;                   // 0..1
    float rms_r;                   // 0..1
    float db;                      // approximate dBFS
    float bass;                    // 0..1 low-end energy
    float beat;                    // 0..1 onset/beat pulse
    uint32_t seq;
} audio_analysis_t;

typedef enum {
    SFX_CLACK = 0,
    SFX_WALL,
    SFX_BUMPER,
    SFX_HOLE,
    SFX_WIN,
    SFX_CLICK,
    SFX_SAND,
    SFX_FLIPPER,
    SFX_SLING,
    SFX_PLUNGER,
    SFX_TRUNK,
    SFX_MAGNET,
    SFX_DROP,
    SFX_SPINNER,
    SFX_RAMP,
    SFX_KICKBACK,
    SFX_TILT,
    SFX_BONUS_TICK,
    SFX_BONUS_DING,
    SFX_KNOCKER,
} sfx_kind_t;

typedef float (*audio_music_cb_t)(int track_id, bool hurry, float inv_sr);

esp_err_t audio_init(i2c_master_bus_handle_t bus);
void audio_get_analysis(audio_analysis_t *out);
void audio_set_sfx_enabled(bool en);
void audio_play_sfx(sfx_kind_t kind, float pitch, float gain);
void audio_set_music(int track_id, bool hurry);
void audio_set_custom_music_cb(audio_music_cb_t cb);
