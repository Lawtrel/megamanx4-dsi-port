/* ARM-mode helpers for VSync/CD callbacks, the global VSync continuation
 * stack and the game entry trampoline.
 *
 * VSync is called directly by Thumb game code through the patched autostub
 * thunk (bx ip).  It saves the caller's callee-saved registers and return
 * address, calls x5_vsync_step() and, when a CD callback is pending, copies
 * the continuation into x5_vsync_stack and jumps to the callback on the
 * dedicated PS1 callback stack (SP=0x02F80000, LR=return trampoline,
 * r0-r11=0, Thumb state, SVC mode with IRQ/FIQ masked), mirroring
 * emulator.py invoke_cd_callback / on_callback_return / do_vsync.
 *
 * Continuation stack entry layout (64 bytes, 32 entries):
 *   +0  caller SP          +4  caller LR (return address from VSync)
 *   +8  r4   +12 r5  +16 r6  +20 r7  +24 r8  +28 r9  +32 r10  +36 r11
 */
    .syntax unified

#define X5_VSYNC_STACK_MAX 32

    .section .text.x5_frame,"ax",%progbits
    .arm
    .p2align 2

/* int32_t VSync(int32_t mode) */
    .global VSync
    .type VSync, %function
    .global x5svc_VSync
VSync:
x5svc_VSync:
    /* Reserve the trailing pad word first so the saved frame layout is
     * [r4..r11, lr, pad] (40 bytes, 8-byte aligned SP for calls). */
    sub sp, sp, #4
    push {r4-r11, lr}
    cmp r0, #0
    bge .Lvsync_advance

    /* mode < 0: return the current frame without advancing. */
    ldr r3, =x5_frame_count
    blx r3
    b .Lvsync_epilogue

.Lvsync_advance:
    ldr r3, =x5_vsync_step
    blx r3
    cmp r0, #0
    beq .Lvsync_return_zero
    mov r12, r0                      /* raw callback pointer (ORR #1 below) */

    /* Push continuation {sp,lr,r4..r11} onto x5_vsync_stack. */
    ldr r1, =x5_vsync_stack_depth
    ldr r2, [r1]
    cmp r2, #X5_VSYNC_STACK_MAX
    bhs .Lvsync_return_zero          /* defensive: stack overflow */
    add r3, r2, #1
    str r3, [r1]
    ldr r1, =x5_vsync_stack
    add r1, r1, r2, lsl #6           /* entry size = 64 bytes */
    add r2, sp, #40
    str r2, [r1, #0]                 /* caller SP */
    ldr r2, [sp, #32]
    str r2, [r1, #4]                 /* saved LR */
    ldr r2, [sp, #0]
    str r2, [r1, #8]                 /* r4 */
    ldr r2, [sp, #4]
    str r2, [r1, #12]                /* r5 */
    ldr r2, [sp, #8]
    str r2, [r1, #16]                /* r6 */
    ldr r2, [sp, #12]
    str r2, [r1, #20]                /* r7 */
    ldr r2, [sp, #16]
    str r2, [r1, #24]                /* r8 */
    ldr r2, [sp, #20]
    str r2, [r1, #28]                /* r9 */
    ldr r2, [sp, #24]
    str r2, [r1, #32]                /* r10 */
    ldr r2, [sp, #28]
    str r2, [r1, #36]                /* r11 */
    b .Lx5_invoke_cb_r12

.Lvsync_return_zero:
    mov r0, #0
.Lvsync_epilogue:
    pop {r4-r11, lr}
    add sp, sp, #4
    bx lr
    .size VSync, . - VSync

/* Invoke the Thumb callback whose raw address is in r12.
 * Emulator invoke_cd_callback: r0-r12=0, SP=CB_STACK_TOP, LR=callback return
 * trampoline, CPSR=Thumb/SVC/IRQ+FIQ masked (0x1F3), PC=(cb|1).  r12
 * necessarily carries the target address (T bit is set by bx); every other
 * register r0-r11 is cleared. */
    .p2align 2
.Lx5_invoke_cb_r12:
    orr r12, r12, #1
    mov r0, #0xD3                    /* SVC mode (0x13), ARM, I=1, F=1 */
    msr cpsr_c, r0
    ldr sp, =0x02F80000              /* X5_CB_STACK_TOP */
    mov r0, #0
    mov r1, #0
    mov r2, #0
    mov r3, #0
    mov r4, #0
    mov r5, #0
    mov r6, #0
    mov r7, #0
    mov r8, #0
    mov r9, #0
    mov r10, #0
    mov r11, #0
    ldr lr, =x5_cb_return_trampoline /* Thumb stub (odd address) */
    bx r12

/* ARM half of the callback-return trampoline.  Entered (via the Thumb stub
 * x5_cb_return_trampoline) after a callback returns normally. */
    .p2align 2
    .global x5_cb_trampoline_arm
    .type x5_cb_trampoline_arm, %function
x5_cb_trampoline_arm:
    mov r0, #0xD3
    msr cpsr_c, r0
    ldr sp, =0x02F80000
    ldr r3, =x5_cb_next
    blx r3
    cmp r0, #0
    beq .Lx5_restore_cont
    mov r12, r0
    b .Lx5_invoke_cb_r12

.Lx5_restore_cont:
    ldr r1, =x5_vsync_stack_depth
    ldr r2, [r1]
    cmp r2, #0
    beq .Lx5_fail_spin
    sub r2, r2, #1
    str r2, [r1]
    ldr r1, =x5_vsync_stack
    add r1, r1, r2, lsl #6
    ldr lr, [r1, #4]
    ldr r4, [r1, #8]
    ldr r5, [r1, #12]
    ldr r6, [r1, #16]
    ldr r7, [r1, #20]
    ldr r8, [r1, #24]
    ldr r9, [r1, #28]
    ldr r10, [r1, #32]
    ldr r11, [r1, #36]
    ldr sp, [r1, #0]
    mov r0, #0
    bx lr

.Lx5_fail_spin:
    b .Lx5_fail_spin
    .size x5_cb_trampoline_arm, . - x5_cb_trampoline_arm

/* void x5_call_on_cb_stack(uintptr_t fn)
 * Standalone helper (used by older callers/tests): invokes `fn` on the CB
 * stack with r0-r11 cleared and restores the caller's context when the
 * callback returns to the dedicated trampoline below. */
    .p2align 2
    .global x5_call_on_cb_stack
    .type x5_call_on_cb_stack, %function
x5_call_on_cb_stack:
    sub sp, sp, #4
    push {r4-r11, lr}
    ldr r3, =x5_cb_saved_sp
    str sp, [r3]
    orr r12, r0, #1
    mov r0, #0xD3
    msr cpsr_c, r0
    ldr sp, =0x02F80000
    mov r0, #0
    mov r1, #0
    mov r2, #0
    mov r3, #0
    mov r4, #0
    mov r5, #0
    mov r6, #0
    mov r7, #0
    mov r8, #0
    mov r9, #0
    mov r10, #0
    mov r11, #0
    ldr lr, =x5_call_cb_tramp
    bx r12
    .size x5_call_on_cb_stack, . - x5_call_on_cb_stack

    .p2align 2
    .global x5_call_cb_return
    .type x5_call_cb_return, %function
x5_call_cb_return:
    mov r0, #0xD3
    msr cpsr_c, r0
    ldr r3, =x5_cb_saved_sp
    ldr sp, [r3]
    pop {r4-r11, lr}
    add sp, sp, #4
    bx lr
    .size x5_call_cb_return, . - x5_call_cb_return

/* void x5_enter_main(uintptr_t entry)
 * Drops into the game's Thumb main with the emulator's memory/register
 * conventions: SP=0x02FF0000, r0-r11 cleared, IRQ/FIQ masked, SVC mode.
 */
    .p2align 2
    .global x5_enter_main
    .type x5_enter_main, %function
x5_enter_main:
    mov r12, r0
    ldr r1, =0xD3          /* SVC mode, I=1, F=1, ARM */
    msr cpsr_c, r1
    ldr sp, =0x02FF0000
    ldr lr, =x5_main_returned
    mov r0, #0
    mov r1, #0
    mov r2, #0
    mov r3, #0
    mov r4, #0
    mov r5, #0
    mov r6, #0
    mov r7, #0
    mov r8, #0
    mov r9, #0
    mov r10, #0
    mov r11, #0
    orr r12, r12, #1
    bx r12
    .size x5_enter_main, . - x5_enter_main

    .ltorg

/* Thumb stubs for callback returns (safe interworking: callbacks are Thumb
 * code and return via bx lr / pop {pc} with an odd LR value). */
    .section .text.x5_frame_tramp,"ax",%progbits
    .thumb
    .p2align 1

    .global x5_cb_return_trampoline
    .type x5_cb_return_trampoline, %function
    .thumb_func
x5_cb_return_trampoline:
    ldr r3, =x5_cb_trampoline_arm
    bx r3
    .size x5_cb_return_trampoline, . - x5_cb_return_trampoline

    .p2align 1
    .global x5_call_cb_tramp
    .type x5_call_cb_tramp, %function
    .thumb_func
x5_call_cb_tramp:
    ldr r3, =x5_call_cb_return
    bx r3
    .size x5_call_cb_tramp, . - x5_call_cb_tramp

    .p2align 2
    .ltorg

    .section .bss.x5_frame,"aw",%nobits
    .p2align 2
    .global x5_cb_saved_sp
x5_cb_saved_sp:
    .space 4

    .p2align 2
    .global x5_vsync_stack_depth
x5_vsync_stack_depth:
    .space 4

    .p2align 2
    .global x5_vsync_stack
x5_vsync_stack:
    .space (X5_VSYNC_STACK_MAX * 64)
