/* DS 3D compositor for the native X5 PS1 GPU renderer.
 *
 * The software rasterizer in x5_gpu.c remains the reference/fallback path.
 * When enabled (default on __NDS__ builds) the GPU path records ordering-table
 * primitives into a packed DS geometry FIFO list during DrawOTag, mirrors
 * PS1 texture tiles/palettes into DS texture VRAM and presents the list with
 * glCallList/glFlush in VBlank.  Any primitive that cannot be represented is
 * rejected and the whole frame is replayed through the software rasterizer.
 */
#ifndef X5_3D_H
#define X5_3D_H

#include <stdint.h>

#ifndef X5_GPU_3D
#if defined(__NDS__) && !defined(X5_GPU_HOST_TEST)
#define X5_GPU_3D 1
#else
#define X5_GPU_3D 0
#endif
#endif

#if X5_GPU_3D
#ifdef __cplusplus
extern "C" {
#endif

/* One-time 3D engine setup (also switches the main screen to Mode 0 3D with
 * banks A/B/D as texture slots and E/F/G as texture palettes). */
void x5_3d_init(void);

/* Frame recording (called from x5svc_DrawOTag).  begin_frame resets the
 * display-list builder; end_frame commits it for the next present. */
void x5_3d_begin_frame(uint16_t clear_color);
int x5_3d_end_frame(void);
void x5_3d_abort_frame(void);

/* Emit primitives.  Return 1 on success, 0 if unsupported/out of space.
 * sx/sy are the screen-space shift (draw_offset - draw_area_start). */
int x5_3d_emit_raw_sprite(uint16_t tpage, uint16_t clut,
                          int x, int y, int w, int h, int u, int v,
                          int semi, int sx, int sy);
int x5_3d_emit_raw_quad(uint16_t tpage, uint16_t clut,
                        const int *xy, const int *uv,
                        int semi, int sx, int sy);
int x5_3d_emit_solid_poly(const int *xy, const uint16_t *colors,
                          int nverts, int alpha, int gouraud,
                          int sx, int sy);

/* Present the last completed GPU frame (waits for VBlank, uploads dirty
 * textures/palettes and flushes the list). */
void x5_3d_present(int disp_on);

/* Invalidate mirrored GPU tiles/palettes after a PS1 VRAM write. */
void x5_3d_vram_invalidate(int x0, int x1, int y0, int y1);
void x5_3d_cache_invalidate_all(void);

/* Called by the software Mode-5 presentation path inside VBlank to switch
 * the display back from Mode 0 3D and release the texture/palette banks.
 * Returns 1 if the display was in 3D mode and must be redrawn. */
int x5_3d_video_leave(void);
int x5_3d_video_is_3d(void);

/* Optional counters for tracing/tests. */
typedef struct {
    uint32_t frames;
    uint32_t fallback_frames;
    uint32_t quads;
    uint32_t upload_runs;
    uint32_t upload_bytes;
    uint32_t upload_waits;
    uint32_t upload_late;
    uint32_t cache_hits;
    uint32_t cache_misses;
} X5Gpu3dStats;
void x5_3d_get_stats(X5Gpu3dStats *out);

#ifdef __cplusplus
}
#endif
#endif /* X5_GPU_3D */

#endif /* X5_3D_H */
