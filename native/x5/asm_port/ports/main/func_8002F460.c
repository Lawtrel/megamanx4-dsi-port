/* Ported from asm/us/main/game_8002F460.s (func_8002F460).
 * Probes the four corners of an object's hitbox against the active solid
 * boxes and the stage collision map, setting the direction bits at +0x70.
 */
#include "types.h"

extern u16 D_800E930A;
extern u16 D_800E930C;
extern u16 D_800E9316;
extern u16 D_800E9318;
extern s16 D_800E931E;
extern s16 D_800E9328[];
extern void func_80030D88(u8* arg0);
extern s32 func_80030AE4(u8* arg0, s16 x, s16 y);

static s32 func_8002F460_hit(u8 code) {
    switch (code) {
    case 0x3:
    case 0x4:
    case 0x5:
    case 0x6:
    case 0xA:
    case 0xB:
    case 0x10:
    case 0x38:
    case 0x39:
    case 0x3A:
    case 0x3C:
    case 0x3E:
    case 0x3F:
        return 1;
    }
    return 0;
}

static s32 func_8002F460_check(u8* arg0, s16 x, s16 y) {
    s32 i;
    s16* e;

    if (D_800E931E > 0) {
        e = D_800E9328;
        for (i = 0; i < D_800E931E; i++, e += 4) {
            if (x < e[0] || e[2] < x || y < e[4] || e[6] < y) {
                continue;
            }
            return 0x38;
        }
    }
    return func_80030AE4(arg0, x, y);
}

void func_8002F460(u8* arg0) {
    s16 x;
    s16 y;
    u8 v;

    if (arg0[0x70] != 0 || *(u8**)(arg0 + 0x68) == 0) {
        return;
    }
    func_80030D88(arg0);

    x = (s16)(D_800E9316 - D_800E930A);
    y = (s16)(D_800E9318 - D_800E930C);
    v = (u8)func_8002F460_check(arg0, x, y);
    if (func_8002F460_hit(v)) {
        arg0[0x70] |= 0x06;
    }

    x = (s16)(D_800E9316 - D_800E930A);
    y = (s16)(D_800E9318 + D_800E930C - 1);
    v = (u8)func_8002F460_check(arg0, x, y);
    if (func_8002F460_hit(v)) {
        arg0[0x70] |= 0x0A;
    }

    x = (s16)(D_800E9316 + D_800E930A - 1);
    y = (s16)(D_800E9318 - D_800E930C);
    v = (u8)func_8002F460_check(arg0, x, y);
    if (func_8002F460_hit(v)) {
        arg0[0x70] |= 0x05;
    }

    x = (s16)(D_800E9316 + D_800E930A - 1);
    y = (s16)(D_800E9318 + D_800E930C - 1);
    v = (u8)func_8002F460_check(arg0, x, y);
    if (func_8002F460_hit(v)) {
        arg0[0x70] |= 0x09;
    }
}
