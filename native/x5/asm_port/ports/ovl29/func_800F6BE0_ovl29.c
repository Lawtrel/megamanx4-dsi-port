/* Ported from asm/us/rockx5/ovl29/ovl29_800F6BE0.s (func_800F6BE0_ovl29). */
#include "types.h"

extern u8 D_80074EE0[];
extern u8 D_80074DA0[];
extern u8 D_800FA4D0_ovl29[];
extern u8 D_800FA4D4_ovl29[];
extern u8 D_800FA4E0_ovl29[];
extern u8 D_800FA4E4_ovl29[];
extern u8 D_800FA4EC_ovl29[];
extern u8 D_800FA4F0_ovl29[];
extern s16 D_800FA4F4_ovl29[];
extern void set_animation(u8* obj, s32 anim);
extern void func_8002D9EC(u8* obj, s32 x_offset, s32 y_offset);

void func_800F6BE0_ovl29(u8* arg0) {
    u8* parent;
    s32 state;
    s32 vel;
    s16 tbl_val;

    parent = *(u8**)(arg0 + 0x7C);
    state = (s8)arg0[2];
    *(u16*)(arg0 + 0x40) = *(u16*)(parent + 0x40);
    *(u8**)(arg0 + 0x30) = *(u8**)(parent + 0x30);
    *(u8**)(arg0 + 0x3C) = *(u8**)(parent + 0x3C);
    arg0[0x5C] = 0;
    arg0[0x16] = 1;
    *(u16*)(arg0 + 0x42) = *(u16*)(parent + 0x42) & 0x7FFF;
    arg0[0x14] = parent[0x14];
    switch (state) {
    case 0:
        *(u8**)(arg0 + 0x58) = D_80074EE0;
        arg0[0x15] = parent[0x15];
        *(u32*)(arg0 + 0x54) = 0;
        arg0[0x60] = 6;
        if (parent[0x15] == 0) {
            *(s32*)(arg0 + 8) = (s32)((u32)*(s32*)(parent + 8) + 0xFFE80000U);
        } else {
            *(s32*)(arg0 + 8) = (s32)((u32)*(s32*)(parent + 8) + 0x00180000U);
        }
        *(s32*)(arg0 + 0xC) = (s32)((u32)*(s32*)(parent + 0xC) + 0x00100000U);
        vel = (arg0[0x15] != 0) ? 0x00060000 : (s32)0xFFFA0000;
        *(s32*)(arg0 + 0x24) = 0x00020000;
        *(s32*)(arg0 + 0x20) = vel;
        *(u16*)(arg0 + 0x88) = 7;
        *(u8**)(arg0 + 0x50) = D_800FA4D0_ovl29;
        *(u32*)(arg0 + 0x68) = 0;
        arg0[5] = 2;
        arg0[4] = (u8)(arg0[4] + 1);
        set_animation(arg0, 0x1C);
        break;
    case 1:
        *(u8**)(arg0 + 0x58) = D_80074DA0;
        arg0[0x15] = 0;
        *(u32*)(arg0 + 0x54) = 0;
        arg0[0x60] = 4;
        if (parent[0x15] == 0) {
            *(s32*)(arg0 + 8) = (s32)((u32)*(s32*)(parent + 8) + 0x00100000U);
        } else {
            *(s32*)(arg0 + 8) = (s32)((u32)*(s32*)(parent + 8) + 0xFFF00000U);
        }
        *(s32*)(arg0 + 0xC) = (s32)((u32)*(s32*)(parent + 0xC) + 0xFFE00000U);
        tbl_val = D_800FA4F4_ovl29[(s8)arg0[7]];
        vel = (s32)((u32)(s32)tbl_val << 12);
        if (arg0[0x15] != 0) {
            vel = -vel;
        }
        *(s32*)(arg0 + 0x20) = vel;
        *(s32*)(arg0 + 0x24) = 0x00050000;
        arg0[5] = 3;
        *(u8**)(arg0 + 0x50) = D_800FA4D4_ovl29;
        *(u32*)(arg0 + 0x68) = 0;
        arg0[4] = (u8)(arg0[4] + 1);
        set_animation(arg0, 0x1D);
        break;
    case 2:
        *(u8**)(arg0 + 0x58) = D_80074EE0;
        arg0[0x15] = parent[0x15];
        *(u32*)(arg0 + 0x54) = 0;
        *(u8**)(arg0 + 0x50) = D_800FA4E0_ovl29;
        *(u8**)(arg0 + 0x68) = D_800FA4E4_ovl29;
        arg0[0x60] = 4;
        *(s32*)(arg0 + 8) = *(s32*)(parent + 8);
        *(s32*)(arg0 + 0xC) = (s32)((u32)*(s32*)(parent + 0xC) + 0xFFC00000U);
        vel = (parent[0x15] != 0) ? 0x00040000 : (s32)0xFFFC0000;
        *(s32*)(arg0 + 0x24) = 0x0001C000;
        *(s32*)(arg0 + 0x20) = vel;
        *(s32*)(arg0 + 0x28) = 0;
        *(s32*)(arg0 + 0x2C) = 0x1300;
        arg0[5] = 4;
        arg0[4] = (u8)(arg0[4] + 1);
        set_animation(arg0, 0x1F);
        break;
    case 3:
        *(u8**)(arg0 + 0x58) = D_80074EE0;
        *(u8**)(arg0 + 0x68) = D_800FA4F0_ovl29;
        *(u8**)(arg0 + 0x50) = D_800FA4EC_ovl29;
        *(u32*)(arg0 + 0x54) = 0;
        arg0[0x60] = (u8)state;
        arg0[5] = 5;
        *(u16*)(arg0 + 0x88) = (u16)state;
        arg0[0x15] = parent[0x15];
        arg0[4] = (u8)(arg0[4] + 1);
        set_animation(arg0, 0x1B);
        break;
    }
    func_8002D9EC(arg0, 0x30, 0x30);
}
