/* Native PCM audio backend for Mega Man X5 (PSY-Q SPU/SS/XA HLE).
 *
 *  - x5_spu.c implements the compact SPU/VAB/SEP engine.
 *  - This file handles the audio arena, CD-XA music streaming from NitroFS,
 *    the Maxmod 18900 Hz stereo manual stream (IRQ enabled for the ARM9 timer
 *    tick used by Maxmod/Calico), and the PSY-Q Ss/Spu service entry points
 *    bound into the X5 game.
 *  - Music files are the 31 PCM16LE mono tracks decoded at build time from
 *    XA/BGM.XA (x5music/NN.pcm, x5audio/music/NN.pcm or root x5mNN.pcm).
 *  - No PSY-Q binary, MIPS interpreter or host DSP is linked.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "x5_audio.h"
#include "x5_spu.h"
#include "x5_sfx.h"

#ifndef X5_AUDIO_HOST_TEST
#include <nds.h>
#include <maxmod9.h>
#include <calico/nds/nitrorom.h>
#include "x5_arm7_audio.h"
#include "x5_psx.h"
#endif
#ifdef X5_TRACE_STATE
#define X5_AUD_DBG(...) iprintf(__VA_ARGS__)
#else
#define X5_AUD_DBG(...) ((void)0)
#endif

#define X5_AUDIO_ARENA_BASE 0x02E10000u
#define X5_AUDIO_ARENA_SIZE 0x000F0000u
#define X5_SPU_RAM_OFF      0x00000u
#define X5_SPU_RAM_SIZE     0x80000u
#define X5_VAB_MEM_OFF      0x80000u
#define X5_VAB_HDR_CAP      0x3000u
#define X5_VAB_MEM_SIZE     (16u * X5_VAB_HDR_CAP)
#define X5_SEP_MEM_OFF      (X5_VAB_MEM_OFF + X5_VAB_MEM_SIZE)
#define X5_SEP_MEM_SIZE     0x20000u
#define X5_WORK_MEM_OFF     (X5_SEP_MEM_OFF + X5_SEP_MEM_SIZE)
#define X5_WORK_MEM_SIZE    (X5_AUDIO_ARENA_SIZE - X5_WORK_MEM_OFF)

#define X5_SAMPLE_RATE      18900u
#define X5_BGM_LBA          35289u
#define X5_BGM_SECTORS      194328u
#define X5_MUSIC_BUF_SAMPLES 8192u

typedef struct {
    uint32_t start, end;
    uint8_t channel, loop;
} X5XaTrack;

/* D_800705DC table from SLUS_013.34 (USA): start/end sector inside XA/BGM.XA,
 * XA filter channel 0..7, loop flag. Validated by prepare_x5_music.py. */
static const X5XaTrack x5_xa_tracks[31] = {
    { 149248u, 149968u, 0, 0 }, /*  0 */
    { 149265u, 149881u, 1, 0 }, /*  1 */
    {      6u,  51566u, 6, 1 }, /*  2 */
    { 102770u, 149114u, 2, 1 }, /*  3 */
    {      7u,  50855u, 7, 1 }, /*  4 */
    {  52660u, 101332u, 4, 1 }, /*  5 */
    {      3u,  52771u, 3, 1 }, /*  6 */
    {      1u,  54273u, 1, 1 }, /*  7 */
    {      0u,  54520u, 0, 1 }, /*  8 */
    {  52939u, 101547u, 3, 1 }, /*  9 */
    { 100765u, 148413u, 5, 1 }, /* 10 */
    { 100726u, 148806u, 6, 1 }, /* 11 */
    {      4u,  52492u, 4, 1 }, /* 12 */
    {      2u,  53994u, 2, 1 }, /* 13 */
    {  54688u, 102784u, 0, 1 }, /* 14 */
    {  51901u, 100597u, 5, 1 }, /* 15 */
    {      5u,  51733u, 5, 1 }, /* 16 */
    {  54162u, 102602u, 2, 1 }, /* 17 */
    {  51023u, 101359u, 7, 1 }, /* 18 */
    { 101715u, 148243u, 3, 1 }, /* 19 */
    { 148974u, 156966u, 6, 1 }, /* 20 */
    { 102952u, 149080u, 0, 1 }, /* 21 */
    { 102833u, 149097u, 1, 1 }, /* 22 */
    {  54441u, 102665u, 1, 1 }, /* 23 */
    { 149068u, 150244u, 4, 0 }, /* 24 */
    { 148411u, 194163u, 3, 1 }, /* 25 */
    { 148287u, 194055u, 7, 1 }, /* 26 */
    {  51734u, 100558u, 6, 1 }, /* 27 */
    { 148581u, 185397u, 5, 0 }, /* 28 */
    { 101527u, 148119u, 7, 1 }, /* 29 */
    { 101500u, 148900u, 4, 1 }, /* 30 */
};

/* --------------------------------------------------------- arena --------- */

#ifdef X5_AUDIO_HOST_TEST
static uint8_t x5_host_arena[X5_AUDIO_ARENA_SIZE] __attribute__((aligned(64)));
#define X5_ARENA_PTR x5_host_arena
#else
#define X5_ARENA_PTR ((uint8_t *)(uintptr_t)X5_AUDIO_ARENA_BASE)
#endif

static uint8_t *x5_arena;
static uint8_t *x5_spu_ram;

/* ------------------------------------------------------------- music ----- */

typedef struct {
    int32_t playing;
    int32_t track;
    int32_t file_id;
    uint32_t file_size;      /* bytes */
    uint32_t file_samples;
    uint32_t file_offset;    /* bytes read into buffer so far */
    uint32_t buf_pos, buf_len;
    uint32_t sample_pos;     /* output samples since ReadS */
    uint32_t start_lba, end_lba;
    uint8_t channel;
    uint8_t cd_mix[4];
    uint8_t filter_file, filter_channel, mode;
    uint8_t bias_active, pad0;
    uint32_t pos_bias;       /* loop-restart position bias (samples) */
    int16_t buf[X5_MUSIC_BUF_SAMPLES];
} X5MusicState;

static X5MusicState *x5_music;
static uint32_t x5_audio_clock;
static uint32_t x5_music_starts;

#ifdef X5_AUDIO_HOST_TEST
static int (*x5_host_resolve)(const char *name, uint32_t *size);
static int (*x5_host_read)(int id, uint32_t offset, void *dst, uint32_t len);
void x5_audio_host_set_file_reader(int (*resolve)(const char *, uint32_t *),
                                   int (*read)(int, uint32_t, void *, uint32_t)) {
    x5_host_resolve = resolve;
    x5_host_read = read;
}
#else
static NitroRom *x5_nr;
#endif

static void x5_name_track(char *out, const char *prefix, const char *suffix,
                          int index) {
    int n = 0;
    while (*prefix) out[n++] = *prefix++;
    static const char hex[] = "0123456789abcdef";
    out[n++] = hex[(index >> 4) & 15];
    out[n++] = hex[index & 15];
    while (*suffix) out[n++] = *suffix++;
    out[n] = 0;
}

static int x5_music_resolve(int index, uint32_t *size) {
#ifdef X5_AUDIO_HOST_TEST
    if (!x5_host_resolve) return -1;
    char name[32];
    x5_name_track(name, "x5music/", ".pcm", index);
    int id = x5_host_resolve(name, size);
    if (id < 0) {
        x5_name_track(name, "x5audio/music/", ".pcm", index);
        id = x5_host_resolve(name, size);
    }
    if (id < 0) {
        x5_name_track(name, "x5m", ".pcm", index);
        id = x5_host_resolve(name, size);
    }
    return id;
#else
    if (!x5_nr) return -1;
    static const char *patterns[] = {
        "x5music/", "x5audio/music/", "x5m"
    };
    for (unsigned p = 0; p < 3; ++p) {
        char name[40];
        x5_name_track(name, patterns[p], ".pcm", index);
        int id = nitroromResolvePath(x5_nr, NITROROM_ROOT_DIR, name);
        if (id >= 0 && id < (int)NITROROM_ROOT_DIR) {
            *size = (uint32_t)nitroromGetFileSize(x5_nr, (u16)id);
            return id;
        }
    }
    return -1;
#endif
}

static int x5_music_read(int id, uint32_t offset, void *dst, uint32_t len) {
#ifdef X5_AUDIO_HOST_TEST
    if (!x5_host_read) return 0;
    return x5_host_read(id, offset, dst, len);
#else
    if (!x5_nr || id < 0) return 0;
    return nitroromReadFile(x5_nr, (u16)id, offset, dst, len) ? 1 : 0;
#endif
}

/* ----------------------------------------------------------- platform ---- */

#if !defined(X5_AUDIO_HOST_TEST) && defined(__arm__)
__attribute__((target("arm"), noinline))
static void x5_audio_enable_irqs(void) {
    uint32_t cpsr, tmp;
    __asm__ volatile("mrs %0, cpsr\n\t"
                     "bic %1, %0, #0x80\n\t"
                     "msr cpsr_c, %1\n\t"
                     : "=&r"(cpsr), "=&r"(tmp) :: "memory");
    /* REG_IME: the DS timer/PXI IRQ handlers used by Maxmod/Calico must be
     * globally enabled; CD callbacks restore this CPSR on return. */
    *(volatile uint32_t *)0x04000208u = 1u;
}
#else
static void x5_audio_enable_irqs(void) {}
#endif

static int x5_stream_open;

#ifndef X5_AUDIO_HOST_TEST
static void x5_audio_render(int16_t *out, uint32_t frames);

static mm_word x5_audio_stream_cb(mm_word frames, mm_addr dest,
                                  mm_stream_formats format) {
    static int dbg_cb;
    (void)format;
    if (!dbg_cb) { dbg_cb = 1; X5_AUD_DBG("A cb "); }
    if (dest && frames) x5_audio_render((int16_t *)dest, (uint32_t)frames);
    return frames;
}

static void x5_stream_start(void) {
    if (x5_stream_open) return;
    X5_AUD_DBG("A stream pre ");
    mm_stream s;
    memset(&s, 0, sizeof(s));
    s.sampling_rate = 18900;
    s.buffer_length = 4096;
    s.callback = x5_audio_stream_cb;
    s.format = MM_STREAM_16BIT_STEREO;
    s.timer = MM_TIMER0;
    s.manual = true;
    mmStreamOpen(&s);
    X5_AUD_DBG("A stream post ");
    x5_stream_open = 1;
}
static void x5_stream_stop(void) {
    if (!x5_stream_open) return;
    mmStreamClose();
    x5_stream_open = 0;
}
#else
static void x5_audio_render(int16_t *out, uint32_t frames);
static void x5_stream_start(void) { x5_stream_open = 1; }
static void x5_stream_stop(void) { x5_stream_open = 0; }
void x5_audio_host_render(int16_t *interleaved, uint32_t frames) {
    x5_audio_render(interleaved, frames);
}
#endif

/* ------------------------------------------------------------- music ----- */

static void x5_music_reset(void) {
    if (!x5_music) return;
    memset(x5_music, 0, sizeof(*x5_music));
    x5_music->file_id = -1;
    x5_music->track = -1;
}

static void x5_music_start_track(int index) {
    X5MusicState *m = x5_music;
    if (!m || index < 0 || index >= 31) return;
    const X5XaTrack *t = &x5_xa_tracks[index];
    m->track = index;
    m->channel = t->channel;
    m->start_lba = X5_BGM_LBA + t->start;
    m->end_lba = X5_BGM_LBA + t->end;
    m->sample_pos = 0;
    m->file_offset = 0;
    m->buf_pos = 0;
    m->buf_len = 0;
    m->file_id = -1;
    m->file_samples = 0;
    m->file_size = 0;
    m->bias_active = 0;
    m->pos_bias = 0;
    m->playing = 1;
    uint32_t size = 0;
    int id = x5_music_resolve(index, &size);
    if (id >= 0) X5_AUD_DBG("M tr=%d id=%d sz=%lu ", index, id, (unsigned long)size);
    else X5_AUD_DBG("M tr=%d MISS ", index);
    if (id >= 0 && size >= 2) {
        m->file_id = id;
        m->file_size = size & ~1u;
        m->file_samples = m->file_size / 2;
    }
    x5_music_starts++;
}

static void x5_music_refill(X5MusicState *m) {
    m->buf_pos = 0;
    m->buf_len = 0;
    if (m->file_id < 0 || m->file_offset >= m->file_size) return;
    uint32_t remain = m->file_size - m->file_offset;
    uint32_t samples = X5_MUSIC_BUF_SAMPLES;
    if (samples > remain / 2) samples = remain / 2;
    if (!samples) return;
    uint32_t bytes = samples * 2;
    if (!x5_music_read(m->file_id, m->file_offset, m->buf, bytes)) return;
    m->file_offset += bytes;
    m->buf_len = samples;
}

static void x5_music_mix(int16_t *out, uint32_t frames) {
    X5MusicState *m = x5_music;
    if (!m || m->playing < 1) return;
    uint32_t gain = 0;
    if (x5_spu_serial_mix_on()) {
        uint32_t sum = (uint32_t)m->cd_mix[0] + m->cd_mix[1] +
                       m->cd_mix[2] + m->cd_mix[3];
        gain = sum / 2u;
        uint32_t sl, sr;
        x5_spu_serial_volumes(&sl, &sr);
        uint32_t sv = (sl + sr) / 2u;
        gain = gain * sv / 127u;
        if (gain > 128u) gain = 128u;
    }
    if (!gain) return;
    for (uint32_t i = 0; i < frames; ++i) {
        int32_t s = 0;
        if (m->file_id >= 0) {
            if (m->buf_pos >= m->buf_len) {
                x5_music_refill(m);
                if (!m->buf_len) {
                    if (m->file_samples && m->track >= 0 &&
                        x5_xa_tracks[m->track].loop) {
                        m->sample_pos = 0;
                        m->bias_active = 0;
                        m->pos_bias = 0;
                        m->file_offset = 0;
                        m->buf_pos = m->buf_len = 0;
                        x5_music_refill(m);
                    } else {
                        m->playing = 0;
                    }
                }
            }
            if (m->buf_pos < m->buf_len) s = m->buf[m->buf_pos++];
        }
        int32_t v = (s * (int32_t)gain) >> 7;
        int32_t l = (int32_t)out[2 * i] + v;
        int32_t r = (int32_t)out[2 * i + 1] + v;
        out[2 * i] = (int16_t)(l < -32768 ? -32768 : l > 32767 ? 32767 : l);
        out[2 * i + 1] = (int16_t)(r < -32768 ? -32768 : r > 32767 ? 32767 : r);
        m->sample_pos++;
    }
}

void x5_audio_cd_setloc(uint32_t lba) { (void)lba; }
void x5_audio_cd_setfilter(uint8_t file, uint8_t channel) {
    if (x5_music) {
        x5_music->filter_file = file;
        x5_music->filter_channel = channel;
    }
}
void x5_audio_cd_setmode(uint8_t mode) {
    if (x5_music) x5_music->mode = mode;
}
void x5_audio_cd_pause(void) {
    if (x5_music) x5_music->playing = 0;
}
void x5_audio_cd_mix(const uint8_t vol[4]) {
    if (x5_music && vol)
        for (unsigned i = 0; i < 4; ++i) x5_music->cd_mix[i] = vol[i];
}
int x5_audio_cd_reads(uint32_t lba, uint8_t channel) {
    X5MusicState *m = x5_music;
    if (!m) return 0;
    if (channel > 7 || lba < X5_BGM_LBA || lba >= X5_BGM_LBA + X5_BGM_SECTORS) {
        m->playing = 0;
        return 0;
    }
    uint32_t rel = lba - X5_BGM_LBA;
    for (int i = 0; i < 31; ++i) {
        const X5XaTrack *t = &x5_xa_tracks[i];
        if (t->channel == channel && rel >= t->start && rel < t->end) {
            /* The game's func_80017C94 detects the loop end 8 raw sectors
             * before the end of the track and then issues SeekL + ReadS at
             * the start LBA.  Keep playing the remaining decoded tail and
             * wrap seamlessly at the exact file end, while reporting the
             * position relative to the restart point. */
            if (m->playing && m->track == i && t->loop &&
                m->file_samples > m->sample_pos &&
                m->file_samples - m->sample_pos <= 2016u) {
                m->pos_bias = m->sample_pos;
                m->bias_active = 1;
                return 1;
            }
            x5_music_start_track(i);
            return 1;
        }
    }
    m->playing = 0;
    return 0;
}
int x5_audio_cd_music_active(void) {
    return x5_music && x5_music->playing ? 1 : 0;
}
uint32_t x5_audio_cd_position(void) {
    X5MusicState *m = x5_music;
    if (!m || !m->playing) return 0;
    uint32_t played = m->sample_pos;
    if (m->bias_active) {
        if (played >= m->pos_bias) played -= m->pos_bias;
        else {
            m->bias_active = 0;
            played = 0;
        }
    }
    uint32_t pos = m->start_lba + played / 126u;
    if (pos > m->end_lba) pos = m->end_lba;
    return pos;
}

uint32_t x5_audio_clock_now(void) { return x5_audio_clock; }

/* ------------------------------------------------------------- render ---- */

static void x5_audio_render(int16_t *out, uint32_t frames) {
    if (!out || !frames) return;
    memset(out, 0, frames * 2u * sizeof(int16_t));
    int16_t *p = out;
    uint32_t left = frames;
    while (left) {
        uint32_t n = left > 64u ? 64u : left;
#ifdef X5_AUDIO_HOST_TEST
        /* Host tests drive the PSY-Q clock directly from render pulls. */
        x5_spu_sep_advance(x5_audio_clock);
        x5_audio_clock += n;
#endif
        x5_music_mix(p, n);
        /* With the ARM7 PCM transport active and no fallback SPU voices
         * active, all SFX are mixed by the ARM7 hardware channels. */
        if (x5_spu_has_software_voice())
            x5_spu_render_add(p, n);
        p += n * 2u;
        left -= n;
    }
}

/* --------------------------------------------------------- lifecycle ----- */

static void x5_audio_arena_init(void) {
    if (x5_arena) return;
    x5_arena = (uint8_t *)X5_ARENA_PTR;
    x5_spu_ram = x5_arena + X5_SPU_RAM_OFF;
    x5_music = (X5MusicState *)(void *)(x5_arena + X5_WORK_MEM_OFF);
    memset(x5_music, 0, sizeof(*x5_music));
    x5_music->file_id = -1;
    x5_music->track = -1;
}

void x5_audio_reset(void) {
    x5_audio_arena_init();
    x5_audio_clock = 0;
    x5_music_starts = 0;
    x5_music_reset();
    x5_sfx_reset();
    x5_spu_init(x5_spu_ram, x5_arena + X5_VAB_MEM_OFF,
                x5_arena + X5_SEP_MEM_OFF, X5_VAB_HDR_CAP);
}

void x5_audio_init(void) {
    X5_AUD_DBG("A init pre-irq ");
    x5_audio_enable_irqs();
    X5_AUD_DBG("A init post-irq ");
#ifndef X5_AUDIO_HOST_TEST
#ifndef X5_INTEGRATED
    static int x5_mm_ready;
    if (!x5_mm_ready) {
        mm_ds_system sys;
        memset(&sys, 0, sizeof(sys));
        X5_AUD_DBG("A mmInit pre ");
        mmInit(&sys);
        X5_AUD_DBG("A mmInit post ");
        x5_mm_ready = 1;
    }
#endif
    x5_nr = x5_nitrorom_self();
    {
        static int x5_arm7_ready;
        if (!x5_arm7_ready) {
            X5_AUD_DBG("A mmInit pre ");
            x5_arm7_audio_init();
            X5_AUD_DBG("A mmInit post ");
            x5_arm7_ready = 1;
        }
    }
#endif
    x5_audio_reset();
}

void x5_audio_start(void) {
    x5_stream_start();
}

void x5_audio_stop(void) {
    if (x5_music) x5_music->playing = 0;
    x5_sfx_stop_all();
    x5_stream_stop();
}

void x5_audio_frame_tick(uint32_t frame) {
    (void)frame;
#ifndef X5_AUDIO_HOST_TEST
    /* SEP events and PSY-Q timing run outside the Maxmod stream callback so
     * SFX commands never re-enter mmStreamUpdate(). */
    x5_sfx_tick();
    x5_spu_sep_advance(x5_audio_clock);
    x5_audio_clock += 315u; /* 18900 Hz / 60 fields */
    if (x5_stream_open) mmStreamUpdate();
#endif
}

void x5_audio_stats(X5AudioStats *out) {
    if (!out) return;
    x5_spu_get_stats(out);
    out->music_starts = x5_music_starts;
    out->last_track = x5_music ? x5_music->track : -1;
    out->output_frames = x5_audio_clock;
    out->sfx_loads = x5_sfx_cache_loads();
    out->sfx_active = x5_sfx_active_count();
}

/* --------------------------------------------------- weak audio hooks ---- */
/* Defined weak in x5_services.c; host unit tests override them strongly. */
__attribute__((weak)) void x5_audio_hook_init(void);
__attribute__((weak)) void x5_audio_hook_start(void);
__attribute__((weak)) void x5_audio_hook_stop(void);

static void x5_call_hook_init(void) {
    void (*volatile fn)(void) = x5_audio_hook_init;
    if (fn) fn();
}
static void x5_call_hook_start(void) {
    void (*volatile fn)(void) = x5_audio_hook_start;
    if (fn) fn();
}
static void x5_call_hook_stop(void) {
    void (*volatile fn)(void) = x5_audio_hook_stop;
    if (fn) fn();
}

/* ---------------------------------------------- PSY-Q Ss/Spu services - */

int32_t x5svc_SsInit(void) {
    x5_audio_init();
    x5_call_hook_init();
    return 0;
}
int32_t x5svc_SsStart(void) {
    x5_audio_start();
    x5_call_hook_start();
    return 0;
}
int32_t x5svc_SsEnd(void) {
    x5_audio_stop();
    x5_call_hook_stop();
    return 0;
}
int32_t x5svc_SsQuit(void) {
    x5_audio_stop();
    x5_call_hook_stop();
    return 0;
}

int32_t x5svc_SsVabOpenHeadSticky(uint32_t addr, int32_t vabid,
                                  uint32_t sbaddr) {
    x5_audio_arena_init();
    return x5_spu_vab_open(addr, vabid, sbaddr);
}
int32_t x5svc_SsVabTransBodyPartly(uint32_t addr, uint32_t size,
                                   uint32_t vabid) {
    return x5_spu_vab_trans_body(addr, size, (int32_t)vabid);
}
int32_t x5svc_SsVabTransCompleted(void) { return 1; }
int32_t x5svc_SsVabClose(int32_t vabid) {
    x5_spu_vab_close(vabid);
    return 0;
}

int32_t x5svc_SpuSetTransferMode(int32_t mode) { (void)mode; return 0; }
int32_t x5svc_SpuGetKeyStatus(uint32_t mask) {
    return x5_spu_get_key_status(mask);
}

int32_t x5svc_SsUtGetVagAtr(uint32_t vabid, uint32_t prog, uint32_t tone,
                            uint32_t out) {
    return x5_spu_vagatr((int32_t)vabid, (int32_t)prog, (int32_t)tone, out);
}
int32_t x5svc_SsUtKeyOnV(int32_t voice, int32_t vabid, int32_t prog,
                         int32_t tone, int32_t note, int32_t fine,
                         int32_t vol_l, int32_t vol_r) {
    return x5_spu_key_on_v(voice, vabid, prog, tone, note, fine, vol_l, vol_r);
}
int32_t x5svc_SsUtKeyOffV(int32_t voice) { return x5_spu_key_off_v(voice); }
int32_t x5svc_SsUtSetVVol(int32_t voice, int32_t vol_l, int32_t vol_r) {
    return x5_spu_set_vvol(voice, vol_l, vol_r);
}

int32_t x5svc_SsSetMVol(int32_t vol_l, int32_t vol_r) {
    x5_spu_set_main_vol(vol_l, vol_r);
    x5_sfx_set_main_vol((int)vol_l, (int)vol_r);
    return 0;
}
int32_t x5svc_SsSetSerialAttr(int32_t serial, int32_t attr, int32_t mode) {
    x5_spu_set_serial_attr(serial, attr, mode);
    return 0;
}
int32_t x5svc_SsSetSerialVol(int32_t serial, int32_t vol_l, int32_t vol_r) {
    x5_spu_set_serial_vol(serial, vol_l, vol_r);
    return 0;
}
int32_t x5svc_SsSetMono(void) { x5_spu_set_stereo(0); return 0; }
int32_t x5svc_SsSetStereo(void) { x5_spu_set_stereo(1); return 0; }
int32_t x5svc_SsSetTableSize(int32_t a, int32_t b, int32_t c) {
    (void)a; (void)b; (void)c; return 0;
}
int32_t x5svc_SsSetTickMode(int32_t mode) { (void)mode; return 0; }
int32_t x5svc_SsUtSetReverbType(int32_t type) { (void)type; return 0; }
int32_t x5svc_SsUtSetReverbDepth(int32_t l, int32_t r) {
    (void)l; (void)r; return 0;
}
int32_t x5svc_SsUtReverbOn(void) { return 0; }
int32_t x5svc_SsUtReverbOff(void) { return 0; }

int32_t x5svc_SsSepOpenJ(uint32_t addr, int32_t vabid, int32_t count) {
    return x5_spu_sep_open(addr, vabid, count);
}
int32_t x5svc_SsSepClose(int32_t access) {
    x5_spu_sep_close(access);
    return 0;
}
int32_t x5svc_SsSepSetVol(int32_t access, int32_t seq, int32_t vol_l,
                          int32_t vol_r) {
    x5_spu_sep_set_vol(access, seq, vol_l, vol_r);
    return 0;
}
int32_t x5svc_SsSepPlay(int32_t access, int32_t seq, int32_t mode,
                        int32_t count) {
    x5_spu_sep_play(access, seq, mode, count);
    return 0;
}
int32_t x5svc_SsSepStop(int32_t access, int32_t seq) {
    x5_spu_sep_stop(access, seq);
    return 0;
}
int32_t x5svc_SsSeqPlay(int32_t access, int32_t mode, int32_t count) {
    (void)access; (void)mode; (void)count; return 0;
}
int32_t x5svc_SsSeqStop(int32_t access, int32_t seq) {
    (void)access; (void)seq; return 0;
}
int32_t x5svc_SsIsEos(int32_t access, int32_t seq) {
    return x5_spu_sep_is_eos(access, seq);
}
int32_t x5svc_SsSeqCalledTbyT(void) { return 0; }
