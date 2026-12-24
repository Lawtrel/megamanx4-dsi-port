/* ARM-mode cooperative context switch + Thumb thread-exit trampoline.
 * Frame layout on a thread stack (40 bytes):
 *   [r4..r11] @0..28, lr @32, pad @36
 */
    .syntax unified

    .section .text.x5_tasks_switch,"ax",%progbits
    .arm
    .p2align 2

    .global ChangeTh
    .type ChangeTh, %function
ChangeTh:
    /* Frame layout is [r4..r11, lr, pad] (40 bytes).  Reserve the trailing
     * pad BEFORE pushing so the saved frame starts at SP and matches
     * x5_make_new_frame() / the ldmia+add #4 restore below. */
    sub sp, sp, #4
    push {r4-r11, lr}
    mov r1, sp
    bl x5_sched_change
    ldr r1, [r0, #0]
    ldr r2, [r0, #4]
    ldr r3, [r0, #8]
    mov sp, r1
    ldmia sp!, {r4-r11, lr}
    add sp, sp, #4
    cmp r2, #0
    bne .Lx5_launch_from_change
    mov r0, r3
    bx lr
.Lx5_launch_from_change:
    mov r12, r2
    mov r0, #0
    mov r1, #0
    mov r2, #0
    mov r3, #0
    bx r12
    .size ChangeTh, . - ChangeTh

    .global x5_exit_entry
    .type x5_exit_entry, %function
x5_exit_entry:
    bl x5_sched_exit
    ldr r1, [r0, #0]
    ldr r2, [r0, #4]
    ldr r3, [r0, #8]
    mov sp, r1
    ldmia sp!, {r4-r11, lr}
    add sp, sp, #4
    cmp r2, #0
    bne .Lx5_launch_from_exit
    mov r0, r3
    bx lr
.Lx5_launch_from_exit:
    mov r12, r2
    mov r0, #0
    mov r1, #0
    mov r2, #0
    mov r3, #0
    bx r12
    .size x5_exit_entry, . - x5_exit_entry

    .section .text.x5_tasks_tramp,"ax",%progbits
    .thumb
    .p2align 1
    .global x5_thread_exit_trampoline
    .type x5_thread_exit_trampoline, %function
    .thumb_func
x5_thread_exit_trampoline:
    ldr r3, =x5_exit_entry
    bx r3
    .size x5_thread_exit_trampoline, . - x5_thread_exit_trampoline
    .p2align 2
    .ltorg
