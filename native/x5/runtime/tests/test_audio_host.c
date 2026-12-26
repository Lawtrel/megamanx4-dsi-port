/* Host test for the native X5 audio backend (x5_audio.c + x5_spu.c).
 *
 * Covers:
 *   - synthetic VAB header/body loading, dense program/tone lookup, VAG
 *     transfer states, key-on/key-off, SPU ADPCM decode + ADSR envelope,
 *     volume/pan (FsVmKeyOnNow squared volume chain) and SsUtSetVVol;
 *   - synthetic SEP stream open/play/stop/EOS, multi-sequence parsing,
 *     note on/off and loop-count semantics (0 = infinite);
 *   - CD-XA music hooks mapped from BGM.XA LBA/channel to PCM files, name
 *     resolution order (x5music/NN.pcm, x5audio/music/NN.pcm, x5mNN.pcm),
 *     CdMix/serial volume attenuation, playback position and loop/stop.
 *
 * The test uses no game data: VAB/SEP/PCM fixtures are generated in memory
 * in the exact formats consumed by the runtime.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "x5_audio.h"

/* x5svc_* entry points implemented in x5_audio.c. */
int32_t x5svc_SsInit(void);
int32_t x5svc_SsStart(void);
int32_t x5svc_SsEnd(void);
int32_t x5svc_SsQuit(void);
int32_t x5svc_SsVabOpenHeadSticky(uint32_t addr, int32_t vabid, uint32_t sbaddr);
int32_t x5svc_SsVabTransBodyPartly(uint32_t addr, uint32_t size, uint32_t vabid);
int32_t x5svc_SsVabTransCompleted(void);
int32_t x5svc_SsVabClose(int32_t vabid);
int32_t x5svc_SpuSetTransferMode(int32_t mode);
int32_t x5svc_SpuGetKeyStatus(uint32_t mask);
int32_t x5svc_SsUtGetVagAtr(uint32_t vabid, uint32_t prog, uint32_t tone,
                            uint32_t out);
int32_t x5svc_SsUtKeyOnV(int32_t voice, int32_t vabid, int32_t prog,
                         int32_t tone, int32_t note, int32_t fine,
                         int32_t vol_l, int32_t vol_r);
int32_t x5svc_SsUtKeyOffV(int32_t voice);
int32_t x5svc_SsUtSetVVol(int32_t voice, int32_t vol_l, int32_t vol_r);
int32_t x5svc_SsSetMVol(int32_t vol_l, int32_t vol_r);
int32_t x5svc_SsSetSerialAttr(int32_t serial, int32_t attr, int32_t mode);
int32_t x5svc_SsSetSerialVol(int32_t serial, int32_t vol_l, int32_t vol_r);
int32_t x5svc_SsSepOpenJ(uint32_t addr, int32_t vabid, int32_t count);
int32_t x5svc_SsSepClose(int32_t access);
int32_t x5svc_SsSepSetVol(int32_t access, int32_t seq, int32_t vol_l,
                          int32_t vol_r);
int32_t x5svc_SsSepPlay(int32_t access, int32_t seq, int32_t mode,
                        int32_t count);
int32_t x5svc_SsSepStop(int32_t access, int32_t seq);
int32_t x5svc_SsIsEos(int32_t access, int32_t seq);

/* Weak hook defaults in x5_services.c are not linked here; provide no-ops. */
void x5_audio_hook_init(void) {}
void x5_audio_hook_start(void) {}
void x5_audio_hook_stop(void) {}

static void wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static void wrbe16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}
static void wrbe24(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 16);
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)v;
}
static void wrbe32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}
static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* ---------------------------------------------------------- fixtures ---- */

static uint8_t vab_header[4096] __attribute__((aligned(16)));
static uint8_t vab_body[256];

#define VAB_STRUCT (32u + 128u * 16u + 1u * 512u + 2u * 2u)

static void build_vab(void) {
    memset(vab_header, 0, sizeof(vab_header));
    wr32(vab_header + 0, 0x56414270u); /* "pBAV" little-endian */
    wr32(vab_header + 4, 7);
    wr32(vab_header + 8, 2);
    wr32(vab_header + 12, VAB_STRUCT + (uint32_t)sizeof(vab_body));
    wr16(vab_header + 18, 1); /* ps */
    wr16(vab_header + 20, 1); /* ts */
    wr16(vab_header + 22, 1); /* vs */
    vab_header[24] = 127;     /* VAB mvol */
    vab_header[25] = 64;      /* VAB pan */
    /* ProgAtr[0]: tones=1, mvol=127, prior=0, mode=0, mpan=64. */
    vab_header[32 + 0] = 1;
    vab_header[32 + 1] = 127;
    vab_header[32 + 4] = 64;
    /* Tone 0 of dense program 0 (32 bytes). */
    uint8_t *tone = vab_header + 32 + 128 * 16;
    tone[0] = 5;    /* prior */
    tone[2] = 127;  /* vol */
    tone[3] = 64;   /* pan */
    tone[4] = 60;   /* center */
    tone[5] = 0;    /* shift */
    tone[6] = 0;    /* min */
    tone[7] = 127;  /* max */
    wr16(tone + 16, 0x80FF);
    wr16(tone + 18, 0x1FC0);
    wr16(tone + 20, 0);
    wr16(tone + 22, 1); /* vag 1 */
    uint8_t *vaglen = vab_header + 32 + 128 * 16 + 512;
    wr16(vaglen + 0, 0);
    wr16(vaglen + 2, (uint16_t)(sizeof(vab_body) / 8u));

    /* 16 ADPCM blocks of 28 samples looping at block 0. filter=0, shift=1
     * (shift=11), constant nibble 1 -> sample value 2048 every sample. */
    memset(vab_body, 0, sizeof(vab_body));
    for (unsigned i = 0; i < sizeof(vab_body) / 16u; i++) {
        uint8_t *b = vab_body + i * 16u;
        b[0] = 0x01;
        b[1] = (i == 0) ? 0x04 : (i == 15 ? 0x03 : 0x00);
        memset(b + 2, 0x11, 14);
    }
}

static uint8_t sep_buf[256];

/* Append a SEP sequence header (first=1 includes the 8-byte pQES prefix,
 * otherwise the 2-byte sequence link prefix) and event data. */
static uint8_t *sep_append_seq(uint8_t *p, int first, uint32_t tempo,
                               const uint8_t *data, uint32_t size) {
    if (first) {
        memcpy(p, "pQES\0\0\0\0", 8);
        p += 8;
    } else {
        *p++ = 0x00;
        *p++ = 0x01;
    }
    wrbe16(p, 48);
    wrbe24(p + 2, tempo);
    p[5] = 4;
    p[6] = 2;
    wrbe32(p + 7, size);
    p += 11;
    memcpy(p, data, size);
    return p + size;
}

static uint32_t build_sep(void) {
    static const uint8_t seq0[] = {
        0x00, 0xC0, 0x00,             /* program change ch0 -> 0 */
        0x00, 0xB0, 0x07, 0x7F,       /* CC7 (channel volume) = 127 */
        0x00, 0x90, 0x3C, 0x7F,       /* note on ch0 C4 velocity 127 */
        0x05, 0x80, 0x3C, 0x00,       /* note off after 5 ticks */
        0x05, 0xFF, 0x2F, 0x00        /* end of sequence at 10 ticks */
    };
    static const uint8_t seq1[] = {
        0x00, 0x90, 0x3C, 0x7F,       /* note on ch0 (running status test) */
        0x05, 0xFF, 0x2F, 0x00
    };
    uint8_t *p = sep_buf;
    p = sep_append_seq(p, 1, 500000u, seq0, (uint32_t)sizeof(seq0));
    p = sep_append_seq(p, 0, 500000u, seq1, (uint32_t)sizeof(seq1));
    return (uint32_t)(p - sep_buf);
}

static int16_t pcm[8192 * 2]; /* interleaved stereo output */
static int16_t mono_pcm[4096];

static void render(uint32_t frames) {
    assert(frames <= 8192);
    memset(pcm, 0, frames * 2u * sizeof(int16_t));
    x5_audio_host_render(pcm, frames);
}

static int render_max_abs(uint32_t frames) {
    render(frames);
    int mx = 0;
    for (uint32_t i = 0; i < frames * 2u; i++) {
        int v = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (v > mx) mx = v;
    }
    return mx;
}

/* --------------------------------------------------------- VAB tests ---- */

static void test_vab_and_spu(void) {
    static uint8_t out[32];
    X5AudioStats st;
    build_vab();
    assert(x5svc_SsInit() == 0);
    assert(x5svc_SsStart() == 0);
    x5_audio_stats(&st);
    assert(st.vab_opens == 0 && st.active_voices == 0);

    static uint8_t bad[64] = {0};
    assert(x5svc_SsVabOpenHeadSticky((uint32_t)(uintptr_t)bad, 4, 0x1000) == -1);
    assert(x5svc_SsVabOpenHeadSticky(0, 4, 0) == -1);

    assert(x5svc_SsVabOpenHeadSticky((uint32_t)(uintptr_t)vab_header, 2,
                                     0x1010) == 2);
    assert(x5svc_SsVabOpenHeadSticky((uint32_t)(uintptr_t)vab_header, 2,
                                     0x2000) == -1); /* slot busy */

    /* Body transfer must complete before key-on/querying attributes. */
    assert(x5svc_SsUtKeyOnV(3, 2, 0, 0, 60, 0, 127, 127) == -1);
    memset(out, 0xAA, sizeof(out));
    assert(x5svc_SsUtGetVagAtr(2, 0, 0, (uint32_t)(uintptr_t)out) == 0);
    for (unsigned i = 0; i < sizeof(out); i++) assert(out[i] == 0);
    assert(x5svc_SsVabTransBodyPartly((uint32_t)(uintptr_t)vab_body, 100,
                                      2) == -2);
    assert(x5svc_SsVabTransCompleted() == 1);
    assert(x5svc_SsVabTransBodyPartly((uint32_t)(uintptr_t)(vab_body + 100),
                                      (uint32_t)sizeof(vab_body) - 100,
                                      2) == 2);
    assert(x5svc_SsVabTransBodyPartly((uint32_t)(uintptr_t)vab_body, 16,
                                      2) == -1);
    x5_audio_stats(&st);
    assert(st.vab_opens == 1 && st.body_bytes == sizeof(vab_body));

    memset(out, 0xAA, sizeof(out));
    assert(x5svc_SsUtGetVagAtr(2, 0, 0, (uint32_t)(uintptr_t)out) == 0);
    assert(out[0] == 5 && out[2] == 127 && out[3] == 64);
    assert(out[4] == 60 && out[5] == 0 && out[6] == 0 && out[7] == 127);
    assert(rd16(out + 16) == 0x80FF && rd16(out + 18) == 0x1FC0);
    assert(rd16(out + 22) == 1);
    /* Invalid tone/vab produce a zeroed attribute (silent) and return 0. */
    memset(out, 0xAA, sizeof(out));
    assert(x5svc_SsUtGetVagAtr(2, 0, 5, (uint32_t)(uintptr_t)out) == 0);
    for (unsigned i = 0; i < sizeof(out); i++) assert(out[i] == 0);
    assert(x5svc_SsUtGetVagAtr(9, 0, 0, (uint32_t)(uintptr_t)out) == 0);
    assert(out[0] == 0);

    /* Key on voice 3, center pan and full volume -> constant 2048 sample at
     * ~0.9 output level, stereo-balanced. */
    assert(x5svc_SpuGetKeyStatus(1u << 3) == 0);
    assert(x5svc_SsUtKeyOnV(3, 2, 0, 0, 60, 0, 127, 127) == 3);
    assert(x5svc_SpuGetKeyStatus(1u << 3) == 1);
    assert(x5svc_SpuGetKeyStatus(0) == -1);
    render(64);
    int l = pcm[20 * 2 + 0], r = pcm[20 * 2 + 1];
    assert(l > 500 && r > 500);
    assert(l - r <= 1 && r - l <= 1);
    for (unsigned i = 0; i < 64u * 2u; i++) {
        assert(pcm[i] == pcm[i & 1u] || pcm[i] - pcm[i ^ 1u] <= 1);
    }
    x5_audio_stats(&st);
    assert(st.key_ons == 1 && st.active_voices >= 1);
    assert(st.output_frames >= 64);

    /* SsUtSetVVol(0,0) silences the voice immediately; restoring it brings
     * the signal back. */
    assert(x5svc_SsUtSetVVol(3, 0, 0) == 0);
    assert(render_max_abs(32) == 0);
    assert(x5svc_SsUtSetVVol(3, 127, 127) == 0);
    assert(render_max_abs(32) > 500);

    /* Key off (release rate 0 in fixture) ends the voice quickly. */
    assert(x5svc_SsUtKeyOffV(3) == 0);
    assert(x5svc_SpuGetKeyStatus(1u << 3) == 2);
    render(512);
    assert(x5svc_SpuGetKeyStatus(1u << 3) == 0);
    x5_audio_stats(&st);
    assert(st.active_voices == 0 && st.key_offs == 1);

    /* Asymmetric voll/volr maps to pan (<64 attenuates left in PSY-Q). */
    assert(x5svc_SsUtKeyOnV(4, 2, 0, 0, 60, 0, 127, 64) == 4);
    render(64);
    int pl = pcm[20 * 2 + 0], pr = pcm[20 * 2 + 1];
    assert(pr > 500 && pl > 0 && pl < pr);
    assert(x5svc_SsUtSetVVol(4, 0, 0) == 0);
    assert(x5svc_SsUtKeyOffV(4) == 0);
    render(512);
    assert(x5svc_SpuGetKeyStatus(1u << 4) == 0);

    assert(x5svc_SsVabClose(2) == 0);
    assert(x5svc_SsUtKeyOnV(5, 2, 0, 0, 60, 0, 127, 127) == -1);
    /* Slot can be reopened after close. */
    assert(x5svc_SsVabOpenHeadSticky((uint32_t)(uintptr_t)vab_header, 2,
                                     0x1010) == 2);
    assert(x5svc_SsVabClose(2) == 0);
}

/* --------------------------------------------------------- SEP tests ---- */

static void test_sep(void) {
    uint32_t len = build_sep();
    X5AudioStats st;

    assert(x5svc_SsInit() == 0);
    assert(x5svc_SsStart() == 0);
    build_vab();
    assert(x5svc_SsVabOpenHeadSticky((uint32_t)(uintptr_t)vab_header, 2,
                                     0x1010) == 2);
    assert(x5svc_SsVabTransBodyPartly((uint32_t)(uintptr_t)vab_body,
                                      (uint32_t)sizeof(vab_body), 2) == 2);
    assert(len < sizeof(sep_buf));

    static uint8_t badsep[32] = {0};
    assert(x5svc_SsSepOpenJ((uint32_t)(uintptr_t)badsep, 2, 1) == -1);

    int access = x5svc_SsSepOpenJ((uint32_t)(uintptr_t)sep_buf, 2, 2);
    assert(access == 0);
    assert(x5svc_SsIsEos(access, 0) == 0);
    assert(x5svc_SsSepSetVol(access, 0, 127, 127) == 0);
    assert(x5svc_SsSepPlay(access, 0, 1, 1) == 0);
    assert(x5svc_SsIsEos(access, 0) == 1);
    x5_audio_stats(&st);
    assert(st.sep_plays == 1);

    /* Note at tick 0 triggers a voice on the first rendered chunk. */
    assert(render_max_abs(128) > 500);
    x5_audio_stats(&st);
    assert(st.key_ons >= 1);

    /* Sequence length: 10 ticks at 500000 us/quarter, res 48 = ~1969
     * samples at 18900 Hz.  After passing EOF the sequence stops and the
     * note is released. */
    render(2200);
    assert(x5svc_SsIsEos(access, 0) == 0);
    render(512);
    assert(x5svc_SpuGetKeyStatus(1u << 23) == 0);
    x5_audio_stats(&st);
    assert(st.active_voices == 0);

    /* Second sequence was parsed after the 2-byte link prefix. */
    assert(x5svc_SsSepPlay(access, 1, 1, 1) == 0);
    assert(render_max_abs(128) > 500);
    render(1200);
    assert(x5svc_SsIsEos(access, 1) == 0);

    /* count == 0 loops forever (X5 flags D_800703C4[1]); stop ends it. */
    assert(x5svc_SsSepPlay(access, 0, 1, 0) == 0);
    render(500);
    assert(x5svc_SsIsEos(access, 0) == 1);
    render(5000);
    assert(x5svc_SsIsEos(access, 0) == 1);
    assert(x5svc_SsSepStop(access, 0) == 0);
    assert(x5svc_SsIsEos(access, 0) == 0);
    render(512);
    x5_audio_stats(&st);
    assert(st.active_voices == 0);

    /* count == 2 plays twice then stops. */
    assert(x5svc_SsSepPlay(access, 0, 1, 2) == 0);
    render(2300); /* after first pass */
    assert(x5svc_SsIsEos(access, 0) == 1);
    render(2300); /* after second pass */
    assert(x5svc_SsIsEos(access, 0) == 0);

    assert(x5svc_SsSepClose(access) == 0);
    assert(x5svc_SsIsEos(access, 0) == 0);
    /* Access slot can be reopened. */
    assert(x5svc_SsSepOpenJ((uint32_t)(uintptr_t)sep_buf, 2, 1) == 0);
    assert(x5svc_SsSepClose(0) == 0);
}

/* --------------------------------------------------------- music tests -- */

static const char *accept_names[3];
static int accept_count;
static char requested[8][40];
static int request_count;
static const uint8_t *fake_data;
static uint32_t fake_size;

static int fake_resolve(const char *name, uint32_t *size) {
    if (request_count < 8) {
        strncpy(requested[request_count], name, sizeof(requested[0]) - 1u);
        requested[request_count][sizeof(requested[0]) - 1u] = 0;
        request_count++;
    }
    for (int i = 0; i < accept_count; i++) {
        if (!strcmp(name, accept_names[i])) {
            *size = fake_size;
            return 7;
        }
    }
    return -1;
}

static int fake_read(int id, uint32_t offset, void *dst, uint32_t len) {
    if (id != 7 || offset > fake_size || len > fake_size - offset) return 0;
    memcpy(dst, fake_data + offset, len);
    return 1;
}

static void reset_requests(void) {
    request_count = 0;
    memset(requested, 0, sizeof(requested));
}

static void set_fake_pcm(const int16_t *samples, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        wr16((uint8_t *)(void *)((uint8_t *)mono_pcm + i * 2u),
             (uint16_t)samples[i]);
    }
    fake_data = (const uint8_t *)mono_pcm;
    fake_size = count * 2u;
}

#define BGM_LBA 35289u

static void test_music_cd_hooks(void) {
    int16_t pcm_const[512];
    for (unsigned i = 0; i < 512; i++) pcm_const[i] = 1000;
    set_fake_pcm(pcm_const, 512);

    assert(x5svc_SsInit() == 0);
    assert(x5svc_SsStart() == 0);
    x5_audio_host_set_file_reader(fake_resolve, fake_read);

    /* No music until a valid BGM ReadS. */
    assert(x5_audio_cd_music_active() == 0);
    assert(x5_audio_cd_position() == 0);
    assert(x5_audio_cd_reads(100, 6) == 0);
    assert(x5_audio_cd_music_active() == 0);

    /* Setup serial mixing as the game does in start_xa_bgm/func_80017E98:
     * CdMix gets {vol/2,vol/2,vol/2,vol/2} for vol=0x73. */
    assert(x5svc_SsSetSerialAttr(0, 0, 1) == 0);
    assert(x5svc_SsSetSerialVol(0, 127, 127) == 0);
    const uint8_t mixvol[4] = {0x39, 0x39, 0x39, 0x39};
    x5_audio_cd_mix(mixvol);
    x5_audio_cd_setfilter(1, 6);
    x5_audio_cd_setmode(0xC8);

    /* Track 2: start=6, channel=6, loop=1.  First candidate name wins. */
    static const char *n1[1] = {"x5music/02.pcm"};
    accept_names[0] = n1[0];
    accept_count = 1;
    reset_requests();
    assert(x5_audio_cd_reads(BGM_LBA + 6, 6) == 1);
    assert(request_count == 1 && !strcmp(requested[0], "x5music/02.pcm"));
    assert(x5_audio_cd_music_active() == 1);
    assert(x5_audio_cd_position() == BGM_LBA + 6);

    X5AudioStats st;
    x5_audio_stats(&st);
    assert(st.music_starts == 1 && st.last_track == 2);

    /* Render 252 mono frames = 2 raw XA sectors; PCM output is 1000 scaled
     * by gain = (0x39*4/2)=114 -> (1000*114)>>7 = 890. */
    render(252);
    assert(pcm[0] == 890 && pcm[1] == 890);
    assert(pcm[250 * 2] == 890 && pcm[250 * 2 + 1] == 890);
    assert(pcm[251 * 2] == 890 && pcm[251 * 2 + 1] == 890);
    assert(x5_audio_cd_position() == BGM_LBA + 6 + 2);

    /* CdMix/serial volume off silences music output. */
    x5svc_SsSetSerialAttr(0, 2, 0); /* attr!=0 must not clear CD mix */
    x5svc_SsSetSerialVol(0, 0, 0);
    assert(render_max_abs(64) == 0);
    x5svc_SsSetSerialVol(0, 127, 127);
    assert(render_max_abs(64) > 500);

    /* Pause stops playback and position query falls back to 0. */
    x5_audio_cd_pause();
    assert(x5_audio_cd_music_active() == 0);
    assert(x5_audio_cd_position() == 0);
    assert(render_max_abs(64) == 0);

    /* Fallback #2: x5music fails, x5audio/music/NN.pcm resolves. */
    static const char *n2[1] = {"x5audio/music/02.pcm"};
    accept_names[0] = n2[0];
    reset_requests();
    assert(x5_audio_cd_reads(BGM_LBA + 6, 6) == 1);
    assert(request_count == 2);
    assert(!strcmp(requested[0], "x5music/02.pcm"));
    assert(!strcmp(requested[1], "x5audio/music/02.pcm"));
    x5_audio_cd_pause();

    /* Fallback #3: root x5mNN.pcm. */
    static const char *n3[1] = {"x5m02.pcm"};
    accept_names[0] = n3[0];
    reset_requests();
    assert(x5_audio_cd_reads(BGM_LBA + 6, 6) == 1);
    assert(request_count == 3);
    assert(!strcmp(requested[0], "x5music/02.pcm"));
    assert(!strcmp(requested[1], "x5audio/music/02.pcm"));
    assert(!strcmp(requested[2], "x5m02.pcm"));
    x5_audio_cd_pause();

    /* Channel/LBA validation. */
    assert(x5_audio_cd_reads(BGM_LBA + 6, 7) == 0);
    assert(x5_audio_cd_music_active() == 0);
    assert(x5_audio_cd_reads(BGM_LBA + 0, 2) == 0);
    assert(x5_audio_cd_reads(100, 6) == 0);

    /* Looping track: short 256-sample fake file wraps back to its start. */
    int16_t pcm_short[256];
    for (unsigned i = 0; i < 256; i++) pcm_short[i] = 1200;
    set_fake_pcm(pcm_short, 256);
    accept_names[0] = n1[0];
    assert(x5_audio_cd_reads(BGM_LBA + 6, 6) == 1);
    render(300);
    assert(x5_audio_cd_music_active() == 1);
    /* 300 frames with wrap at 256 leaves sample_pos=44 (<126 -> start LBA). */
    assert(x5_audio_cd_position() == BGM_LBA + 6);
    assert(pcm[0] > 500 && pcm[299 * 2] > 500);
    x5_audio_cd_pause();

    /* Non-looping track 0 (channel 0, loop=0): stops after fake file end. */
    set_fake_pcm(pcm_short, 256);
    static const char *n0[1] = {"x5music/00.pcm"};
    accept_names[0] = n0[0];
    assert(x5_audio_cd_reads(BGM_LBA + 149248, 0) == 1);
    assert(x5_audio_cd_music_active() == 1);
    render(128);
    assert(x5_audio_cd_music_active() == 1);
    render(200);
    assert(x5_audio_cd_music_active() == 0);
    assert(x5_audio_cd_position() == 0);

    /* Seamless loop restart: when the game issues ReadS at the track start
     * near the end (its func_80017C94 loop detection fires 8 raw sectors
     * early), the remaining tail keeps playing and wraps at the exact end
     * while position is reported relative to the restart point. */
    {
        int16_t ramp[1024];
        for (unsigned i = 0; i < 1024; i++) ramp[i] = (int16_t)(i * 30);
        set_fake_pcm(ramp, 1024);
        accept_names[0] = n1[0];
        assert(x5_audio_cd_reads(BGM_LBA + 6, 6) == 1);
        render(500);
        assert(pcm[499 * 2] == (((500 - 1) * 30 * 114) >> 7));
        assert(x5_audio_cd_position() == BGM_LBA + 6 + 3);
        assert(x5_audio_cd_reads(BGM_LBA + 6, 6) == 1);
        assert(x5_audio_cd_position() == BGM_LBA + 6);
        render(10);
        int32_t expected = (((500 * 30) * 114) >> 7);
        assert(pcm[0] == expected && pcm[1] == expected);
        assert(pcm[9 * 2] == (((509 * 30) * 114) >> 7));
        render(600); /* reaches 1024 -> exact wrap to sample 0 */
        assert(x5_audio_cd_music_active() == 1);
        assert(x5_audio_cd_position() == BGM_LBA + 6);
        x5_audio_cd_pause();
    }

    /* Missing PCM file: silent but track state/position still advance. */
    accept_count = 0;
    assert(x5_audio_cd_reads(BGM_LBA + 6, 6) == 1);
    x5_audio_stats(&st);
    int tracks_before = st.music_starts;
    assert(render_max_abs(64) == 0);
    assert(x5_audio_cd_music_active() == 1);
    assert(x5_audio_cd_position() == BGM_LBA + 6);
    x5_audio_stats(&st);
    assert(st.music_starts == (uint32_t)(tracks_before));
    x5_audio_cd_pause();

    /* Serial mix disabled -> no music output and no position advance. */
    x5svc_SsSetSerialAttr(0, 0, 0);
    assert(x5_audio_cd_reads(BGM_LBA + 6, 6) == 1);
    assert(render_max_abs(64) == 0);
    assert(x5_audio_cd_position() == BGM_LBA + 6);
    x5svc_SsSetSerialAttr(0, 0, 1);
    render(126);
    assert(x5_audio_cd_position() == BGM_LBA + 6 + 1);
    x5_audio_cd_pause();

    assert(x5svc_SsEnd() == 0);
}

int main(void) {
    test_vab_and_spu();
    test_sep();
    test_music_cd_hooks();
    printf("test_audio_host: OK\n");
    return 0;
}
