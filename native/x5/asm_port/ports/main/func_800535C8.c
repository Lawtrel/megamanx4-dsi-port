/* Ported from asm/us/main/game_800535C8.s (func_800535C8).
 * Jump table at jtbl_80011038 resolved below.
 */
#include "types.h"
#include "addr.h"

extern u8 g_playthrough_state[];
extern u8 D_8007C0F4[];
extern u8* D_8007C164[];
extern void set_animation(u8*, s32);
extern void is_on_screen(u8*);

void func_800535C8(u8* arg0) {
    u8* base;
    s8 ch;
    u8 t;
    s32 flag;

    arg0[0] = 0x21;
    arg0[4] = 1;
    arg0[5] = 0;
    arg0[0x15] = 0;
    base = D_1F80001C.bytes;
    *(u8**)(arg0 + 0x30) = D_8007C0F4;
    *(u16*)(arg0 + 0x40) = 0;
    *(u16*)(arg0 + 0x42) = 0x7807;
    *(u8**)(arg0 + 0x3C) = base + *(s32*)(base + 0xC);
    if ((s8)g_playthrough_state[0xC] != 3 ||
        (s8)g_playthrough_state[0x1D] == 5) {
        arg0[0x16] = 6;
    } else {
        arg0[0x16] = 0x20;
    }
    arg0[0x14] = 0;
    t = (u8)(arg0[2] & 0x7F);
    arg0[0] = (u8)(arg0[0] | 0x20);
    arg0[2] = t;
    if (t == 0x26) {
        *(u16*)(arg0 + 0x42) = 0x780B;
    }
    ch = (s8)arg0[2];
    if (ch < 0x10) {
        arg0[0x82] = 0;
    } else if (ch < 0x20) {
        arg0[0x82] = 1;
        *(u16*)(arg0 + 0x42) = 0x780B;
    } else if (ch < 0x27) {
        u8 v = (u8)(arg0[2] - 0x1E);
        arg0[0x82] = v;
        if (v == 8) {
            *(u16*)(arg0 + 0x42) = 0x780B;
        }
    } else if (ch < 0x29) {
        arg0[0x82] = 9;
    } else if (ch == 0x29) {
        arg0[0x82] = 0xA;
    } else {
        *(u16*)(arg0 + 0x42) = 0x780B;
        if (ch == 0x2A) {
            arg0[0x82] = 0xB;
        } else if (ch < 0x2D) {
            arg0[0x82] = (u8)(arg0[2] - 0x1F);
        } else {
            arg0[4] = 3;
            return;
        }
    }
    *(u16*)(arg0 + 0x80) = 0xF0;
    arg0[0x85] = 0;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(u8**)(arg0 + 0x68) = D_8007C164[arg0[0x82]];
    if (*(s32*)(arg0 + 0x10) == 0) {
        *(s32*)(arg0 + 0x24) = 0x80000;
        *(s32*)(arg0 + 0x20) = 0;
        *(s32*)(arg0 + 0x28) = 0;
        *(s32*)(arg0 + 0x2C) = 0x8000;
        arg0[0x67] = 1;
    } else {
        *(s32*)(arg0 + 0x24) = 0;
        *(s32*)(arg0 + 0x2C) = 0x8000;
        arg0[0x67] = 0;
    }
    flag = 0;
    switch (arg0[0x82]) {
    case 0:
        if (*(u32*)(g_playthrough_state + 0x80) &
            (1u << (s8)arg0[2])) {
            flag = 1;
        }
        break;
    case 1:
        if (*(u32*)(g_playthrough_state + 0x80) &
            (0x10000u << ((s8)arg0[2] - 0x10))) {
            flag = 1;
        }
        break;
    case 9:
        if (*(u16*)(g_playthrough_state + 0x7E) &
            (0x1000u << ((s8)arg0[2] - 0x27))) {
            flag = 1;
        }
        break;
    case 10:
        if (*(u16*)(g_playthrough_state + 0x7E) & 0x4000) {
            flag = 1;
        }
        break;
    case 11:
        if (*(u16*)(g_playthrough_state + 0x7E) & 0x8000) {
            flag = 1;
        }
        break;
    default:
        break;
    }
    if (flag != 0) {
        arg0[4] = 3;
        return;
    }
    set_animation(arg0, arg0[0x82]);
    is_on_screen(arg0);
}
