/* Host tests for the X5 ARM7 PCM SFX transport (x5_sfx.c). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "x5_sfx.h"

static int failures;
static void check(int cond, const char *what) {
    if (!cond) { printf("FAIL: %s\n", what); failures++; }
}

/* ---------------------------------------------------------- fake files -- */
static int16_t file0[512];
static int16_t file1[256];

static int fake_resolve(const char *name, uint32_t *size) {
    if (!strcmp(name, "x5sfx/b000.pcm")) {
        *size = sizeof file0;
        return 0;
    }
    if (!strcmp(name, "x5sfx/b001.pcm")) {
        *size = sizeof file1;
        return 1;
    }
    return -1;
}
static int fake_read(int id, uint32_t offset, void *dst, uint32_t len) {
    const uint8_t *src = id == 0 ? (const uint8_t *)file0 : (const uint8_t *)file1;
    uint32_t size = id == 0 ? sizeof file0 : sizeof file1;
    if (id < 0 || id > 1 || offset > size || len > size - offset) return 0;
    memcpy(dst, src + offset, len);
    return 1;
}

/* ----------------------------------------------------------- fake ARM7 -- */
typedef struct {
    int active;
    const int16_t *pcm;
    size_t samples, loop_start;
    int loop;
    unsigned pan, gain, hz;
    unsigned play_calls, stop_calls, vol_calls;
} FakeCh;
static FakeCh ch[8];
static unsigned prepare_calls, prepare_bytes;

static int fb_play(unsigned voice, const int16_t *pcm, size_t samples,
                   int loop, size_t loop_start, unsigned pan, unsigned gain,
                   unsigned hz) {
    if (voice >= 8) return -1;
    ch[voice].active = 1;
    ch[voice].pcm = pcm;
    ch[voice].samples = samples;
    ch[voice].loop = loop;
    ch[voice].loop_start = loop_start;
    ch[voice].pan = pan;
    ch[voice].gain = gain;
    ch[voice].hz = hz;
    ch[voice].play_calls++;
    return 0;
}
static void fb_stop(unsigned voice) {
    if (voice < 8) { ch[voice].active = 0; ch[voice].stop_calls++; }
}
static int fb_active(unsigned voice) {
    return voice < 8 && ch[voice].active;
}
static void fb_prepare(const int16_t *pcm, size_t bytes) {
    (void)pcm; prepare_calls++; prepare_bytes += (unsigned)bytes;
}
static void fb_set_volume(unsigned voice, unsigned pan, unsigned gain) {
    if (voice < 8) {
        ch[voice].pan = pan; ch[voice].gain = gain; ch[voice].vol_calls++;
    }
}
static const X5SfxBackend backend = {
    fb_play, fb_stop, fb_active, fb_prepare, fb_set_volume
};

/* ----------------------------------------------------------- manifest -- */
static const X5SfxSample samples[] = {
    { 0,    320, 0,  0 },   /* bank0 vag1: 320 samples one-shot */
    { 640,  128, 64, 1 },   /* bank0 vag2: 128 samples looped at 64 */
    { 0,    160, 0,  0 },   /* bank1 vag1: 160 samples */
};
static const X5SfxBank banks[] = {
    { 0x1111u, 0x2222u, 2, 0, "x5sfx/b000.pcm" },
    { 0x3333u, 0x4444u, 1, 2, "x5sfx/b001.pcm" },
};
static const X5SfxManifest manifest = { banks, 2, samples, 3 };

static uint8_t cache_buf[4096] __attribute__((aligned(64)));

static void reset_all(void) {
    memset(ch, 0, sizeof ch);
    prepare_calls = prepare_bytes = 0;
    x5_sfx_set_backend(&backend);
    x5_sfx_set_cache(cache_buf, sizeof cache_buf);
    x5_sfx_set_file_reader(fake_resolve, fake_read);
    x5_sfx_host_set_manifest(&manifest);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    for (int i = 0; i < 512; i++) file0[i] = (int16_t)(i - 256);
    for (int i = 0; i < 256; i++) file1[i] = (int16_t)(i * 3);
    reset_all();
    printf("test: manifest ready + bank lookup\n");
    check(x5_sfx_manifest_ready() == 1, "manifest ready");
    check(x5_sfx_find_bank(0x1111u, 0x2222u) == 0, "find bank0");
    check(x5_sfx_find_bank(0x3333u, 0x4444u) == 1, "find bank1");
    check(x5_sfx_find_bank(0x1111u, 0x9999u) == -1, "wrong body hash rejected");

    printf("test: key-on loads PCM, maps gain/pan and pitch to Hz\n");
    int r = x5_sfx_try_play(0, 0, 0x1111u, 0x2222u, 1, 4096, 16383, 16383);
    check(r == 1, "try_play bank0 vag1 handled");
    check(ch[0].active && ch[0].samples == 320 && ch[0].loop == 0,
          "hw0 one-shot 320 samples");
    check(ch[0].pan == 64 && ch[0].gain == 128, "center full gain");
    check(ch[0].hz == 18900, "pitch 0x1000 -> 18900 Hz");
    check(prepare_calls == 1 && prepare_bytes == 640, "prepare flushed PCM");
    check(ch[0].pcm && ch[0].pcm[0] == file0[0] && ch[0].pcm[319] == file0[319],
          "PCM bytes copied from bank file");
    check(((uintptr_t)ch[0].pcm & 31u) == 0, "PCM 32-byte aligned");
    check(x5_sfx_active(0) == 1 && x5_sfx_active_count() == 1, "voice0 active");

    /* Pitch and attenuation/pan. */
    check(x5_sfx_try_play(1, 0, 0x1111u, 0x2222u, 1, 8192, 16383, 16383) == 1,
          "play voice1 pitch 0x2000");
    check(ch[1].hz == 37800, "pitch 0x2000 -> 37800 Hz");
    check(ch[1].gain == 128 && ch[1].pan == 64, "voice1 full");
    check(x5_sfx_try_play(2, 0, 0x1111u, 0x2222u, 1, 2048, 8192, 8192) == 1,
          "play voice2 half volume");
    check(ch[2].hz == 9450, "pitch 0x800 -> 9450 Hz");
    check(ch[2].gain == 64 && ch[2].pan == 64, "half register -> gain 64");
    check(x5_sfx_try_play(3, 0, 0x1111u, 0x2222u, 1, 4096, 16383, 0) == 1,
          "play voice3 hard left");
    check(ch[3].pan == 0 && ch[3].gain == 128, "right=0 -> pan 0 gain 128");
    check(x5_sfx_try_play(4, 0, 0x1111u, 0x2222u, 1, 4096, 0, 16383) == 1,
          "play voice4 hard right");
    check(ch[4].pan == 127 && ch[4].gain == 128, "left=0 -> pan 127 gain 128");

    printf("test: looped sample metadata\n");
    check(x5_sfx_try_play(5, 0, 0x1111u, 0x2222u, 2, 4096, 16383, 16383) == 1,
          "play looped sample");
    check(ch[5].samples == 128 && ch[5].loop == 1 && ch[5].loop_start == 64,
          "loop flag and loop start preserved");
    check(ch[5].pcm && ch[5].pcm[0] == file0[320] && ch[5].pcm[127] == file0[447],
          "looped PCM at second file offset");

    printf("test: 8 hardware channels + LRU stealing + key-off\n");
    /* voices 0..5 occupy hw 0..5; fill hw6/hw7 with voices6/7. */
    check(x5_sfx_try_play(6, 1, 0x3333u, 0x4444u, 1, 4096, 16383, 16383) == 1,
          "voice6 on bank1");
    check(x5_sfx_try_play(7, 1, 0x3333u, 0x4444u, 1, 4096, 16383, 16383) == 1,
          "voice7 on bank1");
    check(x5_sfx_active_count() == 8, "all 8 hardware channels busy");
    check(ch[6].pcm && ch[6].pcm[0] == file1[0], "bank1 PCM loaded");
    unsigned stop_before = ch[0].stop_calls;
    check(x5_sfx_try_play(8, 1, 0x3333u, 0x4444u, 1, 4096, 16383, 16383) == 1,
          "9th voice steals oldest channel");
    check(ch[0].stop_calls == stop_before + 1, "oldest hw0 stopped on steal");
    check(x5_sfx_active(0) == 0, "stolen logical voice0 inactive");
    check(x5_sfx_active_count() == 8, "still 8 active");
    x5_sfx_stop(1);
    check(!ch[1].active && x5_sfx_active(1) == 0, "stop voice1 stops channel");

    printf("test: set_vvol and main volume update active channels\n");
    unsigned vc = ch[2].vol_calls;
    x5_sfx_set_vvol(2, 127, 127);
    check(ch[2].vol_calls == vc + 1 && ch[2].gain == 128, "set_vvol full");
    x5_sfx_set_vvol(2, 64, 64);
    check(ch[2].vol_calls == vc + 2 && ch[2].gain < 128 && ch[2].gain > 0,
          "set_vvol attenuates");
    unsigned before2 = ch[2].gain;
    x5_sfx_set_main_vol(64, 64);
    check(ch[2].gain < before2, "main volume scales active voices");
    x5_sfx_set_main_vol(127, 127);

    printf("test: one-shot completion frees voice and pins\n");
    ch[3].active = 0; /* hardware channel finished */
    check(x5_sfx_active(3) == 0, "finished channel reported inactive");
    check(x5_sfx_active_count() == 6, "active count drops after one-shot end");

    printf("test: cache pressure, eviction and fallback errors\n");
    x5_sfx_stop_all();
    x5_sfx_set_backend(&backend);
    x5_sfx_set_cache(cache_buf, 700); /* one 640-byte sample fits, 320 won't */
    x5_sfx_set_file_reader(fake_resolve, fake_read);
    x5_sfx_host_set_manifest(&manifest);
    check(x5_sfx_try_play(0, 0, 0x1111u, 0x2222u, 1, 4096, 16383, 16383) == 1,
          "load 640-byte sample in 700-byte cache");
    check(x5_sfx_try_play(1, 1, 0x3333u, 0x4444u, 1, 4096, 16383, 16383) == -1,
          "pinned sample prevents eviction -> failure");
    ch[0].active = 0;
    check(x5_sfx_active(0) == 0, "release finished voice pin");
    x5_sfx_tick();
    x5_sfx_tick();
    check(x5_sfx_try_play(1, 1, 0x3333u, 0x4444u, 1, 4096, 16383, 16383) == 1,
          "unpinned sample evicted for new one");
    check(ch[1].pcm && ch[1].pcm[0] == file1[0], "new sample loaded after evict");
    check(x5_sfx_try_play(2, 0xDEADu, 1, 2, 1, 4096, 16383, 16383) == -1,
          "unknown VAB hash handled as failure (no SPU fallback)");
    x5_sfx_set_backend(NULL);
    check(x5_sfx_manifest_ready() == 0, "no backend -> not ready");
    check(x5_sfx_try_play(2, 0, 0x1111u, 0x2222u, 1, 4096, 16383, 16383) == 0,
          "no backend -> fallback to SPU");

    if (failures) {
        printf("FAILED: %d check(s)\n", failures);
        return 1;
    }
    printf("PASS: all x5_sfx host tests passed\n");
    return 0;
}
