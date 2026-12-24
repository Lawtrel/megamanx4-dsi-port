/* Ported from asm/us/rockx5/ovl25/ovl25_800F01CC.s (func_800F01CC_ovl25).
 * Scrolls the background until it reaches the 0x1A00 limit, then sets the
 * object timer and advances its state step.
 */
#include "types.h"

extern u8 background_objects[];
extern s16 D_800F0CE4_ovl25;

void func_800F01CC_ovl25(u8* arg0) {
    background_objects[0xA0] = 1;
    *(s32*)(background_objects + 0x5C) +=
        (s32)((u32)(s32)D_800F0CE4_ovl25 << 15);
    if (*(s16*)(background_objects + 0x5E) >= 0x1A00) {
        *(s16*)(background_objects + 0x5E) = 0x1A00;
        *(u16*)(arg0 + 4) = 0x4650;
        arg0[1] = (u8)(arg0[1] + 1);
    }
}
