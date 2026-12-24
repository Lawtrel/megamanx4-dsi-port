/* Ported from asm/us/rockx5/ovl10/ovl10_800F2EF0.s (func_800F2EF0_ovl10). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u8 g_playthrough_state[];
extern u8 background_objects[];
extern u32* D_80098118;
extern u8 D_80074EE0[];
extern u8 D_800FBD74_ovl10[];
extern u8 D_800FB7E8_ovl10[];
extern u8 D_800FB7F0_ovl10[];
extern u8 D_800FB7F8_ovl10[];
extern u8 D_800FC1C8_ovl10[];
extern void start_player_event(s32 arg0, s32 arg1);
extern void set_animation(u8* obj, s32 anim);
extern s32 play_sound(s32 a0, s32 a1, s32 arg2);

void func_800F2EF0_ovl10(u8* arg0) {
    u8 old_bg;
    u8* p;
    u8* parent;
    s32 state;

    arg0[0x60] = 5;
    arg0[0x5C] = 0;
    arg0[0x61] = 0;
    if (g_playthrough_state[0xC] != 0xC) {
        *(s16*)(arg0 + 0x40) = (s16)((*D_80098118 >> 7) + 0xB0);
    } else {
        *(s16*)(arg0 + 0x40) = (s16)((*D_80098118 >> 7) + 0x210);
        p = D_1F80009C;
        *(s16*)(arg0 + 0x42) = 0x7CCC;
        *(u8**)(arg0 + 0x3C) = p + *(s32*)p;
    }
    *(s32*)(arg0 + 0x2C) = 0x3800;
    *(u8**)(arg0 + 0x30) = D_800FBD74_ovl10;
    *(u8**)(arg0 + 0x54) = D_800FB7F0_ovl10;
    *(u8**)(arg0 + 0x50) = D_800FB7E8_ovl10;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    arg0[0x67] = 0;
    arg0[0x3] = 0;
    arg0[0x16] = 6;
    arg0[0x84] = 0;
    arg0[0x85] = 0;
    *(u16*)(arg0 + 0x92) = 0;
    arg0[0x8D] = 0;
    arg0[0x8C] = 0;
    arg0[0x88] = 0;
    arg0[0x89] = 0;
    arg0[0x86] = 0;
    arg0[0x90] = 0;
    *(s32*)(arg0 + 0x94) = 0;
    arg0[0x8E] = 0;
    arg0[0x8F] = 0;
    arg0[0x14] = g_Player[0x14];
    D_800FC1C8_ovl10[1] = 0;
    state = (s8)arg0[2];
    arg0[4] = 1;
    arg0[7] = 0;
    arg0[0x98] = 0;
    switch (state) {
    case 0:
        arg0[0x16] = 5;
        old_bg = background_objects[0x48];
        background_objects[0x48] = 1;
        D_800FC1C8_ovl10[0] = old_bg;
        *(u32*)(arg0 + 0x68) = 0;
        arg0[0x8B] = 0;
        arg0[0x87] = 0;
        arg0[0x8A] = 0;
        start_player_event(0x14, 0x40);
        set_animation(arg0, 0x11);
        *(u8**)(arg0 + 0x58) = D_80074EE0;
        arg0[0x15] = 0;
        arg0[5] = 1;
        arg0[6] = 0;
        if (g_playthrough_state[0xC] != 0xC) {
            *(s16*)(arg0 + 0xA) = 0x2060;
            *(s16*)(arg0 + 0xE) = 0x480;
        } else {
            *(s16*)(arg0 + 0xA) = 0xB60;
            *(s16*)(arg0 + 0xE) = 0xC0;
        }
        return;
    case 1:
        play_sound(2, 0x2B, (s32)arg0);
        *(u8**)(arg0 + 0x68) = D_800FB7F8_ovl10;
        set_animation(arg0, 0);
        arg0[5] = 5;
        *(u8**)(arg0 + 0x58) = D_80074EE0;
        arg0[6] = 0;
        *(s16*)(arg0 + 0x7E) = 0x3C;
        parent = *(u8**)(arg0 + 0x80);
        *(s32*)(parent + 0x94) = state;
        return;
    case 2:
        play_sound(2, 0x2B, (s32)arg0);
        *(u8**)(arg0 + 0x68) = D_800FB7F8_ovl10;
        arg0[0x5C] = 1;
        set_animation(arg0, 0xF);
        *(u8**)(arg0 + 0x58) = D_80074EE0;
        arg0[5] = 6;
        arg0[6] = 4;
        parent = *(u8**)(arg0 + 0x80);
        *(s32*)(parent + 0x94) = 1;
        return;
    case 3:
        play_sound(2, 0x2B, (s32)arg0);
        *(u8**)(arg0 + 0x68) = D_800FB7F8_ovl10;
        arg0[0x5C] = 1;
        set_animation(arg0, 0xC);
        *(u8**)(arg0 + 0x58) = D_80074EE0;
        arg0[5] = 6;
        arg0[6] = (u8)state;
        return;
    }
}
