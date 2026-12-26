/* Ported from asm/us/rockx5/ovl09/ovl09_800F7D28.s (func_800F7D28_ovl09). */
#include "types.h"
#include "addr.h"

extern u8 background_objects[];
extern u8 g_playthrough_state[];
extern void start_player_event(s32 arg0, s32 arg1);
extern void func_80024548(s32 arg0);
extern void func_800F8FE4_ovl09(u8* parent, s16 x, s16 y, u8 arg3);

void func_800F7D28_ovl09(u8* arg0) {
    u8* ctx;

    if (*(s16*)(background_objects + 0xA) >= 0x640) {
        *(u16*)(background_objects + 0xA) = 0x640;
        start_player_event(0x14, 0x40);
        ctx = D_1F80004C.bytes;
        *(u16*)(ctx + 0x80) = *(u16*)(background_objects + 0x26);
        ctx = D_1F80004C.bytes;
        *(u16*)(ctx + 0x82) = *(u16*)(background_objects + 0x24);
        *(u16*)(background_objects + 0x26) = 0x640;
        *(u16*)(background_objects + 0x24) = 0x640;
        g_playthrough_state[0x26] = 1;
        g_playthrough_state[0x24] = 1;
        g_playthrough_state[0x25] = 0;
        *(u8**)(g_playthrough_state + 0x20) = arg0;
        g_playthrough_state[0xA2] = 0x78;
        func_80024548(0);
        func_800F8FE4_ovl09(arg0, 0x668, 0x808, 0);
        func_800F8FE4_ovl09(arg0, 0x6B8, 0x808, 0);
        func_800F8FE4_ovl09(arg0, 0x708, 0x808, 0);
        func_800F8FE4_ovl09(arg0, 0x758, 0x808, 0);
        *(u16*)(arg0 + 0x7C) = 2;
        arg0[6] = (u8)(arg0[6] + 1);
    }
}
