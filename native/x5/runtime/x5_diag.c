#include "x5_diag.h"
#include <stdio.h>
#include <string.h>

#ifdef X5_DIAG
#include <nds.h>
#include <calico/system/tick.h>
#include "memory_map.h"
#include "x5_layout.h"
#include "x5_psx.h"

extern volatile uint8_t g_playthrough_state[];
extern volatile uint8_t D_800D1F28[];
extern uint32_t x5_frame_count(void);
void x5_audio_stats(X5AudioStats *out);
void x5_3d_get_stats(X5Gpu3dStats *out);
uint32_t x5_audio_cd_music_active(void);
uint32_t x5_audio_cd_position(void);
void x5_overlay_info(int32_t *last_idx, uint32_t *last_dest,
                     uint32_t *loads);
#endif

static void put_row(char *dst, const char *src) {
    size_t n = strlen(src);
    if (n > X5_DIAG_COLS) n = X5_DIAG_COLS;
    memset(dst, ' ', X5_DIAG_COLS);
    memcpy(dst, src, n);
    dst[X5_DIAG_COLS] = '\0';
}

void x5_diag_compose(const X5DiagSnapshot *s,
                     char rows[X5_DIAG_ROWS][X5_DIAG_LINE]) {
    char line[96];
    unsigned i;
    if (!s) return;
    for (i = 0; i < X5_DIAG_ROWS; i++) {
        rows[i][0] = '\0';
        memset(rows[i], ' ', X5_DIAG_COLS);
        rows[i][X5_DIAG_COLS] = '\0';
    }

    put_row(rows[0], "== MMX5 DSi  DIAGNOSTICO ==");

    snprintf(line, sizeof line, "FPS %3lu.%1lu   FRAMES %7lu",
             (unsigned long)(s->fps_x10 / 10u),
             (unsigned long)(s->fps_x10 % 10u),
             (unsigned long)s->frame);
    put_row(rows[1], line);

    snprintf(line, sizeof line, "MS %3lu.%1lu MAX %3lu.%1lu P%6lu",
             (unsigned long)(s->frame_ms_x10 / 10u),
             (unsigned long)(s->frame_ms_x10 % 10u),
             (unsigned long)(s->max_ms_x10 / 10u),
             (unsigned long)(s->max_ms_x10 % 10u),
             (unsigned long)s->present_frames);
    put_row(rows[2], line);

    snprintf(line, sizeof line, "EST %lu/%lu/%lu/%lu  C/D %02lu/%02lu",
             (unsigned long)s->state[0], (unsigned long)s->state[1],
             (unsigned long)s->state[2], (unsigned long)s->state[3],
             (unsigned long)(s->scene_c & 0xFFu),
             (unsigned long)(s->scene_d & 0xFFu));
    put_row(rows[3], line);

    put_row(rows[4], "--- GPU 3D ---------------");

    snprintf(line, sizeof line, "QUADS %6lu  FB %6lu",
             (unsigned long)s->gpu.quads,
             (unsigned long)s->gpu.fallback_frames);
    put_row(rows[5], line);

    snprintf(line, sizeof line, "UPLOAD %5lu  %6luKB",
             (unsigned long)s->gpu.upload_runs,
             (unsigned long)(s->gpu.upload_bytes / 1024u));
    put_row(rows[6], line);

    snprintf(line, sizeof line, "WAIT %5lu  LATE %5lu",
             (unsigned long)s->gpu.upload_waits,
             (unsigned long)s->gpu.upload_late);
    put_row(rows[7], line);

    snprintf(line, sizeof line, "CACHE H%6lu  M%6lu",
             (unsigned long)s->gpu.cache_hits,
             (unsigned long)s->gpu.cache_misses);
    put_row(rows[8], line);

    put_row(rows[9], "--- AUDIO ----------------");

    snprintf(line, sizeof line, "MUS %s  TR %3ld  UND%4lu",
             s->music_active ? "ON " : "OFF",
             (long)s->audio.last_track,
             (unsigned long)s->audio.music_underruns);
    put_row(rows[10], line);

    snprintf(line, sizeof line, "POS %6lu  START %5lu",
             (unsigned long)s->music_pos,
             (unsigned long)s->audio.music_starts);
    put_row(rows[11], line);

    snprintf(line, sizeof line, "VAB %4lu KEY %4lu SEP%4lu",
             (unsigned long)s->audio.vab_opens,
             (unsigned long)s->audio.key_ons,
             (unsigned long)s->audio.sep_plays);
    put_row(rows[12], line);

    snprintf(line, sizeof line, "SPU %2lu SFX %2lu LOAD%6lu",
             (unsigned long)s->audio.active_voices,
             (unsigned long)s->audio.sfx_active,
             (unsigned long)s->audio.sfx_loads);
    put_row(rows[13], line);

    put_row(rows[14], "--- MEMORIA --------------");

    put_row(rows[15], "RAM 16MB   VRAM 1024x512");

    snprintf(line, sizeof line, "BSS %08lX + %3luKB",
             (unsigned long)s->bss_start,
             (unsigned long)((s->bss_size + 1023u) / 1024u));
    put_row(rows[16], line);

    if (s->overlay >= 0) {
        snprintf(line, sizeof line, "OVL %02ld %08lX LD%4lu",
                 (long)s->overlay, (unsigned long)s->overlay_dest,
                 (unsigned long)s->overlay_loads);
    } else {
        snprintf(line, sizeof line, "OVL -- -------- LD%4lu",
                 (unsigned long)s->overlay_loads);
    }
    put_row(rows[17], line);

    put_row(rows[18], "--- CRASH ---------------");
    put_row(rows[19], "NENHUMA EXCECAO");
    put_row(rows[20], "PAD/HUD 3D+2D  DSi HLE");
    put_row(rows[21], "");
    put_row(rows[22], "");
    put_row(rows[23], "");
}

unsigned x5_diag_diff(const char cur[X5_DIAG_ROWS][X5_DIAG_LINE],
                      const char prev[X5_DIAG_ROWS][X5_DIAG_LINE],
                      unsigned char changed[X5_DIAG_ROWS]) {
    unsigned n = 0;
    unsigned i;
    for (i = 0; i < X5_DIAG_ROWS; i++) {
        unsigned char c = (unsigned char)(memcmp(cur[i], prev[i],
                                                 X5_DIAG_LINE) != 0);
        changed[i] = c;
        n += c;
    }
    return n;
}

#ifdef X5_DIAG
static uint64_t last_tick;
static uint64_t window_start;
static uint64_t window_max;
static uint32_t window_frames;
static uint32_t total_present;
static int have_last;
static unsigned char shown_valid;
static char shown[X5_DIAG_ROWS][X5_DIAG_LINE];

static uint32_t ticks_to_ms_x10(uint64_t ticks) {
    uint64_t v = ticks * 10000u / (uint64_t)TICK_FREQ;
    if (v > 0xFFFFFFFFu) v = 0xFFFFFFFFu;
    return (uint32_t)v;
}

void x5_diag_reset(void) {
    iprintf("\x1b[2J\x1b[0;0H");
    last_tick = 0;
    window_start = 0;
    window_max = 0;
    window_frames = 0;
    total_present = 0;
    have_last = 0;
    shown_valid = 0;
    memset(shown, 0, sizeof shown);
}

static void collect_snapshot(X5DiagSnapshot *s) {
    int32_t ovl = -1;
    uint32_t dest = 0, loads = 0;
    memset(s, 0, sizeof *s);
    s->frame = x5_frame_count();
    s->present_frames = total_present;
    x5_3d_get_stats(&s->gpu);
    x5_audio_stats(&s->audio);
    s->music_active = x5_audio_cd_music_active();
    s->music_pos = x5_audio_cd_position();
    s->state[0] = g_playthrough_state[0];
    s->state[1] = g_playthrough_state[1];
    s->state[2] = g_playthrough_state[2];
    s->state[3] = g_playthrough_state[3];
    s->scene_c = g_playthrough_state[0x0C];
    s->scene_d = g_playthrough_state[0x0D];
    s->bss_start = X5_MAIN_BSS_START;
    s->bss_size = X5_MAIN_BSS_SIZE;
    x5_overlay_info(&ovl, &dest, &loads);
    s->overlay = ovl;
    s->overlay_dest = dest;
    s->overlay_loads = loads;
}

static void flush_rows(const char rows[X5_DIAG_ROWS][X5_DIAG_LINE]) {
    unsigned char changed[X5_DIAG_ROWS];
    unsigned i;
    if (!shown_valid) {
        for (i = 0; i < X5_DIAG_ROWS; i++) changed[i] = 1;
    } else {
        x5_diag_diff(rows, shown, changed);
    }
    for (i = 0; i < X5_DIAG_ROWS; i++) {
        if (!changed[i]) continue;
        iprintf("\x1b[%u;0H%s", i, rows[i]);
        memcpy(shown[i], rows[i], X5_DIAG_LINE);
    }
    shown_valid = 1;
}

void x5_diag_on_present(uint32_t frame, int32_t mode) {
    uint64_t now;
    uint64_t delta;
    if (mode != 0) return;
    (void)frame;
    now = tickGetCount();
    total_present++;
    if (!have_last) {
        have_last = 1;
        last_tick = now;
        window_start = now;
        window_max = 0;
        window_frames = 0;
        return;
    }
    delta = now - last_tick;
    last_tick = now;
    window_frames++;
    if (delta > window_max) window_max = delta;
    if (window_frames < 15u) return;

    {
        X5DiagSnapshot snap;
        char rows[X5_DIAG_ROWS][X5_DIAG_LINE];
        uint64_t elapsed = now - window_start;
        uint32_t fps_x10 = 0;
        if (elapsed) {
            uint64_t v = (uint64_t)window_frames * 10u * (uint64_t)TICK_FREQ;
            v /= elapsed;
            if (v > 0xFFFFFFFFu) v = 0xFFFFFFFFu;
            fps_x10 = (uint32_t)v;
        }
        collect_snapshot(&snap);
        snap.fps_x10 = fps_x10;
        snap.frame_ms_x10 = window_frames
            ? ticks_to_ms_x10(elapsed / window_frames) : 0;
        snap.max_ms_x10 = ticks_to_ms_x10(window_max);
        x5_diag_compose(&snap, rows);
        flush_rows(rows);
        window_start = now;
        window_frames = 0;
        window_max = 0;
    }
}

void x5_diag_crash(const void *exc_ctx, unsigned flags) {
    const ExcptContext *ctx = (const ExcptContext *)exc_ctx;
    unsigned i;
    have_last = 0;
    shown_valid = 0;
    iprintf("\x1b[2J\x1b[0;0H");
    iprintf("== MMX5 DSi  EXCECAO %03x ==\n", flags);
    if (!ctx) {
        iprintf("contexto ausente\n");
        return;
    }
    iprintf("PC %08lx LR %08lx\n", (unsigned long)ctx->r[15],
            (unsigned long)ctx->r[14]);
    iprintf("SP %08lx CPSR %08lx\n", (unsigned long)ctx->r[13],
            (unsigned long)ctx->cpsr);
    for (i = 0; i < 12; i += 2) {
        iprintf("R%02u %08lx R%02u %08lx\n", i,
                (unsigned long)ctx->r[i], i + 1,
                (unsigned long)ctx->r[i + 1]);
    }
    iprintf("R12 %08lx F %06lu\n", (unsigned long)ctx->r[12],
            (unsigned long)x5_frame_count());
    iprintf("EST %u/%u/%u/%u C/D %02u/%02u\n",
            g_playthrough_state[0], g_playthrough_state[1],
            g_playthrough_state[2], g_playthrough_state[3],
            g_playthrough_state[0x0C], g_playthrough_state[0x0D]);
    {
        int32_t ovl = -1;
        uint32_t dest = 0, loads = 0;
        x5_overlay_info(&ovl, &dest, &loads);
        iprintf("T %u,%u P %u,%u OVL %d\n",
                D_800D1F28[0], D_800D1F28[1],
                D_800D1F28[2], D_800D1F28[3], (int)ovl);
    }
    {
        uint32_t spv = (uint32_t)ctx->r[13];
        if (spv >= 0x02000000u && spv < 0x03000000u) {
            const volatile uint32_t *st =
                (const volatile uint32_t *)(uintptr_t)spv;
            iprintf("STK %08lx %08lx %08lx %08lx\n",
                    (unsigned long)st[0], (unsigned long)st[1],
                    (unsigned long)st[2], (unsigned long)st[3]);
            iprintf("STK %08lx %08lx %08lx %08lx\n",
                    (unsigned long)st[4], (unsigned long)st[5],
                    (unsigned long)st[6], (unsigned long)st[7]);
        }
    }
    iprintf("Travado. Desligue o console.\n");
}
#endif
