/* Ported from asm/us/rockx5/ovl08/ovl08_800F1934.s (func_800F1934_ovl08). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u8 g_armor_id;
extern u32* D_80098118;
extern u8 D_800F3E48_ovl08[];
extern u8 D_800F3E5C_ovl08[];
extern u8 D_800F3E60_ovl08[];
extern u8 D_800F3E64_ovl08[];
extern u8 D_80075020[];

extern u8 func_8002B5B4(u8 arg0);
extern void set_animation(u8* obj, s32 idx);
extern void func_800F2064_ovl08(u8* obj);
extern void func_800F20CC_ovl08(u8* parent, s16 x, s16 y, u8 arg3);
extern void func_800F2194_ovl08(u8* obj);
extern s32 random_byte(void);

void func_800F1934_ovl08(u8* arg0) {
    s32 r;
    s32 s0;
    s32 x;
    s32 xadj;
    s32 r2;
    s32 y;
    s32* base;
    u16 new_y;

    arg0[0] = 0x41;
    arg0[0x15] = 0;
    *(u16*)(arg0 + 0x40) =
        (u16)(D_80098118[func_8002B5B4(0x8F)] >> 7);

    base = D_1F800020.s32s;
    *(s32*)(arg0 + 0x3C) = (s32)base + base[func_8002B5B4(0x8F)];

    r = func_8002B5B4(0x8F);
    s0 = r * 4;
    x = s0 + 0x18;
    xadj = x;
    r2 = func_8002B5B4(0x8F);
    if (x < 0) {
        xadj = s0 + 0x27;
    }
    y = r2 + 6;
    if (y < 0) {
        y = r2 + 9;
    }
    *(u16*)(arg0 + 0x42) =
        (u16)((x - ((xadj >> 4) * 0x10)) | (((y >> 2) + 0x1E0) << 6));

    *(u8**)(arg0 + 0x30) = D_800F3E48_ovl08;
    arg0[0x75] = 1;
    arg0[0x76] = 0;
    arg0[0x67] = 0;
    arg0[0x60] = 0x10;
    arg0[0x16] = 0x20;
    *(u8**)(arg0 + 0x50) = D_800F3E5C_ovl08;
    *(u8**)(arg0 + 0x54) = D_800F3E60_ovl08;
    arg0[0x47] = 0;
    arg0[0x5C] = 0;
    arg0[0x61] = 0;
    arg0[0x15] = 0;
    arg0[0x65] = 0;
    *(u8**)(arg0 + 0x68) = D_800F3E64_ovl08;
    *(u8**)(arg0 + 0x58) = D_80075020;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[0x14] = g_Player[0x14];
    set_animation(arg0, 0);
    func_800F2064_ovl08(arg0);
    arg0[0xA2] = 1;
    new_y = (u16)(*(u16*)(arg0 + 0xE) - 8);
    *(u16*)(arg0 + 0xE) = new_y;
    func_800F20CC_ovl08(arg0, *(s16*)(arg0 + 0xA), (s16)new_y, 0);
    *(u16*)(arg0 + 0x7E) = *(u16*)(arg0 + 0xE);
    if ((arg0[2] & 0xF) == 0) {
        *(u16*)(arg0 + 0x80) = 0x50;
    } else {
        *(u16*)(arg0 + 0x80) = 0x70;
    }
    *(u16*)(arg0 + 0x82) = (u16)((random_byte() % 100) + 1);
    if (g_Player[2] != 0 || g_armor_id != 3) {
        func_800F2194_ovl08(arg0);
    }
    arg0[4] = 1;
    arg0[5] = 0;
    arg0[6] = 0;
}
