/* Ported from asm/us/rockx5/ovl06/ovl06_800EEA20.s (func_800EEA20_ovl06). */
#include "types.h"
#include "addr.h"

extern u8 D_800FE18C_ovl06[];
extern u8 D_800FDE88_ovl06[];
extern u32* D_80098118;
extern u8 func_8002B5B4(u8 arg0);

void func_800EEA20_ovl06(u8* arg0) {
    s32 idx;
    s32 i4;
    s32 off;
    s32 a1;
    s32 v1;
    s32* base;

    arg0[3] = 1;
    arg0[4] = 1;
    arg0[5] = 0;
    arg0[6] = 0;
    arg0[0x14] = 0;
    arg0[0] = (u8)(arg0[0] | 0x40);
    if ((s8)arg0[2] != 0) {
        arg0[0x15] = 0;
    } else {
        arg0[0x15] = 0x40;
    }
    arg0[2] = 0;
    *(u8**)(arg0 + 0x30) = D_800FE18C_ovl06;
    idx = func_8002B5B4(0x81) & 0xFF;
    i4 = idx * 4;
    base = D_1F800020.s32s;
    *(s32*)(arg0 + 0x3C) = (s32)base + base[idx];
    *(s16*)(arg0 + 0x40) = (s16)(D_80098118[idx] >> 7);
    off = i4 + 0x18;
    a1 = off;
    if (off < 0) {
        a1 = i4 + 0x27;
    }
    v1 = idx + 6;
    if (v1 < 0) {
        v1 = idx + 9;
    }
    *(s16*)(arg0 + 0x42) =
        (s16)((off - (a1 & 0x7F0)) | (((v1 >> 2) + 0x1E0) << 6));
    arg0[0x16] = 3;
    *(u8**)(arg0 + 0x68) = D_800FDE88_ovl06;
    arg0[0x7C] = 1;
    arg0[0x5C] = 0x20;
    arg0[0x60] = 0;
    arg0[0x61] = 0;
    arg0[0x67] = 0;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    *(s32*)(arg0 + 0x54) = 0;
    *(s32*)(arg0 + 0x50) = 0;
    *(s32*)(arg0 + 0x58) = 0;
    arg0[0x7D] = 0;
    arg0[0x7E] = 0;
    arg0[0x83] = 0;
    arg0[0x82] = 0;
    arg0[0x86] = 0;
    arg0[0x81] = 0;
    arg0[0x80] = 0;
    arg0[0x7F] = 0;
    arg0[0x8E] = 0;
    arg0[0x8D] = 0;
    arg0[0x93] = 0;
    arg0[0x97] = 0;
    *(u16*)(arg0 + 0xA6) = 0;
    arg0[0x8C] = 0;
    arg0[0x87] = 0;
}
