/* Ported from asm/us/main/game_80032844.s (func_80032844).
 * Contact/attack response handler between arg0 and arg1 (arg1 has a hitbox
 * pointer at +0x68). Updates arg0's direction byte +0x66 and pushes arg1
 * along the dominant axis.
 */
#include "types.h"

extern u8 g_Player[];
extern s32 func_8002E964(u8* arg0, u8* arg1);
extern s32 func_8002E804(u8* arg0, u8* arg1);
extern void func_8002EAB0(u8* arg0, u8* arg1);
extern void func_8002EBEC(u8* arg0, u8* arg1);

s32 func_80032844(u8* arg0, u8* arg1) {
    s8 saved_dir;

    if (*(u32*)(arg1 + 0x68) == 0) {
        return 1;
    }

    if ((s8)arg0[0x66] == 0) {
        if (func_8002E964(arg0, arg1) != 0) {
            arg1[0x71] = 0xF;
            g_Player[0xF9] = arg0[0x60];
            return 1;
        }
    }

    saved_dir = (s8)arg0[0x66];
    if (func_8002E804(arg0, arg1) != 0) {
        u8 dir_u = arg0[0x66];

        if ((u32)((dir_u + 3) & 0xFF) >= 7U) {
            if (func_8002E964(arg0, arg1) == 0) {
                arg0[0x66] = 0;
            } else {
                u8 u = arg0[0x66];
                if ((s8)arg0[0x66] > 0) {
                    arg0[0x66] = (u8)(u - 2);
                } else {
                    arg0[0x66] = (u8)(u + 2);
                }
            }
        } else if ((u32)((dir_u + 1) & 0xFF) >= 3U) {
            if (func_8002E964(arg0, arg1) == 0) {
                if ((s8)arg0[0x66] > 0) {
                    arg0[0x66] = 1;
                } else {
                    arg0[0x66] = (u8)-1;
                }
            }
        }

        func_8002EAB0(arg0, arg1);
        func_8002EBEC(arg0, arg1);

        {
            s16 dx = *(s16*)(arg1 + 0x6C);
            u16 udx = *(u16*)(arg1 + 0x6C);
            s16 dy = *(s16*)(arg1 + 0x6E);
            u16 udy = *(u16*)(arg1 + 0x6E);
            s16 adx = dx;
            s16 ady = dy;
            s8 dir;
            s32 add_x;

            if (dx < 0) {
                adx = (s16)(-(u32)udx);
            }
            if (dy < 0) {
                ady = (s16)(-(u32)udy);
            }
            dir = (s8)arg0[0x66];
            if (dir == 0) {
                add_x = (adx < ady);
            } else {
                add_x = (dir > 0);
            }
            if (add_x) {
                *(u16*)(arg1 + 0xA) =
                    (u16)(*(u16*)(arg1 + 0xA) + udx);
            } else {
                *(u16*)(arg1 + 0xE) =
                    (u16)(*(u16*)(arg1 + 0xE) + udy);
            }
        }
    }

    arg0[0x66] = (u8)saved_dir;
    return 0;
}
