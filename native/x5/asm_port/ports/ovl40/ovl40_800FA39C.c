/* Ported from asm/us/rockx5/ovl40/ovl40_800FA39C.s (func_800FA39C_ovl40). */
#include "types.h"
#include "mmx5/globals.h"

extern u8 D_80091C44;
extern s32 D_800FA688_ovl40;
extern void open_message_box(s32, s32, s32);

void func_800FA39C_ovl40(u8* arg0) {
    u8* bg;
    s32 delta;

    if (D_80091C44 != 0) {
        return;
    }
    bg = background_objects.u;
    *(u16*)(arg0 + 4) = *(u16*)(arg0 + 4) - 1;
    *(u16*)(bg + 0x5E) = 0x200;
    delta = D_800FA688_ovl40 + (s32)0xFFFE23D8;
    D_800FA688_ovl40 = delta;
    if (*(u16*)(arg0 + 4) & 1) {
        *(s32*)(bg + 0x5C) = *(s32*)(bg + 0x5C) - delta;
    } else {
        *(s32*)(bg + 0x5C) = *(s32*)(bg + 0x5C) + delta;
    }
    bg[0xA0] = 1;
    if (*(s16*)(arg0 + 4) == 0) {
        *(u16*)(bg + 0x5E) = 0x200;
        open_message_box(2, 0xFF, 0);
        arg0[1] = (u8)(arg0[1] + 1);
    }
}
