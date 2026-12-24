/* Ported from asm/us/main/game_80016850.s (func_80016850).
 * Sound-sequence helper selected by play_sound when the VAB attribute byte
 * has a non-zero dispatcher value: stops/replaces an active sequence/sep
 * track and records the active slot state in D_800E8040.
 */
#include "types.h"

extern u8* D_800E6B84;
extern u8 D_800E8040[];
extern s16 D_800703C4[];
extern s32 SsIsEos(s32, s32);
extern void SsSeqStop(s32, s32);
extern void SsSepStop(s32, s32);
extern void SsSepPlay(s32, s32, s32, s16);
extern void SsSeqPlay(s32, s32, s16);

s32 func_80016850(s32 arg0) {
    u8* p;
    u8 b1;
    u8 b2;
    u32 flag;
    u32 pri;
    u8* slot;
    u8 entry;
    s32 result;

    p = D_800E6B84;
    b1 = p[1];
    b2 = p[2];
    flag = b1 >> 7;
    pri = b2 & 0xF;
    slot = D_800E8040 + (b2 >> 4);
    entry = *slot;
    if (entry != 0xFF) {
        if (SsIsEos(b1 & 0x7F, entry & 0x1F) != 0) {
            if (pri < ((u32)entry >> 5)) {
                return -1;
            }
            if ((entry & 0x1F) == 0x1F) {
                SsSeqStop(b1 & 0x7F, entry);
            } else {
                SsSepStop(b1 & 0x7F, entry & 0xF);
            }
        } else {
            goto play;
        }
    }
play:
    if ((arg0 & 0xFF) == 2) {
        u8 sep;
        sep = p[3] & 0x1F;
        SsSepPlay(b1 & 0x7F, sep, 1, D_800703C4[flag]);
        *slot = (u8)(sep | (pri << 5));
    } else {
        SsSeqPlay(b1 & 0x7F, 1, D_800703C4[flag]);
        *slot = (u8)((pri << 5) | 0x1F);
    }
    result = 0;
    return result;
}
