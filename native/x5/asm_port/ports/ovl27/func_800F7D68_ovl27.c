/* Ported from asm/us/rockx5/ovl27/ovl27_800F7D68.s (func_800F7D68_ovl27). */
#include "types.h"
#include "addr.h"

extern s8 g_report_kind;
extern u8 g_Player[];
extern u32* D_80098118;
extern u8 D_800FD9A8_ovl27[];
extern u8 D_80076240[];
extern u8 D_80076380[];
extern u8 D_800762E0[];
extern u8 D_80076420[];
extern void start_player_event(s32 arg0, s32 arg1);
extern void set_animation(u8* obj, s32 anim);

void func_800F7D68_ovl27(u8* arg0) {
    u8* ctx;

    switch ((s8)arg0[2]) {
    case 0:
        if (arg0[5] == 0) {
            start_player_event(0x14, 0x40);
            arg0[5] = 1;
            return;
        }
        if (g_report_kind == 0) {
            return;
        }
        arg0[3] = 0;
        *(u16*)(arg0 + 0x40) = (u16)(((*D_80098118) >> 7) + 0xB0);
        *(u8**)(arg0 + 0x30) = D_800FD9A8_ovl27;
        arg0[0x16] = 5;
        arg0[4] = 1;
        arg0[5] = 2;
        arg0[6] = 0;
        arg0[0x14] = g_Player[0x14];
        ctx = D_1F80004C.bytes;
        ctx[0x8C] = 0x0F;
        ctx = D_1F80004C.bytes;
        ctx[0x88] = 0;
        ctx = D_1F80004C.bytes;
        ctx[0x89] = 0;
        ctx = D_1F80004C.bytes;
        ctx[0x8A] = 0;
        ctx = D_1F80004C.bytes;
        ctx[0x8B] = 0;
        return;
    case 1:
        arg0[0x15] = 0;
        arg0[0x60] = 8;
        set_animation(arg0, 4);
        arg0[3] = 1;
        *(u8**)(arg0 + 0x58) = D_80076240;
        arg0[0x16] = 6;
        arg0[5] = 6;
        goto tail;
    case 2:
        arg0[0x15] = 0;
        arg0[0x60] = 8;
        set_animation(arg0, 0xD);
        arg0[3] = 1;
        *(u8**)(arg0 + 0x58) = D_80076380;
        arg0[0x16] = 6;
        arg0[5] = 7;
        goto tail;
    case 3:
        arg0[0x15] = 0;
        arg0[0x60] = 8;
        set_animation(arg0, 9);
        arg0[3] = 1;
        *(u8**)(arg0 + 0x58) = D_800762E0;
        arg0[0x16] = 6;
        arg0[5] = 8;
        goto tail;
    case 4:
        arg0[0x15] = 0;
        arg0[0x60] = 8;
        set_animation(arg0, 0x12);
        arg0[3] = 1;
        *(u8**)(arg0 + 0x58) = D_80076420;
        arg0[0x16] = 7;
        arg0[5] = 2;
    tail:
        *(u32*)(arg0 + 0x50) = 0;
        *(s32*)(arg0 + 0x68) = 0;
        *(u32*)(arg0 + 0x54) = 0;
        arg0[0x65] = 0;
        arg0[4] = 3;
        arg0[6] = 0;
        ctx = D_1F80004C.bytes;
        *(u16*)(ctx + 0x84) = 0;
        ctx = D_1F80004C.bytes;
        ctx[0x88] = 0;
        return;
    default:
        return;
    }
}
