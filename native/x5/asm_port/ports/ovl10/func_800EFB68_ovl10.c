/* Ported from asm/us/rockx5/ovl10/ovl10_800EFB68.s (func_800EFB68_ovl10). */
#include "types.h"

extern u8 g_Player[];
extern u8 D_80074EE0[];
extern u8 D_800FB2F8_ovl10[];
extern u8 D_800FB364_ovl10[];
extern u8 D_800FB370_ovl10[];
extern void set_animation(u8* obj, s32 idx);

void func_800EFB68_ovl10(u8* arg0) {
    u8* handler;

    *(u8**)(arg0 + 0x30) = D_800FB2F8_ovl10;
    arg0[4] = 1;
    *(u8**)(arg0 + 0x58) = D_80074EE0;
    arg0[5] = 2;
    arg0[0x61] = 0;
    arg0[0x14] = 0;
    arg0[6] = 0;
    *(s32*)(arg0 + 0x68) = 0;
    arg0[3] = 0;
    arg0[0x16] = 6;
    arg0[0x15] = 0;
    *(s32*)(arg0 + 0x54) = 0;
    *(s32*)(arg0 + 0x50) = 0;
    *(u16*)(arg0 + 0x7C) = 0;
    *(u16*)(arg0 + 0x7E) = 0;
    arg0[0x5C] = 8;
    arg0[0x60] = 6;
    arg0[0x67] = 0;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    if (*(s16*)(g_Player + 0xA) < *(s16*)(arg0 + 0xA)) {
        arg0[0x15] = 0;
    } else {
        arg0[0x15] = 0x40;
    }
    if ((s8)arg0[2] != 0) {
        set_animation(arg0, 3);
        handler = D_800FB364_ovl10;
    } else {
        set_animation(arg0, 0);
        handler = D_800FB370_ovl10;
    }
    *(u8**)(arg0 + 0x68) = handler;
}
