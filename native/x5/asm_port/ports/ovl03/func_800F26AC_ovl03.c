/* Ported from asm/us/rockx5/ovl03/ovl03_800F26AC.s (func_800F26AC_ovl03). */
#include "types.h"

extern u8 g_Player[];
extern u8 g_class4_slots[];
extern s16 D_800F9D0C_ovl03[][2];
extern u8 D_800FA238_ovl03;

extern s32 play_sound(s32 a0, s32 a1, s32 arg2);
extern void func_800F2E3C_ovl03(s32 arg0);
extern void func_80047184(s32 arg0);
extern void func_8003EC00(u8* obj);
extern void func_8003CE64(u8* obj);
extern void clear_flash_palette(u8* obj);
extern void refresh_player_palette(u8* obj);
extern void func_8003A1C8(u8* obj);

void func_800F26AC_ovl03(u8* arg0) {
    s32 i;
    s32 j;
    s32 px;
    s32 py;
    s16 x;
    s16 y;
    u8* slot;
    u8 active;

    for (i = 0; i < 0x0E; i++) {
        if (i == 0x0C) {
            continue;
        }
        x = D_800F9D0C_ovl03[i][0];
        y = D_800F9D0C_ovl03[i][1];
        px = *(s16*)(g_Player + 0xA);
        py = *(s16*)(g_Player + 0xE);
        if ((x - 0x18) < px && px < (x + 0x18) &&
            (y - 0x50) < py && py < (y + 0x50)) {
            play_sound(5, 7, (s32)arg0);
            func_800F2E3C_ovl03(2);
            D_800FA238_ovl03 = 1;
            g_Player[5] = 2;
            slot = g_class4_slots;
            for (j = 0; j < 0x40; j++, slot += 0xA4) {
                active = slot[0];
                if (active != 0 && slot[1] == arg0[1]) {
                    slot[0] = (u8)(active | 8);
                }
            }
            arg0[5] = 2;
            arg0[6] = 0;
            arg0[0x7C] = (u8)i;
            arg0[0x7D] = 0;
            func_80047184(1);
            g_Player[0xF7] = 1;
            func_8003EC00(g_Player);
            func_8003CE64(g_Player);
            clear_flash_palette(g_Player);
            refresh_player_palette(g_Player);
            func_8003A1C8(g_Player);
            return;
        }
    }
}
