/* Ported from asm/us/rockx5/ovl18/ovl18_800EEC00.s (func_800EEC00_ovl18). */
#include "types.h"

extern u8 background_objects[];
extern u16 D_800D50DE;
extern u16 D_8009A42E;
extern u16 D_80093E68;
extern u8 D_800D50DC;
extern u8 D_8009A42C;
extern u8 D_80093E66;
extern s32 D_800E92F8;
extern s32 D_80093DD0[];
extern void func_8002C1C8(void);

void func_800EEC00_ovl18(u8* arg0) {
    u16 t;

    t = (u16)(*(u16*)(arg0 + 0x16) + 1);
    *(u16*)(arg0 + 0x16) = t;
    if ((s16)t % 3 == 0) {
        D_800D50DE = (u16)(D_800D50DE + 1);
        D_8009A42E = (u16)(D_8009A42E + 0x20);
        D_80093E68 = (u16)(D_80093E68 + 0x400);
        if ((u16)D_800D50DE >= 0x1F) {
            *(u16*)(arg0 + 0x18) = 0;
            arg0[6] = (u8)(arg0[6] + 1);
            background_objects[0x58] = 2;
            *(s16*)(background_objects + 0x96) = -0x150;
            *(s16*)(background_objects + 0x94) = -0x7EE;
            *(s16*)(background_objects + 0xEA) = 0x590;
            *(s16*)(background_objects + 0xE8) = 0xA90;
            background_objects[0xAC] = 1;
            background_objects[0xA0] = 1;
            background_objects[0xF4] = 1;
            D_800D50DC = 1;
            D_800E92F8 = 1;
            D_8009A42C = 1;
            D_80093E66 = 1;
            func_8002C1C8();
            D_800D50DE = 0x1F;
            D_80093E68 = 0x7C00;
            D_8009A42E = 0x3E0;
            D_80093DD0[2] |= 0x60000;
            *(u16*)(arg0 + 0x16) = 0;
        }
    }
}
