#ifndef X5_GPU_H
#define X5_GPU_H

/* PS1 GPU software renderer and PSY-Q Graphics service entry points for the
 * native X5 DSi runtime.  All x5svc_* functions use the ARM EABI calling
 * convention; the game (Thumb) calls them through the patched autostub
 * thunks, so 5th+ arguments are naturally read from the caller's stack. */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* PS1 VRAM: 1024x512 16-bit pixels = 1 MiB, placed in DSi extended RAM. */
#define X5_VRAM_BASE 0x02A00000u
#define X5_VRAM_W    1024u
#define X5_VRAM_H    512u

/* Initialise the DS main-screen Mode 5 bitmap and reset the GPU state. */
void x5_gpu_init(void);

/* Present the captured display area (DISPENV) scaled onto the 256x192 DS
 * screen.  `mode` is the original PSY-Q VSync mode; only mode == 0 should
 * wait for a hardware VBlank (the game calls VSync(0) once per frame and
 * VSync(1) as a timer read). */
void x5_gpu_present(uint32_t frame, int32_t mode);

/* --------------------------- PSY-Q GPU service functions ------------------ */

int32_t x5svc_ResetGraph(int32_t mode);
int32_t x5svc_InitGeom(void);
int32_t x5svc_SetGeomOffset(int32_t x, int32_t y);
int32_t x5svc_SetGeomScreen(int32_t z);
int32_t x5svc_SetDispMask(int32_t on);
int32_t x5svc_DrawSync(int32_t mode);
int32_t x5svc_DrawSyncCallback(void *cb);

int32_t x5svc_ClearImage(const void *rect, int32_t r, int32_t g, int32_t b);
int32_t x5svc_LoadImage(const void *rect, const void *data);
int32_t x5svc_StoreImage(const void *rect, void *data);
int32_t x5svc_MoveImage(const void *rect, int32_t x, int32_t y);

int32_t x5svc_PutDispEnv(const void *env);
int32_t x5svc_PutDrawEnv(const void *env);
int32_t x5svc_DrawOTag(const void *ot);
int32_t x5svc_ClearOTagR(void *ot, int32_t n);

int32_t x5svc_GetTPage(int32_t tp, int32_t abr, int32_t x, int32_t y);
void *x5svc_SetDefDrawEnv(void *env, int32_t x, int32_t y, int32_t w, int32_t h);
void *x5svc_SetDefDispEnv(void *env, int32_t x, int32_t y, int32_t w, int32_t h);
int32_t x5svc_SetDrawMode(void *p, int32_t dfe, int32_t dtd, int32_t tpage,
                          const void *tw);
int32_t x5svc_SetDrawArea(void *p, const void *rect);
int32_t x5svc_SetDrawOffset(void *p, const void *ofs);

#ifdef __cplusplus
}
#endif

#endif /* X5_GPU_H */
