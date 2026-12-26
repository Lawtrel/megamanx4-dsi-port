/* Ported from asm/us/rockx5/ovl09/ovl09_800EF44C.s (func_800EF44C_ovl09). */
#include "types.h"

extern u8 g_Player[];
extern u8 D_800FA764_ovl09[];
extern s32 func_8002E024(u8* arg0, u8* arg1);
extern void set_animation(u8* obj, s32 idx);
extern void set_velocity_from_angle(u8* obj, s32 angle);

void func_800EF44C_ovl09(u8* arg0) {
    u16 timer;
    s32 angle;
    s32 vx;
    s32 vy;

    timer = (u16)(*(u16*)(arg0 + 0x7C) - 1);
    *(u16*)(arg0 + 0x7C) = timer;
    if ((s16)timer != -1) {
        return;
    }
    angle = func_8002E024(arg0, g_Player);
    set_animation(arg0, D_800FA764_ovl09[((u32)angle >> 2) & 0xFF]);
    angle = func_8002E024(arg0, g_Player);
    set_velocity_from_angle(arg0, angle);
    arg0[6] = 2;
    vx = *(s32*)(arg0 + 0x20) * 4;
    vy = *(s32*)(arg0 + 0x24) * 4;
    *(s32*)(arg0 + 0x20) = vx;
    *(s32*)(arg0 + 0x24) = vy;
    if (vx > 0) {
        arg0[0x15] = 0x40;
    } else {
        arg0[0x15] = 0;
    }
}
