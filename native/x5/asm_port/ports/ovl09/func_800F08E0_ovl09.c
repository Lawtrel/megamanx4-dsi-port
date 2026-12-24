/* Ported from asm/us/rockx5/ovl09/ovl09_800F08E0.s (func_800F08E0_ovl09). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u32* D_80098118;
extern u8 D_80074EE0[];
extern u8 D_80075700[];
extern u8 D_800FA9B8_ovl09[];
extern u8 D_800FAAB4_ovl09[];
extern u8 D_800D50DC;
extern u8 D_8009A42C;
extern u8 D_80093E66;

extern u8 func_8002B5B4(u8 arg0);
extern void set_animation(u8* obj, s32 idx);
extern void func_8002C218(void);

void func_800F08E0_ovl09(u8* arg0) {
    s32 r;
    s32 s0;
    s32 x;
    s32 xadj;
    s32 y;
    s32 r2;
    s32* base;

    arg0[0] = 0x41;
    *(u16*)(arg0 + 0x40) =
        (u16)(D_80098118[func_8002B5B4((u8)arg0[1])] >> 7);

    r = func_8002B5B4((u8)arg0[1]);
    s0 = r * 4;
    x = s0 + 0x18;
    xadj = x;
    r2 = func_8002B5B4((u8)arg0[1]);
    if (x < 0) {
        xadj = s0 + 0x27;
    }
    y = r2 + 6;
    if (y < 0) {
        y = r2 + 9;
    }
    *(u16*)(arg0 + 0x42) =
        (u16)((x - ((xadj >> 4) * 0x10)) | (((y >> 2) + 0x1E0) << 6));

    base = D_1F800020.s32s;
    arg0[0x5C] = 0x10;
    *(u8**)(arg0 + 0x58) = D_80074EE0;
    arg0[0x60] = 0;
    arg0[0x61] = 0;
    *(s32*)(arg0 + 0x3C) =
        (s32)base + base[func_8002B5B4((u8)arg0[1])];
    *(u8**)(arg0 + 0x54) = D_800FA9B8_ovl09;
    *(u8**)(arg0 + 0x58) = D_80075700;
    *(u8**)(arg0 + 0x30) = D_800FAAB4_ovl09;
    arg0[0x67] = 0;
    arg0[0x16] = 6;
    arg0[0x75] = 1;
    arg0[0x76] = 0;
    *(s32*)(arg0 + 0x50) = 0;
    arg0[0x14] = g_Player[0x14];
    set_animation(arg0, 0);
    *(s32*)(arg0 + 0x68) = 0;
    if ((s8)arg0[2] == 0) {
        arg0[0x15] = 0x40;
    } else {
        arg0[0x15] = 0;
    }
    arg0[5] = 2;
    arg0[0x67] = 1;
    arg0[4] = 1;
    arg0[6] = 0;
    *(u16*)(arg0 + 0x7E) = 0;
    D_800D50DC = 0;
    D_8009A42C = 0;
    D_80093E66 = 0;
    func_8002C218();
}
