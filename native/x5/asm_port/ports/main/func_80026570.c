/* Ported from asm/us/main/game_80026570.s (func_80026570). */
#include "types.h"

extern s32 D_80093DD0[];
extern u16 D_800D50DE;
extern u16 D_8009A42E;
extern u16 D_80093E68;
extern u8 D_800D50DC;
extern u8 D_8009A42C;
extern u8 D_80093E66;

u16 func_80026570(u16 c) {
    u16 fade;
    u16 x;
    u16 y;
    u32 r;
    u32 g;
    u32 b;

    if ((D_80093DD0[0] & 0xC000) == 0) {
        return c;
    }
    fade = D_800D50DE;
    x = D_8009A42E;
    y = D_80093E68;
    if ((fade | x | y) == 0) {
        return c;
    }
    if (fade != (x >> 5) || fade != (y >> 10)) {
        return c;
    }
    r = c & 0x1F;
    if (D_800D50DC != 0) {
        r = (r < fade) ? 0 : (r - fade);
    } else {
        r += fade;
        if (r >= 0x20) {
            r = 0x1F;
        }
    }
    g = c & 0x3E0;
    if (D_8009A42C != 0) {
        g = (g < x) ? 0 : (g - x);
    } else {
        g += x;
        if (g >= 0x3E1) {
            g = 0x3E0;
        }
    }
    b = c & 0x7C00;
    if (D_80093E66 != 0) {
        b = (b < y) ? 0 : (b - y);
    } else {
        b += y;
        if (b >= 0x7C01) {
            b = 0x7C00;
        }
    }
    return (u16)((r | g | b) | (c & 0x8000));
}
