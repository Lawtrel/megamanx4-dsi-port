#ifndef X5_PSX_H
#define X5_PSX_H

/* Shared declarations for the native X5 PSY-Q service runtime.
 *
 * Target objects are compiled Thumb (-mthumb -mthumb-interwork) with
 * -fno-builtin; x5_tasks.c and the callback/context-switch assembly are
 * compiled ARM (-marm).  Platform code can override any of the weak hooks
 * below with strong definitions in another translation unit.
 */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define X5_CB_STACK_TOP 0x02F80000u

/* ---------------------------------------------------------------- hooks -- */

/* PAD: return PS1 active-high button mask for port (0 or 1).  Default: none.
 * Bit layout matches emulator.py:
 *   SELECT 0x0100, L3 0x0200, R3 0x0400, START 0x0800,
 *   UP 0x1000, RIGHT 0x2000, DOWN 0x4000, LEFT 0x8000,
 *   L2 0x01, R2 0x02, L1 0x04, R1 0x08,
 *   TRIANGLE 0x10, CIRCLE 0x20, CROSS 0x40, SQUARE 0x80. */
uint32_t x5_pad_read_buttons(int port);

/* Presentation: called after VSync advances frames, once per VSync call that
 * advanced at least one frame when mode == 0 (and optionally for other modes;
 * the renderer decides whether to wait for VBlank).  `mode` is the original
 * PSY-Q VSync(mode) argument. */
void x5_present_hook(uint32_t frame, int32_t mode);

/* CD virtual drive file hooks.
 * x5_cd_fs_size: size in bytes of a disc file (0 = use built-in metadata).
 * x5_cd_fs_read: copy len bytes at byte offset of file name into dst.
 *   Must return 1 on success; 0 leaves the caller's buffer zero-filled.
 * x5_cd_disc_read_raw: optional raw 2352-byte sector hook for LBAs outside
 *   ROCK_X5.DAT / ROCK_X5.BIN (return 1 if filled).
 * x5_cd_preload_overlay: load native BIN member idx into PS1 address dest and
 *   return a stable pointer/size to the blob bytes used to serve subsequent
 *   sector reads (return 1 on success).  The pointer must stay valid until
 *   the next preload/CdReset/runtime reset. */
uint32_t x5_cd_fs_size(const char *name);
int x5_cd_fs_read(const char *name, uint32_t offset, void *dst, uint32_t len);
int x5_cd_disc_read_raw(uint32_t lba, void *dst_2352);
int x5_cd_preload_overlay(uint32_t idx, uint32_t dest,
                          const uint8_t **blob, uint32_t *blob_size);

/* SPU integration hooks (all SPU services still return the emulator values). */
void x5_audio_hook_init(void);
void x5_audio_hook_start(void);
void x5_audio_hook_stop(void);

/* ------------------------------------------------------ shared internals -- */

/* Flush cached raw sectors (call if platform disc contents change). */
void x5_cd_cache_invalidate(void);
/* Full native state reset for tests/boot (equivalent to fresh emulator). */
void x5_cd_runtime_reset(void);

void x5_pad_update_frame(uint32_t frame);

int x5_cd_callback_pending(void);
uintptr_t x5_cd_callback_get(void);

/* ARM implementation lives in x5_frame_asm.S (strong overrides weak fallback
 * in x5_frame.c used by host tests). */
void x5_call_on_cb_stack(uintptr_t fn);

/* Cached NitroFS self-access with hardware fallbacks (see x5_main.c):
 * plain nitroromGetSelf(), then Slot-1 card open via ntrcard when booted
 * from card, then FAT init + retry when the launcher passed argv[0].
 * Returns NULL only when every mechanism failed. */
struct NitroRom;
struct NitroRom *x5_nitrorom_self(void);

#ifdef __cplusplus
}
#endif

#endif /* X5_PSX_H */
