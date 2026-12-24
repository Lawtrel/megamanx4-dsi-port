/* Ported from asm/us/rockx5/ovl09/ovl09_800F6FE0.s (func_800F6FE0_ovl09). */
#include "types.h"

extern u8 D_800FB0B8_ovl09[];
extern u8 D_800FAE94_ovl09[];
extern u8 D_80074DA0[];
extern s32 D_800FB67C_ovl09;
extern void set_animation(u8* obj, s32 anim);

void func_800F6FE0_ovl09(u8* arg0) {
    u8* parent;
    s32 value;

    parent = *(u8**)(arg0 + 0x7C);
    *(u16*)(arg0 + 0x40) = *(u16*)(parent + 0x40);
    *(u8**)(arg0 + 0x30) = D_800FB0B8_ovl09;
    *(u16*)(arg0 + 0x42) = (u16)(*(u16*)(parent + 0x42) & 0x7FFF);
    arg0[0x16] = 2;
    arg0[0x14] = 0;
    *(s32*)(arg0 + 0x3C) = *(s32*)(parent + 0x3C);
    *(u8**)(arg0 + 0x50) = D_800FAE94_ovl09;
    arg0[0x67] = 0;
    arg0[3] = 0;
    *(s32*)(arg0 + 0x68) = 0;
    *(u32*)(arg0 + 0x54) = 0;
    *(u8**)(arg0 + 0x58) = D_80074DA0;
    arg0[0x15] = parent[0x15];
    *(u16*)(arg0 + 0xA) = *(u16*)(parent + 0xA);
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[0x5C] = 1;
    arg0[0x60] = 4;
    *(u16*)(arg0 + 0xE) = *(u16*)(*(u8**)(arg0 + 0x7C) + 0xE);
    set_animation(arg0, 0xB);
    value = (D_800FB67C_ovl09 != 0) ? 0x1E : 0x28;
    *(s32*)(arg0 + 0x8C) = value;
    arg0[5] = 0;
    arg0[4] = (u8)(arg0[4] + 1);
}
