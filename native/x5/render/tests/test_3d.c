/* Host tests for the DS 3D compositor path (x5_3d.c) integrated with
 * x5_gpu.c.  The compositor now follows the X4 formula: integer 4/5 screen
 * scaling, unified 8bpp RGB256 tile pool (banks A-D), 192 256-colour
 * palettes (banks E/F/G), packed FIFO and bounded VBlank upload runs. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "x5_gpu.h"
#include "x5_3d.h"
#include "x5_3d_host.h"

extern uint16_t *x5_test_vram(void);

#define VRAM_W X5_VRAM_W
#define VRAM_H X5_VRAM_H
#define NPIX ((int)(VRAM_W * VRAM_H))

static int failures;
static void check(int cond, const char *what) {
    if (!cond) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* --------------------------------------------------------- mock 3D host -- */

static uint8_t host_arena[0xE0000] __attribute__((aligned(32)));
static uint8_t mock_tex[0x80000] __attribute__((aligned(32)));
static uint8_t mock_pal[0x18000] __attribute__((aligned(32)));
static unsigned upload_frame_bytes;
static unsigned upload_frame_calls;
static unsigned upload_total_bytes;
static unsigned upload_max_call_bytes;
static unsigned upload_bad_bank;
static unsigned upload_pal_bank_mask;
static unsigned upload_tile_slots;
static unsigned upload_pal_slots;
static unsigned upload_tex_chunk_over32;
static unsigned upload_pal_chunk_over16;

uint8_t *x5_3d_test_arena_base(void) { return host_arena; }
const uint16_t *x5_3d_test_vram(void) { return x5_test_vram(); }
uint8_t *x5_3d_test_bank_ptr(unsigned bank) {
    switch (bank) {
    case 0: return mock_tex + 0x00000;
    case 1: return mock_tex + 0x20000;
    case 2: return mock_tex + 0x40000;
    case 3: return mock_tex + 0x60000;
    case 4: return mock_pal + 0x00000;
    case 5: return mock_pal + 0x10000;
    case 6: return mock_pal + 0x14000;
    default: upload_bad_bank++; return mock_pal;
    }
}
void DC_FlushRange(const void *p, unsigned n) { (void)p; (void)n; }

/* --------------------------------------------------------- FIFO parser --- */

typedef struct {
    uint32_t texfmt, palfmt, poly;
    int type;
    int nverts;
    int16_t vx[4], vy[4], vu[4], vv[4];
    uint16_t vcol[4];
    uint16_t z;
} QRec;

#define MAXQ 2048
static QRec quads[MAXQ];
static int nquads;
static int parse_err;
static int submit_count;
static uint16_t last_clear;
static unsigned last_list_words;

static void parse_fifo(const uint32_t *list, unsigned words) {
    unsigned total, pos;
    uint32_t texfmt = 0, palfmt = 0, poly = 0, color = 0;
    int begin = -1, cnt = 0, have_uv = 0;
    int16_t pu = 0, pv = 0;
    QRec cur;
    if (words <= 1) return;
    if (!list) { parse_err++; return; }
    total = list[0] + 1u;
    if (total != words) { parse_err++; return; }
    pos = 1;
    memset(&cur, 0, sizeof cur);
    while (pos < total) {
        uint32_t ow = list[pos++];
        int j;
        for (j = 0; j < 4; j++) {
            unsigned opc = (ow >> (j * 8)) & 0xffu;
            if (!opc) continue;
            switch (opc) {
            case FIFO_TEX_FORMAT:
                if (pos >= total) { parse_err++; return; }
                texfmt = list[pos++];
                break;
            case FIFO_PAL_FORMAT:
                if (pos >= total) { parse_err++; return; }
                palfmt = list[pos++];
                break;
            case FIFO_POLY_FORMAT:
                if (pos >= total) { parse_err++; return; }
                poly = list[pos++];
                break;
            case FIFO_COLOR:
                if (pos >= total) { parse_err++; return; }
                color = list[pos++];
                break;
            case FIFO_TEX_COORD:
                if (pos >= total) { parse_err++; return; }
                {
                    uint32_t uv = list[pos++];
                    pu = (int16_t)(uv & 0xffffu);
                    pv = (int16_t)(uv >> 16);
                    have_uv = 1;
                }
                break;
            case FIFO_BEGIN:
                if (pos >= total) { parse_err++; return; }
                begin = (int)list[pos++];
                cnt = 0;
                memset(&cur, 0, sizeof cur);
                cur.type = begin;
                cur.texfmt = texfmt;
                cur.palfmt = palfmt;
                cur.poly = poly;
                break;
            case FIFO_VERTEX16:
            case FIFO_VERTEX_XY: {
                uint32_t xy;
                int16_t z = 0;
                if (pos >= total) { parse_err++; return; }
                xy = list[pos++];
                if (opc == FIFO_VERTEX16) {
                    if (pos >= total) { parse_err++; return; }
                    z = (int16_t)list[pos++];
                }
                if (begin < 0 || cnt >= 4) { parse_err++; break; }
                cur.vx[cnt] = (int16_t)(xy & 0xffffu);
                cur.vy[cnt] = (int16_t)(xy >> 16);
                cur.vu[cnt] = have_uv ? pu : 0;
                cur.vv[cnt] = have_uv ? pv : 0;
                cur.vcol[cnt] = (uint16_t)color;
                if (cnt == 0) cur.z = (uint16_t)z;
                have_uv = 0;
                cnt++;
                if (cnt == ((begin == GL_QUADS) ? 4 : 3)) {
                    cur.nverts = cnt;
                    if (nquads < MAXQ) quads[nquads++] = cur;
                    else parse_err++;
                    cnt = 0;
                    begin = -1;
                }
                break;
            }
            default:
                parse_err++;
                break;
            }
        }
    }
    if (have_uv) parse_err++;
    if (cnt != 0) parse_err++;
}

void x5_3d_host_init(void) {
    memset(mock_tex, 0, sizeof mock_tex);
    memset(mock_pal, 0, sizeof mock_pal);
    nquads = 0;
    parse_err = 0;
    submit_count = 0;
    last_clear = 0;
    last_list_words = 0;
}
void x5_3d_host_wait_window(void) {}
void x5_3d_host_upload(unsigned bank, const uint8_t *src, uint8_t *dst,
                       unsigned bytes) {
    unsigned slots = (bank < 4u) ? bytes / 256u : bytes / 512u;
    memcpy(dst, src, bytes);
    upload_frame_bytes += bytes;
    upload_frame_calls++;
    if (bytes > upload_max_call_bytes) upload_max_call_bytes = bytes;
    if (bank < 4u) {
        upload_tile_slots += slots;
        if (slots > 32) upload_tex_chunk_over32++;
        if (bytes != slots * 256u) upload_bad_bank++;
    } else {
        upload_pal_slots += slots;
        if (slots > 16) upload_pal_chunk_over16++;
        if (bytes != slots * 512u || bank > 6u) upload_bad_bank++;
        upload_pal_bank_mask |= 1u << bank;
    }
}
void x5_3d_host_enter_3d(void) {}
void x5_3d_host_submit(uint16_t clear_color, const uint32_t *list,
                       unsigned words) {
    submit_count++;
    last_clear = clear_color;
    last_list_words = words;
    nquads = 0;
    parse_err = 0;
    if (words > 1) parse_fifo(list, words);
}

/* ------------------------------------------------------ platform stubs --- */

static int video_init_calls;
static int sw_present_calls;
void x5_platform_video_init(void) { video_init_calls++; }
void x5_platform_present(const uint16_t *vram, int x, int y, int w, int h,
                         int on) {
    (void)vram; (void)x; (void)y; (void)w; (void)h; (void)on;
    sw_present_calls++;
}

/* ------------------------------------------------------------ OT arena --- */

#define OT_ARENA_BASE 0x02100000u
#define OT_ARENA_END  0x02200000u
#define MAX_NODES 8192
static uintptr_t ot_pkt_next;
static uintptr_t ot_node_addr[MAX_NODES];
static int ot_node_len[MAX_NODES];
static int ot_node_count;

static void ot_begin(void) {
    ot_pkt_next = OT_ARENA_BASE;
    ot_node_count = 0;
}
static uint32_t *ot_node(const uint32_t *words, int len) {
    uintptr_t p = (ot_pkt_next + 7) & ~(uintptr_t)7;
    uint32_t *w = (uint32_t *)(p + 4);
    int i;
    if (ot_node_count >= MAX_NODES || p + 4 + (uintptr_t)len * 4 >= OT_ARENA_END) {
        printf("FAIL: OT arena overflow\n");
        exit(2);
    }
    for (i = 0; i < len; i++) w[i] = words[i];
    ot_pkt_next = p + 4 + (uintptr_t)len * 4;
    ot_node_addr[ot_node_count] = p;
    ot_node_len[ot_node_count] = len;
    ot_node_count++;
    return w;
}
static void ot_cmd(const uint32_t *w, int len) { ot_node(w, len); }
static void ot_cmd1(uint32_t a) { ot_node(&a, 1); }
static const void *ot_end(void) {
    int i;
    if (!ot_node_count) {
        uint32_t *term = (uint32_t *)OT_ARENA_BASE;
        *term = 0x00FFFFFFu;
        return term;
    }
    for (i = 0; i < ot_node_count; i++) {
        uintptr_t next = (i + 1 < ot_node_count) ? ot_node_addr[i + 1] : 0xFFFFFFu;
        *(uint32_t *)ot_node_addr[i] =
            ((uint32_t)ot_node_len[i] << 24) | ((uint32_t)next & 0xFFFFFFu);
    }
    return (const void *)ot_node_addr[0];
}

static uint32_t enc_xy(int x, int y) {
    return ((uint32_t)(x & 0x7ff)) | ((uint32_t)(y & 0x7ff) << 16);
}

/* ------------------------------------------------------------ env setup -- */

static uint8_t draw_env[0x40] __attribute__((aligned(4)));
static uint8_t disp_env[0x40] __attribute__((aligned(4)));

static void setup_env(int draw_y, int r, int g, int b) {
    int16_t *s = (int16_t *)draw_env;
    int16_t *d = (int16_t *)disp_env;
    memset(draw_env, 0, sizeof draw_env);
    memset(disp_env, 0, sizeof disp_env);
    s[0] = 0; s[1] = (int16_t)draw_y; s[2] = 320; s[3] = 240;
    s[4] = 0; s[5] = (int16_t)draw_y;
    draw_env[0x14] = 0x1e; draw_env[0x15] = 0;
    draw_env[0x16] = 0; draw_env[0x17] = 1;
    draw_env[0x18] = 1; draw_env[0x19] = (uint8_t)r;
    draw_env[0x1A] = (uint8_t)g; draw_env[0x1B] = (uint8_t)b;
    d[0] = 0; d[1] = 0; d[2] = 320; d[3] = 240;
    x5svc_PutDispEnv(disp_env);
    x5svc_PutDrawEnv(draw_env);
}

static void frame_reset_stats(void) {
    sw_present_calls = 0;
    submit_count = 0;
    nquads = 0;
    parse_err = 0;
    upload_frame_bytes = 0;
    upload_frame_calls = 0;
    upload_max_call_bytes = 0;
    upload_bad_bank = 0;
    upload_pal_bank_mask = 0;
    upload_tile_slots = 0;
    upload_pal_slots = 0;
    upload_tex_chunk_over32 = 0;
    upload_pal_chunk_over16 = 0;
    last_list_words = 0;
}

static void frame_run(const void *ot, int bg_r, int bg_g, int bg_b) {
    frame_reset_stats();
    setup_env(0, bg_r, bg_g, bg_b);
    x5svc_DrawOTag(ot);
    x5_gpu_present(1, 0);
    upload_total_bytes += upload_frame_bytes;
}

/* ------------------------------------------------------ texture helpers -- */

static void clear_texture_vram(void) {
    uint16_t *v = x5_test_vram();
    memset(v, 0, (size_t)NPIX * 2);
    x5_3d_cache_invalidate_all();
}

static unsigned tex_slot(const QRec *q) {
    return (unsigned)(q->texfmt & 0xffffu) / 32u;
}
static unsigned tex_addr(const QRec *q) { return tex_slot(q) * 256u; }
static unsigned pal_slot(const QRec *q) { return (unsigned)(q->palfmt & 0x1fffu) / 32u; }
static unsigned pal_addr(const QRec *q) { return pal_slot(q) * 512u; }

static int dsx(int x) {
    int p = x * 4;
    return 32 + (p >= 0 ? p / 5 : -((-p + 4) / 5));
}
static int dsy(int y) {
    int p = y * 4;
    return 24 + (p >= 0 ? p / 5 : -((-p + 4) / 5));
}

static uint16_t gpu_pal_data(const uint16_t *v, int is8, uint16_t clut,
                             uint16_t out[256], uint8_t *swap_out,
                             uint8_t *transparent_out) {
    int colors = is8 ? 256 : 16;
    int cy = (clut >> 6) & 511;
    int cx = (clut & 63) * 16;
    uint16_t orig[256];
    uint32_t zero = 0;
    int i, sw = 0;
    memset(out, 0, 256 * sizeof(uint16_t));
    for (i = 0; i < colors; i++) {
        uint16_t o = v[cy * VRAM_W + ((cx + i) & 1023)];
        orig[i] = o;
        out[i] = (uint16_t)(o & 0x7fff);
        if (!o) zero = 1;
    }
    if (orig[0] != 0 && zero) {
        for (i = 1; i < colors; i++) if (!orig[i]) { sw = i; break; }
    }
    if (sw) { out[sw] = out[0]; out[0] = 0; }
    *swap_out = (uint8_t)sw;
    *transparent_out = (uint8_t)(zero ? 1 : 0);
    return (uint16_t)zero;
}

static void ref_decode4(uint16_t tpage, int u4, int v4, uint16_t clut,
                        uint8_t out[256]) {
    const uint16_t *v = x5_test_vram();
    int cy = (clut >> 6) & 511;
    int cx = (clut & 63) * 16;
    uint16_t orig[16];
    uint8_t mapv[16];
    int sw = 0, i, py, k;
    for (i = 0; i < 16; i++) {
        orig[i] = v[cy * VRAM_W + ((cx + i) & 1023)];
        if (!orig[i] && i) sw = sw ? sw : i;
    }
    if (!orig[0] || !sw) sw = 0;
    if (sw) {
        for (i = 0; i < 16; i++) {
            if (!orig[i]) mapv[i] = 0;
            else if (i == 0) mapv[i] = (uint8_t)sw;
            else mapv[i] = (uint8_t)i;
        }
    } else {
        for (i = 0; i < 16; i++) mapv[i] = orig[i] ? (uint8_t)i : 0;
    }
    {
        int tx = (tpage & 15) * 64;
        int tyb = ((tpage >> 4) & 1) * 256;
        int sx = tx + u4 * 4;
        int sy = tyb + v4 * 16;
        memset(out, 0, 256);
        for (py = 0; py < 16; py++) {
            const uint16_t *r = v + (sy + py) * VRAM_W + sx;
            for (k = 0; k < 8; k++) {
                uint16_t w16 = r[k >> 1];
                uint8_t b = (k & 1) ? (uint8_t)(w16 >> 8) : (uint8_t)w16;
                out[py * 16 + 2 * k] = mapv[b & 15u];
                out[py * 16 + 2 * k + 1] = mapv[b >> 4];
            }
        }
    }
}

static void ref_decode8(uint16_t tpage, int u4, int v4, uint16_t clut,
                        uint8_t out[256]) {
    const uint16_t *v = x5_test_vram();
    int cy = (clut >> 6) & 511;
    int cx = (clut & 63) * 16;
    uint16_t orig[256];
    uint32_t zero[8];
    int sw = 0, i, py, k;
    memset(zero, 0, sizeof zero);
    for (i = 0; i < 256; i++) {
        orig[i] = v[cy * VRAM_W + ((cx + i) & 1023)];
        if (!orig[i]) zero[i >> 5] |= 1u << (i & 31);
    }
    if (orig[0] != 0) {
        for (i = 1; i < 256; i++) if (!orig[i]) { sw = i; break; }
    }
    {
        int tx = (tpage & 15) * 64;
        int tyb = ((tpage >> 4) & 1) * 256;
        int sx0 = tx + u4 * 8;
        int sy = tyb + v4 * 16;
        for (py = 0; py < 16; py++) {
            const uint16_t *r = v + (sy + py) * VRAM_W;
            for (k = 0; k < 8; k++) {
                uint16_t w16 = r[(sx0 + k) & 1023];
                unsigned a = w16 & 255u, b = w16 >> 8;
                unsigned ma = (zero[a >> 5] & (1u << (a & 31))) ? 0 :
                              (a == 0 && sw ? (unsigned)sw : a);
                unsigned mb = (zero[b >> 5] & (1u << (b & 31))) ? 0 :
                              (b == 0 && sw ? (unsigned)sw : b);
                out[py * 16 + 2 * k] = (uint8_t)ma;
                out[py * 16 + 2 * k + 1] = (uint8_t)mb;
            }
        }
    }
}

/* --------------------------------------------------------------- tests --- */

static void test_sprite4_fifo(void) {
    uint16_t *v = x5_test_vram();
    uint8_t exp[256];
    uint16_t palexp[256];
    uint8_t swap = 0, transp = 0;
    uint32_t words[3];
    int py, k;
    printf("test: 4bpp raw sprite -> RGB256 tile, palette, integer 4/5 coords\n");
    clear_texture_vram();
    for (py = 0; py < 16; py++) {
        for (k = 0; k < 4; k++) {
            int b0 = (py + k * 4) & 15;
            int b1 = (py + k * 4 + 1) & 15;
            int b2 = (py + k * 4 + 2) & 15;
            int b3 = (py + k * 4 + 3) & 15;
            v[py * VRAM_W + 320 + k] =
                (uint16_t)(b0 | (b1 << 4) | (b2 << 8) | (b3 << 12));
        }
    }
    v[480 * VRAM_W + 0] = 0x1234;
    v[480 * VRAM_W + 5] = 0x0000;
    for (k = 1; k < 16; k++) {
        if (k != 5) v[480 * VRAM_W + k] = (uint16_t)((k * 0x0421) & 0x7fff);
    }
    gpu_pal_data(v, 0, 0x7800, palexp, &swap, &transp);
    ref_decode4(0x25, 0, 0, 0x7800, exp);

    ot_begin();
    ot_cmd1(0xE1000025u);
    words[0] = 0x7D000000u;
    words[1] = enc_xy(10, 20);
    words[2] = 0u | (0u << 8) | (0x7800u << 16);
    ot_cmd(words, 3);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && sw_present_calls == 0, "sprite4 GPU submit");
    check(parse_err == 0 && nquads == 1, "sprite4 FIFO one quad");
    if (nquads == 1) {
        const QRec *q = &quads[0];
        unsigned addr = tex_addr(q), paddr = pal_addr(q);
        check(((q->texfmt >> 26) & 7u) == 4u, "sprite4 GL_RGB256 format");
        check(((q->texfmt >> 20) & 7u) == 1u && ((q->texfmt >> 23) & 7u) == 1u,
              "sprite4 16x16 size bits");
        check((q->texfmt & (1u << 29)) != 0, "sprite4 color0 transparent bit");
        check((q->palfmt & 31u) == 0, "sprite4 PAL_FORMAT 32-unit aligned");
        check(q->nverts == 4 && q->type == GL_QUADS, "sprite4 quad");
        check(q->vx[0] == dsx(10) && q->vy[0] == dsy(20), "sprite4 TL scaled");
        check(q->vx[1] == dsx(26) && q->vy[1] == dsy(20), "sprite4 TR scaled");
        check(q->vx[2] == dsx(26) && q->vy[2] == dsy(36), "sprite4 BR scaled");
        check(q->vx[3] == dsx(10) && q->vy[3] == dsy(36), "sprite4 BL scaled");
        check(q->vx[0] >= 32 && q->vx[2] <= 288 &&
              q->vy[0] >= 24 && q->vy[2] <= 216, "sprite4 inside viewport box");
        check(q->vu[0] == 0 && q->vv[0] == 0, "sprite4 UV TL 0,0");
        check(q->vu[1] == 256 && q->vv[1] == 0, "sprite4 UV TR 256,0");
        check(q->vu[2] == 256 && q->vv[2] == 256, "sprite4 UV BR 256,256");
        check(q->vu[3] == 0 && q->vv[3] == 256, "sprite4 UV BL 0,256");
        check(q->vcol[0] == 32767u, "sprite4 white vertex color");
        check(((q->poly >> 16) & 31u) == 31u, "sprite4 opaque alpha");
        check(addr + 256 <= sizeof mock_tex && memcmp(mock_tex + addr, exp, 256) == 0,
              "sprite4 8bpp tile bytes");
        check(paddr + 512 <= sizeof mock_pal &&
              memcmp(mock_pal + paddr, palexp, 512) == 0, "sprite4 palette bytes");
        check(upload_tex_chunk_over32 == 0 && upload_pal_chunk_over16 == 0 &&
              upload_bad_bank == 0, "sprite4 upload bounds");
    }
    /* Identical second frame: cache hits, no uploads. */
    ot_begin();
    ot_cmd1(0xE1000025u);
    words[0] = 0x7D000000u; words[1] = enc_xy(10, 20);
    words[2] = 0u | (0u << 8) | (0x7800u << 16);
    ot_cmd(words, 3);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && sw_present_calls == 0, "sprite4 hit submit");
    check(upload_frame_bytes == 0 && upload_frame_calls == 0, "sprite4 hit no upload");
    {
        X5Gpu3dStats st;
        x5_3d_get_stats(&st);
        check(st.cache_hits >= 1 && st.cache_misses >= 1, "cache stats counted");
    }
}

static void test_sprite8(void) {
    uint16_t *v = x5_test_vram();
    uint8_t exp[256];
    uint16_t palexp[256];
    uint8_t swap = 0, transp = 0;
    uint32_t words[3];
    int py, k;
    printf("test: 8bpp raw sprite -> RGB256 tile + 256-colour palette\n");
    clear_texture_vram();
    for (py = 0; py < 16; py++) {
        for (k = 0; k < 8; k++) {
            unsigned idx0 = (unsigned)((py * 16 + 2 * k) % 14);
            unsigned idx1 = (unsigned)((py * 16 + 2 * k + 1) % 14);
            if ((py + k) % 7 == 0) idx0 = 7;
            if ((py + k) % 11 == 0) idx1 = 0;
            v[(256 + 32 + py) * VRAM_W + (704 + 8 + k)] =
                (uint16_t)(idx0 | (idx1 << 8));
        }
    }
    v[487 * VRAM_W + 0] = 0x7fff;
    v[487 * VRAM_W + 7] = 0x0000;
    v[487 * VRAM_W + 9] = 0x0000;
    for (k = 1; k < 256; k++) {
        if (k != 7 && k != 9)
            v[487 * VRAM_W + k] = (uint16_t)((k * 73 + 5) & 0x7fff);
    }
    gpu_pal_data(v, 1, 0x79c0, palexp, &swap, &transp);
    ref_decode8(0xbb, 1, 2, 0x79c0, exp);
    ot_begin();
    ot_cmd1(0xE10000bbu);
    words[0] = 0x7D000000u;
    words[1] = enc_xy(40, 30);
    words[2] = 16u | (32u << 8) | (0x79c0u << 16);
    ot_cmd(words, 3);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && sw_present_calls == 0, "sprite8 GPU submit");
    check(parse_err == 0 && nquads == 1, "sprite8 one quad");
    if (nquads == 1) {
        const QRec *q = &quads[0];
        unsigned addr = tex_addr(q), paddr = pal_addr(q);
        check(((q->texfmt >> 26) & 7u) == 4u, "sprite8 GL_RGB256");
        check((q->texfmt & (1u << 29)) != 0, "sprite8 color0 transparent bit");
        check(q->vu[0] == 0 && q->vu[1] == 256 && q->vv[2] == 256,
              "sprite8 UV 0..256");
        check(memcmp(mock_tex + addr, exp, 256) == 0, "sprite8 tile bytes");
        check(memcmp(mock_pal + paddr, palexp, 512) == 0, "sprite8 palette bytes");
    }
}

static void test_adjacent_and_raw_quad(void) {
    uint16_t *v = x5_test_vram();
    uint32_t words[9];
    int i;
    printf("test: adjacent sprite edges, 0x2D flipped raw quad split\n");
    clear_texture_vram();
    for (i = 0; i < 1024; i++) {
        v[i] = 0x1111;
        v[480 * VRAM_W + i] = (uint16_t)((i * 37) & 0x7fff);
        v[481 * VRAM_W + i] = (uint16_t)((i * 53) & 0x7fff);
    }
    v[480 * VRAM_W + 0] = 0;
    for (i = 0; i < 16; i++) v[480 * VRAM_W + 192 + i] = (uint16_t)(0x001f * (i & 15));

    /* 0x65 variable-width sprite 32x16 = two tile blocks sharing one edge. */
    ot_begin();
    ot_cmd1(0xE1000000u);
    words[0] = 0x65000000u;
    words[1] = enc_xy(10, 20);
    words[2] = 0u | (0u << 8) | (0x7800u << 16);
    words[3] = 32u | (16u << 16);
    ot_cmd(words, 4);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && parse_err == 0 && nquads == 2, "0x65 split two quads");
    if (nquads == 2) {
        const QRec *a = &quads[0], *b = &quads[1];
        check(a->vx[1] == b->vx[0], "adjacent quads share exact right/left x");
        check(a->vx[0] == dsx(10) && a->vx[1] == dsx(26), "0x65 q0 x scaled");
        check(b->vx[1] == dsx(42), "0x65 q1 right x");
        check(a->vy[2] == b->vy[2] && a->vy[0] == dsy(20), "0x65 y scaled");
        check(a->vu[0] == 0 && a->vu[1] == 256, "0x65 q0 UV 0..256");
        check(b->vu[0] == 0 && b->vu[1] == 256, "0x65 q1 UV 0..256");
    }

    /* Flipped 16px-wide raw quad: u 47..31 crosses the 16-texel block at
     * the last pixel, so it must split into two tile quads with UV 0..256. */
    ot_begin();
    ot_cmd1(0xE1000027u);
    words[0] = 0x2D000000u;
    words[1] = enc_xy(103, 120);
    words[2] = 47u | (0u << 8) | (0x784cu << 16);
    words[3] = enc_xy(119, 120);
    words[4] = 31u | (0u << 8) | (0x0027u << 16);
    words[5] = enc_xy(103, 136);
    words[6] = 47u | (16u << 8);
    words[7] = enc_xy(119, 136);
    words[8] = 31u | (16u << 8);
    ot_cmd(words, 9);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && parse_err == 0 && nquads == 2,
          "flipped raw quad splits at texel block");
    if (nquads == 2) {
        const QRec *a = &quads[0], *b = &quads[1];
        check(a->vx[0] == dsx(103) && a->vx[1] == dsx(118), "flip run0 x");
        check(b->vx[0] == dsx(118) && b->vx[1] == dsx(119), "flip run1 x");
        check(a->vx[1] == b->vx[0], "flip runs share exact edge");
        check(a->vu[0] == 240 && a->vu[1] == 0, "flip run0 U 240..0");
        check(b->vu[0] == 256 && b->vu[1] == 240, "flip run1 U 256..240");
        check(a->vv[0] == 0 && a->vv[2] == 256, "flip V 0..256");
        check(a->vu[0] >= 0 && a->vu[1] <= 256 && b->vu[1] >= 0,
              "flip UV stays in tile range");
        check(((a->texfmt >> 20) & 0xfffu) == ((b->texfmt >> 20) & 0xfffu),
              "flip runs share format/size bits");
        check(tex_slot(a) != tex_slot(b), "flip runs use two different tiles");
    }

    /* Unflipped 16x16 raw quad stays a single quad. */
    ot_begin();
    ot_cmd1(0xE1000027u);
    words[0] = 0x2D000000u;
    words[1] = enc_xy(10, 10);
    words[2] = 0u | (0u << 8) | (0x784cu << 16);
    words[3] = enc_xy(26, 10);
    words[4] = 16u | (0u << 8) | (0x0027u << 16);
    words[5] = enc_xy(10, 26);
    words[6] = 0u | (16u << 8);
    words[7] = enc_xy(26, 26);
    words[8] = 16u | (16u << 8);
    ot_cmd(words, 9);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && parse_err == 0 && nquads == 1,
          "unflipped raw quad one quad");
    if (nquads == 1) {
        const QRec *q = &quads[0];
        check(q->vx[0] == dsx(10) && q->vx[2] == dsx(26), "raw quad x scaled");
        check(q->vu[0] == 0 && q->vu[1] == 256 && q->vv[2] == 256,
              "raw quad UV 0..256");
    }
}

static void test_solid_and_fades(void) {
    uint32_t words[8];
    printf("test: solid gouraud/semi quads, ABR2 fade, draw order\n");
    clear_texture_vram();
    /* ABR2 grayscale subtract fade -> black alpha 1 fullscreen. */
    ot_begin();
    ot_cmd1(0xE1000045u);
    words[0] = 0x62171717u;
    words[1] = enc_xy(0, 0);
    words[2] = 320u | (240u << 16);
    ot_cmd(words, 3);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && sw_present_calls == 0, "fade GPU submit");
    check(parse_err == 0 && nquads == 1, "fade one quad");
    if (nquads == 1) {
        const QRec *q = &quads[0];
        check(q->texfmt == 0, "fade untextured TEX_FORMAT 0");
        check(q->vx[0] == 32 && q->vy[0] == 24 &&
              q->vx[2] == 288 && q->vy[2] == 216, "fade fullscreen scaled box");
        check(q->vcol[0] == 0, "fade black");
        check(((q->poly >> 16) & 31u) == 1u, "fade alpha 1");
        check(((q->poly >> 24) & 63u) != 0, "fade translucent poly id");
    }
    /* Color 0 ABR2 fade is a no-op. */
    ot_begin();
    ot_cmd1(0xE1000045u);
    words[0] = 0x62000000u;
    words[1] = enc_xy(0, 0);
    words[2] = 320u | (240u << 16);
    ot_cmd(words, 3);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && parse_err == 0 && nquads == 0, "fade zero no-op");

    /* 0x3A semi gouraud quad ABR0: PS1 order TL,TR,BL,BR -> GL TL,TR,BR,BL. */
    ot_begin();
    ot_cmd1(0xE1000000u);
    words[0] = 0x3A00FF00u;
    words[1] = enc_xy(0, 0);
    words[2] = 0x78FF0000u;
    words[3] = enc_xy(160, 0);
    words[4] = 0x0000FFFFu;
    words[5] = enc_xy(0, 80);
    words[6] = 0x00FFFFFFu;
    words[7] = enc_xy(160, 80);
    ot_cmd(words, 8);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && parse_err == 0 && nquads == 1, "3A submit");
    if (nquads == 1) {
        const QRec *q = &quads[0];
        check(q->type == GL_QUADS && q->nverts == 4, "3A quad");
        check(((q->poly >> 16) & 31u) == 15u, "3A alpha 15 (50%)");
        check(q->vcol[0] == 0x03e0u, "3A v0 green TL");
        check(q->vcol[1] == 0x7c00u, "3A v1 blue TR");
        check(q->vcol[2] == 0x7fffu, "3A v2 white BR (PS1 v3)");
        check(q->vcol[3] == 0x03ffu, "3A v3 yellow BL (PS1 v2)");
        check(q->vx[0] == 32 && q->vy[0] == 24, "3A TL scaled");
        check(q->vx[1] == dsx(160) && q->vy[1] == 24, "3A TR scaled");
        check(q->vx[2] == dsx(160) && q->vy[2] == dsy(80), "3A BR scaled");
        check(q->vx[3] == 32 && q->vy[3] == dsy(80), "3A BL scaled");
    }

    /* Draw order: later primitive in OT must be drawn later in FIFO. */
    clear_texture_vram();
    for (int i = 0; i < 1024; i++) {
        x5_test_vram()[i] = 0x1111;
        x5_test_vram()[480 * VRAM_W + i] = (uint16_t)((i * 37) & 0x7fff);
    }
    x5_test_vram()[480 * VRAM_W] = 0;
    ot_begin();
    ot_cmd1(0xE1000025u);
    words[0] = 0x60000000u; /* variable-size solid square, first */
    words[1] = enc_xy(10, 10);
    words[2] = 16u | (16u << 16);
    ot_cmd(words, 3);
    {
        uint32_t spr[3];
        spr[0] = 0x7D000000u; spr[1] = enc_xy(20, 20);
        spr[2] = 0u | (0u << 8) | (0x7800u << 16);
        ot_cmd(spr, 3);
    }
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && parse_err == 0 && nquads == 2, "order two quads");
    if (nquads == 2) {
        check(quads[0].texfmt == 0, "order: solid emitted first");
        check(quads[1].texfmt != 0, "order: sprite emitted after solid");
    }
}

static void test_loadimage_snapshot(void) {
    uint16_t *v = x5_test_vram();
    uint32_t words[3];
    uint16_t img[64 * 16];
    int py, k;
    printf("test: LoadImage snapshot preservation + texture/palette invalidation\n");
    clear_texture_vram();
    for (k = 0; k < 16; k++) v[480 * VRAM_W + k] = (uint16_t)(0x001f * k + 1);
    v[480 * VRAM_W + 0] = 0;
    for (py = 0; py < 16; py++)
        for (k = 0; k < 4; k++) v[py * VRAM_W + 320 + k] = (uint16_t)(0x1111 * (py & 7));
    ot_begin();
    ot_cmd1(0xE1000025u);
    words[0] = 0x7D000000u; words[1] = enc_xy(10, 20);
    words[2] = 0u | (0u << 8) | (0x7800u << 16);
    ot_cmd(words, 3);
    frame_reset_stats();
    setup_env(0, 0, 0, 0);
    x5svc_DrawOTag(ot_end());
    {
        int16_t rect[4] = { 320, 0, 64, 16 };
        for (k = 0; k < 64 * 16; k++) img[k] = 0x7777;
        x5svc_LoadImage(rect, img);
    }
    x5_gpu_present(1, 0);
    upload_total_bytes += upload_frame_bytes;
    check(submit_count == 1 && parse_err == 0 && nquads == 1, "snapshot present");
    if (nquads == 1) {
        unsigned addr = tex_addr(&quads[0]);
        int ok = 1;
        for (py = 0; py < 16 && ok; py++) {
            uint8_t b = (uint8_t)(py & 7);
            for (k = 0; k < 16; k++) if (mock_tex[addr + py * 16 + k] != b) ok = 0;
        }
        check(ok, "snapshot uploads old tile before present");
    }
    /* Next frame decodes the new texture data. */
    ot_begin();
    ot_cmd1(0xE1000025u);
    words[0] = 0x7D000000u; words[1] = enc_xy(10, 20);
    words[2] = 0u | (0u << 8) | (0x7800u << 16);
    ot_cmd(words, 3);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && parse_err == 0 && nquads == 1, "post-load frame");
    if (nquads == 1) {
        unsigned addr = tex_addr(&quads[0]);
        int ok = 1;
        for (py = 0; py < 16; py++)
            for (k = 0; k < 16; k++) if (mock_tex[addr + py * 16 + k] != 7) ok = 0;
        check(ok, "new frame decodes updated texture");
    }
    /* CLUT update invalidation. */
    {
        int16_t rect[4] = { 0, 480, 16, 1 };
        uint16_t row[16];
        for (k = 0; k < 16; k++) row[k] = (uint16_t)(0x7fff - k * 3);
        row[0] = 0;
        x5svc_LoadImage(rect, row);
    }
    ot_begin();
    ot_cmd1(0xE1000025u);
    words[0] = 0x7D000000u; words[1] = enc_xy(10, 20);
    words[2] = 0u | (0u << 8) | (0x7800u << 16);
    ot_cmd(words, 3);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && parse_err == 0 && nquads == 1, "palette update frame");
    if (nquads == 1) {
        unsigned paddr = pal_addr(&quads[0]);
        const uint16_t *up = (const uint16_t *)(mock_pal + paddr);
        check(up[1] == (uint16_t)(0x7fff - 3), "updated CLUT uploaded");
    }
}

static void test_upload_bounds_and_palette_banks(void) {
    uint16_t *v = x5_test_vram();
    uint32_t words[3];
    int i;
    printf("test: upload runs <=32 tiles, <=16 palettes, palette banks E/F/G\n");
    clear_texture_vram();
    for (i = 0; i < 1024; i++) {
        v[i] = 0x1111;
        v[100 * VRAM_W + i] = (uint16_t)((i * 17) & 0x7fff);
        v[256 * VRAM_W + i] = (uint16_t)((i * 29) & 0x7fff);
    }
    /* Frame with 96 distinct 4bpp tiles (same tile page, different u4/v4)
     * and 161 distinct palettes (rows 100..260 -> crosses E, F and G). */
    ot_begin();
    for (i = 0; i < 96; i++) {
        int u4 = i & 15, v4 = (i >> 4) & 15;
        ot_cmd1(0xE1000025u);
        words[0] = 0x7D000000u;
        words[1] = enc_xy((i & 15) * 16, (i >> 4) * 16);
        words[2] = (uint32_t)(u4 * 16) | ((uint32_t)(v4 * 16) << 8) |
                   ((uint32_t)(0x7800u + (i & 3) * 0x40) << 16);
        ot_cmd(words, 3);
    }
    for (i = 0; i < 161; i++) {
        uint16_t clut = (uint16_t)(((100 + i) << 6));
        ot_cmd1(0xE1000025u);
        words[0] = 0x7D000000u;
        words[1] = enc_xy((i & 15) * 16, (i >> 4) * 8);
        words[2] = 0u | (0u << 8) | ((uint32_t)clut << 16);
        ot_cmd(words, 3);
    }
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && sw_present_calls == 0, "big frame stays GPU");
    check(parse_err == 0 && nquads == 257, "big frame quad count");
    check(upload_tex_chunk_over32 == 0 && upload_pal_chunk_over16 == 0,
          "upload chunk bounds respected");
    check(upload_bad_bank == 0, "upload bank/bytes sane");
    check(upload_tile_slots >= 96, "uploaded at least 96 tiles");
    check(upload_pal_slots >= 161, "uploaded 161 palettes");
    check((upload_pal_bank_mask & (1u << 4)) &&
          (upload_pal_bank_mask & (1u << 5)) &&
          (upload_pal_bank_mask & (1u << 6)), "palettes uploaded to E, F and G");
    check(upload_max_call_bytes <= 8192, "upload call <= 8 KiB");
    /* Confirm slot 160 lands in mock bank G (contiguous mock layout). */
    if (nquads == 257) {
        const QRec *last = &quads[256];
        unsigned slot = pal_slot(last);
        check(slot >= 160 && slot < 192, "161st palette slot in G range");
        check(pal_addr(last) + 512 <= sizeof mock_pal, "palette slot in mock VRAM");
    }
}

static void test_capacity_two_frames(void) {
    uint16_t *v = x5_test_vram();
    uint32_t words[3];
    int fr, i;
    printf("test: 1100 distinct tiles per frame across two frames\n");
    clear_texture_vram();
    for (i = 0; i < 1024; i++) {
        v[i] = 0x1111;
        v[480 * VRAM_W + i] = (uint16_t)((i * 37) & 0x7fff);
    }
    v[480 * VRAM_W] = 0;
    for (fr = 0; fr < 2; fr++) {
        ot_begin();
        for (i = 0; i < 1100; i++) {
            int idx = i + fr * 1100;
            int u4 = idx & 15;
            int v4 = (idx >> 4) & 15;
            int tpage = 0x20 + ((idx >> 8) & 0x1f);
            if (tpage == 0x25) tpage = 0x26;
            ot_cmd1((uint32_t)(0xE1000000u | (uint32_t)tpage));
            words[0] = 0x7D000000u;
            words[1] = enc_xy((i & 15) * 16, ((i >> 4) & 7) * 16);
            words[2] = (uint32_t)(u4 * 16) | ((uint32_t)(v4 * 16) << 8) |
                       (0x7800u << 16);
            ot_cmd(words, 3);
        }
        frame_run(ot_end(), 0, 0, 0);
        check(submit_count == 1 && sw_present_calls == 0, "capacity frame GPU");
        check(parse_err == 0 && nquads == 1100, "capacity quad count");
        check(upload_tex_chunk_over32 == 0 && upload_bad_bank == 0,
              "capacity upload bounds");
    }
}

static void test_fallback(void) {
    uint32_t words[3];
    printf("test: unsupported primitive triggers software fallback + cooldown\n");
    clear_texture_vram();
    ot_begin();
    words[0] = 0x40000000u;
    words[1] = enc_xy(0, 0);
    words[2] = enc_xy(10, 10);
    ot_cmd(words, 3);
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 0 && sw_present_calls == 1, "line falls back to software");
    ot_begin();
    ot_cmd1(0xE1000025u);
    {
        uint32_t spr[3] = { 0x7D000000u, enc_xy(0, 0), 0x78000000u };
        ot_cmd(spr, 3);
    }
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 0 && sw_present_calls == 1, "cooldown frame 1 software");
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 0 && sw_present_calls == 1, "cooldown frame 2 software");
    frame_run(ot_end(), 0, 0, 0);
    check(submit_count == 1 && sw_present_calls == 0, "GPU resumes after cooldown");
    check(parse_err == 0 && nquads == 1, "resumed frame parse");
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    void *mem = mmap((void *)0x02000000u, 0x01000000u, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (mem == MAP_FAILED || mem != (void *)0x02000000u) {
        perror("mmap 0x02000000");
        return 2;
    }
    memset(mem, 0, 0x01000000u);
    x5_gpu_init();
    check(video_init_calls == 1, "video init called");
    test_sprite4_fifo();
    test_sprite8();
    test_adjacent_and_raw_quad();
    test_solid_and_fades();
    test_loadimage_snapshot();
    test_upload_bounds_and_palette_banks();
    test_capacity_two_frames();
    test_fallback();
    if (failures) {
        printf("FAILED: %d check(s)\n", failures);
        return 1;
    }
    printf("PASS: all x5_3d host tests passed\n");
    return 0;
}
