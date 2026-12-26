/* Ported from asm/us/rockx5/ovl31/10618C.s (func_800FA18C_ovl31). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u8 g_playthrough_state[];
extern u8 background_objects[];
extern u8 D_80075E80[];
extern u8 D_800FFA80_ovl31[];
extern u8 D_800FF864_ovl31[];
extern u8 D_800FF868_ovl31[];
extern u8 D_800FF86C_ovl31[];
extern u16 D_800FFC2C_ovl31[2];
extern u16 D_800FFC30_ovl31;
extern u16 D_800FFC32_ovl31;
extern u16 D_800FFC34_ovl31;
extern u16 D_800FFC36_ovl31;
extern u16 D_800FFC38_ovl31;
extern u16 D_800FFC3A_ovl31;
extern u16 D_800FFC3C_ovl31;
extern u16 D_800FFC3E_ovl31;
extern void func_80024548(s32 arg0);
extern void start_player_event(s32 arg0, s32 arg1);
extern u8* alloc_class3_slot(void);

void func_800FA18C_ovl31(u8* arg0) {
    u8* p;
    u8* slot;

    D_800FFC2C_ovl31[0] = 0x1280;
    D_800FFC2C_ovl31[1] = 0x110;
    D_800FFC30_ovl31 = 0x11C0;
    D_800FFC32_ovl31 = 0x12C0;
    D_800FFC34_ovl31 = 0x118;
    D_800FFC36_ovl31 = 0x188;
    D_800FFC38_ovl31 = 0x1240;
    D_800FFC3A_ovl31 = 0x150;
    D_800FFC3C_ovl31 = 0x162;
    D_800FFC3E_ovl31 = 0x180;
    if (g_playthrough_state[0xC] == 0xC) {
        D_800FFC2C_ovl31[0] = 0x1240;
        D_800FFC2C_ovl31[1] = 0x40;
        D_800FFC30_ovl31 = 0x1180;
        D_800FFC32_ovl31 = 0x1280;
        D_800FFC34_ovl31 = 0x48;
        D_800FFC36_ovl31 = 0xB8;
        D_800FFC38_ovl31 = 0x1200;
        D_800FFC3A_ovl31 = 0x80;
        D_800FFC3C_ovl31 = 0x92;
        D_800FFC3E_ovl31 = 0xB0;
    }
    arg0[0] = 0x61;
    if (g_playthrough_state[0xC] != 0xC) {
        *(u16*)(arg0 + 0x40) = 0;
    } else {
        *(u16*)(arg0 + 0x40) = 0x140;
        p = D_1F80009C;
        *(u16*)(arg0 + 0x42) = 0x7CCC;
        *(u8**)(arg0 + 0x3C) = p + *(s32*)p;
    }
    *(u8**)(arg0 + 0x30) = D_800FFA80_ovl31;
    arg0[0x16] = 5;
    *(u8**)(arg0 + 0x68) = D_800FF864_ovl31;
    *(u8**)(arg0 + 0x54) = D_800FF86C_ovl31;
    arg0[0x15] = 0;
    arg0[0x67] = 0;
    arg0[3] = 0;
    *(u8**)(arg0 + 0x50) = D_800FF868_ovl31;
    arg0[0x62] = 0;
    arg0[0x61] = 0;
    arg0[0x14] = g_Player[0x14];
    *(u8**)(arg0 + 0x58) = D_80075E80;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[0x5C] = 0;
    arg0[0x60] = 4;
    *(u16*)(arg0 + 0xA) = D_800FFC2C_ovl31[0];
    *(u16*)(arg0 + 0xE) = D_800FFC2C_ovl31[1];
    g_playthrough_state[0x25] = 1;
    g_playthrough_state[0xA2] = 0x2C;
    *(u8**)(g_playthrough_state + 0x20) = arg0;
    if (g_playthrough_state[0xC] == 0xC) {
        func_80024548(-1);
    } else {
        func_80024548(1);
    }
    arg0[0x90] = 0;
    start_player_event(0x14, 0x40);
    *(s32*)(arg0 + 0x90) = (s8)background_objects[0x48];
    background_objects[0x48] = 1;
    arg0[5] = 2;
    arg0[4] = (u8)(arg0[4] + 1);
    slot = alloc_class3_slot();
    if (slot != 0) {
        slot[0] = 1;
        slot[1] = 0x11;
        *(u8**)(slot + 0x14) = arg0;
    }
}
