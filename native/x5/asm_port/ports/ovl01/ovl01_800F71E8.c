/* Ported from asm/us/rockx5/ovl01/ovl01_800F71E8.s (func_800F71E8_ovl01).
 * Tests a bit in the per-character event/flag bitmap at
 * g_playthrough_state + 0xCD + arg0 * 0x20 + arg1 / 8.
 */
#include "types.h"

extern u8 g_playthrough_state[];

s32 func_800F71E8_ovl01(s32 arg0, s32 arg1) {
    s32 adjusted;
    s32 bit;
    u8 flags;

    adjusted = arg1;
    if (arg1 < 0) {
        adjusted = arg1 + 7;
    }
    bit = arg1 - ((adjusted >> 3) << 3);
    flags = g_playthrough_state[(arg0 << 5) + (arg1 >> 3) + 0xCD];
    return ((flags & (u8)(1 << bit)) != 0) ? 1 : 0;
}
