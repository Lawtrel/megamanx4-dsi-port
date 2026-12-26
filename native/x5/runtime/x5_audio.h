#ifndef X5_AUDIO_H
#define X5_AUDIO_H

/* Native PCM audio backend for Mega Man X5 (PSY-Q SPU/SS/XA HLE).
 *
 * Runtime layout (device): fixed DSi extended-RAM arena 0x02E10000..0x02F00000
 * (currently unused: after the X5 overlay cache end 0x02E04984 and before the
 * X5 task-handle area 0x02F00000). 512 KiB SPU RAM + VAB headers + SEP event
 * tables + music stream buffer live there; no libnds heap is used.
 *
 * Output: Maxmod streaming callback at 18900 Hz stereo (MM_STREAM_16BIT_STEREO,
 * manual update from x5_frame.c).  Music tracks are PCM16LE mono files from
 * NitroFS (x5music/NN.pcm, x5audio/music/NN.pcm or root x5mNN.pcm), decoded at
 * build time from XA/BGM.XA. Effects use a compact PS1 SPU ADPCM/ADSR/addressing
 * engine driven by the original game's SsVab, SsUt and SsSep calls; no MIPS/PSY-Q
 * emulator is involved.
 */
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialise/reset the audio engine (called from SsInit / runtime reset). */
void x5_audio_init(void);
void x5_audio_start(void);
void x5_audio_stop(void);
void x5_audio_reset(void);

/* Called once per emulated VSync field from x5_frame.c (pumps Maxmod). */
void x5_audio_frame_tick(uint32_t frame);

/* CD-XA / streamed music hooks called by x5_cd.c. */
int x5_audio_cd_reads(uint32_t lba, uint8_t channel);
void x5_audio_cd_setloc(uint32_t lba);
void x5_audio_cd_setfilter(uint8_t file, uint8_t channel);
void x5_audio_cd_setmode(uint8_t mode);
void x5_audio_cd_pause(void);
void x5_audio_cd_mix(const uint8_t vol[4]);
int x5_audio_cd_music_active(void);
uint32_t x5_audio_cd_position(void);

/* Statistics/diagnostics (optional for tests/logging). */
typedef struct {
    uint32_t vab_opens, vab_closes, body_bytes;
    uint32_t key_ons, key_offs, sep_plays;
    uint32_t music_starts, music_underruns;
    int32_t last_track, last_error;
    uint32_t output_frames;
    uint32_t active_voices;
} X5AudioStats;
void x5_audio_stats(X5AudioStats *out);

#ifdef X5_AUDIO_HOST_TEST
/* Host-test hooks: provide the music PCM files in memory and pull PCM. */
void x5_audio_host_set_file_reader(
    int (*resolve)(const char *name, uint32_t *size),
    int (*read)(int id, uint32_t offset, void *dst, uint32_t len));
void x5_audio_host_render(int16_t *interleaved, uint32_t frames);
#endif

#ifdef __cplusplus
}
#endif

#endif /* X5_AUDIO_H */
