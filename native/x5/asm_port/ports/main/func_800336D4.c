/* Ported from asm/us/main/game_800336D4.s (func_800336D4). */
#include "types.h"

extern u16 D_800C9320;
extern u8 D_80073370[];
extern u8 g_Player[];
extern s32 play_sound(s32, s32, s32);

void func_800336D4(u8* arg0) {
    s8 orig = (s8)arg0[0x14];
    u8* slots = arg0 + 0x16;

    switch (D_800C9320) {
    case 0x800:
        arg0[4] = 2;
        arg0[5] = 0;
        break;
    case 0x40:
        if ((u8)arg0[0x14] < 0xA) {
            u8 w = D_80073370[(s8)arg0[0x14]];
            g_Player[0x93] = w;
            if ((s8)g_Player[2] == 1) {
                switch ((s8)w) {
                case 2:
                    g_Player[0x93] = g_Player[2];
                    break;
                case 6:
                    g_Player[0x93] = 2;
                    break;
                case 7:
                    g_Player[0x93] = 3;
                    break;
                default:
                    g_Player[0x93] = 0;
                    break;
                }
            }
            arg0[4] = 2;
            arg0[5] = 0;
        }
        play_sound(0, 0x22, 0);
        break;
    case 0x1000: {
        s8 cand = (s8)(orig - 2);
        for (;;) {
            s32 count = 0;
            if (cand < 0) {
                cand = 0xA;
                if (arg0[0x20] != 0) {
                    arg0[5] = 1;
                } else {
                    s32 v = 1;
                    for (;;) {
                        count = v & 0xFFFF;
                        cand = (s8)(cand + 1);
                        if ((u32)count >= 3) {
                            break;
                        }
                        v = count + 1;
                        if (slots[cand] != 0) {
                            arg0[5] = 1;
                            break;
                        }
                    }
                }
                if (count == 3) {
                    cand = (s8)arg0[0x14];
                }
            }
            if ((s8)arg0[0x14] == cand) {
                arg0[0x14] = (u8)cand;
                break;
            }
            if (cand == 0) {
                arg0[0x14] = (u8)cand;
                break;
            }
            if (slots[cand] == 0) {
                cand = (s8)(cand - 2);
                continue;
            }
            arg0[0x14] = (u8)cand;
            break;
        }
        break;
    }
    case 0x4000: {
        s8 cand = (s8)(orig + 2);
        for (;;) {
            if (cand < 0xA) {
                if ((s8)arg0[0x14] == cand) {
                    arg0[0x14] = (u8)cand;
                    break;
                }
                if (slots[cand] != 0) {
                    arg0[0x14] = (u8)cand;
                    break;
                }
                cand = (s8)(cand + 2);
                continue;
            }
            cand = 0xD;
            if (arg0[0x23] != 0) {
                arg0[5] = 2;
                arg0[0x14] = (u8)cand;
                break;
            }
            {
                s32 count = 0;
                s32 v = 1;
                for (;;) {
                    count = v & 0xFFFF;
                    cand = (s8)(cand + 1);
                    if ((u32)count >= 4) {
                        arg0[0x14] = (u8)cand;
                        break;
                    }
                    v = count + 1;
                    if (slots[cand] != 0) {
                        arg0[5] = 2;
                        arg0[0x14] = (u8)cand;
                        break;
                    }
                }
            }
            break;
        }
        break;
    }
    case 0x2000: {
        s8 start = (s8)(orig + 1);
        if (start & 1) {
            s8 cand = start;
            if (slots[cand] != 0) {
                arg0[0x14] = (u8)cand;
            } else {
                s32 wrapped = 0;
                for (;;) {
                    if (wrapped == 0) {
                        cand = (s8)(cand + 2);
                        if (cand >= 0xB) {
                            cand = (s8)(cand - 2);
                            wrapped = 1;
                        }
                    } else {
                        cand = (s8)(cand - 2);
                    }
                    if (cand == start) {
                        break;
                    }
                    if (slots[cand] != 0) {
                        arg0[0x14] = (u8)cand;
                        break;
                    }
                }
            }
        }
        break;
    }
    case 0x8000: {
        s8 start = (s8)(orig - 1);
        if ((start & 1) == 0) {
            s8 cand = start;
            if (slots[cand] != 0) {
                arg0[0x14] = (u8)cand;
            } else {
                s32 wrapped = 0;
                for (;;) {
                    if (wrapped == 0) {
                        cand = (s8)(cand - 2);
                        if (cand < 0) {
                            cand = (s8)(cand + 2);
                            wrapped = 1;
                        }
                    } else {
                        cand = (s8)(cand + 2);
                    }
                    if (cand == start) {
                        break;
                    }
                    if (slots[cand] != 0) {
                        arg0[0x14] = (u8)cand;
                        break;
                    }
                }
            }
        }
        break;
    }
    }
    if ((s8)arg0[0x14] != orig) {
        play_sound(0, 0xC, 0);
    }
}
