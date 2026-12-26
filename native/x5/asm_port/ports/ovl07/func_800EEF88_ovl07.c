/* Ported from asm/us/rockx5/ovl07/ovl07_800EEF88.s (func_800EEF88_ovl07). */
#include "types.h"

extern u8 g_Player[];
extern u8 background_objects[];
extern u8 D_801007DC_ovl07[];
extern void (*D_80100870_ovl07[])(u8*);
extern void func_8004D4F4(s32 n, u8* src, u8* parent);
extern void is_on_screen(u8* obj);
extern void func_8002FB58(u8* obj);
extern void func_800EEE64_ovl07(u8* obj);
extern void func_800F09F0_ovl07(u8* obj);
extern u8 func_800F09A0_ovl07(u8* obj);
extern void func_800F07B4_ovl07(u8* obj);
extern void func_800F01E8_ovl07(u8* obj);
extern void func_800F0ADC_ovl07(u8* obj);
extern void func_800F0C14_ovl07(u8* obj);

void func_800EEF88_ovl07(u8* arg0) {
    u8 hp;
    u8 t;

    hp = arg0[0x5C];
    if ((s8)hp == 0 || (s8)g_Player[0x5C] == 0) {
        g_Player[0x5C] = 0x80;
        arg0[0x5C] = 0x80;
        func_8004D4F4(0xB, D_801007DC_ovl07, arg0);
        arg0[4] = 3;
        return;
    }
    if ((s8)hp < 0) {
        t = (u8)(hp & 0x7F);
        if (t != 0) {
            arg0[0x9A] = 1;
            arg0[0x61] = 0x79;
            arg0[0x85] = 1;
            g_Player[0x5C] = t;
        }
    }
    if (background_objects[0x51] != 0) {
        arg0[0x9B] = 0;
        arg0[4] = 2;
        arg0[5] = 0;
        arg0[6] = 0;
        is_on_screen(arg0);
        return;
    }
    if ((s8)background_objects[4] == 1 && (s8)arg0[0x9B] != 0) {
        *(u16*)(arg0 + 0xA) = (u16)(*(u16*)(arg0 + 0xA) +
            *(u16*)(background_objects + 0xA) -
            *(u16*)(background_objects + 0x16));
        *(u16*)(arg0 + 0xE) = (u16)(*(u16*)(arg0 + 0xE) +
            *(u16*)(background_objects + 0xE) -
            *(u16*)(background_objects + 0x1A));
    }
    D_80100870_ovl07[(s8)arg0[5]](arg0);
    func_8002FB58(arg0);
    func_800EEE64_ovl07(arg0);
    if ((s8)arg0[5] != 0) {
        func_800F09F0_ovl07(arg0);
        arg0[0x83] = arg0[0x82];
        arg0[0x82] = func_800F09A0_ovl07(arg0);
        func_800F07B4_ovl07(arg0);
        if (arg0[0x89] != 0) {
            arg0[0x89] = (u8)(arg0[0x89] - 1);
        }
        func_800F01E8_ovl07(arg0);
    }
    func_800F0ADC_ovl07(arg0);
    func_800F0C14_ovl07(arg0);
    is_on_screen(arg0);
}
