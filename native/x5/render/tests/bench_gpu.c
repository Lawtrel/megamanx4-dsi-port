/* Host synthetic microbenchmark for native/x5/render/x5_gpu.c.
 *
 * Times representative X5 GPU workloads (OT walk, raw 4bpp 16x16 sprites,
 * 0x2D raw textured quads, 0x65 variable sprites, 0x62 semi rects, 0x3A
 * gouraud quads, background clear) using only the public x5svc_* API.
 * This is not a correctness test; run_host_tests.sh is the bit-exact oracle.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#include "x5_gpu.h"

#define VRAM_W X5_VRAM_W
#define VRAM_H X5_VRAM_H
#define NPIX ((int)(VRAM_W * VRAM_H))

/* Platform hooks (unused by x5svc_* here). */
void x5_platform_video_init(void) {}
void x5_platform_present(const uint16_t *v, int x, int y, int w, int h, int on) {
    (void)v; (void)x; (void)y; (void)w; (void)h; (void)on;
}

extern uint16_t *x5_test_vram(void);
#ifdef X5_BENCH_BASE
/* Baseline renderer (pre-tile-cache) has no cache counters. */
static uint32_t x5_test_tc_hits, x5_test_tc_misses, x5_test_tc_inval;
#else
extern uint32_t x5_test_tc_hits, x5_test_tc_misses, x5_test_tc_inval;
#endif

#define OT_AREA_BASE  0x02100000u
#define PKT_AREA_BASE 0x02200000u
#define PKT_AREA_END  0x02800000u
#define MAX_NODES 4096

static uintptr_t pkt_next;
static uintptr_t node_addr[MAX_NODES];
static int node_len[MAX_NODES];
static int node_count;

static void ot_begin(void) {
    pkt_next = PKT_AREA_BASE;
    node_count = 0;
}

static void ot_node(const uint32_t *words, int len) {
    uintptr_t p = (pkt_next + 7) & ~(uintptr_t)7;
    uint32_t *w = (uint32_t *)(p + 4);
    if (node_count >= MAX_NODES || p + 4 + (uintptr_t)len * 4 >= PKT_AREA_END) {
        fprintf(stderr, "OT arena overflow\n");
        exit(2);
    }
    for (int i = 0; i < len; i++) w[i] = words[i];
    pkt_next = p + 4 + (uintptr_t)len * 4;
    node_addr[node_count] = p;
    node_len[node_count] = len;
    node_count++;
}
static void ot_cmd1(uint32_t a) { ot_node(&a, 1); }
static void ot_cmd2(uint32_t a, uint32_t b) { uint32_t w[2] = {a, b}; ot_node(w, 2); }
static void ot_cmd4(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    uint32_t w[4] = {a, b, c, d};
    ot_node(w, 4);
}
static const void *ot_end(void) {
    if (!node_count) {
        uint32_t *term = (uint32_t *)PKT_AREA_BASE;
        *term = 0x00FFFFFFu;
        return term;
    }
    for (int i = 0; i < node_count; i++) {
        uintptr_t next = (i + 1 < node_count) ? node_addr[i + 1] : 0xFFFFFFu;
        *(uint32_t *)node_addr[i] =
            ((uint32_t)node_len[i] << 24) | ((uint32_t)next & 0xFFFFFFu);
    }
    return (const void *)node_addr[0];
}

static uint32_t rng_state = 0x12345678u;
static uint32_t rnd(void) {
    uint32_t x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    rng_state = x;
    return x;
}
static uint32_t enc_xy(int x, int y) {
    return ((uint32_t)(x & 0x7FF)) | ((uint32_t)(y & 0x7FF) << 16);
}

static void put_ot(const void *ot) {
    x5svc_DrawOTag(ot);
}

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static void init_vram(void) {
    uint16_t *v = x5_test_vram();
    x5svc_ResetGraph(0);
    for (int i = 0; i < NPIX; i++) {
        uint32_t r = rnd();
        uint16_t val = (uint16_t)(r & 0xFFFF);
        if ((r & 7) == 0) val = 0; /* 12.5% transparent */
        v[i] = val;
    }
    /* CLUT rows 480..511 random colors (16 entries at x=0 for 4bpp). */
    for (int y = 480; y < 512; y++) {
        for (int x = 0; x < 256; x++) {
            uint16_t c = (uint16_t)(rnd() & 0x7FFF);
            if ((rnd() & 7) == 0) c = 0;
            v[y * VRAM_W + x] = c;
        }
    }
    /* Row 485: fully opaque palette for the opaque-blit benchmark. */
    for (int x = 0; x < 256; x++)
        v[485 * VRAM_W + x] = (uint16_t)((rnd() & 0x7FFF) | 1u);
}

static double bench(const char *name, const void *ot, int iters) {
    double t0, t1;
    uint32_t h0 = x5_test_tc_hits, m0 = x5_test_tc_misses, i0 = x5_test_tc_inval;
    put_ot(ot); /* warm cache */
    h0 = x5_test_tc_hits; m0 = x5_test_tc_misses; i0 = x5_test_tc_inval;
    t0 = now_ms();
    for (int i = 0; i < iters; i++) put_ot(ot);
    t1 = now_ms();
    double us = (t1 - t0) * 1000.0 / (double)iters;
    printf("  %-28s %9.2f us/frame  hit=%.1f miss=%.1f inval=%.2f\n", name, us,
           (double)(x5_test_tc_hits - h0) / iters,
           (double)(x5_test_tc_misses - m0) / iters,
           (double)(x5_test_tc_inval - i0) / iters);
    return us;
}

int main(int argc, char **argv) {
    int iters = argc > 1 ? atoi(argv[1]) : 2000;
    void *mem = mmap((void *)0x02000000u, 0x01000000u, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (mem == MAP_FAILED || mem != (void *)0x02000000u) {
        perror("mmap 0x02000000");
        return 2;
    }
    memset(mem, 0, 0x01000000u);
    init_vram();

    printf("x5_gpu host microbenchmark (iters=%d)\n", iters);

    /* 0: OT walk with empty nodes (len 0) + tail primitive. */
    {
        ot_begin();
        for (int i = 0; i < 900; i++) ot_cmd1(0x00000000u);
        uint32_t w[4] = {0xE100001Eu, 0, 0, 0};
        ot_node(w, 1);
        uint32_t s[3] = {0x7D000000u, enc_xy(0, 0), 0x7800F0F0u};
        ot_node(s, 3);
        bench("ot_walk_900_empty+1spr", ot_end(), iters);
    }

    /* 1: 212 raw 16x16 4bpp sprites (dominant stage case). */
    {
        ot_begin();
        ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                0xE5000000u, 0xE6000000u);
        ot_cmd2(0xE1000000u | 0x01Eu, 0xE2000000u);
        for (int i = 0; i < 212; i++) {
            int x = (int)(rnd() % 320) - 12;
            int y = (int)(rnd() % 240) - 12;
            int u = (int)(rnd() & 0xFF);
            int v = (int)(rnd() & 0xFF);
            int clut = 0x7900 | (int)(rnd() & 0x3F); /* y=484, x=0..63*16 */
            uint32_t w[3] = {
                0x7D000000u,
                enc_xy(x, y),
                (uint32_t)u | ((uint32_t)v << 8) | ((uint32_t)clut << 16)
            };
            ot_node(w, 3);
        }
        bench("sprites_212x_7D_16x16", ot_end(), iters);
    }

    /* 1b: 212 raw 16x16 sprites drawn from 16 repeated tile keys. */
    {
        ot_begin();
        ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                0xE5000000u, 0xE6000000u);
        ot_cmd2(0xE1000000u | 0x01Eu, 0xE2000000u);
        for (int i = 0; i < 212; i++) {
            int t = i & 15;
            int x = (int)(rnd() % 320) - 12;
            int y = (int)(rnd() % 240) - 12;
            int u = (t * 16) & 0xFF;
            int v = ((t >> 1) * 32) & 0xFF;
            int clut = 0x7900 | ((t & 3) * 16);
            uint32_t w[3] = {
                0x7D000000u,
                enc_xy(x, y),
                (uint32_t)u | ((uint32_t)v << 8) | ((uint32_t)clut << 16)
            };
            ot_node(w, 3);
        }
        bench("sprites_212x_7D_16repeat", ot_end(), iters);
    }

    /* 1c: 212 raw 16x16 sprites from 16 repeated fully opaque tiles. */
    {
        ot_begin();
        ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                0xE5000000u, 0xE6000000u);
        ot_cmd2(0xE1000000u | 0x01Eu, 0xE2000000u);
        for (int i = 0; i < 212; i++) {
            int t = i & 15;
            int x = (int)(rnd() % 320) - 12;
            int y = (int)(rnd() % 240) - 12;
            int u = (t * 16) & 0xFF;
            int v = ((t >> 1) * 32) & 0xFF;
            uint32_t w[3] = {
                0x7D000000u,
                enc_xy(x, y),
                (uint32_t)u | ((uint32_t)v << 8) | (0x7940u << 16)
            };
            ot_node(w, 3);
        }
        bench("sprites_212x_7D_16opaque", ot_end(), iters);
    }

    /* 2: 40 E1 state nodes + 2 raw 16x16 0x2D quads + 2 0x65 sprites. */
    {
        ot_begin();
        ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                0xE5000000u, 0xE6000000u);
        for (int i = 0; i < 40; i++) {
            ot_cmd2(0xE1000000u | 0x01Eu, 0u);
            ot_cmd2(0xE5000000u, 0u);
        }
        ot_cmd2(0xE1000000u | 0x01Eu, 0xE2000000u);
        for (int i = 0; i < 2; i++) {
            int x0 = (int)(rnd() % 200) + 20;
            int y0 = (int)(rnd() % 160) + 20;
            uint32_t w[9] = {
                0x2D000000u,
                enc_xy(x0, y0), 0x78000000u,
                enc_xy(x0 + 15, y0), 0x00250000u,
                enc_xy(x0, y0 + 15), 0x00C01000u,
                enc_xy(x0 + 15, y0 + 15), 0x00250010u
            };
            ot_node(w, 9);
        }
        for (int i = 0; i < 2; i++) {
            int x0 = (int)(rnd() % 200) + 20;
            int y0 = (int)(rnd() % 160) + 20;
            uint32_t w[4] = {
                0x65000000u,
                enc_xy(x0, y0), 0x78020000u,
                0x00200060u
            };
            ot_node(w, 4);
        }
        bench("state40+2x2D+2x65", ot_end(), iters);
    }

    /* 3: full-screen 0x62 semi-transparent rect 320x240. */
    {
        ot_begin();
        ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                0xE5000000u, 0xE6000000u);
        ot_cmd2(0xE1000000u | 0x002u, 0xE2000000u);
        uint32_t w[3] = {0x62FFFFFFu, 0u, 0x00F00140u};
        ot_node(w, 3);
        bench("rect_62_full_semi", ot_end(), iters);
    }

    /* 4: opaque full-screen 0x62 rect. */
    {
        ot_begin();
        ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                0xE5000000u, 0xE6000000u);
        ot_cmd2(0xE1000000u | 0x002u, 0xE2000000u);
        uint32_t w[3] = {0x60FFFFFFu, 0u, 0x00F00140u};
        ot_node(w, 3);
        bench("rect_60_full_opaque", ot_end(), iters);
    }

    /* 5: semi gouraud 0x3A quad 320x4 (HUD/overlay style). */
    {
        ot_begin();
        ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                0xE5000000u, 0xE6000000u);
        ot_cmd2(0xE1000000u | 0x002u, 0xE2000000u);
        uint32_t w[8] = {
            0x3AFFFFFFu, enc_xy(0, 100), 0xFF0000FFu,
            enc_xy(320, 100), 0x00FF00FFu, enc_xy(0, 104),
            0x0000FFFFu, enc_xy(320, 104)
        };
        /* Wait: 0x3A is an untextured gouraud quad: code,xy1,col2,xy2,col3,xy3,col4,xy4. */
        w[0] = 0x3AFFFFFFu;
        w[1] = enc_xy(0, 100);
        w[2] = 0xFF0000FFu;
        w[3] = enc_xy(320, 100);
        w[4] = 0x00FF00FFu;
        w[5] = enc_xy(0, 104);
        w[6] = 0x0000FFFFu;
        w[7] = enc_xy(320, 104);
        ot_node(w, 8);
        bench("quad_3A_320x4_gouraud", ot_end(), iters);
    }

    /* 6: PutDrawEnv background clear 320x240. */
    {
        uint8_t env[0x40] __attribute__((aligned(4)));
        memset(env, 0, sizeof env);
        env[0] = 0; env[1] = 0;         /* x=0 */
        env[2] = 0; env[3] = 0;         /* y=0 */
        env[4] = 0x40; env[5] = 0x01;   /* w=320 */
        env[6] = 0xF0; env[7] = 0x00;   /* h=240 */
        env[0x14] = 0x1E;               /* tpage */
        env[0x16] = 1;                  /* dtd */
        env[0x18] = 1;                  /* isbg */
        env[0x19] = 10; env[0x1A] = 20; env[0x1B] = 30;
        x5svc_PutDrawEnv(env);
        double t0, t1;
        t0 = now_ms();
        for (int i = 0; i < iters; i++) x5svc_PutDrawEnv(env);
        t1 = now_ms();
        printf("  %-28s %9.2f us/frame\n", "putdrawenv_bg_clear_320x240",
               (t1 - t0) * 1000.0 / (double)iters);
    }

    return 0;
}
