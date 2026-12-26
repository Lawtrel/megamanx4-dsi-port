/* Ported from asm/us/rockx5/ovl00/ovl00_800F15AC.s (func_800F15AC_ovl00).
 * Intro-stage capsule/object: initializes state 0, moves in state 1 and
 * animates in state 2, signalling the event flag when the animation ends.
 */
#include "types.h"

extern u8 g_Player[];
extern u8 D_800D1C28[];
extern u8 D_800FAA14_ovl00[];
extern void set_animation(u8* obj, s32 anim);
extern void play_sound(s32 a0, s32 a1, u8* obj);
extern void move_object(u8* obj);
extern void animate_object(u8* obj);

void func_800F15AC_ovl00(u8* arg0) {
    s32 state;

    state = (s8)arg0[4];
    if (state == 0) {
        *(u8**)(arg0 + 0x30) = D_800FAA14_ovl00;
        *(u16*)(arg0 + 0xA) = 0x1210;
        *(u16*)(arg0 + 0xE) = 0xC0;
        arg0[0x14] = 0;
        arg0[0x15] = 0;
        *(s32*)(arg0 + 0x20) = 0;
        *(s32*)(arg0 + 0x24) = (s32)0xFFF80000;
        if ((s8)g_Player[2] == 0) {
            set_animation(arg0, 1);
        } else {
            set_animation(arg0, 0);
        }
        play_sound(1, 0xD, arg0);
        arg0[0x16] = 0x20;
        arg0[3] = 1;
        arg0[4] = (u8)(arg0[4] + 1);
    } else if (state == 1) {
        move_object(arg0);
        if ((s16)*(u16*)(arg0 + 0xE) < 0x164) {
            return;
        }
        *(u16*)(arg0 + 0xE) = 0x163;
        arg0[4] = (u8)(arg0[4] + 1);
    } else if (state == 2) {
        animate_object(arg0);
        if ((s8)arg0[0x45] != 0) {
            D_800D1C28[0] = 1;
        }
    }
}
