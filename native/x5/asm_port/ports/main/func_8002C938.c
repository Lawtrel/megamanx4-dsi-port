/* Ported from asm/us/main/game_8002C938.s (func_8002C938).
 * Finds the first free object in D_80092090 (48 slots of 0x9C bytes),
 * clears it, clears the slot's bit in the class4 slot descriptors and
 * returns the object pointer (or NULL if none is free).
 */
#include "types.h"
#include "mmx5/object.h"

u8* func_8002C938(void) {
    u8* start = D_80092090;
    u8* end = D_80092090 + 0x1D40;
    u8* p;
    s32 index;

    if ((u32)start >= (u32)end) {
        return 0;
    }

    index = 0;
    for (p = start; (u32)p < (u32)end; p += 0x9C, index++) {
        if (((s8*)p)[0] != 0) {
            continue;
        }

        {
            u8* q = p;
            s32 n = 0x9C;

            while (n--) {
                *q++ = 0;
            }
        }

        *(u32*)(p + 0x50) = 0;
        *(u32*)(p + 0x54) = 0;
        *(u32*)(p + 0x68) = 0;

        {
            u32 clear_mask = ~(1u << (index & 0x1F));
            u32 word = (u32)index >> 5;
            u8* desc = g_class4_slots.u + 0x98 + word * 4;
            s32 j;

            for (j = 0; j < 64; j++, desc += 0xA4) {
                *(u32*)desc &= clear_mask;
            }
        }

        return p;
    }

    return 0;
}
