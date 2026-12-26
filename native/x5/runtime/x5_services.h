#ifndef X5_SERVICES_H
#define X5_SERVICES_H

/* Native X5 PSY-Q runtime services (non-GPU/non-CD/non-thread) and the
 * VSync/frame state machine.  Entry code should call x5_services_reset()
 * once at boot/reset (it resets the frame counter, CD callback budget,
 * VSync continuation stack depth, OpenEvent ids and the fake stream header;
 * x5_cd_runtime_reset() and x5_tasks_reset() are separate). */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void x5_services_reset(void);

/* Frame/VSync state (x5_frame.c). */
void x5_frame_reset(void);
uint32_t x5_frame_count(void);

/* Internal helpers called from x5_frame_asm.S (VSync/callback trampoline). */
uint32_t x5_vsync_step(int32_t mode);
uint32_t x5_cb_next(void);

/* PSY-Q VSync entry point (ARM in x5_frame_asm.S). */
int32_t VSync(int32_t mode);
int32_t x5svc_VSync(int32_t mode);

/* Hot PSY-Q libc helpers (x5_services.c); also used by x5_cd.c. */
void *x5svc_memcpy(void *dst, const void *src, uint32_t n);
void *x5svc_memset(void *dst, int32_t c, uint32_t n);
char *x5svc_strcpy(char *dst, const char *src);

#ifdef __cplusplus
}
#endif

#endif /* X5_SERVICES_H */
