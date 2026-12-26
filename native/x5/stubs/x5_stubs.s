/* Native runtime stubs for the X5 link. */
.syntax unified
.thumb
.section .text.x5_stubs,"ax",%progbits
.p2align 2

.global x5_noop_handler
.type x5_noop_handler, %function
.thumb_func
x5_noop_handler:
    bx lr
.size x5_noop_handler, . - x5_noop_handler

.global x5_stub_func
.type x5_stub_func, %function
.thumb_func
x5_stub_func:
    movs r0, #0
    movs r1, #0
    bx lr
.size x5_stub_func, . - x5_stub_func
