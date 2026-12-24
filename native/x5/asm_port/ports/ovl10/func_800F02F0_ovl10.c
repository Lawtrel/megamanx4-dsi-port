/* Ported from asm/us/rockx5/ovl10/ovl10_800F02F0.s (func_800F02F0_ovl10).
 * Initializes the entity animation/script pointers and starts animation 6.
 */
#include "types.h"

extern u8 D_80074DA0[];
extern u8 D_800FB488_ovl10[];
extern u8 D_800FB48C_ovl10[];
extern void set_animation(u8* arg0, s32 anim);

void func_800F02F0_ovl10(u8* arg0) {
    arg0[0x16] = 5;
    *(u8**)(arg0 + 0x68) = D_800FB488_ovl10;
    *(u8**)(arg0 + 0x58) = D_80074DA0;
    arg0[0x60] = 3;
    *(u8**)(arg0 + 0x54) = D_800FB48C_ovl10;
    *(u8**)(arg0 + 0x50) = D_800FB48C_ovl10;
    arg0[3] = 1;
    arg0[0x5C] = 1;
    *(s32*)(arg0 + 0x24) = 0;
    arg0[4] = (u8)(arg0[4] + 1);
    *(s32*)(arg0 + 0x20) *= 4;
    set_animation(arg0, 6);
}
