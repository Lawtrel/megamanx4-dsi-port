/* Ported from asm/us/rockx5/ovl00/ovl00_800F56D8.s (func_800F56D8_ovl00).
 * Spawns the intro object: picks random palette/position data, selects its
 * animation tables based on the object variant, and clears its motion state.
 */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u32* D_80098118;
extern s32 func_8002B5B4(s32);
extern u8 D_80075020[];
extern u8 D_800FB25C_ovl00[];
extern u8 D_800FB260_ovl00[];
extern u8 D_800FB264_ovl00[];
extern u8 D_800FB268_ovl00[];

void func_800F56D8_ovl00(u8* arg0) {
    s32 state;
    s32 a;
    s32 b;

    arg0[5] = 2;
    arg0[0] = 0x41;
    arg0[6] = 0;
    arg0[4] = (u8)(arg0[4] + 1);
    arg0[0x14] = g_Player[0x14];
    {
        s32 idx = func_8002B5B4(0x83);
        *(s16*)(arg0 + 0x40) = (s16)(D_80098118[idx] >> 7);
    }
    {
        s32 idx = func_8002B5B4(0x83);
        s32* base = D_1F800020.s32s;
        *(s32*)(arg0 + 0x3C) = (s32)base + base[idx];
    }
    a = func_8002B5B4(0x83);
    b = func_8002B5B4(0x83);
    *(s16*)(arg0 + 0x42) =
        (s16)(((a * 4 + 0x18) % 16) | (((b + 6) / 4 + 0x1E0) << 6));
    arg0[0x16] = 7;
    state = (s8)arg0[2];
    if (state == 1) {
        *(u8**)(arg0 + 0x68) = D_800FB25C_ovl00;
        *(u8**)(arg0 + 0x54) = D_800FB264_ovl00;
        arg0[0x47] = 0;
        arg0[0x60] = 0xA;
        arg0[0x75] = 1;
    } else if (state < 2) {
        if (state == 0) {
            *(s16*)(arg0 + 0xA) = 0xD20;
            *(u8**)(arg0 + 0x68) = D_800FB260_ovl00;
            *(u8**)(arg0 + 0x54) = D_800FB268_ovl00;
            arg0[0x47] = 1;
            arg0[0x60] = 0x14;
            arg0[0x75] = 1;
        } else {
            arg0[0x75] = 1;
        }
    } else if (state == 2) {
        *(u8**)(arg0 + 0x68) = D_800FB25C_ovl00;
        *(u8**)(arg0 + 0x54) = D_800FB264_ovl00;
        arg0[0x47] = 0;
        arg0[0x60] = 0xA;
        arg0[0x75] = 1;
    } else {
        arg0[0x75] = 1;
    }
    *(s32*)(arg0 + 0x80) = 0;
    arg0[0x61] = 0;
    arg0[0x15] = 0;
    arg0[0x65] = 0;
    *(u8**)(arg0 + 0x58) = D_80075020;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
}
