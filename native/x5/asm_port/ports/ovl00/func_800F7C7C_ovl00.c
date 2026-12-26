/* Ported from asm/us/rockx5/ovl00/ovl00_800F7C7C.s (func_800F7C7C_ovl00).
 * Second intro-object initializer: picks palette/position data, configures
 * the variant-specific hooks and marks the object active.
 */
#include "types.h"
#include "addr.h"

extern u32* D_80098118;
extern s32 D_800FB694_ovl00;
extern s32 func_8002B5B4(s32);
extern void is_on_screen(u8* arg0);

void func_800F7C7C_ovl00(u8* arg0) {
    s32 state;
    s32 a;
    s32 b;
    s32 idx;
    s32* base;

    idx = func_8002B5B4(0x8A);
    *(s16*)(arg0 + 0x40) = (s16)(D_80098118[idx] >> 7);
    a = func_8002B5B4(0x8A);
    b = func_8002B5B4(0x8A);
    *(s16*)(arg0 + 0x42) =
        (s16)(((a * 4 + 0x18) % 16) | (((b + 6) / 4 + 0x1E0) << 6));
    idx = func_8002B5B4(0x8A);
    base = D_1F800020.s32s;
    *(s32*)(arg0 + 0x3C) = (s32)base + base[idx];
    arg0[0x16] = 0x30;
    arg0[0x14] = 1;
    arg0[3] = 1;
    arg0[0x15] = 0;
    state = (s8)arg0[2];
    if (state == 0) {
        arg0[0x47] = 0;
        D_800FB694_ovl00 = -1;
    } else if (state == 1 || state == 2 || state == 3) {
        arg0[0x47] = (u8)state;
    }
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0x1800;
    arg0[5] = 0;
    arg0[4] = (u8)(arg0[4] + 1);
    is_on_screen(arg0);
}
