/* Enter the linked X5 game with the Unicorn harness initial CPU state:
 *   SP = 0x02FF0000, r0-r3 = 0, LR = fail trampoline, CPSR = Thumb/SVC/IRQ+FIQ off
 * r0 on entry is the Thumb entry address (main|1).
 */
    .syntax unified
    .arm
    .section .text.x5_entry,"ax",%progbits
    .p2align 2

    .global x5_start_game
    .type x5_start_game, %function
x5_start_game:
    mrs r2, cpsr
    bic r2, r2, #0x3f
    orr r2, r2, #0x13       @ SVC mode
    orr r2, r2, #0xc0       @ IRQ + FIQ disabled
    bic r2, r2, #0x20       @ ARM state until bx
    msr cpsr_c, r2
    ldr sp, =0x02FF0000
    ldr lr, =x5_game_exit_trampoline
    mov r12, r0
    mov r0, #0
    mov r1, #0
    mov r2, #0
    mov r3, #0
    bx r12
    .size x5_start_game, . - x5_start_game

    .section .text.x5_entry_exit,"ax",%progbits
    .thumb
    .p2align 1
    .global x5_game_exit_trampoline
    .thumb_func
    .type x5_game_exit_trampoline, %function
x5_game_exit_trampoline:
    ldr r3, =x5_game_exited
    bx r3
    .size x5_game_exit_trampoline, . - x5_game_exit_trampoline
    .p2align 2
    .ltorg
