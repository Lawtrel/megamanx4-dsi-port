/* Ported from asm/us/rockx5/ovl09/ovl09_800F2234.s (func_800F2234_ovl09). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u8 g_playthrough_state[];
extern u8 background_objects[];

extern u16 D_800FB618_ovl09;
extern u16 D_800FB61A_ovl09;
extern u16 D_800FB61C_ovl09;
extern u16 D_800FB61E_ovl09;
extern u16 D_800FB620_ovl09;
extern u16 D_800FB622_ovl09;
extern u16 D_800FB624_ovl09;
extern u16 D_800FB626_ovl09;
extern u16 D_800FB628_ovl09;
extern u16 D_800FB62A_ovl09;
extern u16 D_800FB62C_ovl09;
extern u16 D_800FB62E_ovl09;
extern u16 D_800FB630_ovl09;
extern u16 D_800FB632_ovl09;
extern u16 D_800FB634_ovl09;
extern u16 D_800FB636_ovl09;
extern u16 D_800FB638_ovl09;
extern u16 D_800FB63A_ovl09;
extern u16 D_800FB63C_ovl09;
extern u16 D_800FB63E_ovl09;
extern u16 D_800FB640_ovl09;
extern u16 D_800FB642_ovl09;
extern u16 D_800FB644_ovl09;
extern u16 D_800FB646_ovl09;
extern u16 D_800FB648_ovl09;
extern u16 D_800FB64A_ovl09;
extern u16 D_800FB64C_ovl09;
extern u16 D_800FB64E_ovl09;
extern u16 D_800FB650_ovl09;
extern u16 D_800FB652_ovl09;
extern u16 D_800FB654_ovl09;
extern u16 D_800FB656_ovl09;
extern u16 D_800FB658_ovl09;
extern u16 D_800FB664_ovl09;
extern u16 D_800FB666_ovl09;
extern u16 D_800FB668_ovl09;
extern u16 D_800FB66A_ovl09;
extern u16 D_800FB66C_ovl09;
extern u16 D_800FB66E_ovl09;
extern u16 D_800FB670_ovl09;
extern u16 D_800FB672_ovl09;
extern u16 D_800FB674_ovl09;
extern u16 D_800FB676_ovl09;
extern u16 D_800FB678_ovl09;
extern u16 D_800FB67A_ovl09;
extern s32 D_800FB65C_ovl09;
extern s32 D_800FB67C_ovl09;

extern u8 D_800FAD24_ovl09[];
extern u8 D_800FAB98_ovl09[];
extern u8 D_800FAB9C_ovl09[];
extern u8 D_800FABA4_ovl09[];
extern u8 D_80075DE0[];

extern void func_80024548(s32 arg0);
extern void start_player_event(s32 arg0, s32 arg1);

void func_800F2234_ovl09(u8* arg0) {
    s32 prev48;

    D_800FB618_ovl09 = 0xFBE;
    D_800FB61A_ovl09 = 0x64;
    D_800FB61C_ovl09 = 0xFF0;
    D_800FB620_ovl09 = 0xF30;
    D_800FB61E_ovl09 = 0x32;
    D_800FB622_ovl09 = 0x1010;
    D_800FB626_ovl09 = 0x7C;
    D_800FB628_ovl09 = 0xF10;
    D_800FB624_ovl09 = 0x32;
    D_800FB62A_ovl09 = 0x1030;
    D_800FB62C_ovl09 = 0xFA0;
    D_800FB62E_ovl09 = 0xF20;
    D_800FB630_ovl09 = 0x1020;
    D_800FB632_ovl09 = 0xFA0;
    D_800FB634_ovl09 = 0x32;
    D_800FB636_ovl09 = 0xFA0;
    D_800FB638_ovl09 = 0x32;
    D_800FB63A_ovl09 = 0xF40;
    D_800FB63C_ovl09 = 0x32;
    D_800FB640_ovl09 = 0x32;
    D_800FB642_ovl09 = 0xF70;
    D_800FB63E_ovl09 = 0x1000;
    D_800FB644_ovl09 = 0x49;
    D_800FB646_ovl09 = 0xFD0;
    D_800FB648_ovl09 = 0x49;
    D_800FB64C_ovl09 = 0x60;
    D_800FB650_ovl09 = 0x78;
    D_800FB654_ovl09 = 0x90;
    D_800FB658_ovl09 = 0x90;
    D_800FB64A_ovl09 = 0xFA0;
    D_800FB64E_ovl09 = 0xFA0;
    D_800FB652_ovl09 = 0xF40;
    D_800FB656_ovl09 = 0x1000;
    D_800FB664_ovl09 = 0xF00;
    D_800FB666_ovl09 = 0x1040;
    D_800FB668_ovl09 = 0xAA;
    D_800FB66A_ovl09 = 0xF14;
    D_800FB66C_ovl09 = 0xF3C;
    D_800FB66E_ovl09 = 0xF64;
    D_800FB670_ovl09 = 0xF8C;
    D_800FB672_ovl09 = 0xFB4;
    D_800FB674_ovl09 = 0xFDC;
    D_800FB676_ovl09 = 0x1004;
    D_800FB678_ovl09 = 0x102C;
    D_800FB67A_ovl09 = 0xC8;

    if ((s8)g_playthrough_state[0xC] == 0xC) {
        D_800FB618_ovl09 = 0xD1E;
        D_800FB61A_ovl09 = 0x74;
        D_800FB61C_ovl09 = 0xD50;
        D_800FB620_ovl09 = 0xC90;
        D_800FB61E_ovl09 = 0x42;
        D_800FB622_ovl09 = 0xD70;
        D_800FB626_ovl09 = 0x8C;
        D_800FB624_ovl09 = 0x42;
        D_800FB628_ovl09 = 0xC70;
        D_800FB62A_ovl09 = 0xD90;
        D_800FB62C_ovl09 = 0xD00;
        D_800FB62E_ovl09 = 0xC80;
        D_800FB630_ovl09 = 0xD80;
        D_800FB632_ovl09 = 0xD00;
        D_800FB636_ovl09 = 0xD00;
        D_800FB634_ovl09 = 0x42;
        D_800FB638_ovl09 = 0x42;
        D_800FB63A_ovl09 = 0xCA0;
        D_800FB63C_ovl09 = 0x42;
        D_800FB640_ovl09 = 0x42;
        D_800FB63E_ovl09 = 0xD60;
        D_800FB642_ovl09 = 0xCD0;
        D_800FB644_ovl09 = 0x59;
        D_800FB646_ovl09 = 0xD30;
        D_800FB648_ovl09 = 0x59;
        D_800FB64C_ovl09 = 0x70;
        D_800FB64A_ovl09 = 0xD00;
        D_800FB650_ovl09 = 0x88;
        D_800FB654_ovl09 = 0xA0;
        D_800FB658_ovl09 = 0xA0;
        D_800FB64E_ovl09 = 0xD00;
        D_800FB652_ovl09 = 0xCA0;
        D_800FB656_ovl09 = 0xD60;
        D_800FB664_ovl09 = 0xC60;
        D_800FB666_ovl09 = 0xDA0;
        D_800FB668_ovl09 = 0xBA;
        D_800FB66A_ovl09 = 0xC74;
        D_800FB66C_ovl09 = 0xC9C;
        D_800FB66E_ovl09 = 0xCC4;
        D_800FB670_ovl09 = 0xCEC;
        D_800FB672_ovl09 = 0xD14;
        D_800FB674_ovl09 = 0xD3C;
        D_800FB676_ovl09 = 0xD64;
        D_800FB678_ovl09 = 0xD8C;
        D_800FB67A_ovl09 = 0xD8;
        *(u16*)(arg0 + 0x40) = 0x210;
        *(u16*)(arg0 + 0x42) = 0x7CCC;
        *(s32*)(arg0 + 0x3C) =
            (s32)(D_1F80009C + *(s32*)D_1F80009C);
    } else {
        *(u16*)(arg0 + 0x40) = 0xB0;
    }

    *(u8**)(arg0 + 0x30) = D_800FAD24_ovl09;
    arg0[0x16] = 5;
    *(u8**)(arg0 + 0x68) = D_800FAB98_ovl09;
    *(u8**)(arg0 + 0x54) = D_800FABA4_ovl09;
    arg0[0x15] = 0;
    arg0[0x67] = 0;
    arg0[0x3] = 0;
    *(u8**)(arg0 + 0x50) = D_800FAB9C_ovl09;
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
    *(u16*)(arg0 + 0xA) = D_800FB618_ovl09;
    *(u16*)(arg0 + 0xE) = D_800FB61A_ovl09;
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
    D_800FB67C_ovl09 = 0;
    arg0[5] = 2;
    arg0[4] = (u8)(arg0[4] + 1);
    if ((s8)g_playthrough_state[0xC] != 0xC) {
        background_objects[0xAB] = 0;
    }
    prev48 = (s8)background_objects[0x48];
    background_objects[0x48] = 1;
    D_800FB65C_ovl09 = prev48;
}
