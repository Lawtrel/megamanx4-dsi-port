/* Ported from asm/us/main/game_8003EA98.s (func_8003EA98).
 * Buster charge progression/state update for the player object.
 */
#include "types.h"
#include "mmx5/sound.h"

extern u8 D_800D1D10;
extern s32 D_800E9550;
extern s32 get_weapon_energy_cost(void* obj, s8 index);

void func_8003EA98(u8* p) {
    u8 a0;
    u8 a1;
    u8 a2;
    s8 a3;
    s32 cost;
    u16* cost_slot;
    s32 half;
    s32 limit;

    if (p[0xF7] != 0) {
        if (D_800E9550 == 0) {
            return;
        }
    }

    if (!(*(u16*)(p + 0x7C) & 0x10)) {
        if (!(D_800D1D10 & 1)) {
            return;
        }
        if ((s8)p[0x93] != 0) {
            return;
        }
    }

    a0 = (u8)p[0x9B];
    if ((s8)a0 == 2) {
        return;
    }

    a2 = p[0xFA];
    if (a2 == 3) {
        if ((s8)a0 == 1) {
            p[0x9B] = 2;
            return;
        }
    }

    a3 = (s8)p[0x93];
    a1 = p[0x93];
    if (a3 != 0) {
        if (a2 != 1 && a2 != 4) {
            return;
        }
        cost_slot = (u16*)(p + 0xA8 + ((s32)a3 << 1));
        cost = get_weapon_energy_cost(p, (s8)(a1 + 9));
        if ((s32)(s16)*cost_slot < cost) {
            return;
        }
    }

    a0 = (u8)(p[0x9D] + 1);
    p[0x9D] = a0;

    if (*(u32*)(p + 0xFC) & 0x2000) {
        half = 0x2D;
        limit = 0x0C;
    } else {
        half = 0x5A;
        limit = 0x19;
    }

    if ((u8)a0 == limit) {
        play_sound(1, 7, p);
        p[0x9B] = 1;
        return;
    }
    if ((u8)a0 == half) {
        p[0x9B] = 2;
    }
}
