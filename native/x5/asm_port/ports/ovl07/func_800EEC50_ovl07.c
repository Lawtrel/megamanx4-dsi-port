/* Ported from asm/us/rockx5/ovl07/ovl07_800EEC50.s (func_800EEC50_ovl07). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u8 background_objects[];
extern u8 D_80100744_ovl07[];
extern u8 D_801007EC_ovl07[];
extern u8 D_801007E8_ovl07[];
extern u32* D_80098118;
extern u8 func_8002B5B4(u8 arg0);
extern void func_8002FCC8(u8* arg0);
extern void set_animation(u8* obj, s32 idx);
extern void func_800F0B24_ovl07(u8* arg0, u8 arg1);
extern u8* alloc_class3_slot(void);

void func_800EEC50_ovl07(u8* arg0) {
    s32 idx;
    s32 i4;
    s32 off;
    s32 a1;
    s32 v1;
    s32 pos;
    s32* base;
    u8 hp;
    u8* p;

    arg0[4] = 1;
    arg0[5] = 0;
    arg0[6] = 0;
    arg0[3] = 1;
    arg0[0] = (u8)(arg0[0] | 0x40);
    *(s32*)(arg0 + 8) = *(s32*)(g_Player + 8);
    *(s32*)(arg0 + 0xC) = *(s32*)(g_Player + 0xC);
    arg0[0x15] = 0x40;
    *(u8**)(arg0 + 0x30) = D_80100744_ovl07;
    idx = func_8002B5B4(0x82);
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
    pos = (off - ((a1 >> 4) << 4)) | (((v1 >> 2) + 0x1E0) << 6);
    *(s16*)(arg0 + 0x42) = (s16)pos;
    if ((s8)g_Player[2] != 0) {
        *(s16*)(arg0 + 0x42) = (s16)(pos + 2);
    }
    *(u8**)(arg0 + 0x54) = D_801007EC_ovl07;
    arg0[0x60] = 0;
    arg0[0x61] = 0;
    arg0[0x67] = 0;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[0x16] = 4;
    *(s32*)(arg0 + 0x50) = 0;
    *(u8**)(arg0 + 0x68) = D_801007E8_ovl07;
    *(s32*)(arg0 + 0x58) = 0;
    hp = g_Player[0x5C];
    arg0[0x5C] = hp;
    func_8002FCC8(arg0);
    arg0[0x7E] = 0;
    arg0[0x83] = 0;
    arg0[0x82] = 0;
    arg0[0x7C] = 1;
    arg0[0x7D] = 0;
    arg0[0x81] = 0;
    arg0[0x80] = 0;
    g_Player[0xD5] = 1;
    arg0[0x9B] = 1;
    *(u16*)(arg0 + 0x8E) = 0;
    set_animation(arg0, 0);
    g_Player[0xD8] = 0x41;
    g_Player[6] = 0;
    arg0[0x89] = 0;
    arg0[0x98] = 0;
    arg0[0x9A] = 0;
    *(u16*)(arg0 + 0x9C) = 0;
    *(u16*)(background_objects + (s8)arg0[0x14] * 0x54 + 0x30) = 0x200;
    func_800F0B24_ovl07(arg0, 0);
    p = alloc_class3_slot();
    if (p != 0) {
        p[0] = 1;
        p[1] = 0x1B;
        *(u8**)(arg0 + 0xA0) = p;
    }
    background_objects[0x44] = 1;
    background_objects[0x98] = 1;
    background_objects[0xEC] = 1;
}
