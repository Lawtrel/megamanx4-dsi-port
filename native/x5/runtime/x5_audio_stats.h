/* Pure audio statistics shared by x5_audio.c, x5_diag.c and host tests. */
#ifndef X5_AUDIO_STATS_H
#define X5_AUDIO_STATS_H

#include <stdint.h>

typedef struct {
    uint32_t vab_opens, vab_closes, body_bytes;
    uint32_t key_ons, key_offs, sep_plays;
    uint32_t music_starts, music_underruns;
    int32_t last_track, last_error;
    uint32_t output_frames;
    uint32_t active_voices;
    uint32_t sfx_loads;   /* ARM7 pre-baked PCM cache loads */
    uint32_t sfx_active;  /* logical SFX voices currently owned */
} X5AudioStats;

#endif /* X5_AUDIO_STATS_H */
