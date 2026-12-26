/* Host unit tests for native/x5/render/x5_gpu.c.
 *
 * Compiles x5_gpu.c with -DX5_GPU_HOST_TEST (VRAM becomes a static array and
 * platform hooks are stubbed here) and compares every rendered pixel against a
 * literal copy of the psyz sdl3_software.c rasterizer + libgpu.c dispatch.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "x5_gpu.h"
#include "ref_soft.h"

extern uint16_t *x5_test_vram(void);

#define VRAM_W X5_VRAM_W
#define VRAM_H X5_VRAM_H
#define NPIX ((int)(VRAM_W * VRAM_H))
extern void x5_test_set_grid(unsigned source_width, unsigned target_width);
static int build_random_prim(uint32_t *w);
static uint32_t enc_xy(int x, int y);
static uint32_t rnd_color(void);

static uint16_t golden[NPIX];
static int failures;

/* ----------------------------------------------------- platform hook stubs -- */
static int video_init_count;
static int present_calls;
static struct {
    const uint16_t *vram;
    int x, y, w, h, on;
} last_present;

void x5_platform_video_init(void) { video_init_count++; }
void x5_platform_present(const uint16_t *vram, int x, int y, int w, int h,
                         int on) {
    present_calls++;
    last_present.vram = vram;
    last_present.x = x;
    last_present.y = y;
    last_present.w = w;
    last_present.h = h;
    last_present.on = on;
}

/* ----------------------------------------------------------- test helpers -- */
static void check(int cond, const char *what) {
    if (!cond) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void dump_vram(const char *tag) {
    FILE *f;
    char path[128];
    snprintf(path, sizeof path, "/tmp/x5gpu/x5_%s.bin", tag);
    f = fopen(path, "wb");
    if (f) {
        fwrite(x5_test_vram(), 2, NPIX, f);
        fclose(f);
    }
    snprintf(path, sizeof path, "/tmp/x5gpu/ref_%s.bin", tag);
    f = fopen(path, "wb");
    if (f) {
        fwrite(ref_vram(), 2, NPIX, f);
        fclose(f);
    }
}

static int compare_vram(const char *label, int dump) {
    const uint16_t *a = x5_test_vram();
    const uint16_t *b = ref_vram();
    int bad = 0;
    for (int i = 0; i < NPIX; i++) {
        if (a[i] != b[i]) {
            if (bad < 8) {
                printf("  mismatch %s at (%d,%d): x5=%04x ref=%04x\n", label,
                       i % VRAM_W, i / VRAM_W, a[i], b[i]);
            }
            bad++;
        }
    }
    if (bad) {
        printf("FAIL: %s: %d differing pixels\n", label, bad);
        if (dump) dump_vram(label);
        failures++;
    }
    return bad;
}

static void sync_vram_from_golden(void) {
    memcpy(x5_test_vram(), golden, sizeof golden);
    memcpy(ref_vram(), golden, sizeof golden);
}

static uint32_t rng_state = 0x12345678u;
static uint32_t rnd(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}
static int rnd_range(int lo, int hi) {
    return lo + (int)(rnd() % (uint32_t)(hi - lo + 1));
}

static void reset_both(void) {
    x5svc_ResetGraph(0);
    ref_reset();
}

/* --------------------------------------------------------------- OT arena -- */
#define OT_AREA_BASE 0x02100000u
#define PKT_AREA_BASE 0x02200000u
#define PKT_AREA_END 0x02800000u
#define MAX_NODES 16384

static uintptr_t pkt_next;
static uintptr_t node_addr[MAX_NODES];
static int node_len[MAX_NODES];
static int node_count;

static void ot_begin(void) {
    pkt_next = PKT_AREA_BASE;
    node_count = 0;
}

/* Add a node whose payload is `len` GPU words (after the tag). */
static uint32_t *ot_node(const uint32_t *words, int len) {
    uintptr_t p = (pkt_next + 7) & ~(uintptr_t)7;
    uint32_t *w = (uint32_t *)(p + 4);
    if (node_count >= MAX_NODES || p + 4 + (uintptr_t)len * 4 >= PKT_AREA_END) {
        printf("FAIL: OT arena overflow\n");
        exit(2);
    }
    for (int i = 0; i < len; i++) w[i] = words[i];
    pkt_next = p + 4 + (uintptr_t)len * 4;
    node_addr[node_count] = p;
    node_len[node_count] = len;
    node_count++;
    return w;
}
static void ot_cmd1(uint32_t a) { ot_node(&a, 1); }
static void ot_cmd2(uint32_t a, uint32_t b) {
    uint32_t w[2] = {a, b};
    ot_node(w, 2);
}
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

static void run_ot_both(const void *ot) {
    ref_draw_otag(ot);
    x5svc_DrawOTag(ot);
}

/* -------------------------------------------------------- service tests --- */
static void put16(uint8_t *p, int off, uint16_t v) {
    p[off] = (uint8_t)v;
    p[off + 1] = (uint8_t)(v >> 8);
}

static void test_services(void) {
    uint8_t env[0x40] __attribute__((aligned(4)));
    uint32_t buf[8] __attribute__((aligned(4)));
    int16_t rect[4] = {10, 20, 30, 40};
    uint16_t tw[4] = {8, 16, 24, 40};
    int16_t ofs[2] = {5, -3};

    /* GetTPage */
    for (int i = 0; i < 200; i++) {
        int tp = rnd() & 3, abr = rnd() & 3;
        int x = rnd() & 0x3FF, y = rnd() & 0x1FF;
        int expect = (((x >> 6) & 0xF) | (((y >> 8) & 1) << 4) |
                      ((tp & 3) << 7) | ((abr & 3) << 5)) & 0xFFFF;
        int got = x5svc_GetTPage(tp, abr, x, y);
        if (got != expect) {
            printf("FAIL: GetTPage(%d,%d,%d,%d)=%x expect=%x\n", tp, abr, x, y,
                   got, expect);
            failures++;
            break;
        }
    }

    /* SetDefDrawEnv */
    memset(env, 0xAA, sizeof env);
    check(x5svc_SetDefDrawEnv(env, 10, 20, 320, 240) == env,
          "SetDefDrawEnv returns env");
    {
        uint8_t e[0x40];
        memset(e, 0, sizeof e);
        put16(e, 0, 10);
        put16(e, 2, 20);
        put16(e, 4, 320);
        put16(e, 6, 240);
        put16(e, 8, 10);
        put16(e, 10, 20);
        put16(e, 12, 0);
        put16(e, 14, 0);
        put16(e, 0x14, 0x000A); /* GetTPage(0,0,640,0) */
        e[0x16] = 1;
        e[0x17] = 1;
        check(memcmp(env, e, 0x1C) == 0, "SetDefDrawEnv bytes");
    }
    x5svc_SetDefDrawEnv(env, 0, 240, 320, 480);
    check(env[0x17] == 0, "SetDefDrawEnv dfe=0 for h>256");
    put16(env, 2, 240);
    check((int16_t)(env[2] | (env[3] << 8)) == 240, "SetDefDrawEnv y=240");

    /* SetDefDispEnv */
    memset(env, 0xAA, sizeof env);
    check(x5svc_SetDefDispEnv(env, 0, 240, 320, 240) == env,
          "SetDefDispEnv returns env");
    {
        uint8_t e[0x40];
        memset(e, 0, sizeof e);
        put16(e, 2, 240);
        put16(e, 4, 320);
        put16(e, 6, 240);
        check(memcmp(env, e, 0x14) == 0, "SetDefDispEnv bytes");
    }

    /* SetDrawMode */
    buf[0] = 0x02123456;
    buf[1] = buf[2] = 0xDEADBEEF;
    check(x5svc_SetDrawMode(buf, 0, 0, 0x1E, NULL) == 0,
          "SetDrawMode returns 0");
    check(buf[0] == 0x02123456, "SetDrawMode tag");
    check(buf[1] == 0xE100001E, "SetDrawMode E1 basic");
    check(buf[2] == 0, "SetDrawMode tw NULL -> 0");
    buf[0] = 0x00ABCDEF;
    x5svc_SetDrawMode(buf, 1, 1, 0x23E, tw);
    check(buf[0] == 0x02ABCDEF, "SetDrawMode tag keeps low24");
    check(buf[1] == (0xE1000000u | 0x23Eu | 0x400u | 0x200u),
          "SetDrawMode E1 dfe/dtd");
    {
        /* emulator.py get_tw_code: c0=(8>>3)=1,c1=2,c2=(-24&0xFF)>>3=29,
         * c3=(-40&0xFF)>>3=27 */
        uint32_t exp = 0xE2000000u | (2u << 15) | (1u << 10) | (27u << 5) | 29u;
        check(buf[2] == exp, "SetDrawMode get_tw_code");
    }

    /* SetDrawArea */
    buf[0] = 0x00ABCDEF;
    buf[1] = buf[2] = 0;
    check(x5svc_SetDrawArea(buf, rect) == 0, "SetDrawArea returns 0");
    check(buf[0] == 0x02ABCDEF, "SetDrawArea tag");
    check(buf[1] == (0xE3000000u | (20u << 10) | 10u), "SetDrawArea start");
    check(buf[2] == (0xE4000000u | (59u << 10) | 39u), "SetDrawArea end");

    /* SetDrawOffset */
    buf[0] = 0x00111111;
    buf[1] = buf[2] = 0xFFFFFFFF;
    check(x5svc_SetDrawOffset(buf, ofs) == 0, "SetDrawOffset returns 0");
    check(buf[0] == 0x02111111, "SetDrawOffset tag");
    check(buf[1] == (0xE5000000u | ((uint32_t)(-3) & 0x7FFu) << 11 | 5u),
          "SetDrawOffset E5");
    check(buf[2] == 0, "SetDrawOffset pad 0");

    /* Random SetDrawMode/SetDrawArea/SetDrawOffset bit encodings. */
    for (int i = 0; i < 200; i++) {
        uint16_t twv[4];
        int16_t rv[4], ov[2];
        uint32_t exp, tag;
        uint32_t tp = rnd() & 0x3FF;
        int dfe = rnd() & 1, dtd = rnd() & 1;
        for (int j = 0; j < 4; j++) {
            twv[j] = (uint16_t)rnd();
            rv[j] = (int16_t)rnd();
        }
        for (int j = 0; j < 2; j++) ov[j] = (int16_t)rnd();
        buf[0] = 0x00A5A5A5u;
        x5svc_SetDrawMode(buf, dfe, dtd, tp, twv);
        exp = 0xE1000000u | (tp & 0x9FFu);
        if (dtd) exp |= 0x200u;
        if (dfe) exp |= 0x400u;
        if (buf[0] != 0x02A5A5A5u || buf[1] != exp) {
            printf("FAIL: random SetDrawMode E1\n");
            failures++;
            break;
        }
        {
            uint32_t c0 = (twv[0] & 0xFF) >> 3;
            uint32_t c1 = (twv[1] & 0xFF) >> 3;
            uint32_t c2 = ((uint32_t)(-(int)twv[2]) & 0xFF) >> 3;
            uint32_t c3 = ((uint32_t)(-(int)twv[3]) & 0xFF) >> 3;
            exp = 0xE2000000u | (c1 << 15) | (c0 << 10) | (c3 << 5) | c2;
            if (buf[2] != exp) {
                printf("FAIL: random SetDrawMode tw\n");
                failures++;
                break;
            }
        }
        buf[0] = 0x00123456u;
        x5svc_SetDrawArea(buf, rv);
        exp = 0xE3000000u | (((uint32_t)rv[1] & 0x3FFu) << 10) |
              ((uint32_t)rv[0] & 0x3FFu);
        if (buf[1] != exp) {
            printf("FAIL: random SetDrawArea start\n");
            failures++;
            break;
        }
        exp = 0xE4000000u |
              (((uint32_t)((int)rv[1] + rv[3] - 1) & 0x3FFu) << 10) |
              ((uint32_t)((int)rv[0] + rv[2] - 1) & 0x3FFu);
        if (buf[2] != exp) {
            printf("FAIL: random SetDrawArea end\n");
            failures++;
            break;
        }
        tag = 0x00777777u;
        buf[0] = tag;
        x5svc_SetDrawOffset(buf, ov);
        exp = 0xE5000000u | (((uint32_t)ov[1] & 0x7FFu) << 11) |
              ((uint32_t)ov[0] & 0x7FFu);
        if (buf[0] != 0x02777777u || buf[1] != exp || buf[2] != 0) {
            printf("FAIL: random SetDrawOffset\n");
            failures++;
            break;
        }
    }

    /* ClearImage / LoadImage / StoreImage / MoveImage */
    reset_both();
    sync_vram_from_golden();
    {
        int16_t r[4] = {100, 50, 40, 30};
        x5svc_ClearImage(r, 0x12, 0x34, 0x56);
        ref_clear_image(100, 50, 40, 30, 0x12, 0x34, 0x56);
        /* r,g,b are u_char in PSY-Q: mask high bits too */
        int16_t r2[4] = {300, 400, 200, 200};
        x5svc_ClearImage(r2, 0x1FF, 0x80, 0x180);
        ref_clear_image(300, 400, 200, 200, 0xFF, 0x80, 0x80);
        compare_vram("ClearImage", 1);
    }
    {
        static uint16_t src[64 * 32];
        static uint16_t s1[64 * 32], s2[64 * 32];
        for (int i = 0; i < 64 * 32; i++) src[i] = (uint16_t)(rnd() & 0xFFFF);
        int16_t r[4] = {500, 10, 64, 32};
        x5svc_LoadImage(r, src);
        ref_load_image(500, 10, 64, 32, src);
        int16_t rbad[4] = {1010, 500, 30, 20};
        x5svc_LoadImage(rbad, src);
        ref_load_image(1010, 500, 30, 20, src);
        compare_vram("LoadImage", 1);
        x5svc_StoreImage(r, s1);
        ref_store_image(500, 10, 64, 32, s2);
        check(memcmp(s1, s2, sizeof s1) == 0, "StoreImage in-bounds");
        x5svc_StoreImage(rbad, s1);
        ref_store_image(1010, 500, 30, 20, s2);
        check(memcmp(s1, s2, 30 * 20 * 2) == 0, "StoreImage clipped");
        int16_t rmove[4] = {500, 10, 40, 20};
        x5svc_MoveImage(rmove, 510, 15);
        ref_move_image(500, 10, 40, 20, 510, 15);
        compare_vram("MoveImage overlap", 1);
    }

    /* ClearOTagR */
    {
        static uint32_t ot[8] __attribute__((aligned(4)));
        memset(ot, 0xAA, sizeof ot);
        check(x5svc_ClearOTagR(ot, 8) == 0, "ClearOTagR returns 0");
        check(ot[0] == 0x00FFFFFFu, "ClearOTagR ot[0]");
        int ok = 1;
        for (int i = 1; i < 8; i++) {
            uint32_t expect = ((uint32_t)(uintptr_t)&ot[i - 1]) & 0xFFFFFFu;
            if (ot[i] != expect) ok = 0;
        }
        check(ok, "ClearOTagR links");
        x5svc_ClearOTagR(ot, 0); /* must not touch */
        x5svc_ClearOTagR(ot, -5);
    }

    /* Single-node OT with next=0xFFFFFF and len>0 must still execute. */
    {
        uint32_t *node = (uint32_t *)OT_AREA_BASE;
        reset_both();
        sync_vram_from_golden();
        node[0] = (3u << 24) | 0x00FFFFFFu;
        node[1] = 0x020000FFu; /* fill rect RGB(ff,00,00) */
        node[2] = 0x00140014u; /* x=20,y=20 */
        node[3] = 0x000A001Eu; /* w=30,h=10 */
        x5svc_DrawOTag(node);
        ref_draw_otag(node);
        compare_vram("OT last node next=FFFFFF", 1);
    }

    /* Terminal word only. */
    {
        uint32_t *node = (uint32_t *)OT_AREA_BASE;
        reset_both();
        sync_vram_from_golden();
        node[0] = 0x00FFFFFFu;
        x5svc_DrawOTag(node);
        compare_vram("OT empty", 1);
    }
}

static void test_present_and_reset(void) {
    uint8_t disp[0x40] __attribute__((aligned(4)));

    memset(disp, 0, sizeof disp);
    x5svc_SetDefDispEnv(disp, 0, 240, 320, 240);
    present_calls = 0;
    x5svc_PutDispEnv(disp);
    x5_gpu_present(1, 0);
    check(present_calls == 1, "present mode 0 calls hook");
    check(last_present.vram == x5_test_vram(), "present passes VRAM pointer");
    check(last_present.x == 0 && last_present.y == 240 &&
              last_present.w == 320 && last_present.h == 240,
          "present captured DISPENV");
    check(last_present.on == 1, "present default display enable=1");
    x5_gpu_present(2, 1);
    x5_gpu_present(3, -1);
    check(present_calls == 1, "present ignores mode != 0");
    x5svc_SetDispMask(0);
    x5_gpu_present(4, 0);
    check(present_calls == 2 && last_present.on == 0, "SetDispMask(0)");
    x5svc_SetDispMask(7);
    x5_gpu_present(5, 0);
    check(present_calls == 3 && last_present.on == 1, "SetDispMask(nonzero)");

    x5svc_ResetGraph(0);
    present_calls = 0;
    x5_gpu_present(6, 0);
    check(present_calls == 1 && last_present.on == 1 &&
              last_present.x == 0 && last_present.y == 0 &&
              last_present.w == 320 && last_present.h == 240,
          "ResetGraph restores default display env and enable");
    check(x5svc_InitGeom() == 0 && x5svc_SetGeomOffset(1, 2) == 0 &&
              x5svc_SetGeomScreen(3) == 0 && x5svc_DrawSync(0) == 0 &&
              x5svc_DrawSyncCallback(NULL) == 0,
          "geometry/sync services return 0");

    /* x5_gpu_init zeroes VRAM and calls platform video init. */
    memset(x5_test_vram(), 0x5A, NPIX * 2);
    int before = video_init_count;
    x5_gpu_init();
    {
        int nz = 0;
        const uint16_t *v = x5_test_vram();
        for (int i = 0; i < NPIX; i++) if (v[i]) { nz = 1; break; }
        check(!nz, "x5_gpu_init clears VRAM");
        check(video_init_count == before + 1, "x5_gpu_init inits video");
    }
}

static void apply_ref_drawenv(const uint8_t *env) {
    const int16_t *s = (const int16_t *)env;
    int clip_x = s[0], clip_y = s[1], clip_w = s[2], clip_h = s[3];
    int sx = clip_x < 0 ? 0 : (clip_x > 1023 ? 1023 : clip_x);
    int sy = clip_y < 0 ? 0 : (clip_y > 511 ? 511 : clip_y);
    int ex = clip_x + clip_w - 1;
    int ey = clip_y + clip_h - 1;
    if (ex < 0) ex = 0; else if (ex > 1023) ex = 1023;
    if (ey < 0) ey = 0; else if (ey > 511) ey = 511;
    uint32_t mode;
    uint16_t twx, twy, tww, twh;
    uint32_t c0, c1, c2, c3, code;
    ref_set_area_start(sx, sy);
    ref_set_area_end(ex, ey);
    ref_set_offset(s[4], s[5]);
    mode = 0xE1000000u | ((uint32_t)env[0x14] | ((uint32_t)env[0x15] << 8));
    if (env[0x16]) mode |= 0x200u;
    if (env[0x17]) mode |= 0x400u;
    ref_set_texpage_mode(mode);
    twx = (uint16_t)(env[0x0C] | (env[0x0D] << 8));
    twy = (uint16_t)(env[0x0E] | (env[0x0F] << 8));
    tww = (uint16_t)(env[0x10] | (env[0x11] << 8));
    twh = (uint16_t)(env[0x12] | (env[0x13] << 8));
    c0 = (twx & 0xFF) >> 3;
    c1 = (twy & 0xFF) >> 3;
    c2 = ((uint16_t)(-(int)tww) & 0xFF) >> 3;
    c3 = ((uint16_t)(-(int)twh) & 0xFF) >> 3;
    code = 0xE2000000u | (c1 << 15) | (c0 << 10) | (c3 << 5) | c2;
    ref_set_texture_window(code & 0x1F, (code >> 5) & 0x1F,
                           (code >> 10) & 0x1F, (code >> 15) & 0x1F);
    ref_set_mask(0, 0);
    if (env[0x18]) {
        int rw = clip_w < 0 ? 0 : (clip_w > 1023 ? 1023 : clip_w);
        int rh = clip_h < 0 ? 0 : (clip_h > 511 ? 511 : clip_h);
        ref_clear_image(clip_x, clip_y, rw, rh, env[0x19], env[0x1A],
                        env[0x1B]);
    }
}

static void test_putdrawenv(void) {
    struct {
        int16_t clip[4];
        int16_t ofs[2];
        uint16_t tw[4];
        uint16_t tpage;
        uint8_t dtd, dfe, isbg, r, g, b;
    } cases[] = {
        {{10, 20, 100, 50}, {5, -3}, {8, 16, 24, 40}, 0x23E, 1, 1, 1, 200, 100, 50},
        {{0, 0, 320, 240}, {0, 0}, {0, 0, 0, 0}, 0x01E, 0, 0, 1, 10, 20, 30},
        {{-20, -30, 90, 80}, {0, 0}, {0, 0, 256, 128}, 0x1FF, 1, 0, 1, 255, 255, 255},
        {{1000, 480, 100, 100}, {1023, -1024}, {255, 255, 1, 1}, 0x000, 0, 1, 1, 64, 128, 192},
        {{50, 50, 0, 0}, {0, 0}, {0, 0, 0, 0}, 0x000, 1, 1, 1, 255, 0, 0},
    };
    for (unsigned ci = 0; ci < sizeof cases / sizeof cases[0]; ci++) {
        uint8_t env[0x40] __attribute__((aligned(4)));
        uint8_t *e = env;
        memset(env, 0, sizeof env);
        put16(e, 0, (uint16_t)cases[ci].clip[0]);
        put16(e, 2, (uint16_t)cases[ci].clip[1]);
        put16(e, 4, (uint16_t)cases[ci].clip[2]);
        put16(e, 6, (uint16_t)cases[ci].clip[3]);
        put16(e, 8, (uint16_t)cases[ci].ofs[0]);
        put16(e, 10, (uint16_t)cases[ci].ofs[1]);
        for (int i = 0; i < 4; i++)
            put16(e, 0x0C + i * 2, cases[ci].tw[i]);
        put16(e, 0x14, cases[ci].tpage);
        e[0x16] = cases[ci].dtd;
        e[0x17] = cases[ci].dfe;
        e[0x18] = cases[ci].isbg;
        e[0x19] = cases[ci].r;
        e[0x1A] = cases[ci].g;
        e[0x1B] = cases[ci].b;

        reset_both();
        sync_vram_from_golden();
        apply_ref_drawenv(env);
        x5svc_PutDrawEnv(env);
        x5svc_DrawOTag((const uint32_t *)0); /* no-op */
        {
            char label[64];
            snprintf(label, sizeof label, "PutDrawEnv case %u bg", ci);
            compare_vram(label, 1);
        }

        /* Render a few things under this draw env. */
        ot_begin();
        {
            uint32_t w[10];
            int n;
            /* 0x2D raw textured quad (16bpp page 0x001? page bits) */
            w[0] = 0x2D001234u;
            w[1] = (uint32_t)(uint16_t)(20 | (30 << 16));
            w[2] = 0x00000000u | 0x0010u; /* clut (ignored) */
            w[3] = (uint32_t)(uint16_t)(140 | (30 << 16));
            w[4] = 0x001F0010u;
            w[5] = (uint32_t)(uint16_t)(140 | (150 << 16));
            w[6] = 0x001F001Fu;
            w[7] = (uint32_t)(uint16_t)(20 | (150 << 16));
            w[8] = 0x0010001Fu;
            n = 9;
            ot_node(w, n);
            /* semi gouraud 0x3A quad */
            w[0] = 0x3AFFFFFFu;
            w[1] = (uint32_t)(uint16_t)(60 | (60 << 16));
            w[2] = 0xFF0000FFu;
            w[3] = (uint32_t)(uint16_t)(200 | (70 << 16));
            w[4] = 0x00FF00FFu;
            w[5] = (uint32_t)(uint16_t)(180 | (170 << 16));
            w[6] = 0x0000FFFFu;
            w[7] = (uint32_t)(uint16_t)(70 | (160 << 16));
            n = 8;
            ot_node(w, n);
        }
        {
            const void *ot = ot_end();
            run_ot_both(ot);
            char label[64];
            snprintf(label, sizeof label, "PutDrawEnv case %u draw", ci);
            compare_vram(label, 1);
        }
    }

    /* Randomized DRAWENV translation. */
    for (int i = 0; i < 60; i++) {
        uint8_t env[0x40] __attribute__((aligned(4)));
        int16_t clip[4];
        clip[0] = (int16_t)rnd_range(-60, 420);
        clip[1] = (int16_t)rnd_range(-60, 300);
        clip[2] = (int16_t)rnd_range(-10, 400);
        clip[3] = (int16_t)rnd_range(-10, 300);
        if ((rnd() & 15) == 0) { clip[0] = 1000; clip[1] = 500; clip[2] = 100; clip[3] = 100; }
        int16_t ofsv[2] = {(int16_t)rnd_range(-1300, 1300),
                           (int16_t)rnd_range(-1300, 1300)};
        uint16_t twv[4];
        for (int j = 0; j < 4; j++) twv[j] = (uint16_t)rnd();
        memset(env, 0, sizeof env);
        put16(env, 0, (uint16_t)clip[0]);
        put16(env, 2, (uint16_t)clip[1]);
        put16(env, 4, (uint16_t)clip[2]);
        put16(env, 6, (uint16_t)clip[3]);
        put16(env, 8, (uint16_t)ofsv[0]);
        put16(env, 10, (uint16_t)ofsv[1]);
        for (int j = 0; j < 4; j++) put16(env, 0x0C + j * 2, twv[j]);
        put16(env, 0x14, (uint16_t)(rnd() & 0x3FF));
        env[0x16] = (uint8_t)(rnd() & 1);
        env[0x17] = (uint8_t)(rnd() & 1);
        env[0x18] = (uint8_t)(rnd() & 1);
        env[0x19] = (uint8_t)rnd();
        env[0x1A] = (uint8_t)rnd();
        env[0x1B] = (uint8_t)rnd();
        reset_both();
        sync_vram_from_golden();
        apply_ref_drawenv(env);
        x5svc_PutDrawEnv(env);
        {
            char label[64];
            snprintf(label, sizeof label, "PutDrawEnv random %d bg", i);
            compare_vram(label, 1);
        }
        ot_begin();
        {
            uint32_t w[24];
            int n = build_random_prim(w);
            ot_node(w, n);
        }
        run_ot_both(ot_end());
        {
            char label[64];
            snprintf(label, sizeof label, "PutDrawEnv random %d draw", i);
            compare_vram(label, 1);
        }
    }
}

static void test_raw_sprites(void) {
    for (int depth = 0; depth < 3; depth++) {
        for (int trial = 0; trial < 40; trial++) {
            uint32_t w[24];
            uint32_t saved[9][24];
            int slen[9];
            int nsaved = 0;
            int tx = rnd_range(0, 15);
            int ty = rnd() & 1;
            uint32_t mode = (uint32_t)((depth << 7) | (ty << 4) | tx);
            sync_vram_from_golden();
            reset_both();
            ot_begin();
            ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                    0xE5000000u, 0xE6000000u);
            ot_cmd2(0xE1000000u | mode, 0xE2000000u);
            for (int k = 0; k < 8; k++) {
                int base = (k == 0) ? 0x7D : 0x65;
                int x = rnd_range(-10, 360);
                int y = rnd_range(-10, 280);
                int sw = rnd_range(1, 40);
                int sh = rnd_range(1, 40);
                int u = rnd_range(0, 255);
                int v = rnd_range(0, 255);
                int clut = (int)(rnd() & 0xFFFF);
                int len;
                if (base == 0x65) {
                    w[0] = 0x65000000u | rnd_color();
                    w[1] = enc_xy(x, y);
                    w[2] = (uint32_t)u | ((uint32_t)v << 8) |
                           ((uint32_t)clut << 16);
                    w[3] = (uint32_t)(uint16_t)sw |
                           ((uint32_t)(uint16_t)sh << 16);
                    len = 4;
                } else {
                    w[0] = 0x7D000000u | rnd_color();
                    w[1] = enc_xy(x, y);
                    w[2] = (uint32_t)u | ((uint32_t)v << 8) |
                           ((uint32_t)clut << 16);
                    len = 3;
                }
                ot_node(w, len);
                memcpy(saved[nsaved], w, (size_t)len * 4);
                slen[nsaved++] = len;
            }
            {
                /* Raw textured quad through polygon path. */
                int x0 = rnd_range(-20, 200), y0 = rnd_range(-20, 120);
                int cw = rnd_range(10, 180), ch = rnd_range(10, 160);
                w[0] = 0x2D000000u | rnd_color();
                w[1] = enc_xy(x0, y0);
                w[2] = ((uint32_t)(rnd() & 0xFFFF) << 16) |
                       (uint32_t)rnd_range(0, 255) |
                       ((uint32_t)rnd_range(0, 255) << 8);
                w[3] = enc_xy(x0 + cw, y0 + rnd_range(0, 8));
                w[4] = ((uint32_t)mode << 16) |
                       ((uint32_t)rnd_range(0, 255) << 8) |
                       (uint32_t)rnd_range(0, 255);
                w[5] = enc_xy(x0 + cw, y0 + ch);
                w[6] = 0x00FF0000u | ((uint32_t)rnd_range(0, 255) << 8) |
                       (uint32_t)rnd_range(0, 255);
                w[7] = enc_xy(x0, y0 + ch);
                w[8] = 0x000000FFu | ((uint32_t)rnd_range(0, 255) << 8) |
                       (uint32_t)rnd_range(0, 255);
                ot_node(w, 9);
                memcpy(saved[nsaved], w, 9 * 4);
                slen[nsaved++] = 9;
            }
            run_ot_both(ot_end());
            {
                char label[64];
                snprintf(label, sizeof label, "raw sprites depth %d trial %d",
                         depth, trial);
                if (compare_vram(label, 1)) {
                    printf("  mode=%08x tx=%d ty=%d\n", mode, tx, ty);
                    for (int j = 0; j < nsaved; j++) {
                        sync_vram_from_golden();
                        reset_both();
                        ot_begin();
                        ot_cmd4(0xE3000000u,
                                0xE4000000u | (511u << 10) | 1023u,
                                0xE5000000u, 0xE6000000u);
                        ot_cmd2(0xE1000000u | mode, 0xE2000000u);
                        ot_node(saved[j], slen[j]);
                        run_ot_both(ot_end());
                        if (compare_vram("  single", 1)) {
                            printf("  culprit primitive %d words:", j);
                            for (int q = 0; q < slen[j]; q++)
                                printf(" %08x", saved[j][q]);
                            printf("\n");
                        }
                    }
                    return;
                }
            }
        }
    }
}

static void test_grid_scaling(void) {
    static const unsigned factors[][2] = {{1, 2}, {1, 4}, {2, 3}, {3, 2}};
    for (unsigned fi = 0; fi < sizeof factors / sizeof factors[0]; fi++) {
        sync_vram_from_golden();
        reset_both();
        x5_test_set_grid(factors[fi][0], factors[fi][1]);
        ref_set_grid(factors[fi][0], factors[fi][1]);
        ot_begin();
        ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                0xE5000000u, 0xE6000000u);
        ot_cmd2(0xE1000000u | 0x002u, 0xE2000000u);
        {
            uint32_t w[24];
            /* polygon triangles, textured quad, gouraud quad */
            w[0] = 0x2AFF8040u;
            w[1] = enc_xy(10, 10);
            w[2] = enc_xy(80, 20);
            w[3] = enc_xy(60, 90);
            w[4] = enc_xy(5, 70);
            ot_node(w, 5);
            w[0] = 0x2D001234u;
            w[1] = enc_xy(20, 20);
            w[2] = 0x00000000u;
            w[3] = enc_xy(60, 25);
            w[4] = 0x001F0010u;
            w[5] = enc_xy(55, 70);
            w[6] = 0x001F001Fu;
            w[7] = enc_xy(15, 65);
            w[8] = 0x0010001Fu;
            ot_node(w, 9);
            w[0] = 0x3AFFFFFFu;
            w[1] = enc_xy(90, 20);
            w[2] = 0xFF0000FFu;
            w[3] = enc_xy(150, 30);
            w[4] = 0x00FF00FFu;
            w[5] = enc_xy(140, 100);
            w[6] = 0x0000FFFFu;
            w[7] = enc_xy(80, 90);
            ot_node(w, 8);
            /* variable textured sprite (scaled width) */
            w[0] = 0x65001234u;
            w[1] = enc_xy(30, 120);
            w[2] = 0x00020005u;
            w[3] = 0x00100010u;
            ot_node(w, 4);
            /* raw 16x16 sprite */
            w[0] = 0x7DFFFFFFu;
            w[1] = enc_xy(60, 140);
            w[2] = 0x000000F0u | (0xF0u << 8);
            ot_node(w, 3);
            /* variable untextured rect */
            w[0] = 0x60208040u;
            w[1] = enc_xy(100, 130);
            w[2] = 0x0008000C;
            ot_node(w, 3);
            if (factors[fi][1] == 4) {
                /* Huge-area triangle: exercises the slow 64-bit fallback
                 * (area after scaling exceeds FAST_AREA_LIMIT). */
                w[0] = 0x22C08040u;
                w[1] = enc_xy(-1000, -500);
                w[2] = enc_xy(1000, 900);
                w[3] = enc_xy(0, 0);
                ot_node(w, 4);
            }
        }
        run_ot_both(ot_end());
        {
            char label[64];
            snprintf(label, sizeof label, "grid %u/%u", factors[fi][0],
                     factors[fi][1]);
            compare_vram(label, 1);
        }
        /* Reset grid for subsequent tests. */
        reset_both();
    }
}

/* ------------------------------------------------------ primitive packing -- */
static uint32_t enc_xy(int x, int y) {
    return ((uint32_t)(x & 0x7FF)) | ((uint32_t)(y & 0x7FF) << 16);
}
static uint32_t rnd_color(void) {
    /* bias towards extreme values to exercise clamps */
    uint32_t r = rnd();
    uint32_t out = 0;
    for (int i = 0; i < 3; i++) {
        int v = (int)((r >> (i * 8)) & 0xFF);
        if ((rnd() & 3) == 0) v = (rnd() & 1) ? 0xFF : 0;
        out |= (uint32_t)v << (i * 8);
    }
    return out;
}
static uint32_t rnd_uv(int i, int textured, int with_tpage) {
    uint32_t u = rnd() & 0xFF;
    uint32_t v = (rnd() >> 8) & 0xFF;
    uint32_t hi = (uint32_t)(rnd() & 0xFFFF);
    if (with_tpage && i == 1) {
        /* valid page: depth(2)|abr(2)|ty(1)|tx(4), bit 9 sometimes */
        uint32_t mode = (uint32_t)(rnd() & 0x3FF);
        hi = mode;
    }
    (void)textured;
    return u | (v << 8) | (hi << 16);
}

static int build_random_prim(uint32_t *w) {
    int code = 0x20 + (int)(rnd() % 0x60); /* 0x20..0x7F */
    int at = 0;
    int textured = (code & 0x04) != 0;
    int gouraud = (code & 0x10) != 0;
    int semi = (code & 0x02) != 0;
    (void)semi;
    w[at++] = ((uint32_t)code << 24) | rnd_color();
    if (code < 0x40) {
        int count = (code & 0x08) ? 4 : 3;
        uint32_t color = w[0];
        for (int i = 0; i < count; i++) {
            int x = rnd_range(-80, 420);
            int y = rnd_range(-80, 340);
            w[at++] = enc_xy(x, y);
            if (textured) w[at++] = rnd_uv(i, 1, 1);
            if (gouraud && i + 1 < count) {
                color = rnd_color();
                w[at++] = color;
            }
        }
    } else if (code < 0x60) {
        int raw_points = ((code >> 2) & 3) + 1;
        int padding = raw_points != 1;
        int points = raw_points == 1 ? 2 : raw_points;
        uint32_t color = w[0];
        for (int i = 0; i < points; i++) {
            int x = rnd_range(-80, 420);
            int y = rnd_range(-80, 340);
            w[at++] = enc_xy(x, y);
            if (gouraud && i + 1 < points) {
                color = rnd_color();
                w[at++] = color;
            }
        }
        if (padding) w[at++] = 0x55555555u;
    } else {
        int base = code & ~3;
        int x = rnd_range(-40, 360);
        int y = rnd_range(-40, 280);
        w[at++] = enc_xy(x, y);
        if (textured) w[at++] = rnd_uv(0, 1, 0);
        if (base == 0x60 || base == 0x64) {
            int sw = rnd_range(0, 40);
            int sh = rnd_range(0, 40);
            if ((rnd() & 15) == 0) sw = 0;
            if ((rnd() & 15) == 0) sh = 0;
            w[at++] = ((uint32_t)(uint16_t)sw) | ((uint32_t)(uint16_t)sh << 16);
        }
    }
    return at;
}

static void random_tests(int batches, int prims_per_batch) {
    uint32_t w[24];
    for (int b = 0; b < batches; b++) {
        sync_vram_from_golden();
        reset_both();
        ot_begin();

        /* Random state node. */
        {
            int x0 = rnd_range(-20, 80), y0 = rnd_range(-20, 80);
            int x1 = x0 + rnd_range(40, 380), y1 = y0 + rnd_range(40, 300);
            if ((rnd() & 7) == 0) { x0 = 0; y0 = 0; x1 = 1023; y1 = 511; }
            if ((rnd() & 31) == 0) { int t = x0; x0 = x1; x1 = t; }
            int ox = rnd_range(-70, 70) & 0x7FF;
            int oy = rnd_range(-70, 70) & 0x7FF;
            uint32_t e3 = 0xE3000000u | (((uint32_t)y0 & 0x3FF) << 10) |
                          ((uint32_t)x0 & 0x3FF);
            uint32_t e4 = 0xE4000000u | (((uint32_t)y1 & 0x3FF) << 10) |
                          ((uint32_t)x1 & 0x3FF);
            uint32_t e5 = 0xE5000000u | ((uint32_t)oy << 11) | (uint32_t)ox;
            uint32_t tw = (rnd() & 3) ? (0xE2000000u | (rnd() & 0x7FFF))
                                      : 0xE2000000u;
            uint32_t e6 = (rnd() & 3) ? (0xE6000000u | (rnd() & 3))
                                      : 0xE6000000u;
            uint32_t mode = (uint32_t)(rnd() & 0x3FF);
            uint32_t e1 = 0xE1000000u | mode;
            ot_cmd4(e3, e4, e5, e6);
            ot_cmd2(e1, tw);
        }

        for (int k = 0; k < prims_per_batch; k++) {
            int n = build_random_prim(w);
            if ((rnd() & 15) == 0) {
                /* occasionally change state mid-list */
                uint32_t mode = (uint32_t)(rnd() & 0x3FF);
                ot_cmd2(0xE1000000u | mode,
                        0xE2000000u | (rnd() & 0x7FFF));
            }
            ot_node(w, n);
            if ((rnd() & 31) == 0) {
                ot_cmd1(0xE6000000u | (rnd() & 3));
            }
        }

        {
            const void *ot = ot_end();
            run_ot_both(ot);
        }
        if (compare_vram("random batch", 1)) {
            printf("  in batch %d (prims=%d)\n", b, prims_per_batch);
            return;
        }
    }
}

static void test_multi_command_node(void) {
    /* A merged node containing E1/E2 then two primitives, exercising
     * DispatchPackets' internal i-advance over commands and primitives. */
    uint32_t w[32];
    int at = 0;
    uint32_t prim1[10], prim2[8];
    int n1 = 0, n2 = 0;
    w[at++] = 0xE1000000u | 0x002u; /* 4bpp page 0, abr 0, no dither */
    w[at++] = 0xE2000000u | 0x0000u; /* full texture window */
    /* flat quad 0x28 */
    prim1[n1++] = 0x28345678u;
    prim1[n1++] = enc_xy(30, 30);
    prim1[n1++] = enc_xy(120, 40);
    prim1[n1++] = enc_xy(110, 130);
    prim1[n1++] = enc_xy(20, 120);
    /* semi gouraud triangle 0x32 */
    prim2[n2++] = 0x32FFFFFFu;
    prim2[n2++] = enc_xy(150, 50);
    prim2[n2++] = 0x00000080u;
    prim2[n2++] = enc_xy(250, 60);
    prim2[n2++] = 0x0000FF00u;
    prim2[n2++] = enc_xy(200, 160);
    for (int i = 0; i < n1; i++) w[at++] = prim1[i];
    for (int i = 0; i < n2; i++) w[at++] = prim2[i];

    sync_vram_from_golden();
    reset_both();
    ot_begin();
    ot_node(w, at);
    run_ot_both(ot_end());
    compare_vram("merged node", 1);
}

static void test_mask_and_semi(void) {
    /* Deliberately exercise mask bit set/preserve and all ABR modes with
     * overlapping semi primitives/textures. */
    for (int mode = 0; mode < 4; mode++) {
        for (int mask = 0; mask < 4; mask++) {
            uint32_t w[12];
            sync_vram_from_golden();
            reset_both();
            ot_begin();
            ot_cmd2(0xE1000000u | ((uint32_t)mode << 5) | 0x002u | 0x200u,
                    0xE2000000u);
            ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                    0xE5000000u, 0xE6000000u | (uint32_t)mask);
            w[0] = 0x62FFFFFFu; /* semi 320x240 white-ish rect */
            w[1] = 0u;
            w[2] = 0x00F00140u;
            ot_node(w, 3);
            w[0] = 0x3A8040FFu; /* semi gouraud quad */
            w[1] = enc_xy(40, 30);
            w[2] = 0xFF80C040u;
            w[3] = enc_xy(260, 50);
            w[4] = 0x00FF8040u;
            w[5] = enc_xy(240, 200);
            w[6] = 0x4000FFFFu;
            w[7] = enc_xy(30, 180);
            ot_node(w, 8);
            w[0] = 0x66001234u; /* semi textured tile 0x64 */
            w[1] = enc_xy(100, 100);
            w[2] = 0x00000005u;
            w[3] = 0x00300030u;
            ot_node(w, 4);
            w[0] = 0x3EFFFFFFu; /* semi textured quad (4bpp page 2) */
            w[1] = enc_xy(60, 60);
            w[2] = 0x00020000u;
            w[3] = enc_xy(200, 60);
            w[4] = 0x00200040u;
            w[5] = enc_xy(220, 190);
            w[6] = 0x00200080u;
            w[7] = enc_xy(50, 200);
            w[8] = 0x00000080u;
            ot_node(w, 9);
            run_ot_both(ot_end());
            {
                char label[64];
                snprintf(label, sizeof label, "mask/abr %d/%d", mode, mask);
                compare_vram(label, 1);
            }
        }
    }
}

static void test_edges_and_lines(void) {
    /* Dedicated triangle edge/top-left cases: tiny triangles, shared edges,
     * degenerate (zero area), far negative/positive coordinates. */
    static const int coords[][6] = {
        {0, 0, 1, 0, 0, 1},
        {5, 5, 6, 5, 5, 6},
        {10, 10, 10, 20, 20, 20},
        {10, 10, 20, 10, 10, 20},
        {10, 10, 20, 20, 10, 20},
        {100, 100, 100, 100, 100, 100},
        {-30, -20, 50, -10, 10, 60},
        {400, 0, -30, 300, 350, 400},
        {0, 0, 1023, 511, 0, 511},
        {0, 0, 1023, 0, 1023, 511},
        {-1000, -500, 1000, 900, 0, 0},
        {319, 239, 0, 0, 319, 0},
    };
    for (unsigned ci = 0; ci < sizeof coords / sizeof coords[0]; ci++) {
        for (int variant = 0; variant < 6; variant++) {
            uint32_t w[20];
            int at = 0;
            int code = (variant < 3) ? 0x22 : (variant == 3 ? 0x2A : (variant == 4 ? 0x24 : 0x2C));
            sync_vram_from_golden();
            reset_both();
            ot_begin();
            ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u,
                    0xE5000000u, 0xE6000000u);
            if (code == 0x2A || code == 0x2C) {
                /* quad: repeat last vertex as 4th */
                w[at++] = ((uint32_t)code << 24) | 0x00C08040u;
                w[at++] = enc_xy(coords[ci][0], coords[ci][1]);
                if (code == 0x2C) w[at++] = 0x00000000u;
                w[at++] = enc_xy(coords[ci][2], coords[ci][3]);
                if (code == 0x2C) w[at++] = 0x00000000u;
                w[at++] = enc_xy(coords[ci][4], coords[ci][5]);
                if (code == 0x2C) w[at++] = 0x00000000u;
                w[at++] = enc_xy(coords[ci][4], coords[ci][5]);
                if (code == 0x2C) w[at++] = 0x00000000u;
            } else {
                w[at++] = ((uint32_t)code << 24) | 0x00C08040u;
                for (int i = 0; i < 3; i++)
                    w[at++] = enc_xy(coords[ci][i * 2], coords[ci][i * 2 + 1]);
            }
            ot_node(w, at);
            /* Also draw lines through the same region. */
            w[0] = 0x4AFFFFFFu;
            w[1] = enc_xy(coords[ci][0], coords[ci][1]);
            w[2] = enc_xy(coords[ci][2], coords[ci][3]);
            w[3] = enc_xy(coords[ci][4], coords[ci][5]);
            w[4] = 0x55555555u;
            ot_node(w, 5);
            run_ot_both(ot_end());
            {
                char label[64];
                snprintf(label, sizeof label, "edges case %u v%d", ci, variant);
                compare_vram(label, 1);
            }
        }
    }
}

/* Tile-cache focused checks: repeated hits, invalidation by every VRAM write
 * path (LoadImage, ClearImage, MoveImage, GP0 fill, rasterized sprite writes,
 * triangles and single-pixel lines), self-overlap fallbacks, wrapped UVs,
 * 8bpp/16bpp cached tiles, state fallbacks and cache eviction. */
static void tc_env_full(uint16_t tpage, uint16_t tw) {
    ot_cmd4(0xE3000000u, 0xE4000000u | (511u << 10) | 1023u, 0xE5000000u,
            0xE6000000u);
    ot_cmd2(0xE1000000u | tpage, 0xE2000000u | tw);
}
static void tc_sprite(int code, int x, int y, int u, int v, uint16_t clut) {
    uint32_t w[4];
    w[0] = (uint32_t)code << 24 | 0x00123456u;
    w[1] = enc_xy(x, y);
    w[2] = (uint32_t)(u & 0xff) | ((uint32_t)(v & 0xff) << 8) |
           ((uint32_t)clut << 16);
    if (code == 0x65) {
        w[3] = 0x00100010u; /* 16x16 raw variable sprite shares the cache */
        ot_node(w, 4);
    } else {
        ot_node(w, 3);
    }
}
static void tc_draw_same(const void *ot) { run_ot_both(ot); }

static void test_tile_cache(void) {
    static uint16_t img[16 * 8];
    int16_t rect[4] = { 896, 256, 8, 2 };
    uint32_t w[24];

    /* 1: repeated hits with 0x7D and 0x65 (odd/even x, clipping) + LoadImage
     * texture mutation between two draws. */
    sync_vram_from_golden();
    reset_both();
    ot_begin();
    tc_env_full(0x01Eu, 0);
    for (int i = 0; i < 12; i++)
        tc_sprite(0x7D, (i & 3) * 21 - 7, (i & 1) * 37 - 3, 0, 0, 0x7900u);
    for (int i = 0; i < 6; i++)
        tc_sprite(0x65, 40 + i * 11, 90, 0, 0, 0x7900u);
    {
        const void *ot = ot_end();
        tc_draw_same(ot);
        for (int i = 0; i < 16 * 8; i++)
            img[i] = (uint16_t)((i & 3) == 0 ? 0 : (0x4000 + i * 37));
        x5svc_LoadImage(rect, img);
        ref_load_image(896, 256, 8, 2, img);
        tc_draw_same(ot);
        compare_vram("tilecache repeated+LoadImage", 1);
    }

    /* 2: repeated hits + GP0 0x02 fill inside texture/CLUT regions + 0x80
     * MoveImage, all inside one OT between two draws of the same sprite. */
    sync_vram_from_golden();
    reset_both();
    ot_begin();
    tc_env_full(0x01Eu, 0);
    tc_sprite(0x7D, 10, 10, 0, 0, 0x7900u);
    w[0] = 0x02FFFFFFu; /* fill 8x2 at texture row 256 */
    w[1] = enc_xy(896, 256);
    w[2] = (uint32_t)8 | (2u << 16);
    ot_node(w, 3);
    w[0] = 0x02123456u; /* fill 16x1 over CLUT row 484 */
    w[1] = enc_xy(0, 484);
    w[2] = (uint32_t)16 | (1u << 16);
    ot_node(w, 3);
    w[0] = 0x80000000u; /* MoveImage 4x2 from texture row to another row */
    w[1] = enc_xy(896, 258);
    w[2] = enc_xy(900, 257);
    w[3] = (uint32_t)4 | (2u << 16);
    ot_node(w, 4);
    tc_sprite(0x7D, 10, 10, 0, 0, 0x7900u);
    tc_sprite(0x7D, 55, 44, 0, 0, 0x7900u);
    run_ot_both(ot_end());
    compare_vram("tilecache GP0 fill/MoveImage", 1);

    /* 3: self-overlap fallbacks (destination overlaps texture page or CLUT). */
    sync_vram_from_golden();
    reset_both();
    ot_begin();
    tc_env_full(0x000u, 0); /* page x=0,y=0 (overlaps framebuffer rows) */
    for (int i = 0; i < 4; i++)
        tc_sprite(0x7D, 0, 0, (i * 5) & 0xff, 0, 0x7800u);
    tc_sprite(0x7D, 20, 3, 3, 1, 0x7800u);
    tc_sprite(0x7D, 0, 480, 0, 0, 0x7800u); /* dest overlaps CLUT row 480 */
    run_ot_both(ot_end());
    compare_vram("tilecache self overlap", 1);

    /* 4: triangle overwrite of texture page and single-pixel line into CLUT. */
    sync_vram_from_golden();
    reset_both();
    ot_begin();
    tc_env_full(0x000u, 0);
    tc_sprite(0x7D, 20, 20, 0, 0, 0x7800u); /* cache tile */
    w[0] = 0x22C08040u; /* flat opaque triangle covering texture page */
    w[1] = enc_xy(0, 0);
    w[2] = enc_xy(70, 0);
    w[3] = enc_xy(0, 20);
    ot_node(w, 4);
    tc_sprite(0x7D, 20, 20, 0, 0, 0x7800u);
    w[0] = 0x40FF8040u; /* zero-length line overwrites one CLUT entry */
    w[1] = enc_xy(0, 480);
    w[2] = enc_xy(0, 480);
    ot_node(w, 3);
    tc_sprite(0x7D, 20, 20, 0, 0, 0x7800u);
    run_ot_both(ot_end());
    compare_vram("tilecache triangle/line invalidation", 1);

    /* 5: 8bpp and 16bpp cached tiles with wrapped u/v, odd x, mutation. */
    for (int depth = 1; depth <= 2; depth++) {
        uint16_t tp = (uint16_t)((depth << 7) | 0x12u); /* tx=128? ty=1 */
        sync_vram_from_golden();
        reset_both();
        ot_begin();
        tc_env_full(tp, 0);
        for (int i = 0; i < 8; i++)
            tc_sprite(0x7D, 15 + i * 13, 20 + (i & 1) * 17, 250, 250,
                      0x7900u);
        {
            const void *ot = ot_end();
            tc_draw_same(ot);
            x5svc_ClearImage(rect, 20, 40, 60);
            ref_clear_image(896, 256, 8, 2, 20, 40, 60);
            tc_draw_same(ot);
            char label[64];
            snprintf(label, sizeof label, "tilecache depth %d", depth);
            compare_vram(label, 1);
        }
    }

    /* 6: texture-window/semi/mask state changes around cached sprites. */
    sync_vram_from_golden();
    reset_both();
    ot_begin();
    tc_env_full(0x01Eu, 0);
    tc_sprite(0x7D, 10, 10, 0, 0, 0x7900u);
    ot_cmd2(0xE2000000u | 0x001Fu, 0u);
    tc_sprite(0x7D, 30, 10, 0, 0, 0x7900u);
    ot_cmd2(0xE2000000u, 0u);
    ot_cmd2(0xE6000000u | 3u, 0u);
    tc_sprite(0x7F, 50, 10, 0, 0, 0x7900u); /* raw+semi fallback */
    ot_cmd2(0xE6000000u, 0u);
    tc_sprite(0x7D, 70, 10, 0, 0, 0x7900u);
    run_ot_both(ot_end());
    compare_vram("tilecache state changes", 1);

    /* 7: cache pressure / eviction with hundreds of unique keys, then reuse. */
    sync_vram_from_golden();
    reset_both();
    ot_begin();
    tc_env_full(0x01Eu, 0);
    for (int i = 0; i < 620; i++) {
        int t = i * 37;
        tc_sprite(0x7D, (i * 7) % 300, (i * 11) % 220, t & 0xff,
                  (t >> 8) & 0xff, 0x7900u | (uint16_t)((i & 7) * 16));
    }
    for (int i = 0; i < 30; i++) {
        int t = i * 37;
        tc_sprite(0x7D, (i * 9) % 300, (i * 13) % 220, t & 0xff,
                  (t >> 8) & 0xff, 0x7900u | (uint16_t)((i & 7) * 16));
    }
    run_ot_both(ot_end());
    compare_vram("tilecache eviction pressure", 0);
}

int main(int argc, char **argv) {
    void *mem;
    int batches = argc > 1 ? atoi(argv[1]) : 400;
    if (argc > 2) rng_state = (uint32_t)strtoul(argv[2], NULL, 0);
    printf("x5_gpu host tests (random batches=%d seed=%08x)\n", batches,
           rng_state);

    mem = mmap((void *)0x02000000u, 0x01000000u, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (mem == MAP_FAILED || mem != (void *)0x02000000u) {
        perror("mmap 0x02000000");
        return 2;
    }
    memset(mem, 0, 0x01000000u);

    /* Golden VRAM image: pseudo-random pixels with frequent transparency
     * (zero) and structured CLUT rows. */
    for (int i = 0; i < NPIX; i++) {
        uint32_t r = rnd();
        uint16_t v = (uint16_t)(r & 0xFFFF);
        if ((r & 7) == 0) v = 0;
        golden[i] = v;
    }
    /* Make CLUT row 480 and 481 (clut y=480/481) have nonzero colorful
     * entries so 8bpp CLUT lookups are mostly visible. */
    for (int x = 0; x < 1024; x++) {
        uint32_t r = rnd();
        golden[480 * 1024 + x] = (uint16_t)((r & 0x7FFF) | 0x8000);
        golden[481 * 1024 + x] = (uint16_t)((r & 0x7FFF) | 1);
    }

    test_services();
    test_present_and_reset();
    test_putdrawenv();
    test_multi_command_node();
    test_mask_and_semi();
    test_edges_and_lines();
    test_raw_sprites();
    test_tile_cache();
    test_grid_scaling();
    random_tests(batches, 6);

    if (failures) {
        printf("FAILED: %d failure(s)\n", failures);
        return 1;
    }
    printf("PASS: all x5_gpu host tests matched the reference rasterizer\n");
    return 0;
}
