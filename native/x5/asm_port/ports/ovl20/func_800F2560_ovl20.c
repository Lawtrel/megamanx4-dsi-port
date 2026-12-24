/* Ported from asm/us/rockx5/nonmatchings/ovl20/func_800F2560_ovl20/func_800F2560_ovl20.s
 * (US version; differs from the older JP decomp in several animation/position constants).
 */
#include "types.h"
#include "addr.h"

extern u32* D_80098118;
extern u8 g_sub_tank2_level[];
extern u8 g_playthrough_state[];
extern u8 D_800F54D8_ovl20[];
extern u16 D_800F54FC_ovl20[][2];

extern u8* func_8002D27C(void);
extern void set_animation(u8* obj, s32 idx);
extern void set_animation_frame(u8* obj, s32 idx, s32 frame);

void func_800F2560_ovl20(u8* arg0) {
    s8 st;
    s32 i;
    s32 idx;
    s32* q;
    u8* p;
    u16 anim_x;

    *(u16*)(arg0 + 0x42) = 0x7800;
    st = (s8)arg0[2];
    *(u16*)(arg0 + 0x40) = (u16)(D_80098118[0] >> 7);
    q = D_1F800020.s32s;
    *(s32*)(arg0 + 0x3C) = (s32)q + q[0];
    *(u8**)(arg0 + 0x30) = D_800F54D8_ovl20;
    arg0[0x14] = 1;
    arg0[0x15] = 0;

    if (st == 0) {
        arg0[0x16] = 3;
        *(u16*)(arg0 + 0xA) = 0x343;
        *(u16*)(arg0 + 0xE) = 0xA9;
        set_animation(arg0, 0);
        arg0[4] = 2;
        for (i = 1; i < 10; i++) {
            p = func_8002D27C();
            if (p != 0) {
                p[0] = 0x41;
                p[1] = 0x0D;
                p[2] = (u8)i;
            }
        }
    } else if (st == 1) {
        arg0[0x16] = 2;
        *(u16*)(arg0 + 0xA) = 0x34C;
        *(u16*)(arg0 + 0xE) = 0x99;
        set_animation(arg0, 1);
        arg0[4] = (u8)st;
    } else if (st == 2) {
        arg0[0x16] = (u8)st;
        *(u16*)(arg0 + 0xA) = 0x359;
        *(u16*)(arg0 + 0xE) = 0x99;
        set_animation(arg0, 1);
        arg0[4] = 1;
    } else if (st == 3) {
        arg0[0x16] = 0x23;
        *(u16*)(arg0 + 0xA) = 0x320;
        *(u16*)(arg0 + 0xE) = 0x50;
        if (g_playthrough_state[0x79] >= 5 &&
            !(g_playthrough_state[0xCB] & 0x80)) {
            *(u16*)(arg0 + 0x42) = 0x788C;
            set_animation_frame(arg0, 2, 2);
        } else {
            *(u16*)(arg0 + 0x42) = 0x7880;
            set_animation_frame(arg0, 2, 0);
        }
        arg0[4] = 2;
    } else if (st == 4) {
        *(u16*)(arg0 + 0x42) = 0x7800;
        arg0[0x16] = 3;
        *(u16*)(arg0 + 0xA) = 0x2F3;
        *(u16*)(arg0 + 0xE) = 0xC7;
        arg0[4] = 3;
    } else if (st >= 5) {
        arg0[0x14] = 1;
        arg0[4] = (u8)st;
        idx = st - 5;
        *(u16*)(arg0 + 0x42) = 0x7800;
        arg0[0x16] = 0;
        anim_x = D_800F54FC_ovl20[idx][0];
        *(u16*)(arg0 + 0xA) = anim_x;
        *(u16*)(arg0 + 0xE) = D_800F54FC_ovl20[idx][1];
        set_animation(arg0, st - 1);
        if (g_sub_tank2_level[1] >= 5) {
            set_animation_frame(arg0, (s8)arg0[2] - 1, 1);
        }
    }

    if ((s8)arg0[2] < 3 && g_sub_tank2_level[1] >= 5) {
        arg0[4] = 4;
    }
}
