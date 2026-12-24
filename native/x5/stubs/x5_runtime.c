/* Native X5 runtime buffers and dispatch state.  The DSi loader owns the
 * real contents; these definitions only give the linked modules valid
 * addresses and a place to keep the current overlay ids. */
#include <stdint.h>
#include "addr.h"

/* The PS1 memory map reserves 0x80100000..0x801EFFFF for the low RAM arena
 * (0xF0000 bytes); stage bundles use nearly all of it.  Keep the arenas in
 * fixed linker sections high in DSi RAM, clear of main/overlay slots. */
uint8_t x5_scratchpad[0x400] __attribute__((aligned(16), section(".x5arena_scratchpad")));
uint8_t x5_highram[0x10000] __attribute__((aligned(16), section(".x5arena_highram")));
uint8_t x5_lowram[0xF0000] __attribute__((aligned(16), section(".x5arena_lowram")));
/* PS1 BIOS Thread Control Blocks (0xC0 bytes each): the game task slots use
 * TCB 1..4 from the BIOS TCB array, with TCB 0 reserved for the boot thread. */
uint8_t x5_tcb[8 * 0xC0] __attribute__((aligned(16), section(".x5arena_tcb")));
/* PS1 low RAM: 0x110 holds the TCB array pointer read by func_80012D88. */
X5LowMem x5_lowmem = { .tcb = x5_tcb };
uint8_t x5_dead_data[0x1000] __attribute__((aligned(16)));
volatile uint32_t x5_slot_a_id;
volatile uint32_t x5_slot_b_id;
