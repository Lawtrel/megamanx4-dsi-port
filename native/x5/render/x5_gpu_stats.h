/* Pure rendering statistics shared by x5_3d.c, x5_diag.c and host tests.
 * No libnds dependency: safe to include from host test builds. */
#ifndef X5_GPU_STATS_H
#define X5_GPU_STATS_H

#include <stdint.h>

typedef struct {
    uint32_t frames;          /* x5_3d_present calls with a prepared frame */
    uint32_t fallback_frames; /* frames replayed by the software rasterizer */
    uint32_t quads;           /* recorded commands (quads/triangles) */
    uint32_t upload_runs;     /* DMA runs committed to texture/palette VRAM */
    uint32_t upload_bytes;    /* bytes copied inside the VBlank window */
    uint32_t upload_waits;    /* VBlank window waits before a DMA slot opened */
    uint32_t upload_late;     /* transfers that ended after the safe window */
    uint32_t cache_hits;      /* tile cache hits while recording */
    uint32_t cache_misses;    /* tile cache misses (new tile decoded/uploaded) */
} X5Gpu3dStats;

#endif /* X5_GPU_STATS_H */
