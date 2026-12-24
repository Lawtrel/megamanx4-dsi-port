/* Ported from asm/us/main/game_800336D4.s (func_80033AA4). */
#include "types.h"

extern u16 D_800C9320;
extern u8 g_Player[];
extern u8 g_playthrough_state[];
extern u8 g_sub_tank2_level;
extern s32 play_sound(s32, s32, s32);

void func_80033AA4(u8* arg0) {
    s8 orig = (s8)arg0[0x14];
    u8* slots = arg0 + 0x16;
    s32 count = 0;
    s32 i;

    for (i = 0; i < 0xA; i++) {
        if (slots[i] != 0) {
            count++;
        }
    }

    switch (D_800C9320) {
    case 0x800:
        arg0[4] = 2;
        arg0[5] = 0;
        break;
    case 0x40: {
        s8 idx = (s8)arg0[0x14];
        *(s32*)(arg0 + 0x30) = 0;
        *(s32*)(arg0 + 0x34) = 0;
        switch (idx) {
        case 10: {
            s32 ch = (s8)g_Player[2];
            s32 hp = (u8)g_Player[0x5C] & 0x7F;
            s32 lim = (s8)g_playthrough_state[ch + 0x47];
            if (hp < lim) {
                arg0[5] = 3;
                if ((g_playthrough_state[0x76] & 0x7F) == 0x20) {
                    *(s32*)(arg0 + 0x30) = 1;
                }
            }
            break;
        }
        case 11: {
            s32 ch = (s8)g_Player[2];
            s32 hp = (u8)g_Player[0x5C] & 0x7F;
            s32 lim = (s8)g_playthrough_state[ch + 0x47];
            if (hp < lim) {
                arg0[5] = 3;
                if ((g_playthrough_state[0x77] & 0x7F) == 0x20) {
                    *(s32*)(arg0 + 0x30) = 1;
                }
            }
            break;
        }
        case 12: {
            s32 found = 0;
            if (*(s16*)(g_Player + 0xA8) < *(s16*)(g_Player + 0x148)) {
                found = 1;
            } else {
                for (i = 1; i < 9; i++) {
                    if (*(s16*)(g_Player + 0xA8 + i * 2) <
                        *(s16*)(g_Player + 0x148)) {
                        found = 1;
                        break;
                    }
                }
            }
            if (found != 0) {
                arg0[5] = 4;
                if ((g_sub_tank2_level & 0x7F) == 0x20) {
                    *(s32*)(arg0 + 0x34) = 1;
                }
            }
            break;
        }
        }
        break;
    }
    case 0x4000: {
        s8 cand;
        if ((s8)arg0[2] != 0 || count == 0) {
            cand = 0xD;
            if (slots[0xD] != 0) {
                arg0[5] = 2;
            } else {
                s32 c = 0;
                s32 v = 1;
                for (;;) {
                    c = v & 0xFFFF;
                    cand = (s8)(cand + 1);
                    if ((u32)c >= 4) {
                        break;
                    }
                    v = c + 1;
                    if (slots[cand] != 0) {
                        arg0[5] = 2;
                        break;
                    }
                }
            }
        } else {
            cand = 0;
            if (slots[0] != 0) {
                arg0[5] = 0;
            } else {
                s32 c = 0;
                s32 v = 1;
                for (;;) {
                    c = v & 0xFFFF;
                    cand = (s8)(cand + 1);
                    if ((u32)c >= 0xA) {
                        break;
                    }
                    v = c + 1;
                    if (slots[cand] != 0) {
                        arg0[5] = 0;
                        break;
                    }
                }
            }
        }
        arg0[0x14] = (u8)cand;
        break;
    }
    case 0x2000: {
        s32 cand = (s32)(s8)(orig + 1);
        while (cand < 0xD) {
            if (slots[cand] != 0) {
                arg0[0x14] = (u8)cand;
                break;
            }
            cand++;
        }
        break;
    }
    case 0x8000: {
        s32 cand = (s32)(s8)(orig - 1);
        while (cand >= 0xA) {
            if (slots[cand] != 0) {
                arg0[0x14] = (u8)cand;
                break;
            }
            cand--;
        }
        break;
    }
    }
    if ((s8)arg0[0x14] != orig) {
        play_sound(0, 0xC, 0);
    }
}
