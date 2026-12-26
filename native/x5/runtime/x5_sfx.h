/* X5 native SFX transport: pre-baked PCM samples played by Calico ARM7
 * channels 8..15, following the X4 formula (x4_sfx + n063_arm7_audio).
 * VAB headers/SEP events stay on ARM9 only for control; PCM comes from
 * NitroFS x5sfx/bNNN.pcm files listed in the generated manifest. */
#ifndef X5_SFX_H
#define X5_SFX_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t offset;      /* byte offset inside the bank .pcm file */
    uint32_t samples;     /* PCM16 sample count (even) */
    uint32_t loop_start;  /* sample index of loop start (even) */
    uint32_t flags;       /* bit0: loop enabled */
} X5SfxSample;

typedef struct {
    uint32_t header_hash; /* FNV-1a of the VAB header copy */
    uint32_t body_hash;   /* FNV-1a of the transferred VAB body */
    uint16_t sample_count;
    uint16_t first_sample;
    const char *path;     /* NitroFS path, e.g. "x5sfx/b000.pcm" */
} X5SfxBank;

typedef struct {
    const X5SfxBank *banks;
    uint32_t bank_count;
    const X5SfxSample *samples;
    uint32_t sample_count;
} X5SfxManifest;

/* Generated manifest provider (weak empty default; strong in device builds). */
const X5SfxManifest *x5_sfx_manifest_get(void);

/* Local Calico ARM7 backend (x5_arm7_audio.c on device, fake in tests).
 * hz is the PCM playback sample rate in Hz; pan is 0..127, gain 0..128. */
typedef struct {
    int (*play)(unsigned voice, const int16_t *pcm, size_t samples,
                int loop, size_t loop_start, unsigned pan, unsigned gain,
                unsigned hz);
    void (*stop)(unsigned voice);
    int (*active)(unsigned voice);
    void (*prepare)(const int16_t *pcm, size_t bytes);
    void (*set_volume)(unsigned voice, unsigned pan, unsigned gain);
} X5SfxBackend;

/* File reader hooks (NitroFS on device, fake in host tests). */
typedef int (*X5SfxResolve)(const char *name, uint32_t *size);
typedef int (*X5SfxRead)(int id, uint32_t offset, void *dst, uint32_t len);

void x5_sfx_set_backend(const X5SfxBackend *backend);
void x5_sfx_set_cache(void *base, uint32_t bytes);
void x5_sfx_set_file_reader(X5SfxResolve resolve, X5SfxRead read);
void x5_sfx_reset(void);

int x5_sfx_manifest_ready(void);
int x5_sfx_find_bank(uint32_t header_hash, uint32_t body_hash);

/* Hook called by x5_spu.c for each key-on:
 *   1 = played on ARM7, -1 = handled but failed (no SPU fallback),
 *   0 = not applicable (manifest/backend absent), allow SPU fallback. */
int x5_sfx_try_play(int voice, int vabid, uint32_t header_hash,
                    uint32_t body_hash, int vag, uint16_t pitch,
                    uint16_t reg_l, uint16_t reg_r);
int x5_sfx_active(int voice);
void x5_sfx_stop(int voice);
void x5_sfx_stop_all(void);
void x5_sfx_set_vvol(int voice, int vol_l, int vol_r);
void x5_sfx_set_main_vol(int vol_l, int vol_r);
void x5_sfx_tick(void);
uint32_t x5_sfx_active_count(void);
uint32_t x5_sfx_cache_loads(void);

#ifdef X5_AUDIO_HOST_TEST
void x5_sfx_host_set_manifest(const X5SfxManifest *manifest);
#endif

#ifdef __cplusplus
}
#endif

#endif /* X5_SFX_H */
