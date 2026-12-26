/* Ported from asm/us/main/game_8002FCC8.s (func_8002FCC8). */
#include "types.h"

extern u16 D_800E930A;
extern u16 D_800E930C;
extern u16 D_800E930E;
extern u16 D_800E9310;
extern u16 D_800E9312;
extern u16 D_800E9314;
extern u16 D_800E9316;
extern u16 D_800E9318;
extern s32 func_800312A8(u8* arg0, s16 arg1, s32 arg2);
extern s32 func_80031430(u8* arg0, s16 arg1);

void func_8002FCC8(u8* arg0) {
    u8* p;
    s32 t2;
    u16 t1;
    u16 v;

    arg0[0x70] = 0;
    arg0[0x79] = 0;
    p = *(u8**)(arg0 + 0x68);
    if (p == 0) {
        return;
    }
    t2 = (s8)p[0];
    D_800E930E = (u16)t2;
    D_800E9310 = (u16)(s8)p[1];
    D_800E930A = p[2];
    D_800E930C = p[3];
    t1 = *(u16*)(arg0 + 0xA);
    D_800E9312 = t1;
    D_800E9314 = *(u16*)(arg0 + 0xE);
    if (arg0[0x15] == 0) {
        v = (u16)(t1 + t2);
    } else {
        v = (u16)(t1 - t2);
    }
    D_800E9316 = v;
    D_800E9318 = (u16)(D_800E9314 + D_800E9310);

    if (func_80031430(arg0, (s16)(D_800E9316 - D_800E930A - 1)) != 0) {
        arg0[0x70] |= 2;
    }
    if (func_80031430(arg0, (s16)(D_800E9316 + D_800E930A)) != 0) {
        arg0[0x70] |= 1;
    }
    if (func_800312A8(arg0, (s16)(D_800E9314 + D_800E9310 + D_800E930C), 1) != 0) {
        arg0[0x70] |= 8;
    }
    if (func_800312A8(arg0, (s16)(D_800E9314 + D_800E9310 - D_800E930C - 1), 0) != 0) {
        arg0[0x70] |= 4;
    }
}
