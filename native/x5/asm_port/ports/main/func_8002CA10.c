/* Ported from asm/us/main/game_8002C938.s (func_8002CA10).
 * Finds and clears a free object slot (0x9C bytes) in the D_80092090 pool.
 * With arg1 == 0 the pool is scanned forward starting after arg0 (or from the
 * first slot if arg0 is NULL); otherwise it is scanned backward from arg0-0x9C
 * (or from the last slot D_80093D34 if arg0 is NULL). Also clears the slot's
 * bit in the class4 descriptors.
 */
#include "types.h"
#include "mmx5/object.h"

extern u8 D_80093D34[];
extern u8 D_80093DD0[];

u8* func_8002CA10(u8* arg0, s32 arg1) {
    u8* p;
    u8* start;
    s32 index;
    u8* desc;
    u32 clear_mask;
    s32 j;

    start = D_80092090;

    if (arg1 == 0) {
        p = (arg0 != 0) ? (arg0 + 0x9C) : start;
        if ((u32)p >= (u32)D_80093DD0) {
            return 0;
        }
        for (;;) {
            if (((s8*)p)[0] == 0) {
                break;
            }
            p += 0x9C;
            if ((u32)p >= (u32)D_80093DD0) {
                return 0;
            }
        }
    } else {
        if (arg0 == 0) {
            p = D_80093D34;
        } else {
            if (arg0 == start) {
                return 0;
            }
            p = arg0 - 0x9C;
        }
        if ((u32)p < (u32)start) {
            return 0;
        }
        for (;;) {
            if (((s8*)p)[0] == 0) {
                break;
            }
            p -= 0x9C;
            if ((u32)p < (u32)start) {
                return 0;
            }
        }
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

    index = (s32)((u32)(p - start) / 0x9C);
    clear_mask = ~(1u << (index & 0x1F));
    desc = g_class4_slots.u + 0x98 + (((u32)index >> 5) << 2);
    for (j = 0; j < 64; j++, desc += 0xA4) {
        *(u32*)desc &= clear_mask;
    }
    return p;
}
