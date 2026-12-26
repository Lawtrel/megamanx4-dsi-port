/* DS 3D compositor for the native X5 PS1 GPU renderer.
 *
 * Follows the X4 formula (native/src/x4_video.c + native/dsi/n06_gpu.c):
 *  - Every PS1 320x240 coordinate is converted on the CPU to the DS 256x192
 *    window with integer arithmetic: X = 32 + floor(x*4/5), Y = 24 + floor(y*4/5).
 *    The projection is glOrthof32(32,288,216,24,-4096,4096) with
 *    glViewport(0,0,255,191), so one DS pixel is exactly one unit and adjacent
 *    primitives share identical integer edges (no fractional seams).
 *  - One unified texture pool of 2048 8bpp/256-colour tiles (16x16, 256 B)
 *    spread over banks A-D as texture slots 0..3, and 192 256-colour GPU
 *    palettes (512 B) in banks E (0..127), F (128..159) and G (160..191).
 *  - Tiles/palettes are decoded from PS1 VRAM on cache misses; VRAM writes
 *    invalidate only overlapping live entries through 32x32 cell references.
 *  - During DrawOTag primitives are recorded as compact commands.  Before
 *    waiting for VBlank the CPU builds a packed FIFO list (4 opcodes/word),
 *    plans upload runs (max 32 tiles / 8 KiB, same bank) and flushes D-cache.
 *    In the VBlank window (VCOUNT 192..204) dirty tiles/palettes are uploaded
 *    with bank remapping and the list is submitted with glCallList/glFlush.
 *  - Any unsupported primitive aborts the frame; x5_gpu.c replays the OT
 *    through the bit-exact software rasterizer.
 */
#include "x5_3d.h"

#if X5_GPU_3D

#ifdef __cplusplus
extern "C" {
#endif

#ifndef X5_3D_HOST_TEST
#include <nds.h>
#include <string.h>
#include "x5_gpu.h"
#else
#include <string.h>
#endif

#if defined(__arm__) && !defined(X5_3D_HOST_TEST) && !defined(X5_3D_NO_ARM_ATTR)
#define X5_3D_HOT __attribute__((target("arm"), optimize("O3")))
#else
#define X5_3D_HOT
#endif
#define X5_3D_INLINE static inline __attribute__((always_inline))

/* ------------------------------------------------------------- arena map -- */

#define X5_3D_ARENA_BASE  0x02520000u
#define X5_3D_ARENA_SIZE  0x000E0000u

#define X5V_TILES          2048u
#define X5V_GPU_PALETTES   192u
#define X5V_MAX_CMDS       1500u
#define X5V_TILE_BUCKETS   4096u
#define X5V_PAL_BUCKETS    256u
#define X5V_MAX_RUNS       2304u

#define OFF_LIST     0x00000u  /* 0x20000: header + packed FIFO list */
#define OFF_TILEDATA 0x20000u  /* 0x80000: 2048 * 256B 8bpp tiles */
#define OFF_PALDATA  0xA0000u  /* 0x18000:  192 * 512B GPU palettes */
#define OFF_META     0xB8000u

typedef struct {
    uint32_t key;   /* bit31 valid; bits0..16 tpage/u4/v4 payload */
    uint16_t clut;  /* 15-bit CLUT address */
    uint16_t pal;   /* logical palette / GPU palette slot */
    uint16_t used;  /* frame sequence protection */
    int16_t next;   /* hash chain */
} TileMeta;
_Static_assert(sizeof(TileMeta) == 12, "TileMeta size");

typedef struct {
    uint32_t zero[8]; /* transparent source index bitmap */
    uint32_t tag;     /* bit31 valid, bit0 depth, bits1..15 clut */
    uint16_t used;
    int16_t next;
    uint8_t swap;
    uint8_t transparent;
    uint8_t dirty;
    uint8_t pad;
} PalMeta;
_Static_assert(sizeof(PalMeta) == 44, "PalMeta size");

typedef struct {
    int16_t x[4], y[4];       /* DS screen-space coordinates (already 4/5) */
    union {
        struct { uint16_t u0, v0, u1, v1; } uv; /* relative to tile, 4.12 */
        uint16_t color[4];                      /* 15-bit vertex colours */
    } d;
    uint16_t tile;  /* texture slot 0..2047 (kind==0) */
    uint8_t pal;    /* GPU palette slot 0..191 (kind==0) */
    uint8_t kind;   /* 0=textured quad, 1=solid quad, 2=solid triangle */
    uint8_t alpha;  /* POLY_ALPHA value 1..31 */
    uint8_t flags;  /* bit0: palette has transparent source colours */
    uint16_t pad;
} X5Cmd;
_Static_assert(sizeof(X5Cmd) == 32, "X5Cmd size");

typedef struct {
    uint16_t bank;  /* 0..3 tiles A-D, 4..6 palettes E-G */
    uint16_t first; /* global tile/palette slot */
    uint16_t count;
    uint16_t pad;
} UploadRun;
_Static_assert(sizeof(UploadRun) == 8, "UploadRun size");

#define M_TILES   (OFF_META)
#define M_PALS    (M_TILES + X5V_TILES * (uint32_t)sizeof(TileMeta))
#define M_TBUCK   (M_PALS + X5V_GPU_PALETTES * (uint32_t)sizeof(PalMeta))
#define M_PBUCK   (M_TBUCK + X5V_TILE_BUCKETS * 2u)
#define M_CELLREFS (M_PBUCK + X5V_PAL_BUCKETS * 2u)
#define M_CELLMASK (M_CELLREFS + 512u * 2u)
#define M_CMDS    (M_CELLMASK + 16u * 4u)
#define M_RUNS    (M_CMDS + X5V_MAX_CMDS * (uint32_t)sizeof(X5Cmd))
#define M_END     (M_RUNS + X5V_MAX_RUNS * (uint32_t)sizeof(UploadRun))
_Static_assert(M_END <= X5_3D_ARENA_SIZE, "X5 3D arena overflow");

#ifdef X5_3D_HOST_TEST
extern uint8_t *x5_3d_test_arena_base(void);
extern const uint16_t *x5_3d_test_vram(void);
#define GPU_ARENA (x5_3d_test_arena_base())
#define GPU_VRAM  (x5_3d_test_vram())
#else
#define GPU_ARENA ((uint8_t *)(uintptr_t)X5_3D_ARENA_BASE)
#define GPU_VRAM  ((const uint16_t *)(uintptr_t)X5_VRAM_BASE)
#endif
#define ARENA_AT(off) (GPU_ARENA + (off))

#define LIST_BUF   ((uint32_t *)ARENA_AT(OFF_LIST))
#define LIST_WORDS (1u + 21u * X5V_MAX_CMDS)
_Static_assert(LIST_WORDS * 4u <= OFF_TILEDATA - OFF_LIST, "GPU list overflow");
_Static_assert((1u + 21u * X5V_MAX_CMDS) * 4u <= 0x20000u, "list size");

#define TILE_DATA ((uint8_t *)ARENA_AT(OFF_TILEDATA))
#define PAL_DATA  ((uint16_t *)ARENA_AT(OFF_PALDATA))
#define TILES     ((TileMeta *)ARENA_AT(M_TILES))
#define PALS      ((PalMeta *)ARENA_AT(M_PALS))
#define TBUCK     ((int16_t *)ARENA_AT(M_TBUCK))
#define PBUCK     ((int16_t *)ARENA_AT(M_PBUCK))
#define CELLREFS  ((uint16_t *)ARENA_AT(M_CELLREFS))
#define CELLMASK  ((uint32_t *)ARENA_AT(M_CELLMASK))
#define CMDS      ((X5Cmd *)ARENA_AT(M_CMDS))
#define RUNS      ((UploadRun *)ARENA_AT(M_RUNS))

/* ------------------------------------------------------------- constants -- */

#define TK_VALID   0x80000000u
#define TK_PAYLOAD 0x0FFFFFFFu
#define PK_VALID   0x80000000u
#define PK_CLUT    0x0000FFFEu
#define PK_8BPP    0x00000001u

#ifndef POLY_CULL_NONE
#define POLY_CULL_NONE (3u << 6)
#endif

typedef struct {
    uint32_t *next;
    uint32_t *op;
    uint32_t word;
    unsigned shift;
} FifoWriter;

/* --------------------------------------------------------------- state --- */

static uint16_t cur_seq;
static uint16_t prev_seq;
static uint16_t tile_cursor;
static uint16_t pal_cursor;
static uint16_t active_count;
static uint32_t tile_dirty_bits[X5V_TILES / 32u];
static uint32_t pal_dirty_bits[(X5V_GPU_PALETTES + 31u) / 32u];
static uint32_t pal_live_bits[(X5V_GPU_PALETTES + 31u) / 32u];
static unsigned cmd_count;
static uint16_t frame_clear_color;
static int frame_building;
static int video_3d;
static int cache_stale;
static int cache_live;
static unsigned semi_counter;
static X5Gpu3dStats stats;
static UploadRun *run_list;
static unsigned run_count;
static unsigned prepared_words;
static unsigned prepared_runs;
static int frame_prepared;

static uint16_t active_tiles[X5V_TILES];
static uint16_t active_pos[X5V_TILES];

#ifdef X5_3D_HOST_TEST
#include "x5_3d_host.h"
#endif

/* ------------------------------------------------------------- helpers --- */

X5_3D_INLINE uint32_t tile_payload(uint16_t tpage, int u4, int v4) {
    return ((uint32_t)tpage & 0x1ffu) |
           (((uint32_t)u4 & 15u) << 9) |
           (((uint32_t)v4 & 15u) << 13);
}

X5_3D_INLINE uint32_t tile_hash(uint32_t payload, uint16_t clut) {
    uint32_t h = (payload | ((uint32_t)(clut & 0x7fffu) << 13)) *
                 2654435761u;
    h ^= h >> 15;
    return h & (X5V_TILE_BUCKETS - 1u);
}

X5_3D_INLINE uint32_t pal_hash(uint16_t clut, int is8) {
    uint32_t h = ((uint32_t)clut | ((uint32_t)is8 << 15)) * 2246822519u;
    h ^= h >> 16;
    return h & (X5V_PAL_BUCKETS - 1u);
}

X5_3D_INLINE int div_floor_pos(int num, int den) {
    /* num >= 0, den > 0 */
    return num / den;
}

X5_3D_INLINE int ds_x(int x) {
    int p = x * 4;
    return 32 + (p >= 0 ? p / 5 : -((-p + 4) / 5));
}

X5_3D_INLINE int ds_y(int y) {
    int p = y * 4;
    return 24 + (p >= 0 ? p / 5 : -((-p + 4) / 5));
}

/* 32x32 cell reference bitmap mirroring the software tile cache's quick
 * invalidation reject. */
static void cells_rect(int x0, int x1, int y0, int y1, int delta) {
    int c0 = x0 >> 5, c1 = x1 >> 5;
    int r0 = y0 >> 5, r1 = y1 >> 5;
    int r, c;
    for (r = r0; r <= r1; r++) {
        uint32_t *bm = &CELLMASK[r];
        int base = r << 5;
        for (c = c0; c <= c1; c++) {
            int idx = base + c;
            uint16_t v = CELLREFS[idx];
            if (delta > 0) {
                if (!v) *bm |= (1u << c);
                CELLREFS[idx] = (uint16_t)(v + 1);
            } else {
                v = (uint16_t)(v - 1);
                CELLREFS[idx] = v;
                if (!v) *bm &= ~(1u << c);
            }
        }
    }
}

static void tile_cells_payload(uint32_t payload, uint16_t clut, int delta) {
    unsigned tpage = payload & 0x1ffu;
    int u4 = (int)((payload >> 9) & 15u);
    int v4 = (int)((payload >> 13) & 15u);
    int depth = (int)((tpage >> 7) & 3u);
    int tx = (int)(tpage & 15u) * 64;
    int tyb = (int)((tpage >> 4) & 1u) * 256;
    int y0 = tyb + v4 * 16;
    int y1 = y0 + 15;
    int x0, x1;
    if (depth == 0) {
        x0 = tx + (u4 * 16 >> 2);
        x1 = x0 + 3;
    } else {
        x0 = tx + (u4 * 16 >> 1);
        x1 = x0 + 7;
    }
    if (x1 <= 1023) {
        cells_rect(x0, x1, y0, y1, delta);
    } else {
        cells_rect(x0, 1023, y0, y1, delta);
        cells_rect(0, x1 - 1023, y0, y1, delta);
    }
    if (depth < 2) {
        int cy = (int)((clut >> 6) & 0x1ffu);
        int cx = (int)(clut & 0x3fu) * 16;
        int ce = cx + (depth == 0 ? 15 : 255);
        if (ce <= 1023) {
            cells_rect(cx, ce, cy, cy, delta);
        } else {
            cells_rect(cx, 1023, cy, cy, delta);
            cells_rect(0, ce - 1023, cy, cy, delta);
        }
    }
}

static int cells_rect_hit(int x0, int x1, int y0, int y1) {
    int c0 = x0 >> 5, c1 = x1 >> 5;
    int r0 = y0 >> 5, r1 = y1 >> 5;
    uint32_t cmask = (c1 == 31 ? 0xFFFFFFFFu : ((1u << (c1 + 1)) - 1u)) &
                     (~0u << c0);
    int r;
    for (r = r0; r <= r1; r++) {
        if (CELLMASK[r] & cmask) return 1;
    }
    return 0;
}

static void active_add(int slot) {
    unsigned n = active_count++;
    active_tiles[n] = (uint16_t)slot;
    active_pos[slot] = (uint16_t)n;
}

static void active_remove(int slot) {
    unsigned n = --active_count;
    unsigned pos = active_pos[slot];
    uint16_t last = active_tiles[n];
    active_tiles[pos] = last;
    active_pos[last] = (uint16_t)pos;
}

static void tile_detach(int slot) {
    TileMeta *m = &TILES[slot];
    if (m->key & TK_VALID) {
        tile_cells_payload(m->key & TK_PAYLOAD, m->clut, -1);
        active_remove(slot);
    }
    m->key &= ~TK_VALID;
}

static void tile_unlink(int slot) {
    TileMeta *m = &TILES[slot];
    if (m->key & TK_VALID) {
        uint32_t payload = m->key & TK_PAYLOAD;
        uint32_t h = tile_hash(payload, m->clut);
        int16_t *link = &TBUCK[h];
        while (*link >= 0) {
            if (*link == (int16_t)slot) {
                *link = m->next;
                break;
            }
            link = &TILES[*link].next;
        }
        tile_detach(slot);
    }
    m->key = 0;
}

static void pal_unlink(int slot) {
    PalMeta *p = &PALS[slot];
    if (!(p->tag & PK_VALID)) return;
    pal_live_bits[slot >> 5] &= ~(1u << (slot & 31));
    {
        uint16_t clut = (uint16_t)((p->tag & PK_CLUT) >> 1);
        int is8 = (int)(p->tag & PK_8BPP);
        uint32_t h = pal_hash(clut, is8);
        int16_t *link = &PBUCK[h];
        while (*link >= 0) {
            if (*link == (int16_t)slot) {
                *link = p->next;
                break;
            }
            link = &PALS[*link].next;
        }
    }
    p->tag = 0;
}

/* ----------------------------------------------------------- VRAM decode -- */

static void pal_build(int slot, uint16_t clut, int is8) {
    int colors = is8 ? 256 : 16;
    int cy = (int)((clut >> 6) & 0x1ffu);
    int cx = (int)(clut & 0x3fu) * 16;
    const uint16_t *row = GPU_VRAM + (unsigned)cy * 1024u;
    uint16_t orig[256];
    uint16_t data[256];
    uint32_t zero[8];
    uint16_t *out = PAL_DATA + (unsigned)slot * 256u;
    unsigned zmask = 0;
    int i, swap = 0;
    memset(zero, 0, sizeof zero);
    for (i = 0; i < 256; i++) {
        if (i < colors) {
            uint16_t o = row[(cx + i) & 1023];
            orig[i] = o;
            data[i] = (uint16_t)(o & 0x7fffu);
            if (!o) {
                zero[i >> 5] |= 1u << (i & 31);
                zmask = 1;
            }
        } else {
            data[i] = 0;
        }
    }
    if (orig[0] != 0 && zmask) {
        for (i = 1; i < colors; i++) {
            if (!orig[i]) {
                swap = i;
                break;
            }
        }
    }
    if (swap) {
        data[swap] = data[0];
        data[0] = 0;
    }
    memcpy(out, data, sizeof data);
    memcpy(PALS[slot].zero, zero, sizeof zero);
    PALS[slot].swap = (uint8_t)swap;
    PALS[slot].transparent = (uint8_t)(zmask ? 1 : 0);
    PALS[slot].dirty = 1;
    pal_dirty_bits[slot >> 5] |= 1u << (slot & 31);
}

static int pal_alloc(uint16_t clut, int is8) {
    uint32_t h = pal_hash(clut, is8);
    uint32_t want = PK_VALID | ((uint32_t)(clut & 0x7fffu) << 1) |
                    (is8 ? PK_8BPP : 0u);
    int16_t s = PBUCK[h];
    int n, pass;
    while (s >= 0) {
        PalMeta *p = &PALS[s];
        if (p->tag == want) {
            p->used = cur_seq;
            return s;
        }
        s = p->next;
    }
    for (pass = 0; pass < 2; pass++) {
        for (n = 0; n < (int)X5V_GPU_PALETTES; n++) {
            int slot = pal_cursor;
            PalMeta *p = &PALS[slot];
            pal_cursor = (uint16_t)((slot + 1) % (int)X5V_GPU_PALETTES);
            if (p->used == cur_seq) continue;
            if (pass == 0 && p->used == prev_seq) continue;
            if (p->tag & PK_VALID) pal_unlink(slot);
            p->tag = want;
            p->used = cur_seq;
            p->dirty = 0;
            p->next = PBUCK[h];
            PBUCK[h] = (int16_t)slot;
            pal_live_bits[slot >> 5] |= 1u << (slot & 31);
            pal_build(slot, clut, is8);
            return slot;
        }
    }
    return -1;
}

X5_3D_INLINE uint8_t pal_map_index(const PalMeta *p, unsigned idx) {
    if (p->zero[idx >> 5] & (1u << (idx & 31))) return 0;
    if (idx == 0 && p->swap) return p->swap;
    return (uint8_t)idx;
}

static void decode4(int slot, uint16_t tpage, int u4, int v4, int pal) {
    uint8_t map[16];
    const PalMeta *p = &PALS[pal];
    int tx = (int)(tpage & 15u) * 64;
    int tyb = (int)((tpage >> 4) & 1u) * 256;
    int sx = tx + u4 * 4;
    int sy = tyb + v4 * 16;
    uint8_t *dst = TILE_DATA + (unsigned)slot * 256u;
    int i, py, k;
    for (i = 0; i < 16; i++) map[i] = pal_map_index(p, (unsigned)i);
    for (py = 0; py < 16; py++) {
        const uint16_t *r = GPU_VRAM + (unsigned)(sy + py) * 1024u + (unsigned)sx;
        uint8_t *o = dst + py * 16;
        for (k = 0; k < 8; k++) {
            uint16_t w = r[k >> 1];
            uint8_t b = (k & 1) ? (uint8_t)(w >> 8) : (uint8_t)w;
            o[2 * k] = map[b & 15u];
            o[2 * k + 1] = map[b >> 4];
        }
    }
}

static void decode8(int slot, uint16_t tpage, int u4, int v4, int pal) {
    const PalMeta *p = &PALS[pal];
    int tx = (int)(tpage & 15u) * 64;
    int tyb = (int)((tpage >> 4) & 1u) * 256;
    int sx0 = tx + u4 * 8;
    int sy = tyb + v4 * 16;
    uint8_t *dst = TILE_DATA + (unsigned)slot * 256u;
    int py, k;
    for (py = 0; py < 16; py++) {
        const uint16_t *r = GPU_VRAM + (unsigned)(sy + py) * 1024u;
        uint8_t *o = dst + py * 16;
        for (k = 0; k < 8; k++) {
            uint16_t w = r[(sx0 + k) & 1023];
            o[2 * k] = pal_map_index(p, w & 0xffu);
            o[2 * k + 1] = pal_map_index(p, w >> 8);
        }
    }
}

/* Look up or decode a PS1 tile into the unified GPU pool. */
static X5_3D_HOT int tile_resolve(uint16_t tpage, int u4, int v4, uint16_t clut,
                                  int *slot_out, int *pal_out, int *transparent_out) {
    int depth = (int)((tpage >> 7) & 3u);
    int is8;
    uint32_t payload, h;
    int16_t *link;
    TileMeta *m;
    int pslot, slot, n, pass;
    uint32_t want_pal;

    if (depth > 1) return 0;
    is8 = (depth == 1);
    u4 &= 15;
    v4 &= 15;
    clut &= 0x7fff;
    payload = tile_payload(tpage, u4, v4);
    h = tile_hash(payload, clut);
    want_pal = PK_VALID | ((uint32_t)clut << 1) | (is8 ? PK_8BPP : 0u);
    link = &TBUCK[h];
    while (*link >= 0) {
        int s = *link;
        TileMeta *tm = &TILES[s];
        if ((tm->key & TK_VALID) && ((tm->key & TK_PAYLOAD) == payload) &&
            tm->clut == clut) {
            int pal = tm->pal;
            if (PALS[pal].tag == want_pal) {
                tm->used = cur_seq;
                PALS[pal].used = cur_seq;
                stats.cache_hits++;
                *slot_out = s;
                *pal_out = pal;
                *transparent_out = PALS[pal].transparent;
                return 1;
            }
            /* Palette changed/invalid: detach the stale tile from the chain. */
            *link = tm->next;
            tile_detach(s);
            continue;
        }
        link = &tm->next;
    }

    stats.cache_misses++;
    pslot = pal_alloc(clut, is8);
    if (pslot < 0) return 0;

    slot = -1;
    for (pass = 0; pass < 2 && slot < 0; pass++) {
        for (n = 0; n < (int)X5V_TILES; n++) {
            int s = tile_cursor;
            tile_cursor = (uint16_t)((s + 1) & (int)(X5V_TILES - 1u));
            if (TILES[s].used == cur_seq) continue;
            if (pass == 0 && TILES[s].used == prev_seq) continue;
            slot = s;
            break;
        }
    }
    if (slot < 0) return 0;

    if (TILES[slot].key & TK_VALID) tile_unlink(slot);
    m = &TILES[slot];
    m->key = (payload | TK_VALID);
    m->clut = clut;
    m->pal = (uint16_t)pslot;
    m->used = cur_seq;
    tile_dirty_bits[slot >> 5] |= 1u << (slot & 31);
    m->next = TBUCK[h];
    TBUCK[h] = (int16_t)slot;
    active_add(slot);
    tile_cells_payload(payload, clut, 1);

    if (is8) decode8(slot, tpage, u4, v4, pslot);
    else decode4(slot, tpage, u4, v4, pslot);
    *slot_out = slot;
    *pal_out = pslot;
    *transparent_out = PALS[pslot].transparent;
    return 1;
}

/* --------------------------------------------------------- invalidation -- */

void x5_3d_cache_invalidate_all(void) {
    memset(ARENA_AT(M_TILES), 0, M_END - M_TILES);
    memset(TBUCK, 0xFF, sizeof(int16_t) * X5V_TILE_BUCKETS);
    memset(PBUCK, 0xFF, sizeof(int16_t) * X5V_PAL_BUCKETS);
    memset(tile_dirty_bits, 0, sizeof tile_dirty_bits);
    memset(pal_dirty_bits, 0, sizeof pal_dirty_bits);
    memset(pal_live_bits, 0, sizeof pal_live_bits);
    active_count = 0;
    tile_cursor = 0;
    pal_cursor = 0;
    cache_live = 0;
}

static int tile_overlaps(uint32_t payload, uint16_t clut,
                         int x0, int x1, int y0, int y1) {
    unsigned tpage = payload & 0x1ffu;
    int u4 = (int)((payload >> 9) & 15u);
    int v4 = (int)((payload >> 13) & 15u);
    int depth = (int)((tpage >> 7) & 3u);
    int tx = (int)(tpage & 15u) * 64;
    int tyb = (int)((tpage >> 4) & 1u) * 256;
    int ty0 = tyb + v4 * 16;
    int ty1 = ty0 + 15;
    int tx0, tx1;
    if (y1 < ty0 || y0 > ty1) goto check_clut;
    if (depth == 0) {
        tx0 = tx + (u4 * 16 >> 2);
        tx1 = tx0 + 3;
    } else {
        tx0 = tx + (u4 * 16 >> 1);
        tx1 = tx0 + 7;
    }
    if (tx1 <= 1023) {
        if (x0 <= tx1 && tx0 <= x1) return 1;
    } else {
        if (x0 <= 1023 && tx0 <= x1) return 1;
        if (x0 <= tx1 - 1023) return 1;
    }
check_clut:
    if (depth < 2) {
        int cy = (int)((clut >> 6) & 0x1ffu);
        if (y0 <= cy && cy <= y1) {
            int cx = (int)(clut & 0x3fu) * 16;
            int ce = cx + (depth == 0 ? 15 : 255);
            if (ce <= 1023) {
                if (x0 <= ce && cx <= x1) return 1;
            } else {
                if (x0 <= 1023 && cx <= x1) return 1;
                if (x0 <= ce - 1023) return 1;
            }
        }
    }
    return 0;
}

X5_3D_HOT void x5_3d_vram_invalidate(int x0, int x1, int y0, int y1) {
    if (!cache_live) return;
    if (x0 > x1 || y0 > y1) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 1023) x1 = 1023;
    if (y1 > 511) y1 = 511;
    if (x0 > x1 || y0 > y1) return;
    if (cells_rect_hit(x0, x1, y0, y1)) {
        int idx = 0;
        while (idx < (int)active_count) {
            int slot = active_tiles[idx];
            TileMeta *m = &TILES[slot];
            if (tile_overlaps(m->key & TK_PAYLOAD, m->clut, x0, x1, y0, y1))
                tile_unlink(slot);
            else
                idx++;
        }
    }
    /* CLUT writes invalidate live GPU palettes (their dirty snapshots stay
     * available for commands already recorded in the current frame). */
    {
        int wi;
        for (wi = 0; wi < (int)(X5V_GPU_PALETTES / 32u); wi++) {
            uint32_t bits = pal_live_bits[wi];
            while (bits) {
                int b = __builtin_ctz(bits);
                int slot;
                PalMeta *p;
                bits &= bits - 1;
                slot = wi * 32 + b;
                p = &PALS[slot];
                if (!(p->tag & PK_VALID)) continue;
                {
                    uint16_t clut = (uint16_t)((p->tag & PK_CLUT) >> 1);
                    int is8 = (int)(p->tag & PK_8BPP);
                    int cy = (int)((clut >> 6) & 0x1ffu);
                    int cx = (int)(clut & 0x3fu) * 16;
                    int ce = cx + (is8 ? 255 : 15);
                    int hit;
                    if (!(y0 <= cy && cy <= y1)) continue;
                    if (ce <= 1023)
                        hit = (x0 <= ce && cx <= x1);
                    else
                        hit = ((x0 <= 1023 && cx <= x1) || (x0 <= ce - 1023));
                    if (hit) pal_unlink(slot);
                }
            }
        }
    }
}

/* --------------------------------------------------------- command emit -- */

X5_3D_INLINE int record_space(void) {
    return cmd_count < X5V_MAX_CMDS;
}

/* Real textured quad recorder with explicit tile coordinates. */
static X5_3D_HOT int emit_tex_quad(uint16_t tpage, uint16_t clut,
                                   int u4, int v4,
                                   int x0, int y0, int x1, int y1,
                                   unsigned u0, unsigned v0,
                                   unsigned u1, unsigned v1,
                                   unsigned alpha) {
    int slot, pslot, transparent;
    X5Cmd *c;
    if (!record_space()) return 0;
    if (!tile_resolve(tpage, u4, v4, clut, &slot, &pslot, &transparent))
        return 0;
    if (x0 == x1 || y0 == y1) return 1; /* collapsed: nothing to draw */
    c = &CMDS[cmd_count++];
    c->x[0] = (int16_t)x0; c->y[0] = (int16_t)y0;
    c->x[1] = (int16_t)x1; c->y[1] = (int16_t)y0;
    c->x[2] = (int16_t)x1; c->y[2] = (int16_t)y1;
    c->x[3] = (int16_t)x0; c->y[3] = (int16_t)y1;
    c->d.uv.u0 = (uint16_t)u0; c->d.uv.v0 = (uint16_t)v0;
    c->d.uv.u1 = (uint16_t)u1; c->d.uv.v1 = (uint16_t)v1;
    c->tile = (uint16_t)slot;
    c->pal = (uint8_t)pslot;
    c->kind = 0;
    c->alpha = (uint8_t)alpha;
    c->flags = (uint8_t)(transparent ? 1 : 0);
    return 1;
}

X5_3D_HOT int x5_3d_emit_raw_sprite(uint16_t tpage, uint16_t clut,
                                    int x, int y, int w, int h, int u, int v,
                                    int semi, int sx, int sy) {
    int depth = (int)((tpage >> 7) & 3u);
    unsigned alpha = semi ? 15u : 31u;
    int x0 = x + sx, y0 = y + sy;
    int dy = 0;
    if (depth > 1 || w <= 0 || h <= 0) return 0;
    while (dy < h) {
        int vv = (v + dy) & 0xff;
        int v4 = vv >> 4;
        int vloc = vv & 15;
        int sh = h - dy;
        int dx = 0;
        if (sh > 16 - vloc) sh = 16 - vloc;
        while (dx < w) {
            int uu = (u + dx) & 0xff;
            int u4 = uu >> 4;
            int uloc = uu & 15;
            int sw = w - dx;
            int xL, yT, xR, yB;
            if (sw > 16 - uloc) sw = 16 - uloc;
            xL = ds_x(x0 + dx);
            yT = ds_y(y0 + dy);
            xR = ds_x(x0 + dx + sw);
            yB = ds_y(y0 + dy + sh);
            if (!emit_tex_quad(tpage, clut, u4, v4, xL, yT, xR, yB,
                               (unsigned)(uloc << 4), (unsigned)(vloc << 4),
                               (unsigned)((uloc + sw) << 4),
                               (unsigned)((vloc + sh) << 4), alpha))
                return 0;
            dx += sw;
        }
        dy += sh;
    }
    return 1;
}

static int div_round_signed(long num, int den) {
    if (num >= 0) return (int)((num + den / 2) / den);
    return -(int)((-num + den / 2) / den);
}

X5_3D_HOT int x5_3d_emit_raw_quad(uint16_t tpage, uint16_t clut,
                                  const int *xy, const int *uv,
                                  int semi, int sx, int sy) {
    int x0, y0, x1, y1, x2, y2, x3, y3;
    int u0, v0, u1, v1, u2, v2, u3, v3;
    int depth = (int)((tpage >> 7) & 3u);
    int xL, xR, yT, yB, w, h;
    int du, dv;
    struct { short t0, t1, block; } xruns[20], yruns[20];
    int nx = 0, ny = 0, t, i, j;
    if (depth > 1) return 0;
    x0 = xy[0]; y0 = xy[1]; x1 = xy[2]; y1 = xy[3];
    x2 = xy[4]; y2 = xy[5]; x3 = xy[6]; y3 = xy[7];
    u0 = uv[0]; v0 = uv[1]; u1 = uv[2]; v1 = uv[3];
    u2 = uv[4]; v2 = uv[5]; u3 = uv[6]; v3 = uv[7];
    if (!(y0 == y1 && y2 == y3 && x0 == x2 && x1 == x3)) return 0;
    if (!(u0 == u2 && u1 == u3 && v0 == v1 && v2 == v3)) return 0;
    xL = x0; xR = x1; yT = y0; yB = y2;
    if (xL >= xR || yT >= yB) return 0;
    w = xR - xL;
    h = yB - yT;
    if (w > 256 || h > 256) return 0;
    du = u1 - u0;
    dv = v2 - v0;
    if ((du < 0 ? -du : du) > w * 32 || (dv < 0 ? -dv : dv) > h * 32)
        return 0;
    /* Split on the 16-texel block sampled at each screen pixel centre. */
    for (t = 0; t < w;) {
        int num = u0 * (2 * w) + du * (2 * t + 1);
        int texel = div_floor_pos(num < 0 ? 0 : num, 2 * w);
        int blk = texel & ~15;
        int t1 = t + 1;
        if (nx >= 20) return 0;
        while (t1 < w) {
            int n2 = u0 * (2 * w) + du * (2 * t1 + 1);
            int tx2 = div_floor_pos(n2 < 0 ? 0 : n2, 2 * w);
            if ((tx2 & ~15) != blk) break;
            t1++;
        }
        xruns[nx].t0 = (short)t;
        xruns[nx].t1 = (short)t1;
        xruns[nx].block = (short)blk;
        nx++;
        t = t1;
    }
    for (t = 0; t < h;) {
        int num = v0 * (2 * h) + dv * (2 * t + 1);
        int texel = div_floor_pos(num < 0 ? 0 : num, 2 * h);
        int blk = texel & ~15;
        int t1 = t + 1;
        if (ny >= 20) return 0;
        while (t1 < h) {
            int n2 = v0 * (2 * h) + dv * (2 * t1 + 1);
            int tx2 = div_floor_pos(n2 < 0 ? 0 : n2, 2 * h);
            if ((tx2 & ~15) != blk) break;
            t1++;
        }
        yruns[ny].t0 = (short)t;
        yruns[ny].t1 = (short)t1;
        yruns[ny].block = (short)blk;
        ny++;
        t = t1;
    }
    for (j = 0; j < ny; j++) {
        int v0b = yruns[j].block;
        long n0 = 16L * ((long)v0 * h + (long)dv * yruns[j].t0 - (long)v0b * h);
        long n1 = 16L * ((long)v0 * h + (long)dv * yruns[j].t1 - (long)v0b * h);
        int Vt0 = div_round_signed(n0, h);
        int Vt1 = div_round_signed(n1, h);
        if (Vt0 < 0) Vt0 = 0;
        if (Vt0 > 256) Vt0 = 256;
        if (Vt1 < 0) Vt1 = 0;
        if (Vt1 > 256) Vt1 = 256;
        for (i = 0; i < nx; i++) {
            int u0b = xruns[i].block;
            long m0 = 16L * ((long)u0 * w + (long)du * xruns[i].t0 - (long)u0b * w);
            long m1 = 16L * ((long)u0 * w + (long)du * xruns[i].t1 - (long)u0b * w);
            int Ut0 = div_round_signed(m0, w);
            int Ut1 = div_round_signed(m1, w);
            int XL, XR, YT, YB;
            if (Ut0 < 0) Ut0 = 0;
            if (Ut0 > 256) Ut0 = 256;
            if (Ut1 < 0) Ut1 = 0;
            if (Ut1 > 256) Ut1 = 256;
            XL = ds_x(xL + xruns[i].t0 + sx);
            XR = ds_x(xL + xruns[i].t1 + sx);
            YT = ds_y(yT + yruns[j].t0 + sy);
            YB = ds_y(yT + yruns[j].t1 + sy);
            if (!emit_tex_quad(tpage, clut, (u0b >> 4) & 15, (v0b >> 4) & 15,
                               XL, YT, XR, YB,
                               (unsigned)Ut0, (unsigned)Vt0,
                               (unsigned)Ut1, (unsigned)Vt1,
                               semi ? 15u : 31u))
                return 0;
        }
    }
    return 1;
}

X5_3D_HOT int x5_3d_emit_solid_poly(const int *xy, const uint16_t *colors,
                                    int nverts, int alpha, int gouraud,
                                    int sx, int sy) {
    static const uint8_t quad_order[4] = { 0, 1, 3, 2 };
    X5Cmd *c;
    int i;
    if (nverts != 3 && nverts != 4) return 0;
    if (alpha <= 0) return 1;
    if (alpha > 31) alpha = 31;
    if (!record_space()) return 0;
    c = &CMDS[cmd_count++];
    c->kind = (nverts == 4) ? 1 : 2;
    c->tile = 0;
    c->pal = 0;
    c->alpha = (uint8_t)alpha;
    c->flags = 0;
    for (i = 0; i < nverts; i++) {
        int idx = (nverts == 4) ? quad_order[i] : i;
        c->x[i] = (int16_t)ds_x(xy[2 * idx] + sx);
        c->y[i] = (int16_t)ds_y(xy[2 * idx + 1] + sy);
        c->d.color[i] = (uint16_t)(colors[gouraud ? idx : 0] & 0x7fffu);
    }
    return 1;
}

/* ----------------------------------------------------------- frame flow -- */

void x5_3d_begin_frame(uint16_t clear_color) {
    if (cache_stale) {
        x5_3d_cache_invalidate_all();
        cache_stale = 0;
        cur_seq = 1;
        prev_seq = 0xFFFF;
    }
    prev_seq = cur_seq;
    cur_seq++;
    if (cur_seq == 0 || cur_seq == prev_seq) cur_seq++;
    if (cur_seq == 0) cur_seq = 1;
    frame_clear_color = (uint16_t)(clear_color & 0x7fffu);
    cmd_count = 0;
    semi_counter = 0;
    frame_building = 1;
    frame_prepared = 0;
    cache_live = 1;
}

static unsigned build_list(void);
static unsigned plan_uploads(void);

/* CPU-only preparation: build the packed FIFO list, plan upload runs and
 * flush source snapshots before VBlank.  end_frame() runs during DrawOTag,
 * well before present() touches any texture/palette bank. */
static void prepare_frame(void) {
    unsigned words = build_list();
    DC_FlushRange(LIST_BUF, words * 4u);
    prepared_words = words;
    prepared_runs = plan_uploads();
    frame_prepared = 1;
}

int x5_3d_end_frame(void) {
    frame_building = 0;
    stats.quads += cmd_count;
    prepare_frame();
    return 1;
}

void x5_3d_abort_frame(void) {
    frame_building = 0;
    frame_prepared = 0;
    cmd_count = 0;
    cache_live = 0;
    stats.fallback_frames++;
}

/* ---------------------------------------------------------- FIFO builder -- */

static inline __attribute__((always_inline)) void fw_emit(FifoWriter *out,
        unsigned opcode, uint32_t a, uint32_t b, unsigned parameters) {
    if (out->shift == 32) {
        if (out->op) *out->op = out->word;
        out->op = out->next++;
        out->word = 0;
        out->shift = 0;
    }
    out->word |= opcode << out->shift;
    out->shift += 8;
    if (parameters) *out->next++ = a;
    if (parameters == 2) *out->next++ = b;
}

static inline __attribute__((always_inline)) void fw_vertex(FifoWriter *out,
        unsigned uv, int x, int y, unsigned depth, int first) {
    const unsigned opcode = first ? FIFO_VERTEX16 : FIFO_VERTEX_XY;
    unsigned shift = out->shift;
    if (shift == 32) {
        *out->op = out->word;
        out->op = out->next++;
        out->word = 0;
        shift = 0;
    }
    *out->next++ = uv;
    if (shift == 24) {
        *out->op = out->word | ((uint32_t)FIFO_TEX_COORD << 24);
        out->op = out->next++;
        out->word = opcode;
        out->shift = 8;
    } else {
        out->word |= (FIFO_TEX_COORD | (opcode << 8)) << shift;
        out->shift = shift + 16;
    }
    *out->next++ = (uint16_t)x | ((uint32_t)(uint16_t)y << 16);
    if (first) *out->next++ = depth;
}

static unsigned build_list(void) {
    FifoWriter out;
    unsigned count = cmd_count;
    unsigned last_texture = ~0u, last_palette = ~0u, last_poly = ~0u;
    unsigned last_color = ~0u;
    unsigned i;
    out.next = LIST_BUF + 1;
    out.op = NULL;
    out.word = 0;
    out.shift = 32;
    semi_counter = 0;
    for (i = 0; i < count; i++) {
        const X5Cmd *c = &CMDS[i];
        unsigned texture = 0;
        unsigned poly;
        if (c->kind == 0) {
            texture = ((unsigned)c->tile * 32u) | (1u << 20) | (1u << 23) |
                      (4u << 26) | ((c->flags & 1u) ? (1u << 29) : 0u);
        }
        if (texture != last_texture) {
            fw_emit(&out, FIFO_TEX_FORMAT, texture, 0, 1);
            last_texture = texture;
        }
        if (c->kind == 0 && c->pal != last_palette) {
            fw_emit(&out, FIFO_PAL_FORMAT, (uint32_t)c->pal * 32u, 0, 1);
            last_palette = c->pal;
        }
        poly = POLY_ALPHA(c->alpha) | POLY_CULL_NONE |
               POLY_ID(c->alpha < 31 ? (semi_counter++ % 62u) + 1u : 0u);
        if (poly != last_poly) {
            fw_emit(&out, FIFO_POLY_FORMAT, poly, 0, 1);
            last_poly = poly;
        }
        fw_emit(&out, FIFO_BEGIN, c->kind == 2 ? GL_TRIANGLES : GL_QUADS, 0, 1);
        if (c->kind == 0) {
            unsigned u0 = c->d.uv.u0, v0 = c->d.uv.v0;
            unsigned u1 = c->d.uv.u1, v1 = c->d.uv.v1;
            if (last_color != 32767u) {
                fw_emit(&out, FIFO_COLOR, 32767u, 0, 1);
                last_color = 32767u;
            }
            fw_vertex(&out, u0 | (v0 << 16), c->x[0], c->y[0], i, 1);
            fw_vertex(&out, u1 | (v0 << 16), c->x[1], c->y[1], i, 0);
            fw_vertex(&out, u1 | (v1 << 16), c->x[2], c->y[2], i, 0);
            fw_vertex(&out, u0 | (v1 << 16), c->x[3], c->y[3], i, 0);
        } else {
            int nverts = (c->kind == 1) ? 4 : 3;
            int j;
            for (j = 0; j < nverts; j++) {
                unsigned col = c->d.color[j];
                if (col != last_color) {
                    fw_emit(&out, FIFO_COLOR, col, 0, 1);
                    last_color = col;
                }
                fw_vertex(&out, 0, c->x[j], c->y[j], i, j == 0);
            }
        }
    }
    if (out.op) *out.op = out.word;
    {
        unsigned used = (unsigned)(out.next - LIST_BUF);
        LIST_BUF[0] = used - 1u;
        return used;
    }
}

/* ------------------------------------------------------------- uploads -- */

#define UPLOAD_LAST_START 204
#define UPLOAD_CHUNK_TILES 32
#define UPLOAD_CHUNK_PALETTES 16

static void vblank_window_wait(void) {
#ifdef X5_3D_HOST_TEST
    x5_3d_host_wait_window();
#else
    for (;;) {
        unsigned v = REG_VCOUNT;
        if (v >= 192 && v <= UPLOAD_LAST_START) return;
        if (v > UPLOAD_LAST_START) {
            while (REG_VCOUNT >= 192) {
            }
        }
        while (REG_VCOUNT < 192) {
        }
    }
#endif
}

static unsigned add_run(unsigned n, unsigned bank, unsigned first,
                        unsigned count) {
    if (n < X5V_MAX_RUNS) {
        run_list[n].bank = (uint16_t)bank;
        run_list[n].first = (uint16_t)first;
        run_list[n].count = (uint16_t)count;
        run_list[n].pad = 0;
        return n + 1;
    }
    return n;
}

static unsigned plan_uploads(void) {
    unsigned n = 0;
    int w;
    run_list = RUNS;
    /* Tiles: 32-tile (8 KiB) contiguous runs inside the same 512-tile bank. */
    {
        int have = 0, first = 0, last = 0, count = 0, bank = 0;
        for (w = 0; w < (int)(X5V_TILES / 32u); w++) {
            uint32_t bits = tile_dirty_bits[w];
            while (bits) {
                int b = __builtin_ctz(bits);
                int slot = w * 32 + b;
                int sb = slot >> 9;
                bits &= bits - 1;
                if (have && sb == bank && slot == last + 1 &&
                    count < UPLOAD_CHUNK_TILES) {
                    count++;
                } else {
                    if (have) n = add_run(n, (unsigned)bank, (unsigned)first,
                                          (unsigned)count);
                    bank = sb;
                    first = slot;
                    count = 1;
                    have = 1;
                }
                last = slot;
            }
        }
        if (have) n = add_run(n, (unsigned)bank, (unsigned)first, (unsigned)count);
    }
    /* Palettes: contiguous runs inside bank E (0..127), F (128..159), G (160..191). */
    {
        int have = 0, first = 0, last = 0, count = 0, bank = 0;
        for (w = 0; w < (int)((X5V_GPU_PALETTES + 31u) / 32u); w++) {
            uint32_t bits = pal_dirty_bits[w];
            while (bits) {
                int b = __builtin_ctz(bits);
                int slot = w * 32 + b;
                int pb = slot < 128 ? 4 : (slot < 160 ? 5 : 6);
                bits &= bits - 1;
                if (slot >= (int)X5V_GPU_PALETTES) continue;
                if (have && pb == bank && slot == last + 1 &&
                    count < UPLOAD_CHUNK_PALETTES) {
                    count++;
                } else {
                    if (have) n = add_run(n, (unsigned)bank, (unsigned)first,
                                          (unsigned)count);
                    bank = pb;
                    first = slot;
                    count = 1;
                    have = 1;
                }
                last = slot;
            }
        }
        if (have) n = add_run(n, (unsigned)bank, (unsigned)first, (unsigned)count);
    }
    run_count = n;
    /* Flush source snapshots from D-cache before VBlank. */
    for (w = 0; w < (int)n; w++) {
        const UploadRun *r = &RUNS[w];
        if (r->bank < 4u) {
            DC_FlushRange(TILE_DATA + (unsigned)r->first * 256u,
                          (unsigned)r->count * 256u);
        } else {
            DC_FlushRange((const uint8_t *)PAL_DATA + (unsigned)r->first * 512u,
                          (unsigned)r->count * 512u);
        }
    }
    return n;
}

static void consume_run_dirty(const UploadRun *r) {
    unsigned i;
    if (r->bank < 4u) {
        for (i = 0; i < r->count; i++) {
            unsigned s = r->first + i;
            tile_dirty_bits[s >> 5] &= ~(1u << (s & 31));
        }
    } else {
        for (i = 0; i < r->count; i++) {
            unsigned s = r->first + i;
            PALS[s].dirty = 0;
            pal_dirty_bits[s >> 5] &= ~(1u << (s & 31));
        }
    }
}

#ifndef X5_3D_HOST_TEST
static void texture_bank(unsigned bank, int lcd) {
    switch (bank) {
    case 0: vramSetBankA(lcd ? VRAM_A_LCD : VRAM_A_TEXTURE_SLOT0); break;
    case 1: vramSetBankB(lcd ? VRAM_B_LCD : VRAM_B_TEXTURE_SLOT1); break;
    case 2: vramSetBankC(lcd ? VRAM_C_LCD : VRAM_C_TEXTURE_SLOT2); break;
    case 3: vramSetBankD(lcd ? VRAM_D_LCD : VRAM_D_TEXTURE_SLOT3); break;
    case 4: vramSetBankE(lcd ? VRAM_E_LCD : VRAM_E_TEX_PALETTE); break;
    case 5: vramSetBankF(lcd ? VRAM_F_LCD : VRAM_F_TEX_PALETTE_SLOT4); break;
    default: vramSetBankG(lcd ? VRAM_G_LCD : VRAM_G_TEX_PALETTE_SLOT5); break;
    }
}

static void map_3d_banks(void) {
    vramSetBankA(VRAM_A_TEXTURE_SLOT0);
    vramSetBankB(VRAM_B_TEXTURE_SLOT1);
    vramSetBankC(VRAM_C_TEXTURE_SLOT2);
    vramSetBankD(VRAM_D_TEXTURE_SLOT3);
    vramSetBankE(VRAM_E_TEX_PALETTE);
    vramSetBankF(VRAM_F_TEX_PALETTE_SLOT4);
    vramSetBankG(VRAM_G_TEX_PALETTE_SLOT5);
}

static void enter_3d_mode(void) {
    videoSetMode(MODE_0_3D);
    map_3d_banks();
    glViewport(0, 0, 255, 191);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrthof32(32, 288, 216, 24, -4096, 4096);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    video_3d = 1;
}
#endif

int x5_3d_video_leave(void) {
#ifndef X5_3D_HOST_TEST
    if (!video_3d) return 0;
    video_3d = 0;
    videoSetMode(MODE_5_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    (void)bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    /* Mode 5 bitmap DMA overwrites bank A; re-decode on next GPU frame. */
    cache_stale = 1;
    cache_live = 0;
    return 1;
#else
    if (!video_3d) return 0;
    video_3d = 0;
    return 1;
#endif
}

int x5_3d_video_is_3d(void) { return video_3d; }

static void upload_run(const UploadRun *r) {
    unsigned bank = r->bank;
    unsigned bytes;
    const uint8_t *src;
    uint8_t *dst_base;
    unsigned local;
    if (bank < 4u) {
        local = (unsigned)(r->first - bank * 512u) * 256u;
        bytes = (unsigned)r->count * 256u;
        src = TILE_DATA + (unsigned)r->first * 256u;
#ifndef X5_3D_HOST_TEST
        dst_base = bank == 0 ? (uint8_t *)VRAM_A :
                   bank == 1 ? (uint8_t *)VRAM_B :
                   bank == 2 ? (uint8_t *)VRAM_C : (uint8_t *)VRAM_D;
#endif
    } else {
        unsigned base = bank == 4u ? 0u : (bank == 5u ? 128u : 160u);
        local = (unsigned)(r->first - base) * 512u;
        bytes = (unsigned)r->count * 512u;
        src = (const uint8_t *)PAL_DATA + (unsigned)r->first * 512u;
#ifndef X5_3D_HOST_TEST
        dst_base = bank == 4u ? (uint8_t *)VRAM_E :
                   bank == 5u ? (uint8_t *)VRAM_F : (uint8_t *)VRAM_G;
#endif
    }
#ifdef X5_3D_HOST_TEST
    dst_base = x5_3d_test_bank_ptr(bank);
    (void)dst_base;
    (void)local;
    x5_3d_host_upload(bank, src, dst_base + local, bytes);
#else
    for (;;) {
        int irq_state = enterCriticalSection();
        unsigned v = REG_VCOUNT;
        if (v >= 192 && v <= UPLOAD_LAST_START) {
            texture_bank(bank, 1);
            dmaCopyWords(3, src, dst_base + local, bytes);
            texture_bank(bank, 0);
            {
                unsigned restored = REG_VCOUNT;
                if (restored < 192 || restored >= 214) stats.upload_late++;
            }
            leaveCriticalSection(irq_state);
            break;
        }
        leaveCriticalSection(irq_state);
        stats.upload_waits++;
        vblank_window_wait();
    }
#endif
    stats.upload_runs++;
    stats.upload_bytes += bytes;
    consume_run_dirty(r);
}

void x5_3d_present(int disp_on) {
    unsigned list_words;
    unsigned runs;
    unsigned i;
    stats.frames++;
    if (!disp_on) {
        frame_prepared = 0;
        vblank_window_wait();
#ifndef X5_3D_HOST_TEST
        if (!video_3d) enter_3d_mode();
        glClearColor(0, 0, 0, 31);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glFlush(GL_TRANS_MANUALSORT);
#else
        x5_3d_host_enter_3d();
        x5_3d_host_submit(0, 0, 0);
#endif
        return;
    }
    /* Normally end_frame() already prepared list/uploads on the CPU.  The
     * fallback keeps direct host-test calls working without a second pass. */
    if (!frame_prepared) prepare_frame();
    list_words = prepared_words;
    runs = prepared_runs;
    vblank_window_wait();
#ifndef X5_3D_HOST_TEST
    if (!video_3d) enter_3d_mode();
#else
    x5_3d_host_enter_3d();
#endif
    for (i = 0; i < runs; i++) upload_run(&RUNS[i]);
    {
        uint16_t c = frame_clear_color;
#ifndef X5_3D_HOST_TEST
        glClearColor(c & 31u, (c >> 5) & 31u, (c >> 10) & 31u, 31);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        if (list_words > 1) glCallList(LIST_BUF);
        glFlush(GL_TRANS_MANUALSORT);
#else
        x5_3d_host_submit(c, list_words > 1 ? LIST_BUF : 0, list_words);
#endif
    }
    frame_prepared = 0;
}

void x5_3d_init(void) {
    memset(ARENA_AT(M_TILES), 0, M_END - M_TILES);
    memset(TBUCK, 0xFF, sizeof(int16_t) * X5V_TILE_BUCKETS);
    memset(PBUCK, 0xFF, sizeof(int16_t) * X5V_PAL_BUCKETS);
    memset(tile_dirty_bits, 0, sizeof tile_dirty_bits);
    memset(pal_dirty_bits, 0, sizeof pal_dirty_bits);
    memset(pal_live_bits, 0, sizeof pal_live_bits);
    active_count = 0;
    tile_cursor = 0;
    pal_cursor = 0;
    cmd_count = 0;
    semi_counter = 0;
    cur_seq = 1;
    prev_seq = 0xFFFFu;
    frame_clear_color = 0;
    frame_building = 0;
    frame_prepared = 0;
    prepared_words = 0;
    prepared_runs = 0;
    video_3d = 0;
    cache_stale = 0;
    cache_live = 0;
    memset(&stats, 0, sizeof stats);
#ifndef X5_3D_HOST_TEST
    videoSetMode(MODE_0_3D);
    map_3d_banks();
    glInit();
    glEnable(GL_TEXTURE_2D | GL_BLEND);
    glDisable(GL_ANTIALIAS | GL_OUTLINE);
    glViewport(0, 0, 255, 191);
    glClearDepth(GL_MAX_DEPTH);
    glClearPolyID(63);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrthof32(32, 288, 216, 24, -4096, 4096);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glClearColor(0, 0, 0, 31);
    video_3d = 1;
#else
    x5_3d_host_init();
#endif
}

void x5_3d_get_stats(X5Gpu3dStats *out) {
    if (out) *out = stats;
}

#ifdef __cplusplus
}
#endif

#endif /* X5_GPU_3D */
