/* Ported from asm/us/main/game_80042494.s (func_80042494).
 * Player shoulder-button/charge action logic.
 */
#include "types.h"

extern u8 D_80074D74[];
extern void func_8003B33C(u8* arg0, s32 idx);
extern void func_8003CF74(u8* arg0, s32 idx);
extern void play_sound(s32 a0, s32 a1, u8* arg2);
extern void player_clear_dash(u8* arg0);
extern void func_800443E4(u8* arg0, s8 arg1);
extern void func_80043E78(u8* arg0);
extern s32 random_byte(void);

s32 func_80042494(u8* arg0) {
    u8 b45;
    u8 cb;
    u8 facing;

    if ((s8)arg0[0xD3] != 0) {
        return 0;
    }
    b45 = arg0[0x45];
    if ((b45 & 0x30) == 0) {
        return 0;
    }

    if ((*(u16*)(arg0 + 0x80) & 0x10) && (b45 & 0x20)) {
        cb = (u8)(arg0[0xCB] + 1);
        arg0[0xCB] = cb;
        func_8003B33C(arg0, (s8)cb + 0x58);
        play_sound(1, D_80074D74[(s8)arg0[0xCB] * 2], arg0);
        if ((s8)arg0[0xCB] >= 2) {
            func_8003CF74(arg0, D_80074D74[(s8)arg0[0xCB] * 2 + 1]);
        } else if (random_byte() & 4) {
            func_8003CF74(arg0, D_80074D74[(s8)arg0[0xCB] * 2 + 1]);
        }
        func_800443E4(arg0, (s8)(arg0[0xCB] + 0x18));
        return 1;
    }

    if ((b45 & 0x10) && (s8)arg0[6] == 1) {
        u16 held = *(u16*)(arg0 + 0x7C);

        facing = arg0[0x15];
        if (((facing & 0x40) == 0 && (held & 1)) ||
            ((facing & 0x40) != 0 && (held & 2))) {
            arg0[6] = 2;
            cb = (u8)(arg0[0xCB] + 1);
            arg0[0xCB] = cb;
            arg0[0x15] = (u8)(facing ^ 0x40);
            if ((s8)cb >= 2) {
                arg0[0xCB] = 1;
            }
            func_8003B33C(arg0, (s8)arg0[0xCB] + 0x58);
            play_sound(1, D_80074D74[(s8)arg0[0xCB] * 2], arg0);
            if (random_byte() & 4) {
                func_8003CF74(arg0, D_80074D74[(s8)arg0[0xCB] * 2 + 1]);
            }
            func_800443E4(arg0, (s8)(arg0[0xCB] + 0x18));
            return 1;
        }
    }

    arg0[0x8E] = 0;
    if ((arg0[0xC9] & 0x10) &&
        (*(u16*)(arg0 + 0x7C) & 4) &&
        (*(u16*)(arg0 + 0x80) & 0x10)) {
        arg0[0x156] = 1;
        arg0[0x8E] = 1;
        arg0[0xCB] = 0;
        arg0[0x8C] = 0;
        player_clear_dash(arg0);
        func_8003B33C(arg0, 0x65);
        func_8003CF74(arg0, 9);
        play_sound(1, 0x10, arg0);
        arg0[5] = 0x39;
        arg0[0x4B] = 0xFF;
        arg0[0x4C] = 4;
        arg0[0x67] = 1;
        arg0[0x7A] = 1;
        arg0[6] = 0;
        arg0[0x4D] = 0xA;
        arg0[0x4E] = 2;
        arg0[0x4F] = 0;
        func_80043E78(arg0);
        return 1;
    }
    arg0[0x8E] = 1;
    return 0;
}
