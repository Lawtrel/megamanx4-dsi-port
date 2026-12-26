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
#include "x5_3d.h"

#define VRAM_W X5_VRAM_W
#define VRAM_H X5_VRAM_H

#ifdef X5_GPU_HOST_TEST
/* Host unit tests supply a regular array instead of the DSi absolute VRAM. */
static uint16_t host_vram[X5_VRAM_W * X5_VRAM_H] __attribute__((aligned(32)));
#define VRAM host_vram
static void TileCacheInvalidateAll(void);
uint16_t *x5_test_vram(void) {
    /* Tests sometimes patch VRAM directly (memcpy golden data); drop cached
     * decoded tiles so such external writes are always observed. */
    TileCacheInvalidateAll();
    return host_vram;
}
#else
#define VRAM ((uint16_t *)(uintptr_t)X5_VRAM_BASE)
#endif

#if defined(__arm__) && !defined(X5_GPU_NO_ARM_ATTR)
#define X5_HOT __attribute__((target("arm"), optimize("O3")))
#else
#define X5_HOT
#endif
#define X5_NOINLINE __attribute__((noinline))

#define X5_AI static inline __attribute__((always_inline))

/* Strict-aliasing-safe 16/32-bit view for aligned VRAM/tile-buffer accesses. */
typedef uint32_t x5_u32a __attribute__((may_alias));
typedef uint16_t x5_u16a __attribute__((may_alias));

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

#if X5_GPU_3D
/* Runtime state of the optional DS 3D compositor path.  Every frame is still
 * validated while walking the OT; on any unsupported primitive the snapshot
 * of the PS1 GPU state is restored and the OT is replayed by the software
 * rasterizer (bit-exact fallback). */
static int gpu3d_enabled = 1;
static int gpu3d_frame_valid;
static int gpu3d_cooldown;
static int gpu3d_bg_valid;
static uint16_t gpu3d_bg_color;
static int gpu3d_disp_ok;

typedef struct {
    uint16_t cur_tpage;
    uint8_t twin_and_x, twin_and_y, twin_or_x, twin_or_y;
    int set_mask_bit, preserve_masked, gpu_dither;
    Point draw_offset, draw_area_start, draw_area_end;
} Gpu3dStateSnap;

static void gpu3d_save_state(Gpu3dStateSnap *s) {
    s->cur_tpage = cur_tpage;
    s->twin_and_x = twin_and_x;
    s->twin_and_y = twin_and_y;
    s->twin_or_x = twin_or_x;
    s->twin_or_y = twin_or_y;
    s->set_mask_bit = set_mask_bit;
    s->preserve_masked = preserve_masked;
    s->gpu_dither = gpu_dither;
    s->draw_offset = draw_offset;
    s->draw_area_start = draw_area_start;
    s->draw_area_end = draw_area_end;
}

static void gpu3d_restore_state(const Gpu3dStateSnap *s) {
    cur_tpage = s->cur_tpage;
    twin_and_x = s->twin_and_x;
    twin_and_y = s->twin_and_y;
    twin_or_x = s->twin_or_x;
    twin_or_y = s->twin_or_y;
    set_mask_bit = s->set_mask_bit;
    preserve_masked = s->preserve_masked;
    gpu_dither = s->gpu_dither;
    draw_offset = s->draw_offset;
    draw_area_start = s->draw_area_start;
    draw_area_end = s->draw_area_end;
}
#endif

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

/* Row span helpers for flat fills / ABR0 semi blend (src bit15 must be 0). */
X5_AI void FillRowOpaque(uint16_t *dst, int n, uint16_t color) {
    uint32_t c32 = (uint32_t)color | ((uint32_t)color << 16);
    uint32_t *d32;
    int pairs;
    if (((uintptr_t)dst & 3u) != 0) {
        *dst++ = color;
        n--;
    }
    d32 = (uint32_t *)dst;
    pairs = n >> 1;
    while (pairs >= 8) {
        d32[0] = c32;
        d32[1] = c32;
        d32[2] = c32;
        d32[3] = c32;
        d32[4] = c32;
        d32[5] = c32;
        d32[6] = c32;
        d32[7] = c32;
        d32 += 8;
        pairs -= 8;
    }
    while (pairs >= 2) {
        d32[0] = c32;
        d32[1] = c32;
        d32 += 2;
        pairs -= 2;
    }
    while (pairs--) *d32++ = c32;
    if (n & 1) *(uint16_t *)d32 = color;
}

X5_AI void BlendRow0(uint16_t *dst, int n, uint16_t color) {
    uint32_t src32 = (uint32_t)color | ((uint32_t)color << 16);
    uint32_t *d32;
    int pairs;
    if (((uintptr_t)dst & 3u) != 0) {
        uint16_t d = *dst;
        *dst++ = (uint16_t)(((uint32_t)color & d) +
                            ((((uint32_t)color ^ d) & 0x7BDEu) >> 1));
        n--;
    }
    d32 = (uint32_t *)dst;
    pairs = n >> 1;
    while (pairs >= 2) {
        uint32_t d0 = d32[0], d1 = d32[1];
        d32[0] = (src32 & d0) + (((src32 ^ d0) & 0x7BDE7BDEu) >> 1);
        d32[1] = (src32 & d1) + (((src32 ^ d1) & 0x7BDE7BDEu) >> 1);
        d32 += 2;
        pairs -= 2;
    }
    while (pairs--) {
        uint32_t d = *d32;
        *d32++ = (src32 & d) + (((src32 ^ d) & 0x7BDE7BDEu) >> 1);
    }
    if (n & 1) {
        uint16_t d = *(uint16_t *)d32;
        *(uint16_t *)d32 =
            (uint16_t)(((uint32_t)color & d) +
                       ((((uint32_t)color ^ d) & 0x7BDEu) >> 1));
    }
}

/* Full-row planar blend for semi-transparent flat rects (ABR 1/2/3), two
 * pixels per 32-bit word using 5-bit-channel SWAR saturation.  ABR0 reuses
 * BlendRow0.  Source bit15 must be 0 (flat sprite/rect colors). */
static X5_HOT void BlendRowABR(uint16_t *dst, int n, uint16_t color, int abr) {
    const uint32_t RM = 0x001F001Fu;
    const uint32_t GUARD = 0x00200020u;
    uint32_t c32;
    uint32_t *d32;
    int pairs;
    if (abr == 0) {
        BlendRow0(dst, n, color);
        return;
    }
    if (((uintptr_t)dst & 3u) != 0) {
        *dst = BlendPixel(color, *dst, abr);
        dst++;
        n--;
    }
    c32 = (uint32_t)color | ((uint32_t)color << 16);
    d32 = (uint32_t *)dst;
    pairs = n >> 1;
    if (abr == 1) {
        uint32_t cr = c32 & RM;
        uint32_t cg = (c32 >> 5) & RM;
        uint32_t cb = (c32 >> 10) & RM;
        while (pairs--) {
            uint32_t d = *d32;
            uint32_t r = (d & RM) + cr;
            uint32_t g = ((d >> 5) & RM) + cg;
            uint32_t b = ((d >> 10) & RM) + cb;
            r = (r & RM) | (((r & GUARD) >> 5) * 31u);
            g = (g & RM) | (((g & GUARD) >> 5) * 31u);
            b = (b & RM) | (((b & GUARD) >> 5) * 31u);
            *d32++ = r | (g << 5) | (b << 10);
        }
    } else if (abr == 2) {
        uint32_t cr = c32 & RM;
        uint32_t cg = (c32 >> 5) & RM;
        uint32_t cb = (c32 >> 10) & RM;
        while (pairs--) {
            uint32_t d = *d32;
            uint32_t r = ((d & RM) | GUARD) - cr;
            uint32_t g = ((((d >> 5) & RM) | GUARD) - cg);
            uint32_t b = ((((d >> 10) & RM) | GUARD) - cb);
            r &= ((r & GUARD) >> 5) * 31u;
            g &= ((g & GUARD) >> 5) * 31u;
            b &= ((b & GUARD) >> 5) * 31u;
            *d32++ = r | (g << 5) | (b << 10);
        }
    } else {
        uint32_t cr = ((c32 & RM) >> 2) & 0x00070007u;
        uint32_t cg = (((c32 >> 5) & RM) >> 2) & 0x00070007u;
        uint32_t cb = (((c32 >> 10) & RM) >> 2) & 0x00070007u;
        while (pairs--) {
            uint32_t d = *d32;
            uint32_t r = (d & RM) + cr;
            uint32_t g = ((d >> 5) & RM) + cg;
            uint32_t b = ((d >> 10) & RM) + cb;
            r = (r & RM) | (((r & GUARD) >> 5) * 31u);
            g = (g & RM) | (((g & GUARD) >> 5) * 31u);
            b = (b & RM) | (((b & GUARD) >> 5) * 31u);
            *d32++ = r | (g << 5) | (b << 10);
        }
    }
    if (n & 1) {
        uint16_t *tail = (uint16_t *)d32;
        *tail = BlendPixel(color, *tail, abr);
    }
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

/* ------------------------------------------------------ 16x16 tile cache -- */
/* Raw 16x16 textured sprites (0x7D, and 0x65 with 16x16 size) dominate X5
 * stages.  Decode each (tpage, clut, u, v) tile once into RGB555 pixels plus
 * per-row nonzero masks, then blit from cached memory with 32-bit stores.
 * Invalidation tracks the exact VRAM source intervals (texture row/column
 * spans and CLUT row/columns) and is checked before every VRAM write, with a
 * 32x32-cell bitmap rejecting the common framebuffer-vs-texture-page
 * write in a handful of instructions.  Entries are only used for the
 * raw/opaque/unmasked/full-texture-window fast path; any self-overlapping
 * source/destination falls back to the scalar interleaved path. */
#ifdef X5_GPU_HOST_TEST
#define TC_SETS 64u
#define TC_WAYS 8u
#else
/* Device cache arena: 0x02640000..0x02800000 is unused DSi extended RAM
 * between the two 128 KiB overlay slots (ends 0x02640000) and x5 lowram
 * (starts 0x02800000).  Keeping the decoded tile tables here avoids growing
 * the ARM9 ELF BSS and leaves more room for the integrated X4+X5 image. */
#define TC_SETS 256u
#define TC_WAYS 8u
#endif
#define TC_ENTRIES (TC_SETS * TC_WAYS)
#define TC_SET_MASK (TC_SETS - 1u)
#define TC_GRID_COLS 32
#define TC_GRID_ROWS 16

typedef struct {
    uint8_t depth;
    uint8_t ntxr;
    uint8_t ntcx;
    uint8_t nclx;
    uint16_t txr0[2], txr1[2]; /* texture row intervals (inclusive) */
    uint16_t tcx0[2], tcx1[2]; /* texture halfword column intervals */
    uint16_t clut_y;
    uint16_t clx0[2], clx1[2]; /* CLUT column intervals */
    uint16_t row_mask[16];
    uint8_t opaque;            /* all 256 texels non-zero */
} TileMeta;

typedef struct {
    uint32_t key;
    uint16_t clut;
    uint16_t pad;
} TileKey;

#ifdef X5_GPU_HOST_TEST
static uint16_t host_tile_pix[TC_ENTRIES][256] __attribute__((aligned(32)));
static TileMeta host_tile_meta[TC_ENTRIES];
static TileKey host_tile_entries[TC_ENTRIES];
#define tile_pix host_tile_pix
#define tile_meta host_tile_meta
#define tile_entries host_tile_entries
#else
#define TC_ARENA_BASE 0x02640000u
#define TC_META_BASE (TC_ARENA_BASE + (uint32_t)TC_ENTRIES * 512u)
#define TC_KEY_BASE (TC_META_BASE + (uint32_t)TC_ENTRIES * (uint32_t)sizeof(TileMeta))
#define tile_pix ((uint16_t (*)[256])(uintptr_t)TC_ARENA_BASE)
#define tile_meta ((TileMeta *)(uintptr_t)TC_META_BASE)
#define tile_entries ((TileKey *)(uintptr_t)TC_KEY_BASE)
_Static_assert(TC_KEY_BASE + (uint32_t)TC_ENTRIES * (uint32_t)sizeof(TileKey) <= 0x02800000u,
               "tile cache arena overflow");
#endif
static uint16_t tile_cell_refs[TC_GRID_ROWS * TC_GRID_COLS];
static uint32_t tile_block_mask[TC_GRID_ROWS];
static uint8_t tile_next[TC_SETS];
static uint16_t tile_active[TC_ENTRIES];
static uint16_t tile_active_pos[TC_ENTRIES];
static int tile_active_count;
static int tile_valid_count;
#ifdef X5_GPU_HOST_TEST
uint32_t x5_test_tc_hits, x5_test_tc_misses, x5_test_tc_inval;
#endif

static X5_HOT void TileGeoInit(TileMeta *m, uint16_t tpage, uint16_t clut,
                        int u0, int v0) {
    int depth = (tpage >> 7) & 3;
    int tx = (tpage & 0xf) * 64;
    int tyb = ((tpage >> 4) & 1) * 256;
    int vend;
    int w, xe;
    m->depth = (uint8_t)depth;
    v0 &= 0xff;
    vend = v0 + 15;
    if (vend <= 255) {
        m->ntxr = 1;
        m->txr0[0] = (uint16_t)(tyb + v0);
        m->txr1[0] = (uint16_t)(tyb + vend);
    } else {
        m->ntxr = 2;
        m->txr0[0] = (uint16_t)(tyb + v0);
        m->txr1[0] = (uint16_t)(tyb + 255);
        m->txr0[1] = (uint16_t)tyb;
        m->txr1[1] = (uint16_t)(tyb + vend - 256);
    }
    if (depth == 0 && u0 <= 240) {
        int xs = tx + (u0 >> 2);
        int xe = tx + ((u0 + 15) >> 2);
        m->ntcx = 1;
        m->tcx0[0] = (uint16_t)xs;
        m->tcx1[0] = (uint16_t)xe;
        m->tcx0[1] = m->tcx1[1] = 0;
    } else {
        w = (depth == 0) ? 64 : ((depth == 1) ? 128 : 256);
        xe = tx + w - 1;
        if (xe <= 1023) {
            m->ntcx = 1;
            m->tcx0[0] = (uint16_t)tx;
            m->tcx1[0] = (uint16_t)xe;
            m->tcx0[1] = m->tcx1[1] = 0;
        } else {
            m->ntcx = 2;
            m->tcx0[0] = (uint16_t)tx;
            m->tcx1[0] = 1023;
            m->tcx0[1] = 0;
            m->tcx1[1] = (uint16_t)(xe - 1024);
        }
    }
    if (depth >= 2) {
        m->nclx = 0;
        m->clut_y = 0;
        m->clx0[0] = m->clx1[0] = m->clx0[1] = m->clx1[1] = 0;
    } else {
        int cx = (clut & 0x3f) * 16;
        int ce = cx + ((depth == 0) ? 15 : 255);
        m->clut_y = (uint16_t)((clut >> 6) & 511);
        if (ce <= 1023) {
            m->nclx = 1;
            m->clx0[0] = (uint16_t)cx;
            m->clx1[0] = (uint16_t)ce;
            m->clx0[1] = m->clx1[1] = 0;
        } else {
            m->nclx = 2;
            m->clx0[0] = (uint16_t)cx;
            m->clx1[0] = 1023;
            m->clx0[1] = 0;
            m->clx1[1] = (uint16_t)(ce - 1024);
        }
    }
    (void)u0;
}

static X5_HOT void TileCellsRect(int x0, int x1, int y0, int y1, int delta) {
    int c0 = x0 >> 5, c1 = x1 >> 5;
    int r0 = y0 >> 5, r1 = y1 >> 5;
    int r, c;
    for (r = r0; r <= r1; r++) {
        uint32_t *bm = &tile_block_mask[r];
        int base = r << 5;
        for (c = c0; c <= c1; c++) {
            int idx = base + c;
            uint16_t v = tile_cell_refs[idx];
            if (delta > 0) {
                if (!v) *bm |= (1u << c);
                tile_cell_refs[idx] = (uint16_t)(v + 1);
            } else {
                v = (uint16_t)(v - 1);
                tile_cell_refs[idx] = v;
                if (!v) *bm &= ~(1u << c);
            }
        }
    }
}

static X5_HOT void TileCellsUpdate(const TileMeta *m, int delta) {
    int ri, ci;
    for (ri = 0; ri < m->ntxr; ri++) {
        for (ci = 0; ci < m->ntcx; ci++)
            TileCellsRect(m->tcx0[ci], m->tcx1[ci], m->txr0[ri], m->txr1[ri],
                          delta);
    }
    for (ci = 0; ci < m->nclx; ci++)
        TileCellsRect(m->clx0[ci], m->clx1[ci], m->clut_y, m->clut_y, delta);
}

X5_AI int TileMetaOverlapsRect(const TileMeta *m, int x0, int x1, int y0,
                               int y1) {
    int ri, ci;
    for (ri = 0; ri < m->ntxr; ri++) {
        if (y0 <= m->txr1[ri] && m->txr0[ri] <= y1) {
            for (ci = 0; ci < m->ntcx; ci++) {
                if (x0 <= m->tcx1[ci] && m->tcx0[ci] <= x1) return 1;
            }
        }
    }
    if (m->nclx && y0 <= m->clut_y && m->clut_y <= y1) {
        for (ci = 0; ci < m->nclx; ci++) {
            if (x0 <= m->clx1[ci] && m->clx0[ci] <= x1) return 1;
        }
    }
    return 0;
}

X5_AI void TileCacheAddActive(int idx) {
    tile_active_pos[idx] = (uint16_t)tile_active_count;
    tile_active[tile_active_count++] = (uint16_t)idx;
    tile_valid_count = tile_active_count;
}

X5_AI void TileCacheRemoveActive(int idx) {
    int pos = tile_active_pos[idx];
    int last = tile_active[--tile_active_count];
    tile_active[pos] = (uint16_t)last;
    tile_active_pos[last] = (uint16_t)pos;
    tile_valid_count = tile_active_count;
}

static void TileCacheInvalidateAll(void) {
    memset(tile_cell_refs, 0, sizeof tile_cell_refs);
    memset(tile_block_mask, 0, sizeof tile_block_mask);
    memset(tile_next, 0, sizeof tile_next);
    memset(tile_entries, 0, (size_t)TC_ENTRIES * sizeof(TileKey));
    memset(tile_meta, 0, (size_t)TC_ENTRIES * sizeof(TileMeta));
    tile_active_count = 0;
    tile_valid_count = 0;
}

static X5_HOT void TileCacheInvalidateRect(int x0, int x1, int y0, int y1) {
    int c0, c1, r0, r1, r, i;
    uint32_t cmask, hit = 0;
    if (!tile_valid_count || x0 > x1 || y0 > y1) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 1023) x1 = 1023;
    if (y1 > 511) y1 = 511;
    if (x0 > x1 || y0 > y1) return;
    c0 = x0 >> 5;
    c1 = x1 >> 5;
    r0 = y0 >> 5;
    r1 = y1 >> 5;
    cmask = (c1 == 31 ? 0xFFFFFFFFu : ((1u << (c1 + 1)) - 1u)) &
            (~0u << c0);
    for (r = r0; r <= r1; r++) {
        if (tile_block_mask[r] & cmask) {
            hit = 1;
            break;
        }
    }
    if (!hit) return;
    for (i = 0; i < tile_active_count; ) {
        int idx = tile_active[i];
        if (TileMetaOverlapsRect(&tile_meta[idx], x0, x1, y0, y1)) {
            TileCellsUpdate(&tile_meta[idx], -1);
            tile_entries[idx].key = 0;
            TileCacheRemoveActive(idx);
#ifdef X5_GPU_HOST_TEST
            x5_test_tc_inval++;
#endif
        } else {
            i++;
        }
    }
}

/* Small palette-expansion cache for 4bpp tile decode/blit.  Each packed source
 * byte (two 4-bit indices) maps to two RGB555 pixels, a 32-bit pair write
 * mask, and a 2-bit non-zero mask.  Entries self-validate against the 16 CLUT
 * halfwords before use; when a slot is recycled, cached 4bpp tiles that refer
 * to it are invalidated. */
#define PAL_CACHE_SLOTS 32
typedef struct {
    uint16_t pal[16];
    uint32_t pair[256];
    uint8_t mask2[256];
} PalCache;
static PalCache pal_cache[PAL_CACHE_SLOTS] __attribute__((aligned(8)));
static uint32_t pal_hash[PAL_CACHE_SLOTS];
static int pal_cache_next;

static X5_HOT X5_NOINLINE PalCache *PalCacheGet(const uint16_t *crow) {
    const x5_u32a *cs = (const x5_u32a *)crow;
    uint32_t h = 2166136261u;
    int i, j;
    PalCache *pc;
    for (j = 0; j < 8; j++) h = (h ^ cs[j]) * 16777619u;
    for (i = 0; i < PAL_CACHE_SLOTS; i++) {
        if (pal_hash[i] == h) {
            const x5_u32a *ps = (const x5_u32a *)pal_cache[i].pal;
            int same = 1;
            for (j = 0; j < 8; j++) {
                if (cs[j] != ps[j]) {
                    same = 0;
                    break;
                }
            }
            if (same) return &pal_cache[i];
        }
    }
    pc = &pal_cache[pal_cache_next];
    pal_hash[pal_cache_next] = h;
    pal_cache_next = (pal_cache_next + 1) % PAL_CACHE_SLOTS;
    {
        x5_u32a *ps = (x5_u32a *)pc->pal;
        for (j = 0; j < 8; j++) ps[j] = cs[j];
    }
    for (i = 0; i < 16; i++) {
        uint32_t hv = pc->pal[i];
        uint32_t hi_pair = hv << 16;
        uint8_t hi_m2 = (uint8_t)((hv != 0) << 1);
        int base = i << 4;
        for (j = 0; j < 16; j++) {
            uint32_t lv = pc->pal[j];
            int k = base + j;
            pc->pair[k] = lv | hi_pair;
            pc->mask2[k] = (uint8_t)((lv != 0) | hi_m2);
        }
    }
    return pc;
}

/* Fast decoder for the dominant 4bpp raw-texture layout: aligned u, no row
 * or column wrap.  Expands into the cached RGB555 tile via the palette pair
 * table (two pixels per 32-bit store). */
X5_AI void TileCacheTouchRect(int x0, int x1, int y0, int y1) {
    int c0, c1, r0, r1, r;
    uint32_t cmask;
    if (!tile_valid_count) return;
    c0 = x0 >> 5;
    c1 = x1 >> 5;
    r0 = y0 >> 5;
    r1 = y1 >> 5;
    cmask = (c1 == 31 ? 0xFFFFFFFFu : ((1u << (c1 + 1)) - 1u)) &
            (~0u << c0);
    for (r = r0; r <= r1; r++) {
        if (tile_block_mask[r] & cmask) {
            TileCacheInvalidateRect(x0, x1, y0, y1);
            return;
        }
    }
}

static X5_HOT X5_NOINLINE void TileDecode4Fast(int idx, uint16_t tpage,
                                               uint16_t clut, int u0, int v0) {
    uint16_t *out = tile_pix[idx];
    uint16_t *rm = tile_meta[idx].row_mask;
    int tx = (tpage & 0xf) * 64 + (u0 >> 2);
    int ty = ((tpage >> 4) & 1) * 256 + v0;
    const uint16_t *crow = VRAM + ((clut >> 6) & 511) * (int)VRAM_W +
                           (clut & 0x3f) * 16;
    const PalCache *pc = PalCacheGet(crow);
    const uint32_t *pair = pc->pair;
    int py;
    for (py = 0; py < 16; py++) {
        const uint16_t *tr = VRAM + (ty + py) * (int)VRAM_W + tx;
        uint16_t *o = out + py * 16;
        uint32_t p0, p1, p2, p3;
        uint32_t bits;
        p0 = tr[0]; p1 = tr[1]; p2 = tr[2]; p3 = tr[3];
#define X5_T4W(pk, base)                                                   \
        do {                                                               \
            uint32_t _b0 = (pk) & 0xffu;                                   \
            uint32_t _b1 = ((pk) >> 8) & 0xffu;                            \
            *(x5_u32a *)(o + (base)) = pair[_b0];                          \
            *(x5_u32a *)(o + (base) + 2) = pair[_b1];                      \
        } while (0)
        X5_T4W(p0, 0);
        X5_T4W(p1, 4);
        X5_T4W(p2, 8);
        X5_T4W(p3, 12);
#undef X5_T4W
        bits = (uint32_t)pc->mask2[p0 & 0xffu] |
               ((uint32_t)pc->mask2[(p0 >> 8) & 0xffu] << 2) |
               ((uint32_t)pc->mask2[p1 & 0xffu] << 4) |
               ((uint32_t)pc->mask2[(p1 >> 8) & 0xffu] << 6) |
               ((uint32_t)pc->mask2[p2 & 0xffu] << 8) |
               ((uint32_t)pc->mask2[(p2 >> 8) & 0xffu] << 10) |
               ((uint32_t)pc->mask2[p3 & 0xffu] << 12) |
               ((uint32_t)pc->mask2[(p3 >> 8) & 0xffu] << 14);
        rm[py] = (uint16_t)bits;
    }
}

static X5_HOT X5_NOINLINE void TileDecodeEntry(int idx, uint16_t tpage,
                                               uint16_t clut, int u0, int v0) {
    uint16_t *pix = tile_pix[idx];
    uint16_t *rm = tile_meta[idx].row_mask;
    int depth = (tpage >> 7) & 3;
    int tx = (tpage & 0xf) * 64;
    int tyb = ((tpage >> 4) & 1) * 256;
    int cx = (clut & 0x3f) * 16;
    int cy = (clut >> 6) & 511;
    const uint16_t *crow = VRAM + cy * (int)VRAM_W;
    int py, px;
    u0 &= 0xff;
    v0 &= 0xff;
    if (depth == 0 && (u0 & 3) == 0 && u0 <= 240 && v0 <= 240) {
        TileDecode4Fast(idx, tpage, clut, u0, v0);
        return;
    }
    if (depth == 0) {
        uint16_t pal[16];
        int nowrap = u0 <= 240;
        for (px = 0; px < 16; px++) pal[px] = crow[cx + px];
        for (py = 0; py < 16; py++) {
            int v = (v0 + py) & 0xff;
            const uint16_t *trow = VRAM + (tyb + v) * (int)VRAM_W;
            uint16_t *out = pix + py * 16;
            uint32_t bits = 0;
            if (nowrap) {
                int u = u0;
                px = 0;
                if ((u0 & 1) == 0) {
                    while (px < 16 && (u & 3)) {
                        uint16_t packed = trow[tx + (u >> 2)];
                        uint16_t t = pal[(packed >> ((u & 3) << 2)) & 15];
                        out[px] = t;
                        if (t) bits |= 1u << px;
                        px++;
                        u++;
                    }
                    while (px + 4 <= 16) {
                        uint16_t packed = trow[tx + (u >> 2)];
                        uint16_t t0 = pal[packed & 15];
                        uint16_t t1 = pal[(packed >> 4) & 15];
                        uint16_t t2 = pal[(packed >> 8) & 15];
                        uint16_t t3 = pal[packed >> 12];
                        *(x5_u32a *)(out + px) =
                            (uint32_t)t0 | ((uint32_t)t1 << 16);
                        *(x5_u32a *)(out + px + 2) =
                            (uint32_t)t2 | ((uint32_t)t3 << 16);
                        if (t0) bits |= 1u << px;
                        if (t1) bits |= 1u << (px + 1);
                        if (t2) bits |= 1u << (px + 2);
                        if (t3) bits |= 1u << (px + 3);
                        px += 4;
                        u += 4;
                    }
                    while (px < 16) {
                        uint16_t packed = trow[tx + (u >> 2)];
                        uint16_t t = pal[(packed >> ((u & 3) << 2)) & 15];
                        out[px] = t;
                        if (t) bits |= 1u << px;
                        px++;
                        u++;
                    }
                } else {
                    while (px < 16) {
                        uint16_t w = trow[tx + (u >> 2)];
                        uint32_t sh = (uint32_t)(u & 3) << 2;
                        uint16_t t0 = pal[(w >> sh) & 15];
                        uint16_t t1;
                        if (sh <= 8)
                            t1 = pal[(w >> (sh + 4)) & 15];
                        else
                            t1 = pal[trow[tx + ((u + 1) >> 2)] & 15];
                        *(x5_u32a *)(out + px) =
                            (uint32_t)t0 | ((uint32_t)t1 << 16);
                        if (t0) bits |= 1u << px;
                        if (t1) bits |= 1u << (px + 1);
                        px += 2;
                        u += 2;
                    }
                }
            } else {
                for (px = 0; px < 16; px++) {
                    int u = (u0 + px) & 0xff;
                    uint16_t packed = trow[(tx + (u >> 2)) & 1023];
                    uint16_t t = pal[(packed >> ((u & 3) << 2)) & 15];
                    out[px] = t;
                    if (t) bits |= 1u << px;
                }
            }
            rm[py] = (uint16_t)bits;
        }
    } else if (depth == 1) {
        int nowrap = u0 <= 240;
        for (py = 0; py < 16; py++) {
            int v = (v0 + py) & 0xff;
            const uint16_t *trow = VRAM + (tyb + v) * (int)VRAM_W;
            uint16_t *out = pix + py * 16;
            uint32_t bits = 0;
            if (nowrap) {
                int u = u0;
                if ((u0 & 1) == 0) {
                    for (px = 0; px < 16; px += 2) {
                        uint16_t packed = trow[(tx + (u >> 1)) & 1023];
                        uint16_t t0 = crow[(cx + (packed & 255)) & 1023];
                        uint16_t t1 = crow[(cx + (packed >> 8)) & 1023];
                        *(x5_u32a *)(out + px) =
                            (uint32_t)t0 | ((uint32_t)t1 << 16);
                        if (t0) bits |= 1u << px;
                        if (t1) bits |= 1u << (px + 1);
                        u += 2;
                    }
                } else {
                    for (px = 0; px < 16; px += 2) {
                        uint16_t p0 = trow[(tx + (u >> 1)) & 1023];
                        uint16_t p1 = trow[(tx + ((u + 1) >> 1)) & 1023];
                        uint16_t t0 = crow[(cx + (p0 >> 8)) & 1023];
                        uint16_t t1 = crow[(cx + (p1 & 255)) & 1023];
                        *(x5_u32a *)(out + px) =
                            (uint32_t)t0 | ((uint32_t)t1 << 16);
                        if (t0) bits |= 1u << px;
                        if (t1) bits |= 1u << (px + 1);
                        u += 2;
                    }
                }
            } else {
                for (px = 0; px < 16; px++) {
                    int u = (u0 + px) & 0xff;
                    uint16_t packed = trow[(tx + (u >> 1)) & 1023];
                    uint16_t t =
                        crow[(cx + ((packed >> ((u & 1) << 3)) & 255)) &
                             1023];
                    out[px] = t;
                    if (t) bits |= 1u << px;
                }
            }
            rm[py] = (uint16_t)bits;
        }
    } else {
        int nowrap = u0 <= 240;
        for (py = 0; py < 16; py++) {
            int v = (v0 + py) & 0xff;
            const uint16_t *trow = VRAM + (tyb + v) * (int)VRAM_W;
            uint16_t *out = pix + py * 16;
            uint32_t bits = 0;
            if (nowrap) {
                int u = u0;
                for (px = 0; px < 16; px += 2) {
                    uint16_t t0 = trow[(tx + u) & 1023];
                    uint16_t t1 = trow[(tx + u + 1) & 1023];
                    *(x5_u32a *)(out + px) =
                        (uint32_t)t0 | ((uint32_t)t1 << 16);
                    if (t0) bits |= 1u << px;
                    if (t1) bits |= 1u << (px + 1);
                    u += 2;
                }
            } else {
                for (px = 0; px < 16; px++) {
                    int u = (u0 + px) & 0xff;
                    uint16_t t = trow[(tx + u) & 1023];
                    out[px] = t;
                    if (t) bits |= 1u << px;
                }
            }
            rm[py] = (uint16_t)bits;
        }
    }
}

static X5_HOT X5_NOINLINE int TileCacheLookup(uint32_t key, uint16_t ckey) {
    uint32_t h = key * 0x9E3779B1u ^ ((uint32_t)ckey * 40503u);
    int set, base, w;
    h ^= h >> 15;
    set = (int)(h & TC_SET_MASK);
    base = set * (int)TC_WAYS;
    for (w = 0; w < (int)TC_WAYS; w++) {
        uint32_t tk = tile_entries[base + w].key;
        if (tk && (tk & 0x7FFFFFFFu) == key &&
            tile_entries[base + w].clut == ckey) {
#ifdef X5_GPU_HOST_TEST
            x5_test_tc_hits++;
#endif
            return base + w;
        }
    }
#ifdef X5_GPU_HOST_TEST
    x5_test_tc_misses++;
#endif
    return -1;
}

static X5_HOT X5_NOINLINE int TileCacheInsert(uint16_t tpage,
                                              uint32_t key, uint16_t ckey,
                                              int u0, int v0) {
    uint32_t h = key * 0x9E3779B1u ^ ((uint32_t)ckey * 40503u);
    int set, base, w, way, idx;
    TileMeta *m;
    h ^= h >> 15;
    set = (int)(h & TC_SET_MASK);
    base = set * (int)TC_WAYS;
    way = -1;
    for (w = 0; w < (int)TC_WAYS; w++) {
        if (!tile_entries[base + w].key) {
            way = w;
            break;
        }
    }
    if (way < 0) {
        way = tile_next[set];
        tile_next[set] = (uint8_t)((way + 1 >= (int)TC_WAYS) ? 0 : way + 1);
    }
    idx = base + way;
    m = &tile_meta[idx];
    if (tile_entries[idx].key) {
        TileCellsUpdate(m, -1);
        tile_entries[idx].key = 0;
        TileCacheRemoveActive(idx);
    }
    TileGeoInit(m, tpage, ckey, u0, v0);
    TileDecodeEntry(idx, tpage, ckey, u0, v0);
    {
        uint32_t all = 0xFFFFu;
        int py;
        for (py = 0; py < 16; py++) all &= m->row_mask[py];
        m->opaque = (all == 0xFFFFu);
    }
    tile_entries[idx].clut = ckey;
    tile_entries[idx].key = key | 0x80000000u;
    TileCacheAddActive(idx);
    TileCellsUpdate(m, 1);
    return idx;
}

/* Copy one fully opaque 16-pixel tile row.  `odd` is the halfword parity of
 * the destination row start (constant for all rows of a tile). */
typedef struct { uint32_t w[8]; } TileRow32;

X5_AI void TileCopyFullRow(uint16_t *d, const uint16_t *s, int odd) {
    const TileRow32 *sr = (const TileRow32 *)s;
    if (!odd) {
        *(TileRow32 *)d = *sr;
    } else {
        const uint32_t *sw = sr->w;
        uint32_t w0 = sw[0], w1 = sw[1], w2 = sw[2], w3 = sw[3];
        uint32_t w4 = sw[4], w5 = sw[5], w6 = sw[6], w7 = sw[7];
        x5_u32a *dw = (x5_u32a *)(d + 1);
        d[0] = (uint16_t)w0;
        dw[0] = (w0 >> 16) | (w1 << 16);
        dw[1] = (w1 >> 16) | (w2 << 16);
        dw[2] = (w2 >> 16) | (w3 << 16);
        dw[3] = (w3 >> 16) | (w4 << 16);
        dw[4] = (w4 >> 16) | (w5 << 16);
        dw[5] = (w5 >> 16) | (w6 << 16);
        dw[6] = (w6 >> 16) | (w7 << 16);
        d[15] = (uint16_t)(w7 >> 16);
    }
}

/* Write only the non-zero texels of a 16-pixel row (bit i of `bits` marks a
 * non-zero texel).  Both destination alignments use branchless 32-bit
 * read-modify-write merges with a 4-entry pair-mask table. */
X5_AI void TileBlitRowPartial(const uint16_t *s, uint16_t *d, uint32_t bits) {
    static const uint32_t pairmask[4] = { 0u, 0x0000FFFFu, 0xFFFF0000u,
                                          0xFFFFFFFFu };
    const x5_u32a *sw = (const x5_u32a *)s;
    if (((uintptr_t)d & 2u) == 0) {
        x5_u32a *dw = (x5_u32a *)d;
        static const uint8_t pop8[256] = {
            0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4,1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,
            1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
            1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
            2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,
            1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5,2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,
            2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,
            2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6,3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,
            3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7,4,5,5,6,5,6,6,7,5,6,6,7,6,7,7,8
        };
        int pop = pop8[bits & 0xffu] + pop8[(bits >> 8) & 0xffu];
        if (pop >= 10) {
            TileRow32 dr = *(const TileRow32 *)d;
            TileRow32 dst2;
            int p;
            for (p = 0; p < 8; p++) {
                uint32_t ms = bits & 3u;
                uint32_t old = dr.w[p];
                uint32_t tw = sw[p];
                dst2.w[p] = old ^ ((old ^ tw) & pairmask[ms]);
                bits >>= 2;
            }
            *(TileRow32 *)d = dst2;
            return;
        }
        {
            int p;
            for (p = 0; p < 8; p++) {
                uint32_t ms = bits & 3u;
                if (ms == 3u) {
                    dw[p] = sw[p];
                } else if (ms) {
                    uint32_t old = dw[p];
                    uint32_t tw = sw[p];
                    uint32_t mask = pairmask[ms];
                    dw[p] = old ^ ((old ^ tw) & mask);
                }
                bits >>= 2;
            }
        }
    } else {
        uint32_t w0 = sw[0], w1 = sw[1], w2 = sw[2], w3 = sw[3];
        uint32_t w4 = sw[4], w5 = sw[5], w6 = sw[6], w7 = sw[7];
        x5_u32a *dw = (x5_u32a *)(d + 1);
        uint32_t b = bits >> 1;
        if (bits & 1u) d[0] = s[0];
        {
            int p;
            for (p = 0; p < 7; p++) {
                uint32_t ms = b & 3u;
                if (ms) {
                    uint32_t tw;
                    if (p == 0) tw = (w0 >> 16) | (w1 << 16);
                    else if (p == 1) tw = (w1 >> 16) | (w2 << 16);
                    else if (p == 2) tw = (w2 >> 16) | (w3 << 16);
                    else if (p == 3) tw = (w3 >> 16) | (w4 << 16);
                    else if (p == 4) tw = (w4 >> 16) | (w5 << 16);
                    else if (p == 5) tw = (w5 >> 16) | (w6 << 16);
                    else tw = (w6 >> 16) | (w7 << 16);
                    if (ms == 3u) {
                        dw[p] = tw;
                    } else {
                        uint32_t old = dw[p];
                        uint32_t mask = pairmask[ms];
                        dw[p] = old ^ ((old ^ tw) & mask);
                    }
                }
                b >>= 2;
            }
        }
        if (bits & 0x8000u) d[15] = s[15];
    }
}

static X5_HOT X5_NOINLINE void TileBlit16(int idx, int x0, int y0, int px0,
                                          int px1, int py0, int py1) {
    const TileMeta *m = &tile_meta[idx];
    const uint16_t *tile = tile_pix[idx];
    int py;
    if (px0 == 0 && px1 == 16) {
        int odd = x0 & 1;
        if (m->opaque) {
            for (py = py0; py < py1; py++)
                TileCopyFullRow(VRAM + (unsigned)(y0 + py) * VRAM_W + x0,
                                tile + py * 16, odd);
            return;
        }
        for (py = py0; py < py1; py++) {
            uint32_t mb = m->row_mask[py];
            const uint16_t *s;
            uint16_t *d;
            if (!mb) continue;
            s = tile + py * 16;
            d = VRAM + (unsigned)(y0 + py) * VRAM_W + x0;
            if (mb == 0xFFFFu)
                TileCopyFullRow(d, s, odd);
            else
                TileBlitRowPartial(s, d, mb);
        }
        return;
    }
    /* Clipped width (screen-edge sprites): rare, keep simple and exact. */
    for (py = py0; py < py1; py++) {
        uint32_t mb = m->row_mask[py];
        const uint16_t *s;
        uint16_t *d;
        int px;
        if (!mb) continue;
        s = tile + py * 16;
        d = VRAM + (unsigned)(y0 + py) * VRAM_W + (x0 + px0);
        for (px = px0; px < px1; px++)
            if (mb & (1u << px)) d[px - px0] = s[px];
    }
}

static X5_HOT int TileSourceOverlapsRect(uint16_t tpage, uint16_t ckey, int v0,
                                  int x0, int x1, int y0, int y1) {
    int depth = (tpage >> 7) & 3;
    int tx = (tpage & 0xf) * 64;
    int tyb = ((tpage >> 4) & 1) * 256;
    int v = v0 & 0xff;
    int vend = v + 15;
    int yhit;
    if (vend <= 255) {
        yhit = (y0 <= tyb + vend && tyb + v <= y1);
    } else {
        yhit = (y0 <= tyb + 255 && tyb + v <= y1) ||
               (y0 <= tyb + vend - 256 && tyb <= y1);
    }
    if (yhit) {
        int xe = tx + ((depth == 0) ? 63 : ((depth == 1) ? 127 : 255));
        int xhit;
        if (xe <= 1023) {
            xhit = (x0 <= xe && tx <= x1);
        } else {
            xhit = (tx <= x1) || (x0 <= xe - 1024);
        }
        if (xhit) return 1;
    }
    if (depth < 2) {
        int cy = (ckey >> 6) & 511;
        if (y0 <= cy && cy <= y1) {
            int cx = (ckey & 0x3f) * 16;
            int ce = cx + ((depth == 0) ? 15 : 255);
            if (ce <= 1023) {
                if (x0 <= ce && cx <= x1) return 1;
            } else {
                if ((cx <= x1) || (x0 <= ce - 1024)) return 1;
            }
        }
    }
    return 0;
}

/* Returns 1 when the tile was drawn from cache, 0 when the caller must use
 * the exact scalar/interleaved path (destination overlaps own source). */
static X5_HOT X5_NOINLINE int TileCacheTryDraw16(int x0, int y0, int u0,
                                                 int v0, uint16_t clut, int px0,
                                                 int px1, int py0, int py1) {
    uint16_t tpage = cur_tpage;
    uint16_t ckey = (uint16_t)(((tpage >> 7) & 3) >= 2 ? 0
                                                       : (clut & 0x7fffu));
    uint32_t key = ((uint32_t)tpage & 0x1ffu) |
                   ((uint32_t)(u0 & 0xff) << 9) |
                   ((uint32_t)(v0 & 0xff) << 17);
    int xd0 = x0 + px0, xd1 = x0 + px1 - 1;
    int yd0 = y0 + py0, yd1 = y0 + py1 - 1;
    int idx = TileCacheLookup(key, ckey);
    if (idx >= 0) {
        if (TileMetaOverlapsRect(&tile_meta[idx], xd0, xd1, yd0, yd1))
            return 0;
    } else {
        if (TileSourceOverlapsRect(tpage, ckey, v0, xd0, xd1, yd0, yd1))
            return 0;
        idx = TileCacheInsert(tpage, key, ckey, u0, v0);
    }
    TileBlit16(idx, x0, y0, px0, px1, py0, py1);
    return 1;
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
    TileCacheInvalidateRect(min_x, max_x, min_y, max_y);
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

/* Incremental exact floor(N/area) stepping: decompose the per-pixel delta
 * d = dq*area + dr (0 <= dr < area) once per triangle, then track quotient
 * and remainder across a scanline span.  Equivalent to DivArea for every
 * pixel inside the triangle, without per-pixel multiplies. */
X5_AI void IncStepConst(int d, int area, int *dq, int *dr) {
    int q = d / area;
    int r = d - q * area;
    if (r < 0) {
        r += area;
        q--;
    }
    *dq = q;
    *dr = r;
}

X5_AI int IncStart(uint32_t n, uint32_t recip, uint32_t area, int *r) {
    int q = DivArea(n, recip, area);
    *r = (int)(n - (uint32_t)q * area);
    return q;
}

#define X5_INC_TAKE(dstv, q, r, dq, dr)                                    \
    do {                                                                   \
        dstv = (q);                                                        \
        (q) += (dq);                                                       \
        (r) += (dr);                                                       \
        if ((r) >= area) {                                                 \
            (r) -= area;                                                   \
            (q)++;                                                         \
        }                                                                  \
    } while (0)

/* Exact per-row span of pixels satisfying A>=tlA && B>=tlB && C>=tlC
 * (equivalent to the reference's signed OR test).  Each edge is linear in
 * x; solving the three inequalities gives one integer interval per row. */
X5_AI int TriEdgeLimit(int r, int d, int *lo, int *hi) {
    if (d == 0) return r >= 0;
    if (d > 0) {
        if (r < 0) {
            uint32_t t = ((uint32_t)(-r) + (uint32_t)d - 1u) / (uint32_t)d;
            if ((int)t > *lo) {
                *lo = (int)t;
                if (*lo > *hi) return 0;
            }
        }
    } else {
        uint32_t t;
        if (r < 0) return 0;
        t = (uint32_t)r / (uint32_t)(-d);
        if ((int)t < *hi) *hi = (int)t;
        if (*lo > *hi) return 0;
    }
    return 1;
}

X5_AI int TriRowSpan(int max_t, int rowA, int rowB, int rowC, int dA, int dB,
                     int dC, int tlA, int tlB, int tlC, int *out_lo,
                     int *out_hi) {
    int lo = 0, hi = max_t;
    if (!TriEdgeLimit(rowA - tlA, dA, &lo, &hi)) return 0;
    if (!TriEdgeLimit(rowB - tlB, dB, &lo, &hi)) return 0;
    if (!TriEdgeLimit(rowC - tlC, dC, &lo, &hi)) return 0;
    if (lo > hi) return 0;
    *out_lo = lo;
    *out_hi = hi;
    return 1;
}

/* Tight leaf loop for the dominant small opaque raw-textured quads (0x2D):
 * 4bpp, depth0, full texture window, no masks/semi, inside the fast range.
 * Returns 0 when the generic RasterRawTriangle fallback must handle the call. */
static X5_HOT X5_NOINLINE int RasterRawTriFast(SwVertex a, SwVertex b,
                                               SwVertex c, int semi,
                                               uint16_t tpage, uint16_t clut) {
    int64_t area64;
    int area, min_x, max_x, min_y, max_y, y, pm, sm;
    int dA_dx, dA_dy, dB_dx, dB_dy, dC_dx, dC_dy;
    int Am, Bm, Cm, tlA, tlB, tlC;
    int dux, duy, dvx, dvy;
    uint32_t recip, rowNu, rowNv;
    const uint16_t *clut_base;
    int tx, tyb;
    if (semi || preserve_masked || set_mask_bit) return 0;
    if (((tpage >> 7) & 3) != 0) return 0;
    if (twin_and_x != 0xff || twin_and_y != 0xff ||
        twin_or_x != 0 || twin_or_y != 0)
        return 0;
    if (draw_area_start.x > draw_area_end.x ||
        draw_area_start.y > draw_area_end.y)
        return 1;
    area64 = (int64_t)(b.x - a.x) * (c.y - a.y) -
             (int64_t)(b.y - a.y) * (c.x - a.x);
    if (!area64) return 1;
    if (area64 < 0) {
        SwVertex t = b;
        b = c;
        c = t;
        area64 = -area64;
    }
    if (area64 > FAST_AREA_LIMIT ||
        (unsigned)(a.x + 4096) > 8192u || (unsigned)(b.x + 4096) > 8192u ||
        (unsigned)(c.x + 4096) > 8192u ||
        (unsigned)(a.y + 4096) > 8192u || (unsigned)(b.y + 4096) > 8192u ||
        (unsigned)(c.y + 4096) > 8192u)
        return 0;
    area = (int)area64;
    min_x = clampi(Min3(a.x, b.x, c.x), draw_area_start.x, draw_area_end.x);
    max_x = clampi(Max3(a.x, b.x, c.x), draw_area_start.x, draw_area_end.x);
    min_y = clampi(Min3(a.y, b.y, c.y), draw_area_start.y, draw_area_end.y);
    max_y = clampi(Max3(a.y, b.y, c.y), draw_area_start.y, draw_area_end.y);
    min_x = clampi(min_x, 0, (int)VRAM_W - 1);
    max_x = clampi(max_x, 0, (int)VRAM_W - 1);
    min_y = clampi(min_y, 0, (int)VRAM_H - 1);
    max_y = clampi(max_y, 0, (int)VRAM_H - 1);
    if (min_x > max_x || min_y > max_y) return 1;
    if ((max_x - min_x + 1) * (max_y - min_y + 1) > 512) return 0;
    TileCacheInvalidateRect(min_x, max_x, min_y, max_y);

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
    dux = dA_dx * a.u + dB_dx * b.u + dC_dx * c.u;
    duy = dA_dy * a.u + dB_dy * b.u + dC_dy * c.u;
    dvx = dA_dx * a.v + dB_dx * b.v + dC_dx * c.v;
    dvy = dA_dy * a.v + dB_dy * b.v + dC_dy * c.v;
    rowNu = (uint32_t)Am * (uint32_t)a.u +
            (uint32_t)Bm * (uint32_t)b.u +
            (uint32_t)Cm * (uint32_t)c.u;
    rowNv = (uint32_t)Am * (uint32_t)a.v +
            (uint32_t)Bm * (uint32_t)b.v +
            (uint32_t)Cm * (uint32_t)c.v;
    clut_base = VRAM + ((clut >> 6) & 511) * (int)VRAM_W +
                (clut & 0x3f) * 16;
    tx = (tpage & 0xf) * 64;
    tyb = ((tpage >> 4) & 1) * 256;
    pm = sm = 0;
    (void)pm;
    (void)sm;

    {
        int rowA = Am, rowB = Bm, rowC = Cm;
        int max_t = max_x - min_x;
        int duq, dur, dvq, dvr;
        IncStepConst(dux, area, &duq, &dur);
        IncStepConst(dvx, area, &dvq, &dvr);
        for (y = min_y; y <= max_y; y++) {
            int lo, hi;
            if (TriRowSpan(max_t, rowA, rowB, rowC, dA_dx, dB_dx, dC_dx,
                           tlA, tlB, tlC, &lo, &hi)) {
                int n = hi - lo + 1;
                uint32_t Nu = rowNu + (uint32_t)dux * (uint32_t)lo;
                uint32_t Nv = rowNv + (uint32_t)dvx * (uint32_t)lo;
                int ru, rv;
                int qu = IncStart(Nu, recip, (uint32_t)area, &ru);
                int qv = IncStart(Nv, recip, (uint32_t)area, &rv);
                uint16_t *dst =
                    VRAM + (unsigned)y * VRAM_W + min_x + lo;
                while (n--) {
                    int u, v;
                    unsigned uu, vv;
                    uint16_t packed, texel;
                    X5_INC_TAKE(u, qu, ru, duq, dur);
                    X5_INC_TAKE(v, qv, rv, dvq, dvr);
                    uu = (unsigned)u & 0xffu;
                    vv = (unsigned)v & 0xffu;
                    packed = VRAM[(tyb + (int)vv) * (int)VRAM_W +
                                  ((tx + (int)(uu >> 2)) & 1023)];
                    texel = clut_base[(packed >> ((uu & 3) << 2)) & 15];
                    if (texel) *dst = texel;
                    dst++;
                }
            }
            rowA += dA_dy;
            rowB += dB_dy;
            rowC += dC_dy;
            rowNu += (uint32_t)duy;
            rowNv += (uint32_t)dvy;
        }
    }
    return 1;
}

/* Axis-aligned raw textured quads (all observed 0x2D draws): coverage is the
 * exact integer rectangle [xL,xR) x [yT,yB) and UVs interpolate independently
 * as floor((u0*(xR-x)+u1*(x-xL))/dx) and likewise for v.  Matches splitting
 * the quad into the two RasterTriangle calls with far less per-pixel work. */
static X5_HOT X5_NOINLINE void RasterRawRectRow0(uint16_t *dst, int n, int qu,
                                                 int dq,
                                                 const uint16_t *texptr,
                                                 const uint16_t *clut_base) {
    while (n >= 2) {
        int u0 = qu & 0xff;
        int u1 = (qu + dq) & 0xff;
        uint16_t p0 = texptr[u0 >> 2];
        uint16_t p1 = texptr[u1 >> 2];
        uint16_t t0 = clut_base[(p0 >> ((u0 & 3) << 2)) & 15];
        uint16_t t1 = clut_base[(p1 >> ((u1 & 3) << 2)) & 15];
        if (t0) dst[0] = t0;
        if (t1) dst[1] = t1;
        dst += 2;
        qu += dq << 1;
        n -= 2;
    }
    if (n) {
        int uu = qu & 0xff;
        uint16_t packed = texptr[uu >> 2];
        uint16_t texel = clut_base[(packed >> ((uu & 3) << 2)) & 15];
        if (texel) *dst = texel;
    }
}

static X5_HOT X5_NOINLINE void RasterRawRectRow(uint16_t *dst, int n, int qu,
                                                int ru, int dq, int dr,
                                                int dx,
                                                const uint16_t *texptr,
                                                const uint16_t *clut_base) {
    do {
        int uu = qu & 0xff;
        uint16_t packed = texptr[uu >> 2];
        uint16_t texel = clut_base[(packed >> ((uu & 3) << 2)) & 15];
        if (texel) *dst = texel;
        dst++;
        qu += dq;
        ru += dr;
        if (ru >= dx) {
            ru -= dx;
            qu++;
        }
    } while (--n);
}

static X5_HOT X5_NOINLINE int RasterRawRectAxis(const SwVertex *v0,
                                                const SwVertex *v1,
                                                const SwVertex *v2,
                                                const SwVertex *v3,
                                                uint16_t tpage,
                                                uint16_t clut) {
    int xL, xR, yT, yB, dx, dy;
    int x0, x1, y0, y1, yy;
    int tx, tyb, u0, u1, v0v, v2v;
    int du, dq, dr, qu0, ru0, dv, dvq, dvr, qv, rv;
    const uint16_t *clut_base;
    if (preserve_masked || set_mask_bit) return 0;
    if (((tpage >> 7) & 3) != 0) return 0;
    if (twin_and_x != 0xff || twin_and_y != 0xff ||
        twin_or_x != 0 || twin_or_y != 0)
        return 0;
    if (!(v0->y == v1->y && v2->y == v3->y &&
          v0->x == v2->x && v1->x == v3->x))
        return 0;
    xL = v0->x;
    xR = v1->x;
    yT = v0->y;
    yB = v2->y;
    if (xL >= xR || yT >= yB) return 0;
    if (!(v0->u == v2->u && v1->u == v3->u &&
          v0->v == v1->v && v2->v == v3->v))
        return 0;
    if ((unsigned)(xL + 4096) > 8192u || (unsigned)(xR + 4096) > 8192u ||
        (unsigned)(yT + 4096) > 8192u || (unsigned)(yB + 4096) > 8192u)
        return 0;
    if (draw_area_start.x > draw_area_end.x ||
        draw_area_start.y > draw_area_end.y)
        return 1;
    x0 = clampi(xL, 0, (int)VRAM_W);
    x1 = clampi(xR, 0, (int)VRAM_W);
    if (x0 < draw_area_start.x) x0 = clampi(draw_area_start.x, 0, (int)VRAM_W);
    if (x1 > draw_area_end.x + 1)
        x1 = clampi(draw_area_end.x + 1, 0, (int)VRAM_W);
    y0 = clampi(yT, 0, (int)VRAM_H);
    y1 = clampi(yB, 0, (int)VRAM_H);
    if (y0 < draw_area_start.y) y0 = clampi(draw_area_start.y, 0, (int)VRAM_H);
    if (y1 > draw_area_end.y + 1)
        y1 = clampi(draw_area_end.y + 1, 0, (int)VRAM_H);
    if (x0 >= x1 || y0 >= y1) return 1;
    TileCacheInvalidateRect(x0, x1 - 1, y0, y1 - 1);
    dx = xR - xL;
    dy = yB - yT;
    u0 = v0->u;
    u1 = v1->u;
    v0v = v0->v;
    v2v = v2->v;
    clut_base = VRAM + ((clut >> 6) & 511) * (int)VRAM_W +
                (clut & 0x3f) * 16;
    tx = (tpage & 0xf) * 64;
    tyb = ((tpage >> 4) & 1) * 256;
    du = u1 - u0;
    IncStepConst(du, dx, &dq, &dr);
    {
        int un0 = u0 * (xR - x0) + u1 * (x0 - xL);
        int vn0 = v0v * (yB - y0) + v2v * (y0 - yT);
        qu0 = un0 / dx;
        ru0 = un0 - qu0 * dx;
        qv = vn0 / dy;
        rv = vn0 - qv * dy;
    }
    dv = v2v - v0v;
    IncStepConst(dv, dy, &dvq, &dvr);
    for (yy = y0; yy < y1; yy++) {
        int vv = qv & 0xff;
        const uint16_t *texptr = VRAM + (tyb + vv) * (int)VRAM_W + tx;
        uint16_t *dst = VRAM + (unsigned)yy * VRAM_W + x0;
        if (dr == 0)
            RasterRawRectRow0(dst, x1 - x0, qu0, dq, texptr, clut_base);
        else
            RasterRawRectRow(dst, x1 - x0, qu0, ru0, dq, dr, dx, texptr,
                             clut_base);
        qv += dvq;
        rv += dvr;
        if (rv >= dy) {
            rv -= dy;
            qv++;
        }
    }
    return 1;
}

/* Raw textured polygons (0x2D quads and similar).  Kept out of the large
 * generic RasterTriangle as a compact function so the dominant small quads
 * stay register- and I-cache-friendly. */
static X5_HOT X5_NOINLINE void RasterRawTriangle(SwVertex a, SwVertex b,
                                                 SwVertex c, int semi,
                                                 int gouraud, uint16_t tpage,
                                                 uint16_t clut) {
    int64_t area64;
    int area, min_x, max_x, min_y, max_y, y, pm, sm, abr;
    int dA_dx, dA_dy, dB_dx, dB_dy, dC_dx, dC_dy;
    int Am, Bm, Cm, tlA, tlB, tlC;
    uint32_t recip;

    if (RasterRawTriFast(a, b, c, semi, tpage, clut)) return;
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
        RasterTriangleSlow(a, b, c, 1, 1, semi, gouraud, tpage, clut);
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
    TileCacheInvalidateRect(min_x, max_x, min_y, max_y);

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
        int max_t = max_x - min_x;
        int large = ((max_t + 1) * (max_y - min_y + 1)) > 512;
        int direct_store = (!semi && !pm && !sm);

        if (!large && direct_store && ti.depth == 0 &&
            twin_and_x == 0xff && twin_and_y == 0xff &&
            twin_or_x == 0 && twin_or_y == 0) {
            const uint16_t *vram = VRAM;
            const uint16_t *clut_base =
                vram + ti.clut_y * (int)VRAM_W + ti.clut_x;
            int tx = ti.tx, tyb = ti.ty_base;
            for (y = min_y; y <= max_y; y++) {
                int A = rowA, B = rowB, C = rowC;
                uint32_t Nu = rowNu, Nv = rowNv;
                int x;
                uint16_t *dst = VRAM + (unsigned)y * VRAM_W + min_x;
                for (x = min_x; x <= max_x; x++, dst++) {
                    if (((A - tlA) | (B - tlB) | (C - tlC)) >= 0) {
                        int u = DivArea(Nu, recip, (uint32_t)area);
                        int v = DivArea(Nv, recip, (uint32_t)area);
                        unsigned uu = (unsigned)u & 0xffu;
                        unsigned vv = (unsigned)v & 0xffu;
                        uint16_t packed =
                            vram[(tyb + (int)vv) * (int)VRAM_W +
                                 ((tx + (int)(uu >> 2)) & 1023)];
                        uint16_t texel =
                            clut_base[(packed >> ((uu & 3) << 2)) & 15];
                        if (texel) *dst = texel;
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

        {
            int duq = 0, dur = 0, dvq = 0, dvr = 0;
            if (large) {
                IncStepConst(dux, area, &duq, &dur);
                IncStepConst(dvx, area, &dvq, &dvr);
            }
            for (y = min_y; y <= max_y; y++) {
                if (large) {
                    int lo, hi;
                    if (TriRowSpan(max_t, rowA, rowB, rowC, dA_dx, dB_dx,
                                   dC_dx, tlA, tlB, tlC, &lo, &hi)) {
                        int n = hi - lo + 1;
                        uint32_t Nu = rowNu + (uint32_t)dux * (uint32_t)lo;
                        uint32_t Nv = rowNv + (uint32_t)dvx * (uint32_t)lo;
                        int ru, rv;
                        int qu = IncStart(Nu, recip, (uint32_t)area, &ru);
                        int qv = IncStart(Nv, recip, (uint32_t)area, &rv);
                        uint16_t *dst =
                            VRAM + (unsigned)y * VRAM_W + min_x + lo;
                        if (direct_store) {
                            while (n--) {
                                int u, v;
                                uint16_t texel;
                                X5_INC_TAKE(u, qu, ru, duq, dur);
                                X5_INC_TAKE(v, qv, rv, dvq, dvr);
                                texel = SampleTex(&ti, u, v);
                                if (texel) *dst = texel;
                                dst++;
                            }
                        } else {
                            while (n--) {
                                int u, v;
                                uint16_t texel;
                                X5_INC_TAKE(u, qu, ru, duq, dur);
                                X5_INC_TAKE(v, qv, rv, dvq, dvr);
                                texel = SampleTex(&ti, u, v);
                                if (texel) {
                                    int blend = semi && (texel & 0x8000);
                                    WritePixelFast(dst, texel, blend, abr,
                                                   pm, sm);
                                }
                                dst++;
                            }
                        }
                    }
                } else if (direct_store) {
                    int A = rowA, B = rowB, C = rowC;
                    uint32_t Nu = rowNu, Nv = rowNv;
                    int x;
                    uint16_t *dst = VRAM + (unsigned)y * VRAM_W + min_x;
                    for (x = min_x; x <= max_x; x++, dst++) {
                        if (((A - tlA) | (B - tlB) | (C - tlC)) >= 0) {
                            int u = DivArea(Nu, recip, (uint32_t)area);
                            int v = DivArea(Nv, recip, (uint32_t)area);
                            uint16_t texel = SampleTex(&ti, u, v);
                            if (texel) *dst = texel;
                        }
                        A += dA_dx;
                        B += dB_dx;
                        C += dC_dx;
                        Nu += (uint32_t)dux;
                        Nv += (uint32_t)dvx;
                    }
                } else {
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
                                WritePixelFast(dst, texel, blend, abr, pm,
                                               sm);
                            }
                        }
                        A += dA_dx;
                        B += dB_dx;
                        C += dC_dx;
                        Nu += (uint32_t)dux;
                        Nv += (uint32_t)dvx;
                    }
                }
                rowA += dA_dy;
                rowB += dB_dy;
                rowC += dC_dy;
                rowNu += (uint32_t)duy;
                rowNv += (uint32_t)dvy;
            }
        }
    }
}

/* ---------------------------------------------------- fast triangle raster -- */

static X5_HOT void RasterTriangle(SwVertex a, SwVertex b, SwVertex c,
                                  int textured, int raw_texture, int semi,
                                  int gouraud, uint16_t tpage, uint16_t clut) {
    if (raw_texture) {
        RasterRawTriangle(a, b, c, semi, gouraud, tpage, clut);
        return;
    }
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
    TileCacheInvalidateRect(min_x, max_x, min_y, max_y);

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
        int max_t = max_x - min_x;
        int large = ((max_t + 1) * (max_y - min_y + 1)) > 512;
        for (y = min_y; y <= max_y; y++) {
            if (large) {
                int lo, hi;
                if (TriRowSpan(max_t, rowA, rowB, rowC, dA_dx, dB_dx,
                               dC_dx, tlA, tlB, tlC, &lo, &hi)) {
                    int n = hi - lo + 1;
                    uint16_t *dst =
                        VRAM + (unsigned)y * VRAM_W + min_x + lo;
                    if (!semi && !pm && !sm) {
                        FillRowOpaque(dst, n, color);
                    } else if (semi && !pm && !sm && abr == 0) {
                        BlendRow0(dst, n, color);
                    } else {
                        while (n--)
                            WritePixelFast(dst++, color, semi, abr, pm, sm);
                    }
                }
            } else if (!semi && !pm && !sm) {
                int A = rowA, B = rowB, C = rowC;
                int x;
                uint16_t *dst = VRAM + (unsigned)y * VRAM_W + min_x;
                for (x = min_x; x <= max_x; x++, dst++) {
                    if (((A - tlA) | (B - tlB) | (C - tlC)) >= 0)
                        *dst = color;
                    A += dA_dx;
                    B += dB_dx;
                    C += dC_dx;
                }
            } else if (semi && !pm && !sm && abr == 0) {
                int A = rowA, B = rowB, C = rowC;
                int x;
                uint16_t *dst = VRAM + (unsigned)y * VRAM_W + min_x;
                for (x = min_x; x <= max_x; x++, dst++) {
                    if (((A - tlA) | (B - tlB) | (C - tlC)) >= 0) {
                        uint16_t d = *dst;
                        *dst = (uint16_t)(((uint32_t)color & d) +
                                          ((((uint32_t)color ^ d) &
                                            0x7BDEu) >> 1));
                    }
                    A += dA_dx;
                    B += dB_dx;
                    C += dC_dx;
                }
            } else {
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
        int max_t = max_x - min_x;
        int large = ((max_t + 1) * (max_y - min_y + 1)) > 512;
        int dqr, drr, dqg, drg, dqb, drb;
        IncStepConst(drx, area, &dqr, &drr);
        IncStepConst(dgx, area, &dqg, &drg);
        IncStepConst(dbx, area, &dqb, &drb);
        for (y = min_y; y <= max_y; y++) {
            if (large) {
                int lo, hi;
                if (TriRowSpan(max_t, rowA, rowB, rowC, dA_dx, dB_dx,
                               dC_dx, tlA, tlB, tlC, &lo, &hi)) {
                    int x = min_x + lo;
                    int n = hi - lo + 1;
                    uint32_t Nr = rowNr + (uint32_t)drx * (uint32_t)lo;
                    uint32_t Ng = rowNg + (uint32_t)dgx * (uint32_t)lo;
                    uint32_t Nb = rowNb + (uint32_t)dbx * (uint32_t)lo;
                    int rr, rg, rb;
                    int qr = IncStart(Nr, recip, (uint32_t)area, &rr);
                    int qg = IncStart(Ng, recip, (uint32_t)area, &rg);
                    int qb = IncStart(Nb, recip, (uint32_t)area, &rb);
                    uint16_t *dst = VRAM + (unsigned)y * VRAM_W + x;
                    const int8_t *drow = dither[y & 3];
                    if (!semi && !pm && !sm) {
                        while (n--) {
                            int r, g, bl, d;
                            uint16_t color;
                            X5_INC_TAKE(r, qr, rr, dqr, drr);
                            X5_INC_TAKE(g, qg, rg, dqg, drg);
                            X5_INC_TAKE(bl, qb, rb, dqb, drb);
                            d = dither_on ? drow[x & 3] : 0;
                            color = PackColor((r + d) >> 3, (g + d) >> 3,
                                              (bl + d) >> 3, 0);
                            *dst++ = color;
                            x++;
                        }
                    } else if (semi && !pm && !sm && abr == 0) {
                        while (n--) {
                            int r, g, bl, d;
                            uint16_t color, dd;
                            X5_INC_TAKE(r, qr, rr, dqr, drr);
                            X5_INC_TAKE(g, qg, rg, dqg, drg);
                            X5_INC_TAKE(bl, qb, rb, dqb, drb);
                            d = dither_on ? drow[x & 3] : 0;
                            color = PackColor((r + d) >> 3, (g + d) >> 3,
                                              (bl + d) >> 3, 0);
                            dd = *dst;
                            *dst++ = (uint16_t)(
                                ((uint32_t)color & dd) +
                                ((((uint32_t)color ^ dd) & 0x7BDEu) >> 1));
                            x++;
                        }
                    } else {
                        while (n--) {
                            int r, g, bl, d;
                            uint16_t color;
                            X5_INC_TAKE(r, qr, rr, dqr, drr);
                            X5_INC_TAKE(g, qg, rg, dqg, drg);
                            X5_INC_TAKE(bl, qb, rb, dqb, drb);
                            d = dither_on ? drow[x & 3] : 0;
                            color = PackColor((r + d) >> 3, (g + d) >> 3,
                                              (bl + d) >> 3, 0);
                            WritePixelFast(dst++, color, semi, abr, pm, sm);
                            x++;
                        }
                    }
                }
            } else {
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

        if (!gouraud) {
            /* Flat-shaded textured (non-raw). */
            int max_t = max_x - min_x;
            int large = ((max_t + 1) * (max_y - min_y + 1)) > 512;
            int duq = 0, dur = 0, dvq = 0, dvr = 0;
            if (large) {
                IncStepConst(dux, area, &duq, &dur);
                IncStepConst(dvx, area, &dvq, &dvr);
            }
            for (y = min_y; y <= max_y; y++) {
                if (large) {
                    int lo, hi;
                    if (TriRowSpan(max_t, rowA, rowB, rowC, dA_dx, dB_dx,
                                   dC_dx, tlA, tlB, tlC, &lo, &hi)) {
                        int n = hi - lo + 1;
                        int x = min_x + lo;
                        uint32_t Nu = rowNu + (uint32_t)dux * (uint32_t)lo;
                        uint32_t Nv = rowNv + (uint32_t)dvx * (uint32_t)lo;
                        int ru, rv;
                        int qu = IncStart(Nu, recip, (uint32_t)area, &ru);
                        int qv = IncStart(Nv, recip, (uint32_t)area, &rv);
                        uint16_t *dst = VRAM + (unsigned)y * VRAM_W + x;
                        while (n--) {
                            int u, v;
                            uint16_t texel;
                            X5_INC_TAKE(u, qu, ru, duq, dur);
                            X5_INC_TAKE(v, qv, rv, dvq, dvr);
                            texel = SampleTex(&ti, u, v);
                            if (texel) {
                                int blend = semi && (texel & 0x8000);
                                uint16_t color =
                                    ShadeTexel(texel, rr, gg, bb, 0, x, y,
                                               do_dither);
                                WritePixelFast(dst, color, blend, abr, pm,
                                               sm);
                            }
                            dst++;
                            x++;
                        }
                    }
                } else {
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
                                uint16_t color =
                                    ShadeTexel(texel, rr, gg, bb, 0, x, y,
                                               do_dither);
                                WritePixelFast(dst, color, blend, abr, pm,
                                               sm);
                            }
                        }
                        A += dA_dx;
                        B += dB_dx;
                        C += dC_dx;
                        Nu += (uint32_t)dux;
                        Nv += (uint32_t)dvx;
                    }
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
            int rowA = Am, rowB = Bm, rowC = Cm;
            int max_t = max_x - min_x;
            int large = ((max_t + 1) * (max_y - min_y + 1)) > 512;
            int duq = 0, dur = 0, dvq = 0, dvr = 0;
            int drq = 0, drr = 0, dgq = 0, dgr = 0, dbq = 0, dbr = 0;
            if (large) {
                IncStepConst(dux, area, &duq, &dur);
                IncStepConst(dvx, area, &dvq, &dvr);
                IncStepConst(drx, area, &drq, &drr);
                IncStepConst(dgx, area, &dgq, &dgr);
                IncStepConst(dbx, area, &dbq, &dbr);
            }
            for (y = min_y; y <= max_y; y++) {
                if (large) {
                    int lo, hi;
                    if (TriRowSpan(max_t, rowA, rowB, rowC, dA_dx, dB_dx,
                                   dC_dx, tlA, tlB, tlC, &lo, &hi)) {
                        int n = hi - lo + 1;
                        int x = min_x + lo;
                        uint32_t Nu = rowNu + (uint32_t)dux * (uint32_t)lo;
                        uint32_t Nv = rowNv + (uint32_t)dvx * (uint32_t)lo;
                        uint32_t Nr = rowNr + (uint32_t)drx * (uint32_t)lo;
                        uint32_t Ng = rowNg + (uint32_t)dgx * (uint32_t)lo;
                        uint32_t Nb = rowNb + (uint32_t)dbx * (uint32_t)lo;
                        int ru, rv, rr2, rg, rb;
                        int qu = IncStart(Nu, recip, (uint32_t)area, &ru);
                        int qv = IncStart(Nv, recip, (uint32_t)area, &rv);
                        int qr = IncStart(Nr, recip, (uint32_t)area, &rr2);
                        int qg = IncStart(Ng, recip, (uint32_t)area, &rg);
                        int qb = IncStart(Nb, recip, (uint32_t)area, &rb);
                        uint16_t *dst = VRAM + (unsigned)y * VRAM_W + x;
                        while (n--) {
                            int u, v, r, g, bl;
                            uint16_t texel;
                            X5_INC_TAKE(u, qu, ru, duq, dur);
                            X5_INC_TAKE(v, qv, rv, dvq, dvr);
                            texel = SampleTex(&ti, u, v);
                            X5_INC_TAKE(r, qr, rr2, drq, drr);
                            X5_INC_TAKE(g, qg, rg, dgq, dgr);
                            X5_INC_TAKE(bl, qb, rb, dbq, dbr);
                            if (texel) {
                                int blend = semi && (texel & 0x8000);
                                uint16_t color =
                                    ShadeTexel(texel, r, g, bl, 0, x, y,
                                               dither_on);
                                WritePixelFast(dst, color, blend, abr, pm,
                                               sm);
                            }
                            dst++;
                            x++;
                        }
                    }
                } else {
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
                                uint16_t color =
                                    ShadeTexel(texel, r, g, bl, 0, x, y,
                                               dither_on);
                                WritePixelFast(dst, color, blend, abr, pm,
                                               sm);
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
#undef X5_INC_TAKE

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
        TileCacheInvalidateRect(a.x, a.x, a.y, a.y);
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

static X5_HOT void RasterRawOpaque(int x0, int y0, int u0, int v0,
                                   uint16_t clut, int px0, int px1, int py0,
                                   int py1) {
    TexInfo ti = MakeTexInfo(cur_tpage, clut);
    const uint16_t *clut_row = VRAM + ti.clut_y * VRAM_W;
    const uint16_t *clut_base = clut_row + ti.clut_x;
    const uint16_t *pal0 = clut_base;
    uint16_t palbuf[16];
    int vbase = v0 & 0xff;
    int py;
    if (ti.depth == 0 && !(ti.clut_y >= y0 + py0 && ti.clut_y < y0 + py1)) {
        int k;
        for (k = 0; k < 16; k++) palbuf[k] = clut_base[k];
        pal0 = palbuf;
    }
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
                uint16_t texel = pal0[idx];
                if (texel) *dst = texel;
                dst++;
                uu = (uu + 1) & 0xff;
                n--;
            }
            while (n >= 4) {
                uint16_t packed = trow[(ti.tx + (uu >> 2)) & 1023];
                uint16_t t0 = pal0[packed & 15];
                if (t0) dst[0] = t0;
                uint16_t t1 = pal0[(packed >> 4) & 15];
                if (t1) dst[1] = t1;
                uint16_t t2 = pal0[(packed >> 8) & 15];
                if (t2) dst[2] = t2;
                uint16_t t3 = pal0[packed >> 12];
                if (t3) dst[3] = t3;
                dst += 4;
                uu = (uu + 4) & 0xff;
                n -= 4;
            }
            while (n--) {
                uint16_t packed = trow[(ti.tx + (uu >> 2)) & 1023];
                int idx = (packed >> ((uu & 3) << 2)) & 15;
                uint16_t texel = pal0[idx];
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
                uint16_t texel = pal0[idx];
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
}

/* Direct raw textured sprite path for OT fast dispatch.  Grid scaling must
 * already be known equal (caller falls back to Dispatch otherwise). */
static X5_HOT void RasterSprite(const SwVertex *origin, int w, int source_w,
                                int h, int u0, int v0, int textured,
                                int raw_texture, int semi, uint16_t clut);
static X5_HOT void DrawRawSpriteFast(int x0, int y0, int w, int h, int u0,
                                     int v0, uint16_t clut) {
    int px0, px1, py0, py1;
    if (w <= 0 || h <= 0) return;
    if (draw_area_start.x > draw_area_end.x ||
        draw_area_start.y > draw_area_end.y)
        return;
    if (x0 >= draw_area_start.x && y0 >= draw_area_start.y &&
        x0 + w <= draw_area_end.x + 1 && y0 + h <= draw_area_end.y + 1 &&
        x0 >= 0 && y0 >= 0 && x0 + w <= (int)VRAM_W &&
        y0 + h <= (int)VRAM_H) {
        px0 = 0;
        px1 = w;
        py0 = 0;
        py1 = h;
    } else {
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
    }
    TileCacheTouchRect(x0 + px0, x0 + px1 - 1, y0 + py0, y0 + py1 - 1);
    if (!preserve_masked && !set_mask_bit && twin_and_x == 0xff &&
        twin_and_y == 0xff && twin_or_x == 0 && twin_or_y == 0) {
        if (w == 16 && h == 16 &&
            TileCacheTryDraw16(x0, y0, u0, v0, clut, px0, px1, py0, py1))
            return;
        RasterRawOpaque(x0, y0, u0, v0, clut, px0, px1, py0, py1);
        return;
    }
    {
        SwVertex origin;
        origin.x = x0;
        origin.y = y0;
        origin.u = origin.v = 0;
        origin.r = origin.g = origin.b = 0;
        RasterSprite(&origin, w, w, h, u0, v0, 1, 1, 0, clut);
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
        int rx0 = x0, rx1 = x0 + w - 1;
        int ry0 = y0, ry1 = y0 + h - 1;
        if (rx0 < draw_area_start.x) rx0 = draw_area_start.x;
        if (ry0 < draw_area_start.y) ry0 = draw_area_start.y;
        if (rx1 > draw_area_end.x) rx1 = draw_area_end.x;
        if (ry1 > draw_area_end.y) ry1 = draw_area_end.y;
        if (rx0 < 0) rx0 = 0;
        if (ry0 < 0) ry0 = 0;
        if (rx1 > (int)VRAM_W - 1) rx1 = (int)VRAM_W - 1;
        if (ry1 > (int)VRAM_H - 1) ry1 = (int)VRAM_H - 1;
        if (rx0 <= rx1 && ry0 <= ry1)
            TileCacheInvalidateRect(rx0, rx1, ry0, ry1);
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
    TileCacheInvalidateRect(x0 + px0, x0 + px1 - 1, y0 + py0, y0 + py1 - 1);

    /* Dominant X5 sprite case (0x7D/0x65/0x2D raw textures): opaque, raw,
     * no mask bits, no active texture window.  Keep the inner loop tiny. */
    if (textured && raw_texture && !semi && !pm && !sm &&
        twin_and_x == 0xff && twin_and_y == 0xff &&
        twin_or_x == 0 && twin_or_y == 0) {
        if (w == 16 && h == 16 && source_w == 16 &&
            TileCacheTryDraw16(x0, y0, u0, v0, clut, px0, px1, py0, py1))
            return;
        RasterRawOpaque(x0, y0, u0, v0, clut, px0, px1, py0, py1);
        return;
    }

    if (!textured) {
        uint16_t color = PackColor(origin->r >> 3, origin->g >> 3,
                                   origin->b >> 3, 0);
        if (!semi && !pm && !sm) {
            int n = px1 - px0;
            for (py = py0; py < py1; py++)
                FillRowOpaque(VRAM + (y0 + py) * VRAM_W + x0 + px0, n, color);
            return;
        }
        if (semi && !pm && !sm) {
            int n = px1 - px0;
            for (py = py0; py < py1; py++)
                BlendRowABR(VRAM + (y0 + py) * VRAM_W + x0 + px0, n, color,
                            abr);
            return;
        }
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

static X5_HOT void Draw_ClearImage(int x, int y, int w, int h, int r, int g, int b) {
    uint16_t color = PackColor(r >> 3, g >> 3, b >> 3, set_mask_bit);
    int x0 = clampi(x, 0, (int)VRAM_W);
    int y0 = clampi(y, 0, (int)VRAM_H);
    int x1 = clampi(x + w, 0, (int)VRAM_W);
    int y1 = clampi(y + h, 0, (int)VRAM_H);
    int yy;
    if (x0 >= x1 || y0 >= y1) return;
    TileCacheInvalidateRect(x0, x1 - 1, y0, y1 - 1);
#if X5_GPU_3D
    x5_3d_vram_invalidate(x0, x1 - 1, y0, y1 - 1);
#endif
    if (!preserve_masked) {
        int n = x1 - x0;
        for (yy = y0; yy < y1; yy++)
            FillRowOpaque(&VRAM[yy * (int)VRAM_W + x0], n, color);
        return;
    }
    for (yy = y0; yy < y1; yy++) {
        int xx;
        for (xx = x0; xx < x1; xx++) {
            uint16_t *p = &VRAM[yy * VRAM_W + xx];
            if (!(*p & 0x8000)) *p = color;
        }
    }
}

X5_AI int RowSame16(const uint16_t *a, const uint16_t *b, int n) {
    while (n >= 2 && (((uintptr_t)a | (uintptr_t)b) & 2u) == 0) {
        if (*(const x5_u32a *)a != *(const x5_u32a *)b) return 0;
        a += 2;
        b += 2;
        n -= 2;
    }
    while (n--) {
        if (*a++ != *b++) return 0;
    }
    return 1;
}

static X5_HOT void Draw_LoadImage(int x, int y, int w, int h, const uint16_t *src) {
    int row;
    int ix0, iy0, ix1, iy1;
    if (w <= 0 || h <= 0) return;
    ix0 = x < 0 ? 0 : x;
    iy0 = y < 0 ? 0 : y;
    ix1 = x + w - 1;
    iy1 = y + h - 1;
    if (ix1 > (int)VRAM_W - 1) ix1 = (int)VRAM_W - 1;
    if (iy1 > (int)VRAM_H - 1) iy1 = (int)VRAM_H - 1;
    if (ix0 > ix1 || iy0 > iy1) return;
    /* Re-uploading identical texture data is a no-op: skip the copy and the
     * tile-cache invalidation (X5 replays many unchanged strips per frame). */
    {
        int same = 1;
        for (row = iy0; row <= iy1; row++) {
            const uint16_t *dst = &VRAM[row * (int)VRAM_W + ix0];
            const uint16_t *s =
                &src[(row - y) * w + (ix0 - x)];
            if (!RowSame16(dst, s, ix1 - ix0 + 1)) {
                same = 0;
                break;
            }
        }
        if (same) return;
    }
    TileCacheInvalidateRect(ix0, ix1, iy0, iy1);
#if X5_GPU_3D
    x5_3d_vram_invalidate(ix0, ix1, iy0, iy1);
#endif
    if (x >= 0 && y >= 0 && x + w <= (int)VRAM_W && y + h <= (int)VRAM_H) {
        for (row = 0; row < h; row++) {
            uint16_t *dst = &VRAM[(y + row) * VRAM_W + x];
            const uint16_t *s = &src[row * w];
            memcpy(dst, s, (size_t)w * sizeof(uint16_t));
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

static X5_HOT void Draw_StoreImage(int x, int y, int w, int h, uint16_t *dst) {
    int row;
    if (w <= 0 || h <= 0) return;
    if (x >= 0 && y >= 0 && x + w <= (int)VRAM_W && y + h <= (int)VRAM_H) {
        for (row = 0; row < h; row++) {
            memcpy(&dst[row * w], &VRAM[(y + row) * VRAM_W + x],
                   (size_t)w * sizeof(uint16_t));
        }
        return;
    }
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

static X5_HOT void Draw_MoveImage(int x, int y, int w, int h, int dx, int dy) {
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
    if (ww <= 0 || hh <= 0) return;
    TileCacheInvalidateRect(dst_x, dst_x + ww - 1, dst_y, dst_y + hh - 1);
#if X5_GPU_3D
    x5_3d_vram_invalidate(dst_x, dst_x + ww - 1, dst_y, dst_y + hh - 1);
#endif
    for (row = 0; row < hh; row++) {
        memcpy(move_row, &VRAM[(src_y + row) * VRAM_W + src_x],
               (size_t)ww * sizeof(uint16_t));
        memcpy(&VRAM[(dst_y + row) * VRAM_W + dst_x], move_row,
               (size_t)ww * sizeof(uint16_t));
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
        if (!(count == 4 && raw_texture && !semi && !gouraud &&
              RasterRawRectAxis(&v[0], &v[1], &v[2], &v[3], tpage, clut))) {
            RasterTriangle(v[0], v[1], v[2], textured, raw_texture, semi,
                           gouraud, tpage, clut);
            if (count == 4)
                RasterTriangle(v[1], v[3], v[2], textured, raw_texture, semi,
                               gouraud, tpage, clut);
        }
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

#if X5_GPU_3D
/* -------------------------------------------- DS 3D OT recorder/fallback -- */

X5_AI int gpu3d_clip_full(void) {
    return draw_area_end.x - draw_area_start.x + 1 == 320 &&
           draw_area_end.y - draw_area_start.y + 1 == 240;
}

X5_AI int gpu3d_twin_default(void) {
    return twin_and_x == 0xff && twin_and_y == 0xff &&
           twin_or_x == 0 && twin_or_y == 0;
}

X5_AI uint16_t gpu3d_rgb555(uint32_t word) {
    return (uint16_t)(((word >> 3) & 0x1fu) |
                      (((word >> 11) & 0x1fu) << 5) |
                      (((word >> 19) & 0x1fu) << 10));
}

/* Translate one GP0 primitive packet into DS 3D quads.  Returns the number of
 * packet words consumed, or -1 when the primitive cannot be represented
 * faithfully and the frame must fall back to software. */
static int gpu3d_record_prim(const uint32_t *words, int max_len) {
    int code, textured, gouraud, semi, raw_texture, polygon, line;
    int sx, sy;
    if (max_len <= 0) return -1;
    code = (int)(words[0] >> 24) & 0xff;
    textured = (code & TEXTURED) != 0;
    gouraud = (code & GOURAUD) != 0;
    semi = (code & SEMITRANSP) != 0;
    raw_texture = textured && (code & 1);
    polygon = !(code & 0x40);
    line = (code & 0x40) && !(code & 0x20);
    if (!gpu3d_clip_full() || set_mask_bit || preserve_masked) return -1;
    if (grid_source != grid_target) return -1;
    sx = draw_offset.x - draw_area_start.x;
    sy = draw_offset.y - draw_area_start.y;

    if (polygon && (code & TRIANGLE)) {
        int count = (code & EXTRA_VERTEX) ? 4 : 3;
        int at = 1, i;
        int xy[8], uv[8];
        uint16_t colors[4];
        uint16_t clut = 0, tpage = cur_tpage;
        uint32_t color = words[0];
        for (i = 0; i < 8; i++) { xy[i] = 0; uv[i] = 0; }
        for (i = 0; i < 4; i++) colors[i] = 0;
        for (i = 0; i < count; i++) {
            uint32_t wxy;
            if (at >= max_len) return -1;
            wxy = words[at++];
            xy[2 * i] = Sign11((int)wxy);
            xy[2 * i + 1] = Sign11((int)(wxy >> 16));
            colors[i] = gpu3d_rgb555(color);
            if (textured) {
                uint32_t wuv;
                if (at >= max_len) return -1;
                wuv = words[at++];
                uv[2 * i] = (int)(wuv & 0xffu);
                uv[2 * i + 1] = (int)((wuv >> 8) & 0xffu);
                if (i == 0) clut = (uint16_t)(wuv >> 16);
                else if (i == 1) tpage = (uint16_t)(wuv >> 16);
            }
            if (gouraud && i + 1 < count) {
                if (at >= max_len) return -1;
                color = words[at++];
            }
        }
        if (textured) {
            int abr;
            if (!raw_texture || gouraud) return -1;
            if (!gpu3d_twin_default()) return -1;
            if (count != 4) return -1;
            abr = (int)((tpage >> 5) & 3u);
            if (semi && abr != 0) return -1;
            if (!x5_3d_emit_raw_quad(tpage, clut, xy, uv, semi, sx, sy))
                return -1;
        } else {
            int alpha = 31;
            if (semi) {
                int abr = (int)((cur_tpage >> 5) & 3u);
                if (abr != 0) return -1;
                /* POLY_ALPHA(15) yields exact 50/50: (16*src+16*dst)/32. */
                alpha = 15;
            }
            if (!x5_3d_emit_solid_poly(xy, colors, count, alpha, gouraud,
                                       sx, sy))
                return -1;
        }
        return at;
    }
    if (line) return -1;

    if ((code & 0x60) == 0x60) {
        int at = 1;
        int rx, ry, u = 0, v = 0, w, h;
        uint16_t clut = 0;
        uint32_t xy, wh;
        int abr;
        if (at >= max_len) return -1;
        xy = words[at++];
        rx = Sign11((int)xy);
        ry = Sign11((int)(xy >> 16));
        if (textured) {
            uint32_t uv;
            if (at >= max_len) return -1;
            uv = words[at++];
            u = (int)(uv & 0xffu);
            v = (int)((uv >> 8) & 0xffu);
            clut = (uint16_t)(uv >> 16);
        }
        switch (code & ~3) {
        case 0x60:
        case 0x64:
            if (at >= max_len) return -1;
            wh = words[at++];
            w = (int)(int16_t)(wh & 0xffffu);
            h = (int)(int16_t)(wh >> 16);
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
        if (w <= 0 || h <= 0) return at;
        abr = (int)((cur_tpage >> 5) & 3u);
        if (textured) {
            if (!raw_texture) return -1;
            if (!gpu3d_twin_default()) return -1;
            if (semi && abr != 0) return -1;
            if (!x5_3d_emit_raw_sprite(cur_tpage, clut, rx, ry, w, h,
                                       u, v, semi, sx, sy))
                return -1;
        } else {
            int r5 = (int)((words[0] >> 3) & 0x1fu);
            int g5 = (int)((words[0] >> 11) & 0x1fu);
            int b5 = (int)((words[0] >> 19) & 0x1fu);
            uint16_t color = (uint16_t)(r5 | (g5 << 5) | (b5 << 10));
            int alpha = 31;
            int qxy[8];
            uint16_t cols[4];
            if (semi) {
                if (abr == 0) {
                    alpha = 15;
                } else if (abr == 2) {
                    /* PS1 subtractive fade (dst - src): approximate a
                     * grayscale subtract with a black alpha-blended quad. */
                    if (r5 == 0 && g5 == 0 && b5 == 0) return at;
                    if (r5 != g5 || g5 != b5) return -1;
                    {
                        int a = (32 * r5 + 15) / 31 - 1;
                        if (a < 1) a = 1;
                        if (a > 31) a = 31;
                        alpha = a;
                        color = 0;
                    }
                } else {
                    return -1;
                }
            }
            qxy[0] = rx;     qxy[1] = ry;
            qxy[2] = rx + w; qxy[3] = ry;
            qxy[4] = rx;     qxy[5] = ry + h;
            qxy[6] = rx + w; qxy[7] = ry + h;
            cols[0] = cols[1] = cols[2] = cols[3] = color;
            if (!x5_3d_emit_solid_poly(qxy, cols, 4, alpha, 0, sx, sy))
                return -1;
        }
        return at;
    }
    return -1;
}

static int gpu3d_record_otag(const void *ot) {
    uintptr_t p = (uintptr_t)ot;
    int guard;
    if (!ot) return 0;
    for (guard = 0; guard < 65536; guard++) {
        uint32_t tag = *(const uint32_t *)p;
        uintptr_t next = (uintptr_t)((tag & 0xFFFFFFu) | 0x02000000u);
        int len = (int)(tag >> 24);
        if (len > 0) {
            const uint32_t *w = (const uint32_t *)(p + 4);
            int i = 0;
            while (i < len) {
                uint32_t op = w[i];
                int c = (int)((op >> 24) & 0xffu);
                switch (c) {
                case 0x00:
                case 0x01:
                    i++;
                    break;
                case 0xE1:
                    set_texpage_mode(op);
                    i++;
                    break;
                case 0xE2:
                    set_texture_window(op & 0x1F, (op >> 5) & 0x1F,
                                       (op >> 10) & 0x1F, (op >> 15) & 0x1F);
                    i++;
                    break;
                case 0xE3:
                    set_drawarea_start((int)op & 0x3FF,
                                       (int)(op >> 10) & 0x3FF);
                    i++;
                    break;
                case 0xE4:
                    set_drawarea_end((int)op & 0x3FF,
                                     (int)(op >> 10) & 0x3FF);
                    i++;
                    break;
                case 0xE5:
                    set_drawoffset((int)op & 0x7FF,
                                   (int)(op >> 11) & 0x7FF);
                    i++;
                    break;
                case 0xE6:
                    set_mask(op & 1, (op >> 1) & 1);
                    i++;
                    break;
                case 0x02:
                case 0x80:
                case 0xA0:
                case 0xC0:
                    return 0; /* in-OT image ops: use software */
                default:
                    if (c >= 0x20 && c < 0x80) {
                        int consumed = gpu3d_record_prim(&w[i], len - i);
                        if (consumed <= 0) return 0;
                        if (i + consumed > len) return 0;
                        i += consumed;
                    } else {
                        return 0;
                    }
                    break;
                }
            }
        }
        if ((tag & 0xFFFFFFu) == 0xFFFFFFu) break;
        if (next == p) break;
        p = next;
    }
    return 1;
}
#endif /* X5_GPU_3D */

/* ------------------------------------------------------- public runtime -- */

void x5_gpu_init(void) {
    TileCacheInvalidateAll();
    memset(VRAM, 0, (size_t)X5_VRAM_W * X5_VRAM_H * sizeof(uint16_t));
    Draw_Reset_env();
    x5_platform_video_init();
#if X5_GPU_3D
    x5_3d_init();
    gpu3d_frame_valid = 0;
    gpu3d_cooldown = 0;
    gpu3d_bg_valid = 0;
    gpu3d_disp_ok = 1;
#endif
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
#if X5_GPU_3D
    if (gpu3d_frame_valid && gpu3d_disp_ok) {
        x5_3d_present(disp_on);
        return;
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
#if X5_GPU_3D
    gpu3d_cooldown = 2;
#endif
    return 0;
}
int32_t x5svc_LoadImage(const void *rect, const void *data) {
    const int16_t *rc = (const int16_t *)rect;
    if (rc && data)
        Draw_LoadImage(rc[0], rc[1], rc[2], rc[3], (const uint16_t *)data);
#if X5_GPU_3D
    if (rc) {
        int x0 = rc[0], y0 = rc[1];
        int x1 = x0 + rc[2], y1 = y0 + rc[3];
        /* Uploads into the display/offscreen framebuffer region are not
         * represented by the 3D compositor; fall back to software next. */
        if (x0 < 320 && x1 > 0 && y0 < 480 && y1 > 0) gpu3d_cooldown = 2;
    }
#endif
    return 0;
}
int32_t x5svc_StoreImage(const void *rect, void *data) {
    const int16_t *rc = (const int16_t *)rect;
    if (rc && data) Draw_StoreImage(rc[0], rc[1], rc[2], rc[3], (uint16_t *)data);
#if X5_GPU_3D
    gpu3d_cooldown = 2;
#endif
    return 0;
}
int32_t x5svc_MoveImage(const void *rect, int32_t x, int32_t y) {
    const int16_t *rc = (const int16_t *)rect;
    if (rc) Draw_MoveImage(rc[0], rc[1], rc[2], rc[3], x, y);
#if X5_GPU_3D
    gpu3d_cooldown = 2;
#endif
    return 0;
}

X5_HOT int32_t x5svc_ClearOTagR(void *ot, int32_t n) {
    uint32_t *p = (uint32_t *)ot;
    int32_t i;
    uint32_t link;
    if (!p || n <= 0) return 0;
    p[0] = 0xFFFFFFu;
    link = (uint32_t)(uintptr_t)p & 0xFFFFFFu;
    for (i = 1; i + 3 < n; i += 4) {
        p[i] = link;
        link = (link + 4u) & 0xFFFFFFu;
        p[i + 1] = link;
        link = (link + 4u) & 0xFFFFFFu;
        p[i + 2] = link;
        link = (link + 4u) & 0xFFFFFFu;
        p[i + 3] = link;
        link = (link + 4u) & 0xFFFFFFu;
    }
    for (; i < n; i++) {
        p[i] = link;
        link = (link + 4u) & 0xFFFFFFu;
    }
    return 0;
}

static X5_HOT int32_t draw_otag_software(const void *ot) {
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
        if (len > 0) {
            const uint32_t *w = (const uint32_t *)(p + 4);
            int code = (int)(w[0] >> 24);
            if (len == 3 && code == 0x7D && grid_source == grid_target) {
                uint32_t xy = w[1], uv = w[2];
                DrawRawSpriteFast(Sign11((int)xy) + draw_offset.x,
                                  Sign11((int)(xy >> 16)) + draw_offset.y,
                                  16, 16, (int)(uv & 0xff),
                                  (int)((uv >> 8) & 0xff),
                                  (uint16_t)(uv >> 16));
            } else if (len == 4 && code == 0x65 &&
                       grid_source == grid_target) {
                uint32_t xy = w[1], uv = w[2], wh = w[3];
                DrawRawSpriteFast(
                    Sign11((int)xy) + draw_offset.x,
                    Sign11((int)(xy >> 16)) + draw_offset.y,
                    (int)(int16_t)(wh & 0xffff), (int)(int16_t)(wh >> 16),
                    (int)(uv & 0xff), (int)((uv >> 8) & 0xff),
                    (uint16_t)(uv >> 16));
            } else if (len == 3 && (code == 0x60 || code == 0x62) &&
                       grid_source == grid_target) {
                SwVertex origin;
                uint32_t xy = w[1], wh = w[2];
                origin.x = Sign11((int)xy) + draw_offset.x;
                origin.y = Sign11((int)(xy >> 16)) + draw_offset.y;
                origin.u = origin.v = 0;
                origin.r = (int)(w[0] & 0xff);
                origin.g = (int)((w[0] >> 8) & 0xff);
                origin.b = (int)((w[0] >> 16) & 0xff);
                {
                    int sw = (int)(int16_t)(wh & 0xffff);
                    int sh = (int)(int16_t)(wh >> 16);
                    RasterSprite(&origin, sw, sw, sh, 0, 0, 0, 0,
                                 code == 0x62, 0);
                }
            } else if (code == 0xE1 &&
                       (len == 1 ||
                        (len == 2 && (w[1] >> 24) <= 1))) {
                set_texpage_mode(w[0]);
            } else if (code == 0xE2 &&
                       (len == 1 ||
                        (len == 2 && (w[1] >> 24) <= 1))) {
                set_texture_window(w[0] & 0x1F, (w[0] >> 5) & 0x1F,
                                   (w[0] >> 10) & 0x1F,
                                   (w[0] >> 15) & 0x1F);
            } else if (len == 2 && code == 0xE3 &&
                       (w[1] >> 24) == 0xE4) {
                set_drawarea_start((int)w[0] & 0x3FF,
                                   (int)(w[0] >> 10) & 0x3FF);
                set_drawarea_end((int)w[1] & 0x3FF,
                                 (int)(w[1] >> 10) & 0x3FF);
            } else if (code == 0xE5 &&
                       (len == 1 ||
                        (len == 2 && (w[1] >> 24) <= 1))) {
                set_drawoffset((int)w[0] & 0x7FF,
                               (int)(w[0] >> 11) & 0x7FF);
            } else if (code == 0xE6 &&
                       (len == 1 ||
                        (len == 2 && (w[1] >> 24) <= 1))) {
                set_mask(w[0] & 1, (w[0] >> 1) & 1);
            } else if (len == 1 && code <= 1) {
                /* nop */
            } else {
                gp0_dispatch(w, len);
            }
        }
#ifdef X5_TRACE_STATE
        else {
            /* keep counter updates above unchanged */
        }
#endif
        if ((tag & 0xFFFFFFu) == 0xFFFFFFu) break;
        if (next == p) break;
        p = next;
    }
    return 0;
}

X5_HOT int32_t x5svc_DrawOTag(const void *ot) {
#if X5_GPU_3D
    if (!ot) return 0;
#ifdef X5_SKIP_DRAW_BEFORE_FRAME
    {
        extern uint32_t x5_frame_count(void);
        if (x5_frame_count() < (uint32_t)X5_SKIP_DRAW_BEFORE_FRAME) return 0;
    }
#endif
    if (gpu3d_enabled && gpu3d_cooldown <= 0 && gpu3d_disp_ok &&
        gpu3d_bg_valid && disp_on) {
        Gpu3dStateSnap snap;
        gpu3d_save_state(&snap);
        x5_3d_begin_frame(gpu3d_bg_color);
        if (gpu3d_record_otag(ot)) {
            x5_3d_end_frame();
            gpu3d_frame_valid = 1;
            gpu3d_bg_valid = 0;
#ifdef X5_TRACE_STATE
            x5_gpu_dbg_nodes++;
#endif
            return 0;
        }
        x5_3d_abort_frame();
        gpu3d_restore_state(&snap);
        gpu3d_cooldown = 2;
        gpu3d_frame_valid = 0;
        gpu3d_bg_valid = 0;
        x5_3d_cache_invalidate_all();
        draw_otag_software(ot);
        return 0;
    }
    if (gpu3d_cooldown > 0) gpu3d_cooldown--;
    gpu3d_frame_valid = 0;
    gpu3d_bg_valid = 0;
    x5_3d_cache_invalidate_all();
    draw_otag_software(ot);
    return 0;
#else
    return draw_otag_software(ot);
#endif
}

X5_HOT int32_t x5svc_PutDispEnv(const void *envp) {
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
#if X5_GPU_3D
    gpu3d_disp_ok = (display_area.x == 0 && display_size.x == 320 &&
                     display_size.y == 240 &&
                     (display_area.y == 0 || display_area.y == 240));
#endif
    return 0;
}

X5_HOT int32_t x5svc_PutDrawEnv(const void *envp) {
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
#if X5_GPU_3D
    gpu3d_frame_valid = 0;
    gpu3d_bg_valid = 0;
    if (env[0x18] && clip_x == 0 && clip_w == 320 && clip_h == 240 &&
        (clip_y == 0 || clip_y == 240) && s[4] == clip_x && s[5] == clip_y) {
        gpu3d_bg_valid = 1;
        gpu3d_bg_color =
            (uint16_t)(PackColor(env[0x19] >> 3, env[0x1A] >> 3,
                                 env[0x1B] >> 3, 0) & 0x7fff);
    }
#endif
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

X5_HOT void *x5svc_SetDefDrawEnv(void *env, int32_t x, int32_t y, int32_t w, int32_t h) {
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
