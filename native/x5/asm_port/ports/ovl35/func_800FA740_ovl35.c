/* Ported from asm/us/rockx5/ovl35/ovl35_800FA740.s (func_800FA740_ovl35). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u8 g_playthrough_state[];
extern u8 background_objects[];

extern u16 D_800FFC50_ovl35[2];
extern u16 D_800FFC54_ovl35;
extern u16 D_800FFC56_ovl35;
extern u16 D_800FFC58_ovl35;
extern u16 D_800FFC5A_ovl35;
extern u16 D_800FFC5C_ovl35;
extern u16 D_800FFC5E_ovl35;
extern u16 D_800FFC60_ovl35;
extern u16 D_800FFC62_ovl35;
extern u16 D_800FFC64_ovl35;
extern u16 D_800FFC66_ovl35;
extern u16 D_800FFC68_ovl35;
extern u16 D_800FFC6A_ovl35;
extern u16 D_800FFC6C_ovl35;
extern u16 D_800FFC6E_ovl35;
extern u16 D_800FFC70_ovl35;
extern u16 D_800FFC72_ovl35;
extern u16 D_800FFC74_ovl35;
extern u16 D_800FFC76_ovl35;
extern u16 D_800FFC78_ovl35;
extern u16 D_800FFC7A_ovl35;
extern u16 D_800FFC7C_ovl35;
extern u16 D_800FFC7E_ovl35;
extern u16 D_800FFC80_ovl35;
extern u16 D_800FFC82_ovl35;
extern u16 D_800FFC84_ovl35;
extern u16 D_800FFC86_ovl35;
extern u16 D_800FFC88_ovl35;
extern u16 D_800FFC8A_ovl35;
extern u16 D_800FFC8C_ovl35;
extern u16 D_800FFC8E_ovl35;
extern u16 D_800FFC90_ovl35;
extern u16 D_800FFC9C_ovl35;
extern u16 D_800FFC9E_ovl35;
extern u16 D_800FFCA0_ovl35;
extern u16 D_800FFCA2_ovl35;
extern u16 D_800FFCA4_ovl35;
extern u16 D_800FFCA6_ovl35;
extern u16 D_800FFCA8_ovl35;
extern u16 D_800FFCAA_ovl35;
extern u16 D_800FFCAC_ovl35;
extern u16 D_800FFCAE_ovl35;
extern u16 D_800FFCB0_ovl35;
extern u16 D_800FFCB2_ovl35;
extern s32 D_800FFC94_ovl35;
extern s32 D_800FFCB4_ovl35;

extern u8 D_800FF82C_ovl35[];
extern u8 D_800FF6A0_ovl35[];
extern u8 D_800FF6A4_ovl35[];
extern u8 D_800FF6AC_ovl35[];
extern u8 D_80075DE0[];

extern void func_80024548(s32 arg0);
extern void start_player_event(s32 arg0, s32 arg1);

void func_800FA740_ovl35(u8* arg0) {
    s32 prev48;

    D_800FFC50_ovl35[0] = 0xFBE;
    D_800FFC50_ovl35[1] = 0x64;
    D_800FFC54_ovl35 = 0xFF0;
    D_800FFC58_ovl35 = 0xF30;
    D_800FFC56_ovl35 = 0x32;
    D_800FFC5A_ovl35 = 0x1010;
    D_800FFC5E_ovl35 = 0x7C;
    D_800FFC60_ovl35 = 0xF10;
    D_800FFC5C_ovl35 = 0x32;
    D_800FFC62_ovl35 = 0x1030;
    D_800FFC64_ovl35 = 0xFA0;
    D_800FFC66_ovl35 = 0xF20;
    D_800FFC68_ovl35 = 0x1020;
    D_800FFC6A_ovl35 = 0xFA0;
    D_800FFC6C_ovl35 = 0x32;
    D_800FFC6E_ovl35 = 0xFA0;
    D_800FFC70_ovl35 = 0x32;
    D_800FFC72_ovl35 = 0xF40;
    D_800FFC74_ovl35 = 0x32;
    D_800FFC78_ovl35 = 0x32;
    D_800FFC7A_ovl35 = 0xF70;
    D_800FFC76_ovl35 = 0x1000;
    D_800FFC7C_ovl35 = 0x49;
    D_800FFC7E_ovl35 = 0xFD0;
    D_800FFC80_ovl35 = 0x49;
    D_800FFC84_ovl35 = 0x60;
    D_800FFC88_ovl35 = 0x78;
    D_800FFC8C_ovl35 = 0x90;
    D_800FFC90_ovl35 = 0x90;
    D_800FFC82_ovl35 = 0xFA0;
    D_800FFC86_ovl35 = 0xFA0;
    D_800FFC8A_ovl35 = 0xF40;
    D_800FFC8E_ovl35 = 0x1000;
    D_800FFC9C_ovl35 = 0xF00;
    D_800FFC9E_ovl35 = 0x1040;
    D_800FFCA0_ovl35 = 0xAA;
    D_800FFCA2_ovl35 = 0xF14;
    D_800FFCA4_ovl35 = 0xF3C;
    D_800FFCA6_ovl35 = 0xF64;
    D_800FFCA8_ovl35 = 0xF8C;
    D_800FFCAA_ovl35 = 0xFB4;
    D_800FFCAC_ovl35 = 0xFDC;
    D_800FFCAE_ovl35 = 0x1004;
    D_800FFCB0_ovl35 = 0x102C;
    D_800FFCB2_ovl35 = 0xC8;

    if ((s8)g_playthrough_state[0xC] == 0xC) {
        D_800FFC50_ovl35[0] = 0xD1E;
        D_800FFC50_ovl35[1] = 0x74;
        D_800FFC54_ovl35 = 0xD50;
        D_800FFC58_ovl35 = 0xC90;
        D_800FFC56_ovl35 = 0x42;
        D_800FFC5A_ovl35 = 0xD70;
        D_800FFC5E_ovl35 = 0x8C;
        D_800FFC5C_ovl35 = 0x42;
        D_800FFC60_ovl35 = 0xC70;
        D_800FFC62_ovl35 = 0xD90;
        D_800FFC64_ovl35 = 0xD00;
        D_800FFC66_ovl35 = 0xC80;
        D_800FFC68_ovl35 = 0xD80;
        D_800FFC6A_ovl35 = 0xD00;
        D_800FFC6E_ovl35 = 0xD00;
        D_800FFC6C_ovl35 = 0x42;
        D_800FFC70_ovl35 = 0x42;
        D_800FFC72_ovl35 = 0xCA0;
        D_800FFC74_ovl35 = 0x42;
        D_800FFC78_ovl35 = 0x42;
        D_800FFC76_ovl35 = 0xD60;
        D_800FFC7A_ovl35 = 0xCD0;
        D_800FFC7C_ovl35 = 0x59;
        D_800FFC7E_ovl35 = 0xD30;
        D_800FFC80_ovl35 = 0x59;
        D_800FFC84_ovl35 = 0x70;
        D_800FFC82_ovl35 = 0xD00;
        D_800FFC88_ovl35 = 0x88;
        D_800FFC8C_ovl35 = 0xA0;
        D_800FFC90_ovl35 = 0xA0;
        D_800FFC86_ovl35 = 0xD00;
        D_800FFC8A_ovl35 = 0xCA0;
        D_800FFC8E_ovl35 = 0xD60;
        D_800FFC9C_ovl35 = 0xC60;
        D_800FFC9E_ovl35 = 0xDA0;
        D_800FFCA0_ovl35 = 0xBA;
        D_800FFCA2_ovl35 = 0xC74;
        D_800FFCA4_ovl35 = 0xC9C;
        D_800FFCA6_ovl35 = 0xCC4;
        D_800FFCA8_ovl35 = 0xCEC;
        D_800FFCAA_ovl35 = 0xD14;
        D_800FFCAC_ovl35 = 0xD3C;
        D_800FFCAE_ovl35 = 0xD64;
        D_800FFCB0_ovl35 = 0xD8C;
        D_800FFCB2_ovl35 = 0xD8;
        *(u16*)(arg0 + 0x40) = 0x210;
        *(u16*)(arg0 + 0x42) = 0x7CCC;
        *(s32*)(arg0 + 0x3C) =
            (s32)(D_1F80009C + *(s32*)D_1F80009C);
    } else {
        *(u16*)(arg0 + 0x40) = 0xB0;
    }

    *(u8**)(arg0 + 0x30) = D_800FF82C_ovl35;
    arg0[0x16] = 5;
    *(u8**)(arg0 + 0x68) = D_800FF6A0_ovl35;
    *(u8**)(arg0 + 0x54) = D_800FF6AC_ovl35;
    arg0[0x15] = 0;
    arg0[0x67] = 0;
    arg0[0x3] = 0;
    *(u8**)(arg0 + 0x50) = D_800FF6A4_ovl35;
    arg0[0x62] = 0;
    arg0[0x61] = 0;
    arg0[0x14] = g_Player[0x14];
    *(u8**)(arg0 + 0x58) = D_80075DE0;
    arg0[0x60] = 4;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[0x5C] = 0;
    *(u16*)(arg0 + 0xA) = D_800FFC50_ovl35[0];
    *(u16*)(arg0 + 0xE) = D_800FFC50_ovl35[1];
    g_playthrough_state[0xA2] = 0x2C;
    g_playthrough_state[0x25] = 0;
    *(u8**)(g_playthrough_state + 0x20) = arg0;
    if ((s8)g_playthrough_state[0xC] == 0xC) {
        func_80024548(-1);
    } else {
        func_80024548(1);
    }
    arg0[0x94] = 0;
    start_player_event(0x14, 0x40);
    D_800FFCB4_ovl35 = 0;
    arg0[5] = 2;
    arg0[4] = (u8)(arg0[4] + 1);
    if ((s8)g_playthrough_state[0xC] != 0xC) {
        background_objects[0xAB] = 0;
    }
    prev48 = (s8)background_objects[0x48];
    background_objects[0x48] = 1;
    D_800FFC94_ovl35 = prev48;
}
