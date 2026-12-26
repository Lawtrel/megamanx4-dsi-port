/* PSY-Q VSync service, CD callback pump and frame counter.
 *
 * Semantics mirror native/x5/emulator.py (do_vsync / invoke_cd_callback /
 * on_callback_return / apply_pad_for_frame):
 *   - VSync(mode < 0): returns the current frame without advancing it.
 *   - VSync(mode >= 0): advances 1 frame when mode == 0, or `mode` frames
 *     when mode > 0.  For each frame: x5_frame++, update the pad buffer
 *     D_800D51A0 via x5_pad_update_frame(), call x5_present_hook(frame, mode)
 *     and increment the CD-callback budget.
 *   - If a CD callback is pending and the budget is nonzero, one callback is
 *     dispatched per budget unit on the separate CB stack (X5_CB_STACK_TOP).
 *     The ARM assembly in x5_frame_asm.S saves the VSync continuation on the
 *     global vsync_stack; the callback return trampoline restores it (or
 *     invokes the next callback first), matching emulator.py's vsync_stack
 *     behaviour even when the callback calls ChangeTh/YIELD/exit.
 *
 * The frame state is compiled independently from x5_frame_asm.S so the
 * numeric logic can be tested on the host with the test stubs in tests/.
 */
#include <stdint.h>
#include "x5_psx.h"
#include "x5_services.h"

extern volatile uint8_t D_800D51A0[4];

/* Defined in x5_frame_asm.S (.bss.x5_frame); host tests provide a stub. */
extern uint32_t x5_vsync_stack_depth;

static uint32_t x5_frame;
static uint32_t x5_cb_budget;

void x5_frame_reset(void) {
    x5_frame = 0;
    x5_cb_budget = 0;
    x5_vsync_stack_depth = 0;
}

uint32_t x5_frame_count(void) {
    return x5_frame;
}

/* Strong definition lives in x5_audio.c; the weak default keeps host and
 * Unicorn tests that link x5_frame.c alone self-contained. */
void x5_audio_frame_tick(uint32_t frame);
__attribute__((weak))
void x5_audio_frame_tick(uint32_t frame) {
    (void)frame;
}
static void x5_call_audio_tick(uint32_t frame) {
    void (*volatile fn)(uint32_t) = x5_audio_frame_tick;
    fn(frame);
}

static void x5_pad_update_inline(void) {
    uint32_t b = x5_pad_read_buttons(0);
    D_800D51A0[0] = 0x00;
    D_800D51A0[1] = 0x41;
    D_800D51A0[2] = (uint8_t)(~(b >> 8) & 0xFFu);
    D_800D51A0[3] = (uint8_t)(~b & 0xFFu);
}

/* Write the PS1-style pad buffer read by the game at D_800D51A0:
 * [0x00, 0x41, ~(b>>8), ~b] with b = x5_pad_read_buttons(0). */
void x5_pad_update_frame(uint32_t frame) {
    (void)frame;
    x5_pad_update_inline();
}

/* Advance frames for VSync(mode >= 0); returns a pending CD callback address
 * (after consuming one unit of budget) or 0 when VSync can return directly.
 * Called from VSync in x5_frame_asm.S. */
uint32_t x5_vsync_step(int32_t mode) {
    uint32_t frames;
    uint32_t i;

    if (mode < 0) return 0;
    frames = (mode == 0) ? 1u : (uint32_t)mode;

    if (__builtin_expect(frames == 1u, 1)) {
        x5_frame++;
        x5_pad_update_inline();
        x5_call_audio_tick(x5_frame);
        x5_present_hook(x5_frame, mode);
        x5_cb_budget++;
    } else {
        for (i = 0; i < frames; i++) {
            x5_frame++;
            x5_pad_update_inline();
            x5_call_audio_tick(x5_frame);
            x5_present_hook(x5_frame, mode);
            x5_cb_budget++;
        }
    }

    if (__builtin_expect(x5_cd_callback_pending(), 0) && x5_cb_budget > 0) {
        uintptr_t cb = x5_cd_callback_get();
        if (cb) {
            x5_cb_budget--;
            return (uint32_t)cb;
        }
    }
    return 0;
}

/* Called by the callback return trampoline (x5_cb_trampoline_arm).  If a
 * callback is still pending and the budget is nonzero, consumes one unit of
 * budget and returns the next callback address; otherwise returns 0 so the
 * trampoline restores the VSync continuation from vsync_stack. */
uint32_t x5_cb_next(void) {
    if (x5_cd_callback_pending() && x5_cb_budget > 0 &&
        x5_vsync_stack_depth > 0) {
        uintptr_t cb = x5_cd_callback_get();
        if (cb) {
            x5_cb_budget--;
            return (uint32_t)cb;
        }
    }
    return 0;
}
