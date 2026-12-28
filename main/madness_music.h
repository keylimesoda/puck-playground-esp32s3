#pragma once

#include <stdbool.h>

// Custom FM music callback for all 6 Marble Madness races (track IDs 20..25)
#define MM_TRACK_BASE 20

float madness_music_next_sample(int track_id, bool hurry, float inv_sr);
void  madness_music_reset(void);
