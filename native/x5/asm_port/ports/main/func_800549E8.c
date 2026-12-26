/* Ported from asm/us/main/game_800549E8.s (func_800549E8).
 * Hitbox overlap test between an object and the player.
 */
#include "types.h"

extern u8 g_Player[];

s32 func_800549E8(u8* arg0) {
    u8* hb;
    u8* phb;
    s16 arg_pos;
    s16 plr_pos;
    s16 diff;
    s32 d;
    s32 arg_low;
    s32 plr_low;
    s32 arg_high;
    s32 plr_high;

    if ((s8)g_Player[0xA4] != 0 || (s8)g_Player[5] == 3) {
        return 0;
    }
    if ((s8)g_Player[2] != 0) {
        if ((s8)g_Player[0x8E] != 0) {
            return 0;
        }
        if ((s8)g_Player[0x14B] != -1) {
            if ((s8)g_Player[0x7A] != 0) {
                return 0;
            }
        }
    } else {
        if ((s8)g_Player[0x7A] != 0) {
            return 0;
        }
    }
    if (*(s16*)(arg0 + 0xA) < *(s16*)(g_Player + 0xA)) {
        return 0;
    }

    hb = *(u8**)(arg0 + 0x68);
    phb = *(u8**)(g_Player + 0x68);

    arg_pos = (s16)(*(u16*)(arg0 + 0xA) + (s8)hb[0]);
    plr_pos = (s16)(*(u16*)(g_Player + 0xA) + (s8)phb[0]);
    d = (s32)arg_pos - (s32)plr_pos;
    if (d < 0) {
        d = -d;
    }
    diff = (s16)d;
    if ((s32)(hb[2] + phb[2]) < (s32)diff) {
        return 0;
    }

    arg_low = (s32)(s8)hb[1] + (s32)(*(u16*)(arg0 + 0xE)) - (s32)hb[3];
    plr_low = (s32)(s8)phb[1] + (s32)(*(u16*)(g_Player + 0xE)) - (s32)phb[3];
    if ((s16)plr_low < (s16)arg_low) {
        return 0;
    }

    arg_high = (s32)(s8)hb[1] + (s32)(*(u16*)(arg0 + 0xE)) + (s32)hb[3];
    plr_high = (s32)(s8)phb[1] + (s32)(*(u16*)(g_Player + 0xE)) + (s32)phb[3];
    return (s16)arg_high >= (s16)plr_high;
}
