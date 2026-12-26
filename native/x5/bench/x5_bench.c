/* Instrumentacao de desempenho do X5 nativo (bench build apenas). */
#include <nds.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "x5_bench.h"

extern uint32_t x5_frame_count(void);

/* --------------------------------------------------------- acumuladores -- */

uint32_t x5_gb_drawotag_ticks;
uint32_t x5_gb_drawotag_calls;
uint32_t x5_gb_drawotag_max;
uint32_t x5_gb_env_ticks;
uint32_t x5_gb_env_clear_ticks;
uint32_t x5_gb_env_calls;
uint32_t x5_gb_dispenv_ticks;
uint32_t x5_gb_clearimage_ticks;
uint32_t x5_gb_loadimage_ticks;
uint32_t x5_gb_moveimage_ticks;
uint32_t x5_gb_storeimage_ticks;
uint32_t x5_gb_clearotag_ticks;
uint32_t x5_gb_gpuother_ticks;
uint32_t x5_gb_nodes;
uint32_t x5_gb_op_ticks[256];
uint32_t x5_gb_op_count[256];

static uint32_t boot_start;
static uint32_t boot_ticks[8];

static uint32_t cp15_c1;
static uint32_t scfg_clk;
static int timer_ok;
static uint32_t selftest_32, selftest_16, selftest_maxjump;

/* estado de frame */
static uint32_t prev_enter, prev_exit;
static int have_prev;
static int prev_present_valid;
static int bench_frame_mode;
static uint32_t report_iters;
static uint32_t prev_pres_total, prev_pres_cvt, prev_pres_vb;
static uint32_t prev_pres_flush, prev_pres_dma;
static uint32_t pres_t0;
static uint32_t pres_cur[4];

/* CD / preloads */
static uint64_t cdread_ticks, cdread_bytes, cdread_calls;
static uint64_t preload_ticks, preload_bytes, preload_calls;
static uint32_t vsync_zero_calls, vsync_pos_calls, vsync_neg_calls;

typedef struct {
    uint32_t n;
    uint64_t total, total_max;
    uint64_t work, work_max;
    uint64_t pres, pres_max;
    uint64_t cvt, vb, flush, dma;
    uint64_t draw, draw_max;
    uint64_t env, env_max, env_clear;
    uint64_t dispenv, clearimage, loadimage, moveimage, storeimage;
    uint64_t clearotag, gpuother;
    uint64_t rest, rest_max;
    uint64_t calls, nodes;
} Stats;

static Stats win, cum;
static uint64_t win_op_ticks[256], win_op_count[256];
static uint64_t cum_op_ticks[256], cum_op_count[256];

typedef struct {
    uint32_t total, work, pres;
    uint32_t cvt, vb, flush, dma;
    uint32_t draw, env, env_clear, dispenv, clearimage, loadimage, moveimage;
    uint32_t storeimage, clearotag, gpuother, rest;
    uint32_t calls, nodes;
} Sample;

static uint32_t ticks_to_us64(uint64_t t) {
    return (uint32_t)((t * 1000000ULL) / X5B_CLK_HZ);
}

static uint32_t ticks_to_ms(uint32_t t) {
    return (uint32_t)(((uint64_t)t * 1000ULL) / X5B_CLK_HZ);
}

static uint32_t max_u32(uint32_t a, uint32_t b) { return a > b ? a : b; }

/* ------------------------------------------------------------ boot/timers -- */

void x5_bench_early_init(void) {
    X5B_TM0H = 0;
    X5B_TM2H = 0;
    X5B_TM3H = 0;
    X5B_TM0L = 0;
    X5B_TM0H = 0x0081u; /* prescaler 64 + enable */
    X5B_TM2L = 0;
    X5B_TM2H = 0x0080u; /* prescaler 1 + enable */
    X5B_TM3L = 0;
    X5B_TM3H = 0x0084u; /* cascade + enable */
    boot_start = x5_bench_now();
    for (int i = 0; i < 8; i++) boot_ticks[i] = 0;
}

void x5_bench_boot_add(int idx, uint32_t ticks) {
    if (idx >= 0 && idx < 8) boot_ticks[idx] += ticks;
}

void x5_bench_print_env(void) {
    uint32_t v, prev, maxjump = 0;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(v));
    cp15_c1 = v;
    scfg_clk = *(volatile uint16_t *)0x04004004u;

    prev = x5_bench_now();
    for (int i = 0; i < 4096; i++) {
        uint32_t cur = x5_bench_now();
        uint32_t d = cur - prev;
        if (d > maxjump) maxjump = d;
        prev = cur;
    }

    while (REG_VCOUNT != 0) {
    }
    {
        uint32_t t0_32 = x5_bench_now();
        uint32_t t0_16 = X5B_TM0L;
        while (REG_VCOUNT < 192) {
        }
        while (REG_VCOUNT >= 192) {
        }
        uint32_t t1_32 = x5_bench_now();
        uint32_t t1_16 = X5B_TM0L;
        selftest_32 = t1_32 - t0_32;
        selftest_16 = (uint16_t)(t1_16 - t0_16);
    }
    selftest_maxjump = maxjump;
    {
        uint32_t expect = selftest_16 * 64u;
        int32_t delta = (int32_t)selftest_32 - (int32_t)expect;
        if (delta < 0) delta = -delta;
        timer_ok = (maxjump < 20000u && delta < (int32_t)(64u * 40u) &&
                    selftest_32 > 500000u && selftest_32 < 620000u) ? 1 : 0;
    }

    iprintf("\x1b[5;0HX5 BENCH (instrumentado)\n");
    iprintf("clkreg=%04X c1=%08lX\n", (unsigned)scfg_clk,
            (unsigned long)cp15_c1);
    iprintf("tmr32=%lu tmr16x64=%lu\n", (unsigned long)selftest_32,
            (unsigned long)(selftest_16 * 64u));
    iprintf("maxj=%lu ok=%d (ref ~558565)\n", (unsigned long)maxjump, timer_ok);
}

/* --------------------------------------------------------------- helpers -- */

static void put_line(int row0, const char *fmt, ...) {
    char buf[64];
    va_list ap;
    int len;
    va_start(ap, fmt);
    vsnprintf(buf, 40, fmt, ap);
    va_end(ap);
    len = (int)strlen(buf);
    if (len > 32) len = 32;
    while (len < 32) buf[len++] = ' ';
    buf[32] = 0;
    iprintf("\x1b[%d;0H%s", row0, buf);
}

static void reset_work(void) {
    x5_gb_drawotag_ticks = 0;
    x5_gb_drawotag_calls = 0;
    x5_gb_drawotag_max = 0;
    x5_gb_env_ticks = 0;
    x5_gb_env_clear_ticks = 0;
    x5_gb_env_calls = 0;
    x5_gb_dispenv_ticks = 0;
    x5_gb_clearimage_ticks = 0;
    x5_gb_loadimage_ticks = 0;
    x5_gb_moveimage_ticks = 0;
    x5_gb_storeimage_ticks = 0;
    x5_gb_clearotag_ticks = 0;
    x5_gb_gpuother_ticks = 0;
    x5_gb_nodes = 0;
    for (int i = 0; i < 256; i++) {
        x5_gb_op_ticks[i] = 0;
        x5_gb_op_count[i] = 0;
    }
}

static void win_reset(void) {
    memset(&win, 0, sizeof win);
    memset(win_op_ticks, 0, sizeof win_op_ticks);
    memset(win_op_count, 0, sizeof win_op_count);
}

static void add_stats(Stats *s, const Sample *sm) {
    s->n++;
    s->total += sm->total;
    s->total_max = max_u32((uint32_t)s->total_max, sm->total);
    s->work += sm->work;
    s->work_max = max_u32((uint32_t)s->work_max, sm->work);
    s->pres += sm->pres;
    s->pres_max = max_u32((uint32_t)s->pres_max, sm->pres);
    s->cvt += sm->cvt;
    s->vb += sm->vb;
    s->flush += sm->flush;
    s->dma += sm->dma;
    s->draw += sm->draw;
    s->draw_max = max_u32((uint32_t)s->draw_max, sm->draw);
    s->env += sm->env;
    s->env_max = max_u32((uint32_t)s->env_max, sm->env);
    s->env_clear += sm->env_clear;
    s->dispenv += sm->dispenv;
    s->clearimage += sm->clearimage;
    s->loadimage += sm->loadimage;
    s->moveimage += sm->moveimage;
    s->storeimage += sm->storeimage;
    s->clearotag += sm->clearotag;
    s->gpuother += sm->gpuother;
    s->rest += sm->rest;
    s->rest_max = max_u32((uint32_t)s->rest_max, sm->rest);
    s->calls += sm->calls;
    s->nodes += sm->nodes;
}

/* ------------------------------------------------------------ frame hooks -- */

void x5_bench_count_vsync(int32_t mode) {
    if (mode < 0) vsync_neg_calls++;
    else if (mode == 0) vsync_zero_calls++;
    else vsync_pos_calls++;
}

void x5_bench_frame_enter(int32_t mode) {
    bench_frame_mode = mode;
    if (mode != 0) return;
    uint32_t now = x5_bench_now();
    uint32_t next_frame = x5_frame_count() + 1u;

    if (have_prev && prev_present_valid &&
        next_frame >= X5_BENCH_MEASURE_FROM) {
        Sample sm;
        uint64_t draw = x5_gb_drawotag_ticks;
        uint64_t env = (uint64_t)x5_gb_env_ticks + x5_gb_dispenv_ticks;
        uint64_t gpu = draw + env + x5_gb_clearimage_ticks +
                       x5_gb_loadimage_ticks + x5_gb_moveimage_ticks +
                       x5_gb_storeimage_ticks + x5_gb_clearotag_ticks +
                       x5_gb_gpuother_ticks;
        uint32_t total = now - prev_enter;
        uint64_t rest = (uint64_t)total - prev_pres_total - gpu;

        sm.total = total;
        sm.work = now - prev_exit;
        sm.pres = prev_pres_total;
        sm.cvt = prev_pres_cvt;
        sm.vb = prev_pres_vb;
        sm.flush = prev_pres_flush;
        sm.dma = prev_pres_dma;
        sm.draw = (uint32_t)draw;
        sm.env = (uint32_t)env;
        sm.env_clear = x5_gb_env_clear_ticks;
        sm.dispenv = x5_gb_dispenv_ticks;
        sm.clearimage = x5_gb_clearimage_ticks;
        sm.loadimage = x5_gb_loadimage_ticks;
        sm.moveimage = x5_gb_moveimage_ticks;
        sm.storeimage = x5_gb_storeimage_ticks;
        sm.clearotag = x5_gb_clearotag_ticks;
        sm.gpuother = x5_gb_gpuother_ticks;
        sm.rest = (uint32_t)rest;
        sm.calls = x5_gb_drawotag_calls;
        sm.nodes = x5_gb_nodes;

        add_stats(&win, &sm);
        add_stats(&cum, &sm);
        for (int i = 0; i < 256; i++) {
            win_op_ticks[i] += x5_gb_op_ticks[i];
            win_op_count[i] += x5_gb_op_count[i];
            cum_op_ticks[i] += x5_gb_op_ticks[i];
            cum_op_count[i] += x5_gb_op_count[i];
        }
    }

    reset_work();
    prev_enter = now;
    have_prev = 1;
    prev_present_valid = 0;
}

static uint64_t class_sum(const uint64_t *ops, int kind) {
    uint64_t s = 0;
    for (int i = 0; i < 256; i++) {
        int match = 0;
        switch (kind) {
        case 0: match = (i >= 0x20 && i < 0x40); break; /* poligonos */
        case 1: match = (i >= 0x60 && i < 0x80); break; /* sprites */
        case 2: match = (i >= 0x40 && i < 0x60); break; /* linhas */
        case 3: match = (i == 0x02); break;             /* ClearImage OT */
        case 4: match = (i == 0xA0); break;             /* LoadImage OT */
        default: break;
        }
        if (match) s += ops[i];
    }
    return s;
}

static uint32_t per_frame_us(uint64_t ticks, uint32_t n) {
    if (!n) return 0;
    return (uint32_t)(((ticks * 1000000ULL) / X5B_CLK_HZ) / n);
}

static uint32_t clamp9999(uint32_t v) { return v > 9999u ? 9999u : v; }
static uint32_t clamp99999(uint32_t v) { return v > 99999u ? 99999u : v; }

static void report(uint32_t frame) {
    uint32_t n = win.n, cn = cum.n;
    uint32_t a, b, c, d;

    put_line(0, "X5B f=%lu t=%d v0=%lu vp=%lu", (unsigned long)frame,
             timer_ok, (unsigned long)vsync_zero_calls,
             (unsigned long)vsync_pos_calls);

    /* janela */
    put_line(3, "-- JANELA ~30 FRAMES (us) --");
    put_line(4, "T %5lu/%6lu D %5lu/%6lu",
             ticks_to_us64(win.total / (n ? n : 1)),
             ticks_to_us64(win.total_max),
             ticks_to_us64(win.draw / (n ? n : 1)),
             ticks_to_us64(win.draw_max));
    put_line(5, "E %4lu/%4lu P %5lu/%5lu",
             clamp9999(ticks_to_us64(win.env / (n ? n : 1))),
             clamp9999(ticks_to_us64(win.env_max)),
             ticks_to_us64(win.pres / (n ? n : 1)),
             clamp99999(ticks_to_us64(win.pres_max)));
    put_line(6, "C=%4lu V=%5lu F=%4lu D=%4lu",
             clamp9999(ticks_to_us64(win.cvt / (n ? n : 1))),
             ticks_to_us64(win.vb / (n ? n : 1)),
             clamp9999(ticks_to_us64(win.flush / (n ? n : 1))),
             clamp9999(ticks_to_us64(win.dma / (n ? n : 1))));
    put_line(7, "R %4lu/%4lu EC %4lu",
             clamp9999(ticks_to_us64(win.rest / (n ? n : 1))),
             clamp9999(ticks_to_us64(win.rest_max)),
             clamp9999(ticks_to_us64(win.env_clear / (n ? n : 1))));
    put_line(8, "POL %5lu SPR %5lu CLR %4lu",
             clamp99999(per_frame_us(class_sum(win_op_ticks, 0), n)),
             clamp99999(per_frame_us(class_sum(win_op_ticks, 1), n)),
             clamp9999(per_frame_us(class_sum(win_op_ticks, 3), n)));
    put_line(9, "N=%4lu C=%2lu LD=%4lu MV=%4lu",
             clamp9999(n ? (uint32_t)(win.nodes / n) : 0),
             clamp9999(n ? (uint32_t)(win.calls / n) : 0),
             clamp9999(per_frame_us(win.loadimage, n)),
             clamp9999(per_frame_us(win.moveimage, n)));

    /* acumulado */
    put_line(10, "-- ACUM f>=%u n=%4lu --", X5_BENCH_MEASURE_FROM,
             (unsigned long)cn);
    put_line(11, "T %5lu/%6lu D %5lu/%6lu",
             ticks_to_us64(cum.total / (cn ? cn : 1)),
             ticks_to_us64(cum.total_max),
             ticks_to_us64(cum.draw / (cn ? cn : 1)),
             ticks_to_us64(cum.draw_max));
    put_line(12, "E %4lu/%4lu P %5lu/%5lu",
             clamp9999(ticks_to_us64(cum.env / (cn ? cn : 1))),
             clamp9999(ticks_to_us64(cum.env_max)),
             ticks_to_us64(cum.pres / (cn ? cn : 1)),
             clamp99999(ticks_to_us64(cum.pres_max)));
    put_line(13, "C=%4lu V=%5lu F=%4lu D=%4lu",
             clamp9999(ticks_to_us64(cum.cvt / (cn ? cn : 1))),
             ticks_to_us64(cum.vb / (cn ? cn : 1)),
             clamp9999(ticks_to_us64(cum.flush / (cn ? cn : 1))),
             clamp9999(ticks_to_us64(cum.dma / (cn ? cn : 1))));
    put_line(14, "R %4lu/%4lu EC %4lu",
             clamp9999(ticks_to_us64(cum.rest / (cn ? cn : 1))),
             clamp9999(ticks_to_us64(cum.rest_max)),
             clamp9999(ticks_to_us64(cum.env_clear / (cn ? cn : 1))));
    put_line(15, "POL %5lu SPR %5lu CLR %4lu",
             clamp99999(per_frame_us(class_sum(cum_op_ticks, 0), cn)),
             clamp99999(per_frame_us(class_sum(cum_op_ticks, 1), cn)),
             clamp9999(per_frame_us(class_sum(cum_op_ticks, 3), cn)));
    put_line(16, "CD=%lums/%lu PL=%lums/%lu A=0",
             (unsigned long)((cdread_ticks * 1000ULL) / X5B_CLK_HZ),
             (unsigned long)cdread_calls,
             (unsigned long)((preload_ticks * 1000ULL) / X5B_CLK_HZ),
             (unsigned long)preload_calls);

    /* opcodes fixos: janela e acumulado (us/frame e contagem) */
    {
        static const uint8_t ops[6] = { 0x7D, 0x2D, 0x3A, 0x62, 0x65, 0x28 };
        put_line(17, "-- OPCODES JANELA (us/f cnt) --");
        for (int line = 0; line < 3; line++) {
            int i0 = ops[line * 2], i1 = ops[line * 2 + 1];
            uint32_t u0 = n ? (uint32_t)(((win_op_ticks[i0] * 1000000ULL) / X5B_CLK_HZ) / n) : 0;
            uint32_t u1 = n ? (uint32_t)(((win_op_ticks[i1] * 1000000ULL) / X5B_CLK_HZ) / n) : 0;
            uint32_t c0 = (uint32_t)(win_op_count[i0] > 9999999u ? 9999999u : win_op_count[i0]);
            uint32_t c1 = (uint32_t)(win_op_count[i1] > 9999999u ? 9999999u : win_op_count[i1]);
            if (u0 > 9999u) u0 = 9999u;
            if (u1 > 9999u) u1 = 9999u;
            put_line(18 + line, "%02X %4lu %7lu %02X %4lu %7lu",
                     i0, (unsigned long)u0, (unsigned long)c0,
                     i1, (unsigned long)u1, (unsigned long)c1);
        }
        put_line(21, "-- OPCODES ACUM (us/f cnt) --");
        {
            int i0 = 0x7D, i1 = 0x2D;
            uint32_t u0 = cn ? (uint32_t)(((cum_op_ticks[i0] * 1000000ULL) / X5B_CLK_HZ) / cn) : 0;
            uint32_t u1 = cn ? (uint32_t)(((cum_op_ticks[i1] * 1000000ULL) / X5B_CLK_HZ) / cn) : 0;
            uint32_t c0 = (uint32_t)(cum_op_count[i0] > 9999999u ? 9999999u : cum_op_count[i0]);
            uint32_t c1 = (uint32_t)(cum_op_count[i1] > 9999999u ? 9999999u : cum_op_count[i1]);
            put_line(22, "%02X %4lu %7lu %02X %4lu %7lu",
                     i0, (unsigned long)u0, (unsigned long)c0,
                     i1, (unsigned long)u1, (unsigned long)c1);
            i0 = 0x3A; i1 = 0x62;
            u0 = cn ? (uint32_t)(((cum_op_ticks[i0] * 1000000ULL) / X5B_CLK_HZ) / cn) : 0;
            u1 = cn ? (uint32_t)(((cum_op_ticks[i1] * 1000000ULL) / X5B_CLK_HZ) / cn) : 0;
            c0 = (uint32_t)(cum_op_count[i0] > 9999999u ? 9999999u : cum_op_count[i0]);
            c1 = (uint32_t)(cum_op_count[i1] > 9999999u ? 9999999u : cum_op_count[i1]);
            put_line(23, "%02X %4lu %7lu %02X %4lu %7lu",
                     i0, (unsigned long)u0, (unsigned long)c0,
                     i1, (unsigned long)u1, (unsigned long)c1);
        }
    }
    (void)a; (void)b; (void)c; (void)d;
}

void x5_bench_frame_exit(void) {
    if (bench_frame_mode != 0) return;
    uint32_t now = x5_bench_now();
    uint32_t f = x5_frame_count();
    prev_exit = now;
    if (f >= X5_BENCH_MEASURE_FROM && win.n > 0u) {
        report_iters++;
        if (report_iters >= X5_BENCH_REPORT_EVERY) {
            report(f);
            /* Exclui o custo da impressao do console do proximo intervalo. */
            {
                uint32_t after = x5_bench_now();
                prev_enter = after;
                prev_exit = after;
                prev_present_valid = 0;
                reset_work();
                win_reset();
                report_iters = 0;
            }
        }
    }
}

int x5_bench_skip_draw(void) {
    return x5_frame_count() < X5_BENCH_SKIP_UNTIL;
}

int x5_bench_skip_present(uint32_t frame) {
    return frame < X5_BENCH_SKIP_UNTIL;
}

void x5_bench_boot_report(void) {
    uint32_t total = x5_bench_now() - boot_start;
    put_line(1, "BT tot=%lums ld=%lums zr=%lums",
             (unsigned long)ticks_to_ms(total),
             (unsigned long)ticks_to_ms(boot_ticks[2]),
             (unsigned long)ticks_to_ms(boot_ticks[3]));
    put_line(2, " nit=%lu bind=%lu init=%lu clk=%lu",
             (unsigned long)ticks_to_ms(boot_ticks[1]),
             (unsigned long)ticks_to_ms(boot_ticks[4]),
             (unsigned long)ticks_to_ms(boot_ticks[5]),
             (unsigned long)ticks_to_ms(boot_ticks[0]));
}

/* ----------------------------------------------------------------- present -- */

void x5_bench_pres_enter(void) {
    pres_t0 = x5_bench_now();
    pres_cur[0] = pres_cur[1] = pres_cur[2] = pres_cur[3] = 0;
}

void x5_bench_pres_add(int part, uint32_t ticks) {
    if ((unsigned)part < 4u) pres_cur[part] += ticks;
}

void x5_bench_pres_exit(void) {
    uint32_t now = x5_bench_now();
    prev_pres_total = now - pres_t0;
    prev_pres_cvt = pres_cur[0];
    prev_pres_vb = pres_cur[1];
    prev_pres_flush = pres_cur[2];
    prev_pres_dma = pres_cur[3];
    prev_present_valid = 1;
}

/* ----------------------------------------------------------- servicos GPU -- */

void x5_bench_add_drawotag(uint32_t ticks) {
    x5_gb_drawotag_ticks += ticks;
    x5_gb_drawotag_calls++;
    if (ticks > x5_gb_drawotag_max) x5_gb_drawotag_max = ticks;
}

void x5_bench_add_env(uint32_t ticks) {
    x5_gb_env_ticks += ticks;
    x5_gb_env_calls++;
}

void x5_bench_add_env_clear(uint32_t ticks) {
    x5_gb_env_clear_ticks += ticks;
}

void x5_bench_add_dispenv(uint32_t ticks) { x5_gb_dispenv_ticks += ticks; }
void x5_bench_add_clearimage(uint32_t ticks) { x5_gb_clearimage_ticks += ticks; }
void x5_bench_add_loadimage(uint32_t ticks) { x5_gb_loadimage_ticks += ticks; }
void x5_bench_add_moveimage(uint32_t ticks) { x5_gb_moveimage_ticks += ticks; }
void x5_bench_add_storeimage(uint32_t ticks) { x5_gb_storeimage_ticks += ticks; }
void x5_bench_add_clearotag(uint32_t ticks) { x5_gb_clearotag_ticks += ticks; }
void x5_bench_add_gpuother(uint32_t ticks) { x5_gb_gpuother_ticks += ticks; }

void x5_bench_add_cdread(uint32_t ticks, uint32_t bytes) {
    cdread_ticks += ticks;
    cdread_bytes += bytes;
    cdread_calls++;
}

void x5_bench_add_preload(uint32_t ticks, uint32_t bytes) {
    preload_ticks += ticks;
    preload_bytes += bytes;
    preload_calls++;
}
