/* Ported from asm/us/rockx5/ovl34/ovl34_800FD8F8.s (func_800FD8F8_ovl34).
 * ovl34 twin of func_800FD530_ovl07: updates the collision box globals from
 * the object's hitbox table, checks floor/ceiling collision and records the
 * landing result.
 */
#include "types.h"

extern s16 D_80100166_ovl34;
extern s16 D_80100168_ovl34;
extern s16 D_8010016A_ovl34;
extern s16 D_8010016C_ovl34;
extern s16 D_8010016E_ovl34;
extern s16 D_80100170_ovl34;
extern u8 D_80100164_ovl34;
extern s32 func_800FDA74_ovl34(u8* o, u8 id);
extern s32 func_800FDB50_ovl34(u8* o, u8 idx, u8 mode);

s32 func_800FD8F8_ovl34(u8* arg0, s32 arg1) {
    u8* t0;
    u8* a1;
    u16 a2;
    u16 a0v;
    u8 id;
    s32 res;

    t0 = *(u8**)(arg0 + 0x7C);
    if (t0[0x8E] == 2) {
        return 0;
    }
    a1 = *(u8**)(arg0 + 0x68);
    a2 = *(u16*)(arg0 + 0xA);
    D_8010016E_ovl34 = (s16)a2;
    D_80100166_ovl34 = (s16)(a2 + (s8)a1[0] - a1[2]);
    D_80100168_ovl34 = (s16)(a1[2] + (a2 + (s8)a1[0]));
    a0v = *(u16*)(arg0 + 0xE);
    D_8010016A_ovl34 = (s16)(a0v + (s8)a1[1] - a1[3]);
    D_80100170_ovl34 = (s16)a0v;
    D_8010016C_ovl34 = (s16)(a1[3] + (a0v + (s8)a1[1]));
    id = t0[0x93];
    D_80100164_ovl34 = id;
    if (id == 0xFF) {
        return 0;
    }
    id &= 0xF;
    D_80100164_ovl34 = id;
    if (func_800FDA74_ovl34(arg0, id) == 0) {
        return 0;
    }
    res = func_800FDB50_ovl34(arg0, D_80100164_ovl34, (u8)arg1);
    if (res == 0) {
        arg0[0x8C] = 0;
    } else if (res == 2 || res == 3) {
        arg0[0x8C] = 1;
    }
    return 1;
}
