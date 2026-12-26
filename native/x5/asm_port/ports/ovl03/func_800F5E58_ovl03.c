/* Ported from asm/us/rockx5/ovl03/ovl03_800F5E58.s (func_800F5E58_ovl03). */
#include "types.h"

extern u8 g_Player[];
extern u8 D_800F9E70_ovl03[];
extern u8 D_800F9E74_ovl03[];
extern u8 D_800750C0[];
extern s16 D_800EE9E8_ovl03[];
extern u16 D_800EEA1C_ovl03[];
extern s32 random_byte(void);
extern void set_animation_frame(u8* obj, s32 anim, s32 frame);

void func_800F5E58_ovl03(u8* arg0) {
    u8* parent;
    u8 idx;
    s16 entry;
    u16 dx;
    u16 dy;

    parent = *(u8**)(arg0 + 0x80);
    *(u16*)(arg0 + 0x40) = *(u16*)(parent + 0x40);
    *(u16*)(arg0 + 0x42) = *(u16*)(parent + 0x42) & 0x7FFF;
    *(u8**)(arg0 + 0x30) = *(u8**)(parent + 0x30);
    *(u8**)(arg0 + 0x3C) = *(u8**)(parent + 0x3C);
    arg0[0x16] = 4;
    arg0[0x14] = g_Player[0x14];
    *(u8**)(arg0 + 0x50) = D_800F9E70_ovl03;
    arg0[0x67] = 0;
    arg0[3] = 0;
    *(u32*)(arg0 + 0x68) = 0;
    *(u8**)(arg0 + 0x54) = D_800F9E74_ovl03;
    *(u8**)(arg0 + 0x58) = D_800750C0;
    arg0[0x62] = 0;
    arg0[0x61] = 0;
    arg0[0x15] = parent[0x15];
    idx = parent[7];
    parent[7] = (u8)(idx + 1);
    arg0[7] = idx;
    entry = D_800EE9E8_ovl03[(s8)idx];
    dx = ((u16*)D_800EEA1C_ovl03)[(s32)entry * 2];
    dy = ((u16*)D_800EEA1C_ovl03)[(s32)entry * 2 + 1];
    *(u16*)(arg0 + 0xA) = (u16)(*(u16*)(parent + 0xA) + dx);
    *(u16*)(arg0 + 0xE) = (u16)(*(u16*)(parent + 0xE) + dy);
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[0x5C] = 3;
    arg0[0x60] = 3;
    arg0[0x90] = 0;
    *(s16*)(arg0 + 0x7C) = (s16)((s8)idx * 4);
    *(u16*)(arg0 + 0x7E) = 0;
    set_animation_frame(arg0, 0xD, random_byte() % 10);
    arg0[5] = 0;
    arg0[4] = (u8)(arg0[4] + 1);
}
