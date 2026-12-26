/* Ported from asm/us/main/game_800336D4.s (func_80033E14). */
#include "types.h"

extern u16 D_800C9320;
extern s32 play_sound(s32, s32, s32);
extern void func_800272DC(void);

void func_80033E14(u8* arg0) {
    s8 orig = (s8)arg0[0x14];
    u8* slots = arg0 + 0x16;
    s32 count = 0;
    s32 i;

    if (D_800C9320 & 0x800) {
        arg0[4] = 2;
        arg0[5] = 0;
    } else {
        for (i = 0; i < 0xA; i++) {
            if (slots[i] != 0) {
                count++;
            }
        }
        switch (D_800C9320) {
        case 0x40: {
            s8 idx = (s8)arg0[0x14];
            if (idx == 0xD) {
                arg0[4] = 2;
                arg0[5] = 0;
                *(s32*)(arg0 + 0x38) = 1;
            } else if (idx == 0xE) {
                arg0[5] = 5;
                arg0[6] = 0;
                func_800272DC();
            } else if (idx == 0xF) {
                arg0[4] = 2;
                arg0[5] = 0;
            } else {
                arg0[5] = 7;
                arg0[6] = 0;
            }
            play_sound(0, 0x22, 0);
            break;
        }
        case 0x1000: {
            if (orig == 0xF) {
                arg0[0x14] = 0xE;
            } else if ((s8)arg0[2] != 0 || count == 0) {
                s32 j;
                for (j = 0; j < 3; j++) {
                    s8 cand = (s8)(0xA + j);
                    if (slots[cand] != 0) {
                        arg0[0x14] = (u8)cand;
                        arg0[5] = 1;
                    }
                }
            } else {
                if (arg0[0x1E] != 0) {
                    arg0[0x14] = 8;
                    arg0[5] = 0;
                } else {
                    s32 cand = 6;
                    for (;;) {
                        if (cand < 0) {
                            arg0[0x14] = (u8)cand;
                            arg0[5] = 0;
                            break;
                        }
                        if (slots[cand] != 0) {
                            arg0[0x14] = (u8)cand;
                            arg0[5] = 0;
                            break;
                        }
                        cand -= 2;
                    }
                }
            }
            break;
        }
        case 0x2000: {
            s32 cand = (s32)orig + 1;
            if (orig == 0xE) {
                arg0[0x14] = 0x10;
            } else {
                for (;;) {
                    if (cand >= 0x11) {
                        arg0[0x14] = 0x10;
                        break;
                    }
                    if (cand == (s32)orig) {
                        arg0[0x14] = (u8)cand;
                        break;
                    }
                    if (slots[cand] != 0) {
                        arg0[0x14] = (u8)cand;
                        break;
                    }
                    cand++;
                }
            }
            break;
        }
        case 0x4000: {
            if (orig == 0xE && arg0[0x25] != 0) {
                arg0[0x14] = 0xF;
            }
            break;
        }
        case 0x8000: {
            if (orig == 0xF) {
                if (arg0[0x23] != 0) {
                    arg0[0x14] = 0xD;
                } else {
                    arg0[0x14] = 0xF;
                }
            } else {
                s32 cand = (s32)orig - 1;
                for (;;) {
                    if (cand < 0xD) {
                        arg0[0x14] = (u8)orig;
                        break;
                    }
                    if (slots[cand] != 0) {
                        arg0[0x14] = (u8)cand;
                        break;
                    }
                    if (cand == (s32)orig) {
                        arg0[0x14] = (u8)cand;
                        break;
                    }
                    cand--;
                }
            }
            break;
        }
        }
    }
    if ((s8)arg0[0x14] != orig) {
        play_sound(0, 0xC, 0);
    }
}
