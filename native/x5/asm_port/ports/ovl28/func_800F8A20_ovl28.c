/* Ported from asm/us/rockx5/ovl28/ovl28_800F8A20.s (func_800F8A20_ovl28). */
#include "types.h"

extern u8 D_800FE76C_ovl28[];
extern u8 D_800FE770_ovl28[];
extern u8 D_80076560[];
extern void set_animation(u8* obj, s32 anim);
extern s32 play_sound(s32 a0, s32 a1, u8* obj);

void func_800F8A20_ovl28(u8* arg0) {
    u8* parent;
    u16 pos;
    u16 y;

    parent = *(u8**)(arg0 + 0x7C);
    *(u16*)(arg0 + 0x40) = *(u16*)(parent + 0x40);
    *(u16*)(arg0 + 0x42) = (u16)(*(u16*)(parent + 0x42) & 0x7FFF);
    *(u8**)(arg0 + 0x30) = *(u8**)(parent + 0x30);
    arg0[0x16] = 1;
    arg0[0x14] = 0;
    *(s32*)(arg0 + 0x3C) = *(s32*)(parent + 0x3C);
    *(u8**)(arg0 + 0x50) = D_800FE76C_ovl28;
    arg0[0x67] = 0;
    arg0[3] = 0;
    *(s32*)(arg0 + 0x68) = 0;
    *(u8**)(arg0 + 0x54) = D_800FE770_ovl28;
    *(u8**)(arg0 + 0x58) = D_80076560;
    arg0[0x15] = parent[0x15];

    pos = *(u16*)(parent + 0xA);
    if (arg0[0x15] == 0) {
        pos = (u16)(pos - 0x40);
    } else {
        pos = (u16)(pos + 0x40);
    }
    *(u16*)(arg0 + 0xA) = pos;
    *(s32*)(arg0 + 0x8C) = (s16)pos;

    y = (u16)(*(u16*)(*(u8**)(arg0 + 0x7C) + 0xE) - 0x4C);
    *(u16*)(arg0 + 0xE) = y;
    *(s32*)(arg0 + 0x90) = (s16)y;

    if (arg0[0x15] == 0) {
        *(s32*)(arg0 + 0x20) = (s32)0xFFFA0000;
    } else {
        *(s32*)(arg0 + 0x20) = 0x60000;
    }
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[0x5C] = 1;
    arg0[0x60] = 0x7F;
    set_animation(arg0, 0x14);
    play_sound(2, 0x92, arg0);
    *(s32*)(arg0 + 0x94) = 0;
    arg0[5] = 0;
    arg0[4] = (u8)(arg0[4] + 1);
}
