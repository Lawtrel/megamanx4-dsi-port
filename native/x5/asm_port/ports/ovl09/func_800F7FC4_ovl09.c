/* Ported from asm/us/rockx5/ovl09/ovl09_800F7FC4.s (func_800F7FC4_ovl09). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u8 D_80074EE0[];
extern u8 D_800750C0[];
extern u8 D_800758E0[];
extern u8 D_800FB44C_ovl09[];
extern u8 D_800FB2D4_ovl09[];
extern u8 D_800FB2D8_ovl09[];
extern void (*D_800FB548_ovl09[])(u8* arg0);
extern void animate_object(u8* obj);
extern void func_8004FD24(u8* obj);
extern void func_8004D4F4(u8 n, u8* src, u8* parent);
extern s32 func_80031DD0(u8* obj);
extern s32 func_80032F70(u8* obj);
extern s32 damage_player(u8* obj);
extern void func_8003240C(u8* obj);

void func_800F7FC4_ovl09(u8* arg0) {
    u8* ctx;
    u8* p;
    u8 dir;
    s16 player_x;
    s16 obj_x;
    s8 diff;
    s32 result;
    u8 flags;

    *(s32*)(arg0 + 0x18) = *(s32*)(arg0 + 0x8);
    *(s32*)(arg0 + 0x1C) = *(s32*)(arg0 + 0xC);
    ctx = D_1F80004C.bytes;
    ctx[0x85] = arg0[0x5C];
    ctx = D_1F80004C.bytes;
    p = *(u8**)(ctx + 0x80);
    if ((s8)p[4] == 2) {
        func_8004FD24(arg0);
        *(s32*)(arg0 + 0x20) = 0;
        func_8004D4F4(6, D_800FB44C_ovl09, arg0);
        arg0[3] = 0;
        arg0[4] = 5;
        return;
    }

    animate_object(arg0);
    D_800FB548_ovl09[(s8)arg0[5]](arg0);
    ctx = D_1F80004C.bytes;
    if (ctx[0x86] != 0) {
        dir = arg0[0x15];
        obj_x = *(s16*)(arg0 + 0xA);
        player_x = *(s16*)(g_Player + 0xA);
        if ((dir == 0 && player_x < obj_x) ||
            (dir == 0x40 && obj_x < player_x)) {
            if ((s8)arg0[2] == 1) {
                *(u8**)(arg0 + 0x58) = D_800750C0;
            } else {
                *(u8**)(arg0 + 0x58) = D_80074EE0;
            }
            *(u8**)(arg0 + 0x54) = D_800FB2D4_ovl09;
            result = func_80031DD0(arg0);
            if (result == 0) {
                *(u8**)(arg0 + 0x58) = D_80074EE0;
                *(u8**)(arg0 + 0x54) = D_800FB2D8_ovl09;
                func_80031DD0(arg0);
                goto after_contact;
            }
            goto contact;
        }
        *(u8**)(arg0 + 0x58) = D_80074EE0;
        *(u8**)(arg0 + 0x54) = D_800FB2D8_ovl09;
        result = func_80031DD0(arg0);
        if (result != 0) {
            goto after_contact;
        }
        if ((s8)arg0[2] == 1) {
            *(u8**)(arg0 + 0x58) = D_800750C0;
        } else {
            *(u8**)(arg0 + 0x58) = D_80074EE0;
        }
        *(u8**)(arg0 + 0x54) = D_800FB2D4_ovl09;
        result = func_80031DD0(arg0);
        if (result == 0) {
            goto after_contact;
        }
    } else {
        *(u8**)(arg0 + 0x58) = D_800758E0;
        func_80032F70(arg0);
        goto after_contact;
    }

contact:
    ctx = D_1F80004C.bytes;
    p = *(u8**)(ctx + 0x80);
    diff = (s8)(ctx[0x85] - arg0[0x5C]);
    p[0x5C] = (u8)(p[0x5C] - diff);
    if (result < 0) {
        func_8004FD24(arg0);
        *(s32*)(arg0 + 0x20) = 0;
        func_8004D4F4(6, D_800FB44C_ovl09, arg0);
        arg0[3] = 0;
        arg0[4] = 4;
        return;
    }

after_contact:
    result = damage_player(arg0);
    if (result == 0) {
        if (g_Player[0xF8] == 0 && (s8)arg0[5] == 3) {
            func_8003240C(arg0);
        }
    }
    flags = g_Player[0x71];
    if (flags != 0) {
        if (arg0[0x15] == 0) {
            if (*(u32*)(g_Player + 0x70) & 0xA00) {
                arg0[0x75] = 1;
            } else {
                arg0[0x75] = 0;
            }
        } else {
            if ((flags & 8) || (flags & 1)) {
                arg0[0x75] = 1;
            } else {
                arg0[0x75] = 0;
            }
        }
    }
}
