/* Ported from asm/us/rockx5/ovl11/ovl11_800F1EA4.s (func_800F1EA4_ovl11). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u8 D_800F9AB4_ovl11[];
extern u8 D_800F9968_ovl11[];
extern u8 D_800F9960_ovl11[];
extern u8 D_800F9964_ovl11[];
extern u8 D_800750C0[];

extern u8 func_8002B5B4(u8 arg0);
extern void set_animation(u8* obj, s32 idx);

void func_800F1EA4_ovl11(u8* arg0) {
    u8* scr;
    u8 idx;
    u8 v85;
    s32 r1;
    s32 r2;
    s32 s0;
    s32 x;
    s32 xadj;
    s32 y;

    scr = D_1F80004C.bytes;
    if ((s8)arg0[2] < 6) {
        scr[0x86] = 0;
        scr[0x85] = (u8)((s8)arg0[2] >> 1);
        idx = (u8)arg0[2] & 1;
        arg0[2] = idx;
        v85 = scr[0x85];
        if (v85 != 0) {
            if (v85 != 2 || idx != 0) {
                r1 = func_8002B5B4((u8)arg0[1]);
                r2 = func_8002B5B4((u8)arg0[1]);
                s0 = r1 * 4;
                x = s0 + 0x1A;
                xadj = x;
                if (x < 0) {
                    xadj = s0 + 0x29;
                }
                y = r2 + 6;
                if (y < 0) {
                    y = r2 + 9;
                }
                *(u16*)(arg0 + 0x42) =
                    (u16)((x - ((xadj >> 4) * 0x10)) |
                          (((y >> 2) + 0x1E0) << 6));
            }
        }
    } else {
        scr[0x86] = 1;
        if ((s8)arg0[2] != 9) {
            arg0[0x7A] = 1;
        }
        scr[0x85] = arg0[2];
    }

    *(u8**)(arg0 + 0x30) = D_800F9AB4_ovl11;
    *(u8**)(arg0 + 0x50) = D_800F9968_ovl11;
    *(u8**)(arg0 + 0x58) = D_800750C0;
    *(u8**)(arg0 + 0x68) = D_800F9960_ovl11;
    arg0[0x16] = 6;
    arg0[0x5C] = 6;
    *(u8**)(arg0 + 0x54) = D_800F9964_ovl11;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[0x67] = 0;
    arg0[0x15] = 0;
    arg0[0x61] = 0;
    arg0[0x60] = 3;
    *(u32*)(arg0 + 0x1C) = *(u32*)(arg0 + 0xC);
    arg0[0x14] = g_Player[0x14];
    *(u32*)(arg0 + 0x18) = *(u32*)(arg0 + 0x8);
    set_animation(arg0, 1);
    arg0[4] = 1;
    if (scr[0x85] != 2) {
        arg0[5] = 2;
    } else {
        arg0[5] = 7;
    }
    if (scr[0x86] != 0) {
        if (*(s32*)(g_Player + 0x8) < *(s32*)(arg0 + 0x8)) {
            arg0[0x15] = 0;
        } else {
            arg0[0x15] = 0x40;
        }
        if ((s8)arg0[2] != 9) {
            arg0[4] = 3;
            arg0[5] = 0;
        } else {
            arg0[4] = 1;
            arg0[5] = 2;
        }
    }
    arg0[6] = 0;
    scr[0x81] = 0;
    scr[0x83] = 0;
}
