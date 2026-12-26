/* Ported from asm/us/rockx5/ovl12/ovl12_800EF988.s (func_800EF988_ovl12). */
#include "types.h"

extern u8 g_Player[];
extern u8 background_objects[];
extern u8 g_playthrough_state[];
extern u8 D_80076100[];
extern u8 D_800F1F4C_ovl12[];
extern u8 D_800F1BC4_ovl12[];
extern u8 D_800F1BD0_ovl12[];
extern void func_80024548(s32 arg0);
extern void start_player_event(s32 arg0, s32 arg1);

void func_800EF988_ovl12(u8* arg0) {
    *(u16*)(arg0 + 0x40) = 0xB0;
    *(u8**)(arg0 + 0x30) = D_800F1F4C_ovl12;
    arg0[0x16] = 5;
    *(u8**)(arg0 + 0x50) = D_800F1BC4_ovl12;
    *(u8**)(arg0 + 0x58) = D_80076100;
    *(u8**)(arg0 + 0x54) = D_800F1BD0_ovl12;
    *(u16*)(arg0 + 0xA) = 0x110;
    arg0[0x60] = 4;
    *(u16*)(arg0 + 0xE) = 0xD0;
    arg0[0x15] = 0;
    arg0[0x67] = 0;
    arg0[3] = 0;
    *(s32*)(arg0 + 0x68) = 0;
    arg0[0x62] = 0;
    arg0[0x61] = 0;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[0x5C] = 0;
    arg0[0x14] = g_Player[0x14];
    g_playthrough_state[0x25] = 0;
    *(u8**)(g_playthrough_state + 0x20) = arg0;
    g_playthrough_state[0xA2] = 0x3A;
    func_80024548(1);
    arg0[0x84] = 0;
    start_player_event(0x14, 0x40);
    *(s32*)(arg0 + 0x90) = (s32)(s8)background_objects[0x48];
    background_objects[0x48] = 1;
    arg0[5] = 2;
    arg0[4] = (u8)(arg0[4] + 1);
}
