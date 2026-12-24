/* PS1 GPU software renderer + PSY-Q GPU services for the native X5 DSi port.
 *
 * Ported from mmx4-decomp psyz sdl3_software.c (software rasterizer) and
 * libgpu.c (GP0/ordering-table dispatch).  PS1 VRAM lives at the fixed DSi
 * extended RAM address 0x02A00000 (1024x512x16bpp = 1 MiB).
 *
 * Ordering-table layout (verified against native/x5/emulator.py and
 * build/emu-logs/ot_probe4.log):
 *   node p:  word0 = tag = (len << 24) | (next_addr & 0xFFFFFF)
 *            word1..word[len] = GPU packet words
 *   len counts the packet words AFTER the tag.  For primitives, word1 is the
 *   color/code word (GP0 opcode in bits 24..31, RGB in bits 0..23) followed by
 *   the vertex/UV words, exactly what libgpu DispatchPackets()/Draw_PushPrim()
 *   expect.  For DR_ENV commands (E1..E6) word1.. are the command words.  The
 *   list terminates on the node whose *next* address field is 0xFFFFFF; that
 *   node is processed first (GPU_Enqueue checks env->len before isendprim).
 *
 * Rendering is immediate.  Rasterization follows sdl3_software.c exactly
 * (3x3 subpixel-style edge Test at integer centers, top-left fill rule,
 * barycentric floor interpolation, dither, ABR blending, mask bits, texture
 * window, 4/8/16bpp CLUT textures, raw textures).  Triangle edge weights are
 * stepped incrementally and attribute interpolation uses exact 32-bit
 * reciprocal division with a one-step correction, avoiding per-pixel 64-bit
 * divisions on ARM9.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "x5_gpu.h"
#include "x5_psx.h"

#define VRAM_W X5_VRAM_W
#define VRAM_H X5_VRAM_H

#ifdef X5_GPU_HOST_TEST
/* Host unit tests supply a regular array instead of the DSi absolute VRAM. */
static uint16_t host_vram[X5_VRAM_W * X5_VRAM_H] __attribute__((aligned(32)));
#define VRAM host_vram
uint16_t *x5_test_vram(void) { return host_vram; }
#else
#define VRAM ((uint16_t *)(uintptr_t)X5_VRAM_BASE)
#endif

#if defined(__arm__) && !defined(X5_GPU_NO_ARM_ATTR)
#define X5_HOT __attribute__((target("arm"), optimize("O2")))
#else
#define X5_HOT
#endif

#define X5_AI static inline __attribute__((always_inline))

typedef struct { int x, y; } Point;
typedef struct {
    int x, y;
    int u, v;
    int r, g, b;
} SwVertex;

#define SEMITRANSP 0x02
#define TEXTURED 0x04
#define EXTRA_VERTEX 0x08
#define GOURAUD 0x10
#define TRIANGLE 0x20

/* Fast-path limit: 255 * area must fit in uint32_t for the exact reciprocal
 * interpolation, and (256 * area) must not wrap.  16,000,000 < 2^32 / 256. */
#define FAST_AREA_LIMIT 16000000

/* Platform hooks (strong implementation in x5_ds_video.c, stubs in host tests). */
extern void x5_platform_video_init(void);
extern void x5_platform_present(const uint16_t *vram, int x, int y, int w,
                                int h, int disp_on);

/* ------------------------------------------------------------------ state -- */

static Point display_area;
static Point display_size = { 320, 240 };
static Point draw_offset;
static Point draw_area_start;
static Point draw_area_end = { (int)VRAM_W - 1, (int)VRAM_H - 1 };
static uint16_t cur_tpage;
static uint8_t twin_and_x = 0xff;
static uint8_t twin_and_y = 0xff;
static uint8_t twin_or_x;
static uint8_t twin_or_y;
static int set_mask_bit;
static int preserve_masked;
static unsigned grid_source = 1;
static unsigned grid_target = 1;
static int gpu_dither;
static int disp_on = 1;
static int disp_inter;
static int disp_rgb24;
static uint16_t move_row[VRAM_W];

#ifdef X5_GPU_HOST_TEST
void x5_test_set_grid(unsigned source_width, unsigned target_width) {
    grid_source = source_width;
    grid_target = target_width;
}
#endif

/* ---------------------------------------------------------------- helpers -- */

X5_AI int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
X5_AI int iabs(int v) { return v < 0 ? -v : v; }
X5_AI int Sign11(int value) {
    value &= 0x7ff;
    return (value ^ 0x400) - 0x400;
}
X5_AI int Min3(int a, int b, int c) {
    int m = a < b ? a : b;
    return m < c ? m : c;
}
X5_AI int Max3(int a, int b, int c) {
    int m = a > b ? a : b;
    return m > c ? m : c;
}
X5_AI int Clamp5(int value) { return clampi(value, 0, 31); }

X5_AI uint16_t PackColor(int r, int g, int b, int mask) {
    return (uint16_t)(Clamp5(r) | (Clamp5(g) << 5) | (Clamp5(b) << 10) |
                      (mask ? 0x8000 : 0));
}

/* Semi-transparent blend of `src` over `dst` (no clip/mask handling). */
X5_AI uint16_t BlendPixel(uint16_t src, uint16_t dst, int abr) {
    int sr = src & 31;
    int sg = (src >> 5) & 31;
    int sb = (src >> 10) & 31;
    int dr = dst & 31;
    int dg = (dst >> 5) & 31;
    int db = (dst >> 10) & 31;
    switch (abr & 3) {
    case 0:
        sr = (sr + dr) >> 1;
        sg = (sg + dg) >> 1;
        sb = (sb + db) >> 1;
        break;
    case 1:
        sr += dr;
        sg += dg;
        sb += db;
        break;
    case 2:
        sr = dr - sr;
        sg = dg - sg;
        sb = db - sb;
        break;
    default:
        sr = dr + (sr >> 2);
        sg = dg + (sg >> 2);
        sb = db + (sb >> 2);
        break;
    }
    return PackColor(sr, sg, sb, (src & 0x8000) != 0);
}

/* WritePixel core for callers that already clipped to the draw area/VRAM. */
X5_AI void WritePixelFast(uint16_t *out, uint16_t src, int semi, int abr,
                                  int pm, int sm) {
    if (pm && (*out & 0x8000)) return;
    if (semi) src = BlendPixel(src, *out, abr);
    *out = (uint16_t)(src | (sm ? 0x8000u : 0u));
}

typedef struct {
    int tx;
    int ty_base;
    int depth;
    int clut_x;
    int clut_y;
    uint8_t and_x, or_x, and_y, or_y;
} TexInfo;

X5_AI TexInfo MakeTexInfo(uint16_t tpage, uint16_t clut) {
    TexInfo t;
    t.tx = (tpage & 0xf) * 64;
    t.ty_base = ((tpage >> 4) & 1) * 256;
    t.depth = (tpage >> 7) & 3;
    t.clut_x = (clut & 0x3f) * 16;
    t.clut_y = (clut >> 6) & 511;
    t.and_x = twin_and_x;
    t.or_x = twin_or_x;
    t.and_y = twin_and_y;
    t.or_y = twin_or_y;
    return t;
}

X5_AI uint16_t SampleTex(const TexInfo *ti, int u, int v) {
    int row;
    u = ((u & ti->and_x) | ti->or_x) & 0xff;
    v = ((v & ti->and_y) | ti->or_y) & 0xff;
    row = ti->ty_base + v;
    if (ti->depth == 0) {
        uint16_t packed =
            VRAM[row * VRAM_W + ((ti->tx + (u >> 2)) & 1023)];
        int index = (packed >> ((u & 3) << 2)) & 15;
        return VRAM[ti->clut_y * VRAM_W + ((ti->clut_x + index) & 1023)];
    }
    if (ti->depth == 1) {
        uint16_t packed =
            VRAM[row * VRAM_W + ((ti->tx + (u >> 1)) & 1023)];
        int index = (packed >> ((u & 1) << 3)) & 255;
        return VRAM[ti->clut_y * VRAM_W + ((ti->clut_x + index) & 1023)];
    }
    return VRAM[row * VRAM_W + ((ti->tx + u) & 1023)];
}

X5_AI uint16_t SampleTex4(const uint16_t *trow, const uint16_t *crow,
                                  int tx, int clut_x, int u) {
    uint16_t packed = trow[(tx + (u >> 2)) & 1023];
    int index = (packed >> ((u & 3) << 2)) & 15;
    return crow[(clut_x + index) & 1023];
}

X5_AI uint16_t SampleTex8(const uint16_t *trow, const uint16_t *crow,
                                  int tx, int clut_x, int u) {
    uint16_t packed = trow[(tx + (u >> 1)) & 1023];
    int index = (packed >> ((u & 1) << 3)) & 255;
    return crow[(clut_x + index) & 1023];
}

X5_AI uint16_t SampleTex16(const uint16_t *trow, int tx, int u) {
    return trow[(tx + u) & 1023];
}

static const int8_t dither[4][4] = {
    { -4, 0, -3, 1 }, { 2, -2, 3, -1 }, { -3, 1, -4, 0 }, { 3, -1, 2, -2 }
};

X5_AI uint16_t ShadeTexel(uint16_t texel, int r, int g, int b, int raw,
                                  int x, int y, int do_dither) {
    int tr, tg, tb;
    if (raw) return texel;
    tr = texel & 31;
    tg = (texel >> 5) & 31;
    tb = (texel >> 10) & 31;
    if (do_dither) {
        int d = dither[y & 3][x & 3];
        tr = Clamp5((clampi((tr * r) >> 4, 0, 255) + d) >> 3);
        tg = Clamp5((clampi((tg * g) >> 4, 0, 255) + d) >> 3);
        tb = Clamp5((clampi((tb * b) >> 4, 0, 255) + d) >> 3);
    } else {
        tr = clampi((tr * r) >> 7, 0, 31);
        tg = clampi((tg * g) >> 7, 0, 31);
        tb = clampi((tb * b) >> 7, 0, 31);
    }
    return PackColor(tr, tg, tb, (texel & 0x8000) != 0);
}

X5_AI int IsTopLeft(const SwVertex *a, const SwVertex *b) {
    int dy = b->y - a->y;
    int dx = b->x - a->x;
    return dy < 0 || (dy == 0 && dx > 0);
}

/* Exact floor(n / area) for 0 <= n <= 255*area and area <= FAST_AREA_LIMIT.
 * recip = floor((2^32 - 1) / area); the estimate is either exact or one low,
 * so a single multiply/compare corrects it. */
X5_AI int DivArea(uint32_t n, uint32_t recip, uint32_t area) {
    uint32_t q = (uint32_t)(((uint64_t)n * recip) >> 32);
    if ((q + 1u) * area <= n) q++;
    return (int)q;
}

/* --------------------------------------------------------- slow fallback -- */

static inline int64_t EdgeRef(const SwVertex *a, const SwVertex *b, int px2,
                              int py2) {
    return (int64_t)(px2 - a->x * 2) * (b->y - a->y) -
           (int64_t)(py2 - a->y * 2) * (b->x - a->x);
}

/* Literal port of sdl3_software.c RasterTriangle for extremely large triangles
 * (area > FAST_AREA_LIMIT or coordinates outside the fast range). */
static void RasterTriangleSlow(SwVertex a, SwVertex b, SwVertex c, int textured,
                               int raw_texture, int semi, int gouraud,
                               uint16_t tpage, uint16_t clut) {
    int64_t area = (int64_t)(b.x - a.x) * (c.y - a.y) -
                   (int64_t)(b.y - a.y) * (c.x - a.x);
    int min_x, max_x, min_y, max_y, abr, y;
    TexInfo ti = MakeTexInfo(tpage, clut);
    int dither_on = gpu_dither;
    if (!area) return;
    if (area < 0) {
        SwVertex swap = b;
        b = c;
        c = swap;
        area = -area;
    }
    min_x = clampi(Min3(a.x, b.x, c.x), draw_area_start.x, draw_area_end.x);
    max_x = clampi(Max3(a.x, b.x, c.x), draw_area_start.x, draw_area_end.x);
    min_y = clampi(Min3(a.y, b.y, c.y), draw_area_start.y, draw_area_end.y);
    max_y = clampi(Max3(a.y, b.y, c.y), draw_area_start.y, draw_area_end.y);
    min_x = clampi(min_x, 0, (int)VRAM_W - 1);
    max_x = clampi(max_x, 0, (int)VRAM_W - 1);
    min_y = clampi(min_y, 0, (int)VRAM_H - 1);
    max_y = clampi(max_y, 0, (int)VRAM_H - 1);
    if (draw_area_start.x > draw_area_end.x ||
        draw_area_start.y > draw_area_end.y)
        return;
    abr = (tpage >> 5) & 3;
    for (y = min_y; y <= max_y; y++) {
        int x;
        for (x = min_x; x <= max_x; x++) {
            int64_t wa = EdgeRef(&b, &c, x * 2, y * 2);
            int64_t wb = EdgeRef(&c, &a, x * 2, y * 2);
            int64_t wc = EdgeRef(&a, &b, x * 2, y * 2);
            int denom;
            int r, g, blue;
            uint16_t color;
            int blend = semi;
            uint16_t *out;
            if (wa > 0 || (wa == 0 && !IsTopLeft(&b, &c)) || wb > 0 ||
                (wb == 0 && !IsTopLeft(&c, &a)) || wc > 0 ||
                (wc == 0 && !IsTopLeft(&a, &b))) {
                continue;
            }
            wa = -wa;
            wb = -wb;
            wc = -wc;
            denom = (int)(area * 2);
            r = gouraud ? (int)((wa * a.r + wb * b.r + wc * c.r) / denom) : a.r;
            g = gouraud ? (int)((wa * a.g + wb * b.g + wc * c.g) / denom) : a.g;
            blue = gouraud
                       ? (int)((wa * a.b + wb * b.b + wc * c.b) / denom)
                       : a.b;
            if (textured) {
                int u = (int)((wa * a.u + wb * b.u + wc * c.u) / denom);
                int v = (int)((wa * a.v + wb * b.v + wc * c.v) / denom);
                uint16_t texel = SampleTex(&ti, u, v);
                if (texel == 0) continue;
                blend = semi && (texel & 0x8000);
                color = ShadeTexel(texel, r, g, blue, raw_texture, x, y,
                                   dither_on && !raw_texture);
            } else {
                int d = dither_on && gouraud ? dither[y & 3][x & 3] : 0;
                color = PackColor((r + d) >> 3, (g + d) >> 3, (blue + d) >> 3,
                                  0);
            }
            out = &VRAM[y * VRAM_W + x];
            if (preserve_masked && (*out & 0x8000)) continue;
            if (blend) color = BlendPixel(color, *out, abr);
            *out = (uint16_t)(color | (set_mask_bit ? 0x8000u : 0u));
        }
    }
}

/* ---------------------------------------------------- fast triangle raster -- */

static X5_HOT void RasterTriangle(SwVertex a, SwVertex b, SwVertex c,
                                  int textured, int raw_texture, int semi,
                                  int gouraud, uint16_t tpage, uint16_t clut) {
    int64_t area64;
    int area, min_x, max_x, min_y, max_y, abr;
    int dA_dx, dA_dy, dB_dx, dB_dy, dC_dx, dC_dy;
    int Am, Bm, Cm;
    int tlA, tlB, tlC;
    int pm, sm, dither_on;
    int y;
    uint32_t recip;

    area64 = (int64_t)(b.x - a.x) * (c.y - a.y) -
             (int64_t)(b.y - a.y) * (c.x - a.x);
    if (!area64) return;
    if (area64 < 0) {
        SwVertex swap = b;
        b = c;
        c = swap;
        area64 = -area64;
    }
    if (area64 > FAST_AREA_LIMIT ||
        (unsigned)(a.x + 4096) > 8192u || (unsigned)(b.x + 4096) > 8192u ||
        (unsigned)(c.x + 4096) > 8192u ||
        (unsigned)(a.y + 4096) > 8192u || (unsigned)(b.y + 4096) > 8192u ||
        (unsigned)(c.y + 4096) > 8192u) {
        RasterTriangleSlow(a, b, c, textured, raw_texture, semi, gouraud,
                           tpage, clut);
        return;
    }
    if (draw_area_start.x > draw_area_end.x ||
        draw_area_start.y > draw_area_end.y)
        return;
    area = (int)area64;
    min_x = clampi(Min3(a.x, b.x, c.x), draw_area_start.x, draw_area_end.x);
    max_x = clampi(Max3(a.x, b.x, c.x), draw_area_start.x, draw_area_end.x);
    min_y = clampi(Min3(a.y, b.y, c.y), draw_area_start.y, draw_area_end.y);
    max_y = clampi(Max3(a.y, b.y, c.y), draw_area_start.y, draw_area_end.y);
    min_x = clampi(min_x, 0, (int)VRAM_W - 1);
    max_x = clampi(max_x, 0, (int)VRAM_W - 1);
    min_y = clampi(min_y, 0, (int)VRAM_H - 1);
    max_y = clampi(max_y, 0, (int)VRAM_H - 1);
    if (min_x > max_x || min_y > max_y) return;

    /* Half weights (Edge/2): A = -L_bc, B = -L_ca, C = -L_ab. */
    dA_dx = b.y - c.y;
    dA_dy = c.x - b.x;
    dB_dx = c.y - a.y;
    dB_dy = a.x - c.x;
    dC_dx = a.y - b.y;
    dC_dy = b.x - a.x;
    Am = (min_y - b.y) * (c.x - b.x) - (min_x - b.x) * (c.y - b.y);
    Bm = (min_y - c.y) * (a.x - c.x) - (min_x - c.x) * (a.y - c.y);
    Cm = (min_y - a.y) * (b.x - a.x) - (min_x - a.x) * (b.y - a.y);
    tlA = IsTopLeft(&b, &c) ? 0 : 1;
    tlB = IsTopLeft(&c, &a) ? 0 : 1;
    tlC = IsTopLeft(&a, &b) ? 0 : 1;
    recip = 0xFFFFFFFFu / (uint32_t)area;
    abr = (tpage >> 5) & 3;
    pm = preserve_masked;
    sm = set_mask_bit;
    dither_on = gpu_dither;

    if (!textured && !gouraud) {
        uint16_t color = PackColor(a.r >> 3, a.g >> 3, a.b >> 3, 0);
        int rowA = Am, rowB = Bm, rowC = Cm;
        for (y = min_y; y <= max_y; y++) {
            int A = rowA, B = rowB, C = rowC;
            int x;
            uint16_t *dst = VRAM + (unsigned)y * VRAM_W + min_x;
            for (x = min_x; x <= max_x; x++, dst++) {
                if (((A - tlA) | (B - tlB) | (C - tlC)) >= 0)
                    WritePixelFast(dst, color, semi, abr, pm, sm);
                A += dA_dx;
                B += dB_dx;
                C += dC_dx;
            }
            rowA += dA_dy;
            rowB += dB_dy;
            rowC += dC_dy;
        }
        return;
    }

    if (!textured) {
        /* Gouraud, untextured: interpolate 8-bit r,g,b. */
        int drx = dA_dx * a.r + dB_dx * b.r + dC_dx * c.r;
        int dry = dA_dy * a.r + dB_dy * b.r + dC_dy * c.r;
        int dgx = dA_dx * a.g + dB_dx * b.g + dC_dx * c.g;
        int dgy = dA_dy * a.g + dB_dy * b.g + dC_dy * c.g;
        int dbx = dA_dx * a.b + dB_dx * b.b + dC_dx * c.b;
        int dby = dA_dy * a.b + dB_dy * b.b + dC_dy * c.b;
        uint32_t rowNr = (uint32_t)Am * (uint32_t)a.r +
                         (uint32_t)Bm * (uint32_t)b.r +
                         (uint32_t)Cm * (uint32_t)c.r;
        uint32_t rowNg = (uint32_t)Am * (uint32_t)a.g +
                         (uint32_t)Bm * (uint32_t)b.g +
                         (uint32_t)Cm * (uint32_t)c.g;
        uint32_t rowNb = (uint32_t)Am * (uint32_t)a.b +
                         (uint32_t)Bm * (uint32_t)b.b +
                         (uint32_t)Cm * (uint32_t)c.b;
        int rowA = Am, rowB = Bm, rowC = Cm;
        for (y = min_y; y <= max_y; y++) {
            int A = rowA, B = rowB, C = rowC;
            uint32_t Nr = rowNr, Ng = rowNg, Nb = rowNb;
            const int8_t *drow = dither[y & 3];
            int x;
            uint16_t *dst = VRAM + (unsigned)y * VRAM_W + min_x;
            for (x = min_x; x <= max_x; x++, dst++) {
                if (((A - tlA) | (B - tlB) | (C - tlC)) >= 0) {
                    int r = DivArea(Nr, recip, (uint32_t)area);
                    int g = DivArea(Ng, recip, (uint32_t)area);
                    int bl = DivArea(Nb, recip, (uint32_t)area);
                    int d = dither_on ? drow[x & 3] : 0;
                    uint16_t color = PackColor((r + d) >> 3, (g + d) >> 3,
                                               (bl + d) >> 3, 0);
                    WritePixelFast(dst, color, semi, abr, pm, sm);
                }
                A += dA_dx;
                B += dB_dx;
                C += dC_dx;
                Nr += (uint32_t)drx;
                Ng += (uint32_t)dgx;
                Nb += (uint32_t)dbx;
            }
            rowA += dA_dy;
            rowB += dB_dy;
            rowC += dC_dy;
            rowNr += (uint32_t)dry;
            rowNg += (uint32_t)dgy;
            rowNb += (uint32_t)dby;
        }
        return;
    }

    {
        TexInfo ti = MakeTexInfo(tpage, clut);
        int dux = dA_dx * a.u + dB_dx * b.u + dC_dx * c.u;
        int duy = dA_dy * a.u + dB_dy * b.u + dC_dy * c.u;
        int dvx = dA_dx * a.v + dB_dx * b.v + dC_dx * c.v;
        int dvy = dA_dy * a.v + dB_dy * b.v + dC_dy * c.v;
        uint32_t rowNu = (uint32_t)Am * (uint32_t)a.u +
                         (uint32_t)Bm * (uint32_t)b.u +
                         (uint32_t)Cm * (uint32_t)c.u;
        uint32_t rowNv = (uint32_t)Am * (uint32_t)a.v +
                         (uint32_t)Bm * (uint32_t)b.v +
                         (uint32_t)Cm * (uint32_t)c.v;
        int rowA = Am, rowB = Bm, rowC = Cm;
        int rr = a.r, gg = a.g, bb = a.b;
        int do_dither = dither_on && !raw_texture;

        if (!gouraud || raw_texture) {
            /* Flat-shaded textured (or raw texture: colour is ignored). */
            for (y = min_y; y <= max_y; y++) {
                int A = rowA, B = rowB, C = rowC;
                uint32_t Nu = rowNu, Nv = rowNv;
                int x;
                uint16_t *dst = VRAM + (unsigned)y * VRAM_W + min_x;
                for (x = min_x; x <= max_x; x++, dst++) {
                    if (((A - tlA) | (B - tlB) | (C - tlC)) >= 0) {
                        int u = DivArea(Nu, recip, (uint32_t)area);
                        int v = DivArea(Nv, recip, (uint32_t)area);
                        uint16_t texel = SampleTex(&ti, u, v);
                        if (texel) {
                            int blend = semi && (texel & 0x8000);
                            uint16_t color = ShadeTexel(texel, rr, gg, bb,
                                                        raw_texture, x, y,
                                                        do_dither);
                            WritePixelFast(dst, color, blend, abr, pm, sm);
                        }
                    }
                    A += dA_dx;
                    B += dB_dx;
                    C += dC_dx;
                    Nu += (uint32_t)dux;
                    Nv += (uint32_t)dvx;
                }
                rowA += dA_dy;
                rowB += dB_dy;
                rowC += dC_dy;
                rowNu += (uint32_t)duy;
                rowNv += (uint32_t)dvy;
            }
            return;
        }

        /* Gouraud + textured (non-raw): interpolate u,v,r,g,b. */
        {
            int drx = dA_dx * a.r + dB_dx * b.r + dC_dx * c.r;
            int dry = dA_dy * a.r + dB_dy * b.r + dC_dy * c.r;
            int dgx = dA_dx * a.g + dB_dx * b.g + dC_dx * c.g;
            int dgy = dA_dy * a.g + dB_dy * b.g + dC_dy * c.g;
            int dbx = dA_dx * a.b + dB_dx * b.b + dC_dx * c.b;
            int dby = dA_dy * a.b + dB_dy * b.b + dC_dy * c.b;
            uint32_t rowNr = (uint32_t)Am * (uint32_t)a.r +
                             (uint32_t)Bm * (uint32_t)b.r +
                             (uint32_t)Cm * (uint32_t)c.r;
            uint32_t rowNg = (uint32_t)Am * (uint32_t)a.g +
                             (uint32_t)Bm * (uint32_t)b.g +
                             (uint32_t)Cm * (uint32_t)c.g;
            uint32_t rowNb = (uint32_t)Am * (uint32_t)a.b +
                             (uint32_t)Bm * (uint32_t)b.b +
                             (uint32_t)Cm * (uint32_t)c.b;
            for (y = min_y; y <= max_y; y++) {
                int A = rowA, B = rowB, C = rowC;
                uint32_t Nu = rowNu, Nv = rowNv;
                uint32_t Nr = rowNr, Ng = rowNg, Nb = rowNb;
                int x;
                uint16_t *dst = VRAM + (unsigned)y * VRAM_W + min_x;
                for (x = min_x; x <= max_x; x++, dst++) {
                    if (((A - tlA) | (B - tlB) | (C - tlC)) >= 0) {
                        int u = DivArea(Nu, recip, (uint32_t)area);
                        int v = DivArea(Nv, recip, (uint32_t)area);
                        uint16_t texel = SampleTex(&ti, u, v);
                        if (texel) {
                            int r = DivArea(Nr, recip, (uint32_t)area);
                            int g = DivArea(Ng, recip, (uint32_t)area);
                            int bl = DivArea(Nb, recip, (uint32_t)area);
                            int blend = semi && (texel & 0x8000);
                            uint16_t color = ShadeTexel(texel, r, g, bl, 0, x,
                                                        y, dither_on);
                            WritePixelFast(dst, color, blend, abr, pm, sm);
                        }
                    }
                    A += dA_dx;
                    B += dB_dx;
                    C += dC_dx;
                    Nu += (uint32_t)dux;
                    Nv += (uint32_t)dvx;
                    Nr += (uint32_t)drx;
                    Ng += (uint32_t)dgx;
                    Nb += (uint32_t)dbx;
                }
                rowA += dA_dy;
                rowB += dB_dy;
                rowC += dC_dy;
                rowNu += (uint32_t)duy;
                rowNv += (uint32_t)dvy;
                rowNr += (uint32_t)dry;
                rowNg += (uint32_t)dgy;
                rowNb += (uint32_t)dby;
            }
        }
    }
}

static SwVertex VertexXY(uint32_t word, uint32_t color) {
    SwVertex v;
    v.x = Sign11((int)word) + draw_offset.x;
    v.y = Sign11((int)(word >> 16)) + draw_offset.y;
    if (grid_source != grid_target) {
        v.x = draw_offset.x +
              (v.x - draw_offset.x) * (int)grid_target / (int)grid_source;
    }
    v.u = 0;
    v.v = 0;
    v.r = color & 0xff;
    v.g = (color >> 8) & 0xff;
    v.b = (color >> 16) & 0xff;
    return v;
}

static X5_HOT void DrawLine(SwVertex a, SwVertex b, int semi, uint16_t tpage) {
    int dx = iabs(b.x - a.x);
    int dy = iabs(b.y - a.y);
    int ox, oy, ex, ey;
    SwVertex q0, q1, q2, q3;
    if (!dx && !dy) {
        uint16_t *out;
        if (a.x < draw_area_start.x || a.x > draw_area_end.x ||
            a.y < draw_area_start.y || a.y > draw_area_end.y || a.x < 0 ||
            a.x >= (int)VRAM_W || a.y < 0 || a.y >= (int)VRAM_H)
            return;
        out = &VRAM[a.y * VRAM_W + a.x];
        WritePixelFast(out, PackColor(a.r >> 3, a.g >> 3, a.b >> 3, 0), semi,
                       (tpage >> 5) & 3, preserve_masked, set_mask_bit);
        return;
    }
    if (dx >= dy) {
        ox = 0;
        oy = 1;
        ex = b.x >= a.x ? 1 : -1;
        ey = 0;
    } else {
        ox = 1;
        oy = 0;
        ex = 0;
        ey = b.y >= a.y ? 1 : -1;
    }
    q0 = a;
    q1 = b;
    q2 = b;
    q3 = a;
    q1.x += ex;
    q1.y += ey;
    q2.x += ex + ox;
    q2.y += ey + oy;
    q3.x += ox;
    q3.y += oy;
    RasterTriangle(q0, q1, q2, 0, 0, semi, 1, tpage, 0);
    RasterTriangle(q0, q2, q3, 0, 0, semi, 1, tpage, 0);
}

/* ---------------------------------------------------------------- sprites -- */

X5_AI void SpritePut(uint16_t *dst, uint16_t texel, int r, int g, int b,
                     int raw, int semi, int abr, int pm, int sm) {
    uint16_t color;
    int blend;
    if (!texel) return;
    blend = semi && (texel & 0x8000);
    if (raw) {
        color = texel;
    } else {
        int tr = clampi(((texel & 31) * r) >> 7, 0, 31);
        int tg = clampi((((texel >> 5) & 31) * g) >> 7, 0, 31);
        int tb = clampi((((texel >> 10) & 31) * b) >> 7, 0, 31);
        color = (uint16_t)(tr | (tg << 5) | (tb << 10) | (texel & 0x8000));
    }
    WritePixelFast(dst, color, blend, abr, pm, sm);
}

/* Literal reference sprite loop for horizontally rescaled sprites
 * (grid_source != grid_target).  Not used by the PS1 game itself, but keeps
 * grid scaling behaviour identical to sdl3_software.c. */
static void RasterSpriteScaled(const SwVertex *origin, int w, int source_w,
                               int h, int u0, int v0, int textured,
                               int raw_texture, int semi, uint16_t clut) {
    int abr = (cur_tpage >> 5) & 3;
    TexInfo ti = MakeTexInfo(cur_tpage, clut);
    for (int py = 0; py < h; py++) {
        int y = origin->y + py;
        if (y < draw_area_start.y || y > draw_area_end.y || y < 0 ||
            y >= (int)VRAM_H)
            continue;
        for (int px = 0; px < w; px++) {
            int x = origin->x + px;
            uint16_t color;
            int blend = semi;
            uint16_t *dst;
            if (x < draw_area_start.x || x > draw_area_end.x || x < 0 ||
                x >= (int)VRAM_W)
                continue;
            if (textured) {
                int sample_x = w ? (px * source_w) / w : 0;
                uint16_t texel = SampleTex(&ti, u0 + sample_x, v0 + py);
                if (texel == 0) continue;
                blend = semi && (texel & 0x8000);
                color = ShadeTexel(texel, origin->r, origin->g, origin->b,
                                   raw_texture, x, y, 0);
            } else {
                color = PackColor(origin->r >> 3, origin->g >> 3,
                                  origin->b >> 3, 0);
            }
            dst = &VRAM[y * VRAM_W + x];
            if (preserve_masked && (*dst & 0x8000)) continue;
            if (blend) color = BlendPixel(color, *dst, abr);
            *dst = (uint16_t)(color | (set_mask_bit ? 0x8000u : 0u));
        }
    }
}

static X5_HOT void RasterSprite(const SwVertex *origin, int w, int source_w,
                                int h, int u0, int v0, int textured,
                                int raw_texture, int semi, uint16_t clut) {
    int abr = (cur_tpage >> 5) & 3;
    int x0 = origin->x, y0 = origin->y;
    int px0, px1, py0, py1, py;
    int pm = preserve_masked, sm = set_mask_bit;
    if (w <= 0 || h <= 0) return;
    if (w != source_w) {
        RasterSpriteScaled(origin, w, source_w, h, u0, v0, textured,
                           raw_texture, semi, clut);
        return;
    }
    if (draw_area_start.x > draw_area_end.x ||
        draw_area_start.y > draw_area_end.y)
        return;

    px0 = 0;
    if (px0 < draw_area_start.x - x0) px0 = draw_area_start.x - x0;
    if (px0 < -x0) px0 = -x0;
    px1 = w;
    if (px1 > draw_area_end.x - x0 + 1) px1 = draw_area_end.x - x0 + 1;
    if (px1 > (int)VRAM_W - x0) px1 = (int)VRAM_W - x0;
    py0 = 0;
    if (py0 < draw_area_start.y - y0) py0 = draw_area_start.y - y0;
    if (py0 < -y0) py0 = -y0;
    py1 = h;
    if (py1 > draw_area_end.y - y0 + 1) py1 = draw_area_end.y - y0 + 1;
    if (py1 > (int)VRAM_H - y0) py1 = (int)VRAM_H - y0;
    if (px0 >= px1 || py0 >= py1) return;

    /* Dominant X5 sprite case (0x7D/0x65/0x2D raw textures): opaque, raw,
     * no mask bits, no active texture window.  Keep the inner loop tiny. */
    if (textured && raw_texture && !semi && !pm && !sm &&
        twin_and_x == 0xff && twin_and_y == 0xff) {
        TexInfo ti = MakeTexInfo(cur_tpage, clut);
        const uint16_t *clut_row = VRAM + ti.clut_y * VRAM_W;
        const uint16_t *clut_base = clut_row + ti.clut_x;
        int vbase = v0 & 0xff;
        for (py = py0; py < py1; py++) {
            int vv = (vbase + py) & 0xff;
            const uint16_t *trow = VRAM + (ti.ty_base + vv) * VRAM_W;
            uint16_t *dst = VRAM + (y0 + py) * VRAM_W + x0 + px0;
            int n = px1 - px0;
            int uu = (u0 + px0) & 0xff;
            /* If the destination row is the texture row being sampled, pixel
             * writes can modify later source words; use the scalar loop so
             * read/write ordering matches the PS1 GPU exactly. */
            int self_row = ((y0 + py) == (ti.ty_base + vv));
            if (ti.depth == 0 && !self_row) {
                /* 4 pixels share each 16-bit 4bpp word.  CLUT reads are
                 * interleaved with writes because the destination can overlap
                 * the CLUT row (live VRAM read/write ordering matters). */
                while (n && (uu & 3)) {
                    uint16_t packed = trow[(ti.tx + (uu >> 2)) & 1023];
                    int idx = (packed >> ((uu & 3) << 2)) & 15;
                    uint16_t texel = clut_base[idx];
                    if (texel) *dst = texel;
                    dst++;
                    uu = (uu + 1) & 0xff;
                    n--;
                }
                while (n >= 4) {
                    uint16_t packed = trow[(ti.tx + (uu >> 2)) & 1023];
                    uint16_t t0 = clut_base[packed & 15];
                    if (t0) dst[0] = t0;
                    uint16_t t1 = clut_base[(packed >> 4) & 15];
                    if (t1) dst[1] = t1;
                    uint16_t t2 = clut_base[(packed >> 8) & 15];
                    if (t2) dst[2] = t2;
                    uint16_t t3 = clut_base[packed >> 12];
                    if (t3) dst[3] = t3;
                    dst += 4;
                    uu = (uu + 4) & 0xff;
                    n -= 4;
                }
                while (n--) {
                    uint16_t packed = trow[(ti.tx + (uu >> 2)) & 1023];
                    int idx = (packed >> ((uu & 3) << 2)) & 15;
                    uint16_t texel = clut_base[idx];
                    if (texel) *dst = texel;
                    dst++;
                    uu = (uu + 1) & 0xff;
                }
            } else if (ti.depth == 1 && !self_row) {
                /* 2 pixels share each 16-bit 8bpp word. */
                while (n && (uu & 1)) {
                    uint16_t packed = trow[(ti.tx + (uu >> 1)) & 1023];
                    int idx = (packed >> ((uu & 1) << 3)) & 255;
                    uint16_t texel = clut_row[(ti.clut_x + idx) & 1023];
                    if (texel) *dst = texel;
                    dst++;
                    uu = (uu + 1) & 0xff;
                    n--;
                }
                while (n >= 2) {
                    uint16_t packed = trow[(ti.tx + (uu >> 1)) & 1023];
                    uint16_t t0 =
                        clut_row[(ti.clut_x + (packed & 255)) & 1023];
                    if (t0) dst[0] = t0;
                    uint16_t t1 =
                        clut_row[(ti.clut_x + (packed >> 8)) & 1023];
                    if (t1) dst[1] = t1;
                    dst += 2;
                    uu = (uu + 2) & 0xff;
                    n -= 2;
                }
                while (n--) {
                    uint16_t packed = trow[(ti.tx + (uu >> 1)) & 1023];
                    int idx = (packed >> ((uu & 1) << 3)) & 255;
                    uint16_t texel = clut_row[(ti.clut_x + idx) & 1023];
                    if (texel) *dst = texel;
                    dst++;
                    uu = (uu + 1) & 0xff;
                }
            } else if (ti.depth == 0) {
                while (n--) {
                    uint16_t packed = trow[(ti.tx + (uu >> 2)) & 1023];
                    int idx = (packed >> ((uu & 3) << 2)) & 15;
                    uint16_t texel = clut_base[idx];
                    if (texel) *dst = texel;
                    dst++;
                    uu = (uu + 1) & 0xff;
                }
            } else if (ti.depth == 1) {
                while (n--) {
                    uint16_t packed = trow[(ti.tx + (uu >> 1)) & 1023];
                    int idx = (packed >> ((uu & 1) << 3)) & 255;
                    uint16_t texel = clut_row[(ti.clut_x + idx) & 1023];
                    if (texel) *dst = texel;
                    dst++;
                    uu = (uu + 1) & 0xff;
                }
            } else {
                while (n--) {
                    uint16_t texel = trow[(ti.tx + uu) & 1023];
                    if (texel) *dst = texel;
                    dst++;
                    uu = (uu + 1) & 0xff;
                }
            }
        }
        return;
    }

    if (!textured) {
        uint16_t color = PackColor(origin->r >> 3, origin->g >> 3,
                                   origin->b >> 3, 0);
        for (py = py0; py < py1; py++) {
            int n = px1 - px0;
            uint16_t *dst = VRAM + (y0 + py) * VRAM_W + x0 + px0;
            while (n--) {
                WritePixelFast(dst++, color, semi, abr, pm, sm);
            }
        }
        return;
    }

    {
        TexInfo ti = MakeTexInfo(cur_tpage, clut);
        const uint16_t *clut_row = VRAM + ti.clut_y * VRAM_W;
        int rr = origin->r, gg = origin->g, bb = origin->b;
        for (py = py0; py < py1; py++) {
            int y = y0 + py;
            int vv = ((v0 + py) & ti.and_y) | ti.or_y;
            const uint16_t *trow =
                VRAM + (ti.ty_base + (vv & 0xff)) * VRAM_W;
            uint16_t *dst = VRAM + y * VRAM_W + x0 + px0;
            int px = px0;
            int n = px1 - px0;
            if (ti.depth == 0) {
                while (n--) {
                    int uu = ((u0 + px) & ti.and_x) | ti.or_x;
                    uint16_t texel = SampleTex4(trow, clut_row, ti.tx,
                                                ti.clut_x, uu & 0xff);
                    SpritePut(dst++, texel, rr, gg, bb, raw_texture, semi, abr,
                              pm, sm);
                    px++;
                }
            } else if (ti.depth == 1) {
                while (n--) {
                    int uu = ((u0 + px) & ti.and_x) | ti.or_x;
                    uint16_t texel = SampleTex8(trow, clut_row, ti.tx,
                                                ti.clut_x, uu & 0xff);
                    SpritePut(dst++, texel, rr, gg, bb, raw_texture, semi, abr,
                              pm, sm);
                    px++;
                }
            } else {
                while (n--) {
                    int uu = ((u0 + px) & ti.and_x) | ti.or_x;
                    uint16_t texel = SampleTex16(trow, ti.tx, uu & 0xff);
                    SpritePut(dst++, texel, rr, gg, bb, raw_texture, semi, abr,
                              pm, sm);
                    px++;
                }
            }
        }
    }
}

/* --------------------------------------------------------------- GPU state -- */

static void Draw_Reset_state(void) {
    cur_tpage = 0;
    draw_offset.x = draw_offset.y = 0;
    draw_area_start.x = draw_area_start.y = 0;
    draw_area_end.x = (int)VRAM_W - 1;
    draw_area_end.y = (int)VRAM_H - 1;
    set_mask_bit = preserve_masked = 0;
    twin_and_x = 0xff;
    twin_and_y = 0xff;
    twin_or_x = 0;
    twin_or_y = 0;
    gpu_dither = 0;
    grid_source = grid_target = 1;
}

static void Draw_Reset_env(void) {
    Draw_Reset_state();
    disp_on = 1;
    display_area.x = display_area.y = 0;
    display_size.x = 320;
    display_size.y = 240;
    disp_inter = 0;
    disp_rgb24 = 0;
}

static inline void set_drawarea_start(int x, int y) {
    draw_area_start.x = x;
    draw_area_start.y = y;
}
static inline void set_drawarea_end(int x, int y) {
    draw_area_end.x = x;
    draw_area_end.y = y;
}
static inline void set_drawoffset(int x, int y) {
    draw_offset.x = Sign11(x);
    draw_offset.y = Sign11(y);
}
static void set_texture_window(unsigned mask_x, unsigned mask_y,
                               unsigned off_x, unsigned off_y) {
    mask_x &= 31;
    mask_y &= 31;
    twin_and_x = (uint8_t)~(mask_x * 8);
    twin_and_y = (uint8_t)~(mask_y * 8);
    twin_or_x = (uint8_t)((off_x & mask_x) * 8);
    twin_or_y = (uint8_t)((off_y & mask_y) * 8);
}
static void set_texpage_mode(uint32_t op) {
    uint16_t mode = (uint16_t)(op & 0xFFFF);
    cur_tpage = mode & 0x1ff;
    gpu_dither = (mode & 0x200) != 0;
}
static void set_mask(int bit0, int bit1) {
    set_mask_bit = bit0 != 0;
    preserve_masked = bit1 != 0;
}

static void Draw_ClearImage(int x, int y, int w, int h, int r, int g, int b) {
    uint16_t color = PackColor(r >> 3, g >> 3, b >> 3, set_mask_bit);
    int x0 = clampi(x, 0, (int)VRAM_W);
    int y0 = clampi(y, 0, (int)VRAM_H);
    int x1 = clampi(x + w, 0, (int)VRAM_W);
    int y1 = clampi(y + h, 0, (int)VRAM_H);
    int yy;
    for (yy = y0; yy < y1; yy++) {
        int xx;
        for (xx = x0; xx < x1; xx++) {
            uint16_t *p = &VRAM[yy * VRAM_W + xx];
            if (!preserve_masked || !(*p & 0x8000)) *p = color;
        }
    }
}

static void Draw_LoadImage(int x, int y, int w, int h, const uint16_t *src) {
    int row;
    if (w <= 0 || h <= 0) return;
    if (x >= 0 && y >= 0 && x + w <= (int)VRAM_W && y + h <= (int)VRAM_H) {
        for (row = 0; row < h; row++) {
            int col;
            uint16_t *dst = &VRAM[(y + row) * VRAM_W + x];
            const uint16_t *s = &src[row * w];
            for (col = 0; col < w; col++) dst[col] = s[col];
        }
        return;
    }
    for (row = 0; row < h; row++) {
        int col;
        for (col = 0; col < w; col++) {
            int vx = x + col, vy = y + row;
            if ((unsigned)vx < VRAM_W && (unsigned)vy < VRAM_H)
                VRAM[vy * VRAM_W + vx] = src[row * w + col];
        }
    }
}

static void Draw_StoreImage(int x, int y, int w, int h, uint16_t *dst) {
    int row;
    if (w <= 0 || h <= 0) return;
    for (row = 0; row < h; row++) {
        int col;
        for (col = 0; col < w; col++) {
            int vx = x + col, vy = y + row;
            dst[row * w + col] =
                ((unsigned)vx < VRAM_W && (unsigned)vy < VRAM_H)
                    ? VRAM[vy * VRAM_W + vx]
                    : 0;
        }
    }
}

static void Draw_MoveImage(int x, int y, int w, int h, int dx, int dy) {
    int src_x = clampi(x, 0, (int)VRAM_W - 1);
    int src_y = clampi(y, 0, (int)VRAM_H - 1);
    int dst_x = clampi(dx, 0, (int)VRAM_W - 1);
    int dst_y = clampi(dy, 0, (int)VRAM_H - 1);
    int max_w = (int)VRAM_W - src_x < (int)VRAM_W - dst_x
                    ? (int)VRAM_W - src_x
                    : (int)VRAM_W - dst_x;
    int max_h = (int)VRAM_H - src_y < (int)VRAM_H - dst_y
                    ? (int)VRAM_H - src_y
                    : (int)VRAM_H - dst_y;
    int ww = clampi(w, 0, max_w);
    int hh = clampi(h, 0, max_h);
    int row;
    for (row = 0; row < hh; row++) {
        int col;
        for (col = 0; col < ww; col++)
            move_row[col] = VRAM[(src_y + row) * VRAM_W + src_x + col];
        for (col = 0; col < ww; col++)
            VRAM[(dst_y + row) * VRAM_W + dst_x + col] = move_row[col];
    }
}

/* ------------------------------------------------------- primitive decode -- */

static int Draw_PushPrim(const uint32_t *words, int max_len) {
    int code;
    int textured, gouraud, semi, raw_texture, polygon, line;
    int at = 1;
    if (max_len <= 0) return 0;
    code = (int)(words[0] >> 24);
    textured = (code & TEXTURED) != 0;
    gouraud = (code & GOURAUD) != 0;
    semi = (code & SEMITRANSP) != 0;
    raw_texture = textured && (code & 1);
    polygon = !(code & 0x40);
    line = (code & 0x40) && !(code & 0x20);
    if (polygon && (code & TRIANGLE)) {
        int count = (code & EXTRA_VERTEX) ? 4 : 3;
        SwVertex v[4];
        uint16_t clut = 0;
        uint16_t tpage = cur_tpage;
        uint32_t color = words[0];
        int i;
        for (i = 0; i < 4; i++) {
            v[i].x = v[i].y = v[i].u = v[i].v = 0;
            v[i].r = v[i].g = v[i].b = 0;
        }
        for (i = 0; i < count && at < max_len; i++) {
            v[i] = VertexXY(words[at++], color);
            if (textured && at < max_len) {
                uint32_t uv = words[at++];
                v[i].u = uv & 0xff;
                v[i].v = (uv >> 8) & 0xff;
                if (i == 0) clut = (uint16_t)(uv >> 16);
                else if (i == 1) tpage = (uint16_t)(uv >> 16);
            }
            if (gouraud && i + 1 < count && at < max_len) {
                color = words[at++];
            }
        }
        RasterTriangle(v[0], v[1], v[2], textured, raw_texture, semi, gouraud,
                       tpage, clut);
        if (count == 4)
            RasterTriangle(v[1], v[3], v[2], textured, raw_texture, semi,
                           gouraud, tpage, clut);
        return at;
    }
    if (line) {
        int points = ((code >> 2) & 3) + 1;
        int padding = points != 1;
        SwVertex prev;
        uint32_t color = words[0];
        int i;
        if (points == 1) points = 2;
        prev.x = prev.y = prev.r = prev.g = prev.b = 0;
        prev.u = prev.v = 0;
        for (i = 0; i < points && at < max_len; i++) {
            SwVertex cur = VertexXY(words[at++], color);
            if (i) DrawLine(prev, cur, semi, cur_tpage);
            prev = cur;
            if (gouraud && i + 1 < points && at < max_len)
                color = words[at++];
        }
        if (padding && at < max_len) at++;
        return at;
    }
    if ((code & 0x60) == 0x60) {
        SwVertex origin;
        uint16_t clut = 0;
        int u = 0, v = 0;
        int w, h, source_w;
        if (at >= max_len) return at;
        origin = VertexXY(words[at++], words[0]);
        if (textured && at < max_len) {
            uint32_t uv = words[at++];
            u = uv & 0xff;
            v = (uv >> 8) & 0xff;
            clut = (uint16_t)(uv >> 16);
        }
        switch (code & ~3) {
        case 0x60:
        case 0x64:
            if (at >= max_len) return at;
            w = (int16_t)(words[at] & 0xffff);
            h = (int16_t)(words[at++] >> 16);
            break;
        case 0x68:
        case 0x6c:
            w = h = 1;
            break;
        case 0x70:
        case 0x74:
            w = h = 8;
            break;
        default:
            w = h = 16;
            break;
        }
        source_w = w;
        if (grid_source != grid_target && grid_source)
            w = w * (int)grid_target / (int)grid_source;
        RasterSprite(&origin, w, source_w, h, u, v, textured, raw_texture,
                     semi, clut);
        return at;
    }
    return 1;
}

/* --------------------------------------------------------- GP0 execution -- */

static void gp0_dispatch(const uint32_t *buf, int len) {
    int i;
    for (i = 0; i < len; i++) {
        uint32_t op = buf[i];
        int code = (int)(op >> 24) & 0xFF;
        switch (code) {
        case 0x00:
        case 0x01:
            break;
        case 0x02:
            if (i + 2 >= len) return;
            Draw_ClearImage((int16_t)(buf[i + 1] & 0xffff),
                            (int16_t)(buf[i + 1] >> 16),
                            (int16_t)(buf[i + 2] & 0xffff),
                            (int16_t)(buf[i + 2] >> 16),
                            (int)(op & 0xff), (int)((op >> 8) & 0xff),
                            (int)((op >> 16) & 0xff));
            i += 2;
            break;
        case 0x80:
            if (i + 3 >= len) return;
            Draw_MoveImage((int16_t)(buf[i + 1] & 0xffff),
                           (int16_t)(buf[i + 1] >> 16),
                           (int16_t)(buf[i + 3] & 0xffff),
                           (int16_t)(buf[i + 3] >> 16),
                           (int16_t)(buf[i + 2] & 0xffff),
                           (int16_t)(buf[i + 2] >> 16));
            i += 3;
            break;
        case 0xA0: {
            int w, h, nwords;
            if (i + 2 >= len) return;
            w = (int16_t)(buf[i + 2] & 0xffff);
            h = (int16_t)(buf[i + 2] >> 16);
            nwords = (w * h + 1) / 2;
            if (w > 0 && h > 0 && nwords > 0 && i + 3 + nwords <= len) {
                Draw_LoadImage((int16_t)(buf[i + 1] & 0xffff),
                               (int16_t)(buf[i + 1] >> 16), w, h,
                               (const uint16_t *)&buf[i + 3]);
            }
            i += 2 + (nwords > 0 ? nwords : 0);
            break;
        }
        case 0xC0:
            if (i + 2 >= len) return;
            i += 2;
            break;
        case 0xE1:
            set_texpage_mode(op);
            break;
        case 0xE2:
            set_texture_window(op & 0x1F, (op >> 5) & 0x1F,
                               (op >> 10) & 0x1F, (op >> 15) & 0x1F);
            break;
        case 0xE3:
            set_drawarea_start((int)op & 0x3FF, (int)(op >> 10) & 0x3FF);
            break;
        case 0xE4:
            set_drawarea_end((int)op & 0x3FF, (int)(op >> 10) & 0x3FF);
            break;
        case 0xE5:
            set_drawoffset((int)op & 0x7FF, (int)(op >> 11) & 0x7FF);
            break;
        case 0xE6:
            set_mask(op & 1, (op >> 1) & 1);
            break;
        default:
            if (code >= 0x20 && code < 0x80) {
                int remaining = len - i;
                int consumed = Draw_PushPrim(&buf[i], remaining);
                if (consumed <= 0) consumed = 1;
                if (consumed > remaining) consumed = remaining;
                i += consumed - 1;
            }
            break;
        }
    }
}

/* ------------------------------------------------------- public runtime -- */

void x5_gpu_init(void) {
    memset(VRAM, 0, (size_t)X5_VRAM_W * X5_VRAM_H * sizeof(uint16_t));
    Draw_Reset_env();
    x5_platform_video_init();
}

#ifdef X5_TRACE_STATE
extern int iprintf(const char *, ...);
extern uint32_t x5_frame_count(void);
static uint32_t x5_gpu_dbg_nodes;
static uint32_t x5_gpu_dbg_prim;
static uint32_t x5_gpu_dbg_frames;
#endif

void x5_gpu_present(uint32_t frame, int32_t mode) {
    (void)frame;
    if (mode != 0) return;
#ifdef X5_SKIP_DRAW_BEFORE_FRAME
    if (frame < (uint32_t)X5_SKIP_DRAW_BEFORE_FRAME) return;
#endif
#ifdef X5_TRACE_STATE
    if ((frame % 60u) == 0u) {
        uint32_t nz = 0;
        int x0 = display_area.x < 0 ? 0 : display_area.x;
        int y0 = display_area.y < 0 ? 0 : display_area.y;
        int x1 = x0 + display_size.x;
        int y1 = y0 + display_size.y;
        if (x1 > (int)VRAM_W) x1 = (int)VRAM_W;
        if (y1 > (int)VRAM_H) y1 = (int)VRAM_H;
        for (int yy = y0; yy < y1; yy++) {
            const uint16_t *row = &VRAM[yy * VRAM_W];
            for (int xx = x0; xx < x1; xx++) if (row[xx] & 0x7fff) nz++;
        }
        iprintf("\x1b[15;0Hg=%lu %d,%d %dx%d on=%d nz=%lu\n",
                (unsigned long)frame, (int)display_area.x, (int)display_area.y,
                (int)display_size.x, (int)display_size.y, disp_on,
                (unsigned long)nz);
        iprintf("\x1b[16;0Hn=%lu p=%lu v=%04x,%04x\n",
                (unsigned long)x5_gpu_dbg_nodes, (unsigned long)x5_gpu_dbg_prim,
                (unsigned)VRAM[(int)display_area.y * (int)VRAM_W + (int)display_area.x],
                (unsigned)VRAM[(int)(display_area.y + 120) * (int)VRAM_W + 160]);
    }
#endif
    x5_platform_present(VRAM, display_area.x, display_area.y, display_size.x,
                        display_size.y, disp_on);
}

int32_t x5svc_ResetGraph(int32_t mode) {
    (void)mode;
    Draw_Reset_env();
    return 0;
}
int32_t x5svc_InitGeom(void) { return 0; }
int32_t x5svc_SetGeomOffset(int32_t x, int32_t y) { (void)x; (void)y; return 0; }
int32_t x5svc_SetGeomScreen(int32_t z) { (void)z; return 0; }
int32_t x5svc_SetDispMask(int32_t on) {
    disp_on = on != 0;
    return 0;
}
int32_t x5svc_DrawSync(int32_t mode) { (void)mode; return 0; }
int32_t x5svc_DrawSyncCallback(void *cb) { (void)cb; return 0; }

int32_t x5svc_ClearImage(const void *rect, int32_t r, int32_t g, int32_t b) {
    const int16_t *rc = (const int16_t *)rect;
    if (rc)
        Draw_ClearImage(rc[0], rc[1], rc[2], rc[3], r & 0xff, g & 0xff,
                        b & 0xff);
    return 0;
}
int32_t x5svc_LoadImage(const void *rect, const void *data) {
    const int16_t *rc = (const int16_t *)rect;
    if (rc && data)
        Draw_LoadImage(rc[0], rc[1], rc[2], rc[3], (const uint16_t *)data);
    return 0;
}
int32_t x5svc_StoreImage(const void *rect, void *data) {
    const int16_t *rc = (const int16_t *)rect;
    if (rc && data) Draw_StoreImage(rc[0], rc[1], rc[2], rc[3], (uint16_t *)data);
    return 0;
}
int32_t x5svc_MoveImage(const void *rect, int32_t x, int32_t y) {
    const int16_t *rc = (const int16_t *)rect;
    if (rc) Draw_MoveImage(rc[0], rc[1], rc[2], rc[3], x, y);
    return 0;
}

int32_t x5svc_ClearOTagR(void *ot, int32_t n) {
    uint32_t *p = (uint32_t *)ot;
    int32_t i;
    if (!p || n <= 0) return 0;
    p[0] = 0xFFFFFFu;
    for (i = 1; i < n; i++)
        p[i] = ((uint32_t)(uintptr_t)&p[i - 1]) & 0xFFFFFFu;
    return 0;
}

int32_t x5svc_DrawOTag(const void *ot) {
    uintptr_t p = (uintptr_t)ot;
    int guard;
    if (!ot) return 0;
#ifdef X5_SKIP_DRAW_BEFORE_FRAME
    {
        extern uint32_t x5_frame_count(void);
        if (x5_frame_count() < (uint32_t)X5_SKIP_DRAW_BEFORE_FRAME) return 0;
    }
#endif
    for (guard = 0; guard < 65536; guard++) {
        uint32_t tag = *(const uint32_t *)p;
        uintptr_t next = (uintptr_t)((tag & 0xFFFFFFu) | 0x02000000u);
        int len = (int)(tag >> 24);
#ifdef X5_TRACE_STATE
        x5_gpu_dbg_nodes++;
        if (len > 0) x5_gpu_dbg_prim++;
#endif
        if (len > 0) gp0_dispatch((const uint32_t *)(p + 4), len);
        if ((tag & 0xFFFFFFu) == 0xFFFFFFu) break;
        if (next == p) break;
        p = next;
    }
    return 0;
}

int32_t x5svc_PutDispEnv(const void *envp) {
    const uint8_t *env = (const uint8_t *)envp;
    const int16_t *d;
    if (!env) return 0;
    d = (const int16_t *)env;
    display_area.x = d[0];
    display_area.y = d[1];
    display_size.x = d[2];
    display_size.y = d[3];
    disp_inter = env[0x10] != 0;
    disp_rgb24 = env[0x11] != 0;
    return 0;
}

int32_t x5svc_PutDrawEnv(const void *envp) {
    const uint8_t *env = (const uint8_t *)envp;
    const int16_t *s;
    int clip_x, clip_y, clip_w, clip_h;
    uint32_t mode;
    uint16_t twx, twy, tww, twh, c0, c1, c2, c3;
    if (!env) return 0;
#ifdef X5_SKIP_DRAW_BEFORE_FRAME
    {
        extern uint32_t x5_frame_count(void);
        if (x5_frame_count() < (uint32_t)X5_SKIP_DRAW_BEFORE_FRAME) return 0;
    }
#endif
    s = (const int16_t *)env;
    clip_x = s[0];
    clip_y = s[1];
    clip_w = s[2];
    clip_h = s[3];
    set_drawarea_start(clampi(clip_x, 0, (int)VRAM_W - 1),
                       clampi(clip_y, 0, (int)VRAM_H - 1));
    set_drawarea_end(clampi(clip_x + clip_w - 1, 0, (int)VRAM_W - 1),
                     clampi(clip_y + clip_h - 1, 0, (int)VRAM_H - 1));
    set_drawoffset(s[4], s[5]);
    mode = 0xE1000000u |
           ((((uint32_t)env[0x14] | ((uint32_t)env[0x15] << 8)) & 0x9FFu));
    if (env[0x16]) mode |= 0x200u; /* dtd */
    if (env[0x17]) mode |= 0x400u; /* dfe (not used by the reference raster) */
    set_texpage_mode(mode);
    twx = (uint16_t)(env[0x0C] | (env[0x0D] << 8));
    twy = (uint16_t)(env[0x0E] | (env[0x0F] << 8));
    tww = (uint16_t)(env[0x10] | (env[0x11] << 8));
    twh = (uint16_t)(env[0x12] | (env[0x13] << 8));
    c0 = (twx & 0xFF) >> 3;
    c1 = (twy & 0xFF) >> 3;
    c2 = ((uint16_t)(-(int)tww) & 0xFF) >> 3;
    c3 = ((uint16_t)(-(int)twh) & 0xFF) >> 3;
    set_texture_window(c2, c3, c0, c1);
    set_mask(0, 0);
    if (env[0x18]) {
        int rx = clip_x, ry = clip_y;
        int rw = clampi(clip_w, 0, (int)VRAM_W - 1);
        int rh = clampi(clip_h, 0, (int)VRAM_H - 1);
        Draw_ClearImage(rx, ry, rw, rh, env[0x19], env[0x1A], env[0x1B]);
    }
    return 0;
}

int32_t x5svc_GetTPage(int32_t tp, int32_t abr, int32_t x, int32_t y) {
    return (int32_t)(((((x >> 6) & 0xF) | (((y >> 8) & 1) << 4) |
                       ((tp & 3) << 7) | ((abr & 3) << 5)) &
                      0xFFFF));
}

static uint32_t get_tw_code(const void *tw_addr) {
    const int16_t *tw;
    unsigned x, y, w, h, c0, c1, c2, c3;
    if (!tw_addr) return 0;
    tw = (const int16_t *)tw_addr;
    x = (uint16_t)tw[0];
    y = (uint16_t)tw[1];
    w = (uint16_t)tw[2];
    h = (uint16_t)tw[3];
    c0 = (x & 0xFF) >> 3;
    c1 = (y & 0xFF) >> 3;
    c2 = ((uint16_t)(-w) & 0xFF) >> 3;
    c3 = ((uint16_t)(-h) & 0xFF) >> 3;
    return (0xE2000000u | (c1 << 15) | (c0 << 10) | (c3 << 5) | c2);
}

void *x5svc_SetDefDrawEnv(void *env, int32_t x, int32_t y, int32_t w, int32_t h) {
    uint8_t *e = (uint8_t *)env;
    int16_t vals[8];
    int i;
    if (!e) return env;
    vals[0] = (int16_t)x;
    vals[1] = (int16_t)y;
    vals[2] = (int16_t)w;
    vals[3] = (int16_t)h;
    vals[4] = (int16_t)x;
    vals[5] = (int16_t)y;
    vals[6] = 0;
    vals[7] = 0;
    for (i = 0; i < 8; i++) {
        e[i * 2] = (uint8_t)(vals[i] & 0xFF);
        e[i * 2 + 1] = (uint8_t)((uint16_t)vals[i] >> 8);
    }
    for (i = 0x0C; i < 0x14; i++) e[i] = 0;
    {
        uint16_t tp = (uint16_t)x5svc_GetTPage(0, 0, 640, 0);
        e[0x14] = (uint8_t)(tp & 0xFF);
        e[0x15] = (uint8_t)(tp >> 8);
    }
    e[0x16] = 1;                  /* dtd */
    e[0x17] = (h <= 256) ? 1 : 0; /* dfe */
    e[0x18] = 0;
    e[0x19] = 0;
    e[0x1A] = 0;
    e[0x1B] = 0;
    return env;
}

void *x5svc_SetDefDispEnv(void *env, int32_t x, int32_t y, int32_t w, int32_t h) {
    uint8_t *e = (uint8_t *)env;
    int16_t vals[8];
    int i;
    if (!e) return env;
    vals[0] = (int16_t)x;
    vals[1] = (int16_t)y;
    vals[2] = (int16_t)w;
    vals[3] = (int16_t)h;
    vals[4] = 0;
    vals[5] = 0;
    vals[6] = 0;
    vals[7] = 0;
    for (i = 0; i < 8; i++) {
        e[i * 2] = (uint8_t)(vals[i] & 0xFF);
        e[i * 2 + 1] = (uint8_t)((uint16_t)vals[i] >> 8);
    }
    for (i = 0x10; i < 0x14; i++) e[i] = 0;
    return env;
}

int32_t x5svc_SetDrawMode(void *p, int32_t dfe, int32_t dtd, int32_t tpage,
                          const void *tw) {
    uint32_t *w = (uint32_t *)p;
    uint32_t tag, code0, code1;
    if (!w) return 0;
    tag = w[0];
    w[0] = (tag & 0x00FFFFFFu) | (2u << 24);
    code0 = 0xE1000000u | ((uint32_t)tpage & 0x9FFu);
    if (dtd) code0 |= 0x200u;
    if (dfe) code0 |= 0x400u;
    w[1] = code0;
    code1 = get_tw_code(tw);
    w[2] = code1;
    return 0;
}

int32_t x5svc_SetDrawArea(void *p, const void *rect) {
    uint32_t *w = (uint32_t *)p;
    const int16_t *r = (const int16_t *)rect;
    uint32_t tag;
    int32_t x, y, ww, hh;
    if (!w || !r) return 0;
    x = r[0];
    y = r[1];
    ww = r[2];
    hh = r[3];
    tag = w[0];
    w[0] = (tag & 0x00FFFFFFu) | (2u << 24);
    w[1] = (0xE3000000u | (((uint32_t)y & 0x3FFu) << 10) |
            ((uint32_t)x & 0x3FFu));
    w[2] = (0xE4000000u | (((uint32_t)(y + hh - 1) & 0x3FFu) << 10) |
            ((uint32_t)(x + ww - 1) & 0x3FFu));
    return 0;
}

int32_t x5svc_SetDrawOffset(void *p, const void *ofs) {
    uint32_t *w = (uint32_t *)p;
    const int16_t *o = (const int16_t *)ofs;
    uint32_t tag;
    if (!w || !o) return 0;
    tag = w[0];
    w[0] = (tag & 0x00FFFFFFu) | (2u << 24);
    w[1] = 0xE5000000u | (((uint32_t)o[1] & 0x7FFu) << 11) |
           ((uint32_t)o[0] & 0x7FFu);
    w[2] = 0;
    return 0;
}
