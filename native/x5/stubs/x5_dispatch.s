/* Shared PS1-address dispatch stubs used by main data tables. */
.syntax unified
.thumb
.section .text.x5_dispatch,"ax",%progbits
.p2align 2

.global x5_dispatch_800F2E38
.type x5_dispatch_800F2E38, %function
.thumb_func
x5_dispatch_800F2E38:
    ldr r3, =x5_slot_a_id
    ldr r3, [r3]
    cmp r3, #6
    beq 1f
    cmp r3, #8
    beq 2f
    b x5_noop_handler
1:  b func_800F2E38_ovl06
2:  b func_800F2E38_ovl08
.size x5_dispatch_800F2E38, . - x5_dispatch_800F2E38

.global x5_dispatch_800EECC0
.type x5_dispatch_800EECC0, %function
.thumb_func
x5_dispatch_800EECC0:
    ldr r3, =x5_slot_a_id
    ldr r3, [r3]
    cmp r3, #3
    beq 1f
    cmp r3, #28
    beq 2f
    b x5_noop_handler
1:  b func_800EECC0_ovl03
2:  b func_800EECC0_ovl28
.size x5_dispatch_800EECC0, . - x5_dispatch_800EECC0

.ltorg
