/* Ported from asm/us/rockx5/ovl20/ovl20_800EF858.s (func_800EF858_ovl20). */
#include "types.h"

extern u16 g_pad1_buttons[];
extern u8 g_playthrough_state[];
extern u8 D_800F5050_ovl20[];
extern u8 D_800F512C_ovl20[][8];
extern u8 D_800F6DFA_ovl20;
extern u8 D_8009A298;
extern s32 play_sound(s32 arg0, s32 arg1, s32 arg2);
extern void func_80028B18(s32 arg0, s32 arg1, s32 arg2, void* arg3);

void func_800EF858_ovl20(u8* arg0) {
    s8 old_state;
    u8 ch;
    u16 pad0;
    u16 pad2;
    u16 dir;
    u16 old;
    s32 idx;

    ch = arg0[0x10F];
    old_state = (s8)g_playthrough_state[0x28];
    if (ch != 2 && ch != 4) {
        pad0 = g_pad1_buttons[0];
        dir = pad0 & 0xF000;
        if (dir == 0x2000) {
            if (((pad0 ^ g_pad1_buttons[2]) & 0x2000) != 0) {
                if (*(s16*)(arg0 + 8) != 0) {
                    *(u16*)(arg0 + 8) = (u16)(*(u16*)(arg0 + 8) - 1);
                } else {
                    old = *(u16*)(arg0 + 0xA);
                    *(u16*)(arg0 + 0xA) = (u16)(old + 1);
                    *(u16*)(arg0 + 8) = ((s16)old < 3) ? 0x1E : 0xA;
                    play_sound(5, 0, 0);
                    if (g_playthrough_state[0x79] < 5) {
                        if ((s8)g_playthrough_state[0x28] < 4) {
                            g_playthrough_state[0x28] =
                                (u8)(g_playthrough_state[0x28] + 4);
                        } else {
                            g_playthrough_state[0x28] =
                                (u8)(g_playthrough_state[0x28] - 4);
                        }
                    } else if ((s8)g_playthrough_state[0x28] == 8) {
                        g_playthrough_state[0x28] = 5;
                    } else if ((s8)g_playthrough_state[0x28] == 1) {
                        g_playthrough_state[0x28] = 8;
                    } else if ((s8)g_playthrough_state[0x28] < 4) {
                        g_playthrough_state[0x28] =
                            (u8)(g_playthrough_state[0x28] + 4);
                    } else {
                        g_playthrough_state[0x28] =
                            (u8)(g_playthrough_state[0x28] - 4);
                    }
                }
            }
        } else if (dir == 0x1000) {
            if (old_state != 8 &&
                ((pad0 ^ g_pad1_buttons[2]) & 0x1000) != 0) {
                if (*(s16*)(arg0 + 8) != 0) {
                    *(u16*)(arg0 + 8) = (u16)(*(u16*)(arg0 + 8) - 1);
                } else {
                    old = *(u16*)(arg0 + 0xA);
                    *(u16*)(arg0 + 0xA) = (u16)(old + 1);
                    *(u16*)(arg0 + 8) = ((s16)old < 3) ? 0x1E : 0xA;
                    play_sound(5, 0, 0);
                    if ((s8)g_playthrough_state[0x28] == 0 ||
                        (s8)g_playthrough_state[0x28] == 4) {
                        g_playthrough_state[0x28] =
                            (u8)(g_playthrough_state[0x28] + 3);
                    } else {
                        g_playthrough_state[0x28] =
                            (u8)(g_playthrough_state[0x28] - 1);
                    }
                }
            }
        } else if (dir == 0x4000) {
            if (old_state != 8 &&
                ((pad0 ^ g_pad1_buttons[2]) & 0x4000) != 0) {
                if (*(s16*)(arg0 + 8) != 0) {
                    *(u16*)(arg0 + 8) = (u16)(*(u16*)(arg0 + 8) - 1);
                } else {
                    old = *(u16*)(arg0 + 0xA);
                    *(u16*)(arg0 + 0xA) = (u16)(old + 1);
                    *(u16*)(arg0 + 8) = ((s16)old < 3) ? 0x1E : 0xA;
                    play_sound(5, 0, 0);
                    if ((s8)g_playthrough_state[0x28] == 3 ||
                        (s8)g_playthrough_state[0x28] == 7) {
                        g_playthrough_state[0x28] =
                            (u8)(g_playthrough_state[0x28] - 3);
                    } else {
                        g_playthrough_state[0x28] =
                            (u8)(g_playthrough_state[0x28] + 1);
                    }
                }
            }
        } else if (dir == 0x8000) {
            if (((pad0 ^ g_pad1_buttons[2]) & 0x8000) != 0) {
                if (*(s16*)(arg0 + 8) != 0) {
                    *(u16*)(arg0 + 8) = (u16)(*(u16*)(arg0 + 8) - 1);
                } else {
                    old = *(u16*)(arg0 + 0xA);
                    *(u16*)(arg0 + 0xA) = (u16)(old + 1);
                    *(u16*)(arg0 + 8) = ((s16)old < 3) ? 0x1E : 0xA;
                    play_sound(5, 0, 0);
                    if (g_playthrough_state[0x79] >= 5) {
                        if ((s8)g_playthrough_state[0x28] == 8) {
                            g_playthrough_state[0x28] = 1;
                        } else if ((s8)g_playthrough_state[0x28] == 5) {
                            g_playthrough_state[0x28] = 8;
                        } else if ((s8)g_playthrough_state[0x28] < 4) {
                            g_playthrough_state[0x28] =
                                (u8)(g_playthrough_state[0x28] + 4);
                        } else {
                            g_playthrough_state[0x28] =
                                (u8)(g_playthrough_state[0x28] - 4);
                        }
                    } else if ((s8)g_playthrough_state[0x28] < 4) {
                        g_playthrough_state[0x28] =
                            (u8)(g_playthrough_state[0x28] + 4);
                    } else {
                        g_playthrough_state[0x28] =
                            (u8)(g_playthrough_state[0x28] - 4);
                    }
                }
            }
        } else {
            *(u16*)(arg0 + 8) = 0;
            *(u16*)(arg0 + 0xA) = 0;
        }
    }
    pad2 = g_pad1_buttons[2];
    if ((pad2 & 0x840) != 0) {
        if ((s8)g_playthrough_state[0x28] == 8) {
            if (arg0[0x10F] == 2) {
                arg0[0xC] = 9;
            } else if (arg0[0x10F] == 4) {
                arg0[0xC] = 0xA;
            } else {
                switch (arg0[0x79]) {
                case 5:
                    arg0[0xC] = 0x10;
                    break;
                case 6:
                    arg0[0xC] = 0x11;
                    break;
                case 7:
                    arg0[0xC] = 0x12;
                    break;
                default:
                    arg0[0xC] = 0xC;
                    break;
                }
            }
        } else {
            arg0[0xC] = D_800F5050_ovl20[(s8)g_playthrough_state[0x28]];
        }
        if ((s8)arg0[0xC] != 0) {
            arg0[0xD] = D_800F6DFA_ovl20;
            play_sound(5, 1, 0);
            arg0[2] = (u8)(arg0[2] + 1);
            g_playthrough_state[0x26] = 1;
            g_playthrough_state[0x2D] = 1;
            *(u16*)(arg0 + 8) = 0;
        }
    } else if ((pad2 & 4) != 0) {
        play_sound(5, 0, 0);
        arg0[1] = 5;
        arg0[2] = 0;
    } else if ((pad2 & 8) != 0 && g_playthrough_state[0x79] < 5) {
        play_sound(5, 0, 0);
        arg0[1] = 7;
        arg0[2] = 0;
    }
    if (old_state != (s8)g_playthrough_state[0x28]) {
        if ((s8)g_playthrough_state[0x28] == 8) {
            if (arg0[0x10F] == 2 || arg0[0x10F] == 4) {
                idx = 8;
            } else {
                idx = (arg0[0x79] < 9) ? 9 : 0xA;
            }
        } else {
            idx = (s8)g_playthrough_state[0x28];
        }
        func_80028B18(1, 0x2E0, 0x90, D_800F512C_ovl20[idx]);
        D_8009A298 = 1;
    }
}
