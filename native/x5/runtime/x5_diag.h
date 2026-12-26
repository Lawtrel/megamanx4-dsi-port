/* Lower-screen diagnostics for the native X5 DSi runtime.
 *
 * Layout follows the X4 lower UI: fixed header, labelled sections and fixed
 * rows.  The panel refreshes at ~4 Hz and writes only rows that changed.
 * Everything except the pure compose/diff helpers is behind X5_DIAG, so
 * release builds without -DX5_DIAG contain no panel code or strings.
 */
#ifndef X5_DIAG_H
#define X5_DIAG_H

#include <stdint.h>
#include "x5_gpu_stats.h"
#include "x5_audio_stats.h"

#ifdef __cplusplus
extern "C" {
#endif

#define X5_DIAG_ROWS 24
#define X5_DIAG_COLS 31
#define X5_DIAG_LINE (X5_DIAG_COLS + 1)

typedef struct {
    uint32_t frame;        /* game/VSync frame number */
    uint32_t present_frames;
    uint32_t fps_x10;      /* 600 = 60.0 fps */
    uint32_t frame_ms_x10; /* 167 = 16.7 ms */
    uint32_t max_ms_x10;
    X5Gpu3dStats gpu;
    X5AudioStats audio;
    uint32_t music_active;
    uint32_t music_pos;
    uint32_t state[4];
    uint32_t scene_c, scene_d;
    uint32_t bss_start, bss_size;
    int32_t overlay;
    uint32_t overlay_dest;
    uint32_t overlay_loads;
} X5DiagSnapshot;

/* Pure formatting/diff used by the device panel and host tests. */
void x5_diag_compose(const X5DiagSnapshot *s,
                     char rows[X5_DIAG_ROWS][X5_DIAG_LINE]);
unsigned x5_diag_diff(const char cur[X5_DIAG_ROWS][X5_DIAG_LINE],
                      const char prev[X5_DIAG_ROWS][X5_DIAG_LINE],
                      unsigned char changed[X5_DIAG_ROWS]);

#ifdef X5_DIAG
void x5_diag_reset(void);
void x5_diag_on_present(uint32_t frame, int32_t mode);
void x5_diag_crash(const void *exc_ctx, unsigned flags);
#endif

#ifdef __cplusplus
}
#endif

#endif /* X5_DIAG_H */
