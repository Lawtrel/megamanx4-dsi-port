/* Ported from asm/us/main/game_80054610.s (func_80054610). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u32* D_80098118;
extern u8 D_8007C338[];
extern u8 D_8007C334[];
extern s8 D_800D1C26;
extern u8 func_8002B5B4(u8);
extern void set_animation(u8*, s32);

void func_80054610(u8* arg0) {
    s32 r;
    s32 i4;
    s32* base;
    u8 t;

    arg0[0] = 0x49;
    arg0[0x16] = 6;
    *(s16*)(arg0 + 0x40) =
        (s16)(D_80098118[func_8002B5B4(0x86)] >> 7);
    base = D_1F800020.s32s;
    r = func_8002B5B4(0x86);
    *(s32*)(arg0 + 0x3C) =
        (s32)base + *(s32*)((u8*)base + r * 4);
    r = func_8002B5B4(0x86);
    i4 = r * 4;
    {
        s32 r2 = func_8002B5B4(0x86);
        s32 x = i4 + 0x18;
        s32 xadj = x;
        s32 y = r2 + 6;

        if (x < 0) {
            xadj = i4 + 0x27;
        }
        if (y < 0) {
            y = r2 + 9;
        }
        *(s16*)(arg0 + 0x42) =
            (s16)((x - ((xadj >> 4) << 4)) | (((y >> 2) + 0x1E0) << 6));
    }
    *(u8**)(arg0 + 0x30) = D_8007C338;
    arg0[0x75] = 1;
    arg0[4] = 1;
    t = arg0[2];
    arg0[0x15] = 0;
    arg0[0x67] = 0;
    *(u8**)(arg0 + 0x68) = D_8007C334;
    arg0[5] = 0;
    arg0[0x14] = g_Player[0x14];
    *(s32*)(arg0 + 0x7C) = t & 0x10;
    arg0[2] = t & 0xF;
    set_animation(arg0, 0);
    if ((s8)arg0[2] == 1) {
        D_800D1C26 = 0;
    }
}
