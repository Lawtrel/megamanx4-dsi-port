/* Ported from asm/us/main/game_80019130.s (func_80019130).
 * HUD/weapon-bar batch builder: emits 5-word rectangle primitives for the
 * character bar and weapon slots, adding alpha-blended bars via func_80018ED0.
 */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u8 g_playthrough_state[];
extern u8 D_800D4F40[];
extern u8 D_80070B44[];
extern u8 D_80070BBC[];
extern u8 D_80073370[];
extern u8 D_80070B38[];
extern X4_P_TAG* D_80091C50[2][4][8];
extern void func_80018ED0(s16 x0, s16 y0, s16 x1, s16 y1, s16 w, s32 idx,
                          s32 den, s32 t);

static inline void link_slot(u8* poly, u8* tpage) {
    u8* slotp = (u8*)D_80091C50 + ((u32)D_1F800000 << 7) + 0x14;
    u8* old = *(u8**)slotp;

    *(u32*)old = (*(u32*)old & 0xFF000000) | ((u32)tpage & 0xFFFFFF);
    *(u32*)tpage = (*(u32*)tpage & 0xFF000000) | ((u32)poly & 0xFFFFFF);
    *(u8**)slotp = poly;
}

static inline void emit_rect5(u8* poly, u8* tpage, s16 v8, s16 vA, s16 vC,
                              s16 vE, s16 v10, s16 v12, s16 v14, s16 v16) {
    poly[3] = 5;
    poly[7] = 0x28;
    poly[4] = 0;
    poly[5] = 0;
    poly[6] = 0;
    *(u16*)(poly + 0x8) = (u16)v8;
    *(u16*)(poly + 0xA) = (u16)vA;
    *(u16*)(poly + 0xC) = (u16)vC;
    *(u16*)(poly + 0xE) = (u16)vE;
    *(u16*)(poly + 0x10) = (u16)v10;
    *(u16*)(poly + 0x12) = (u16)v12;
    *(u16*)(poly + 0x14) = (u16)v14;
    *(u16*)(poly + 0x16) = (u16)v16;
    tpage[3] = 1;
    *(u32*)(tpage + 4) = 0xE1000000;
    link_slot(poly, tpage);
    D_1F800100 = poly + 0x28;
    D_1F800104 = tpage + 8;
}

void func_80019130(void) {
    u8* player;
    s8 character;
    s8 t4;
    u8 hp;
    s32 t8;
    s32 t9;
    u8* e;
    s32 i;

    player = g_Player;
    character = (s8)player[2];
    t4 = (s8)g_playthrough_state[0x47 + (s32)character];
    hp = player[0x5C] & 0x7F;
    t8 = (s32)hp * 2;
    t9 = (s32)t4 * 2;

    emit_rect5(D_1F800100, D_1F800104,
               0x38, 0x32, (s16)(t4 * 2 + 0x38), 0x32,
               0x30, 0x3A, (s16)(t4 * 2 + 0x30), 0x3A);
    if (hp < 9) {
        func_80018ED0(0x38, 0x32, 0x30, 0x3A, (s16)t8, 1, t9, t8);
    } else {
        func_80018ED0(0x38, 0x32, 0x30, 0x3A, (s16)t8, 0, t9, t8);
    }

    if (character == 0) {
        for (i = 1; i < 10; i++) {
            s16 e0;
            s16 e2;
            s16 e4;
            s16 e6;
            s16 e8;
            s16 eA;
            s32 denom;
            s32 tval;
            s32 gval;

            if (D_800D4F40[0x16 + i] == 0) {
                continue;
            }
            e = D_80070B44 + i * 0xC;
            e0 = *(s16*)(e + 0);
            e2 = *(s16*)(e + 2);
            e4 = *(s16*)(e + 4);
            e6 = *(s16*)(e + 6);
            e8 = *(s16*)(e + 8);
            eA = *(s16*)(e + 0xA);
            emit_rect5(D_1F800100, D_1F800104,
                       e0, e2, (s16)(e0 + e8), e2,
                       e4, e6, (s16)(e4 + e8), e6);
            denom = (s8)g_playthrough_state[0x53 + (s32)character];
            tval = ((s32)*(s16*)(player + 0x148) * e8) / denom;
            gval = ((s32)*(s16*)(player + 0xA8 +
                                 ((u32)D_80073370[i] << 1)) *
                    e8) /
                   denom;
            func_80018ED0(e0, e2, e4, e6, (s16)(gval / 6), eA, tval, gval);
        }
    } else {
        for (i = 3; i < 7; i++) {
            s16 e0;
            s16 e2;
            s16 e4;
            s16 e6;
            s16 e8;
            s16 eA;
            s32 denom;
            s32 tval;
            s32 gval;

            if (i != 3 && i != 5 && i != 6) {
                continue;
            }
            if (D_800D4F40[0x16 + i] == 0) {
                continue;
            }
            e = D_80070BBC + i * 0xC;
            e0 = *(s16*)(e + 0);
            e2 = *(s16*)(e + 2);
            e4 = *(s16*)(e + 4);
            e6 = *(s16*)(e + 6);
            e8 = *(s16*)(e + 8);
            eA = *(s16*)(e + 0xA);
            emit_rect5(D_1F800100, D_1F800104,
                       e0, e2, (s16)(e0 + e8), e2,
                       e4, e6, (s16)(e4 + e8), e6);
            denom = (s8)g_playthrough_state[0x53 + (s32)character];
            tval = ((s32)*(s16*)(player + 0x148) * e8) / denom;
            gval = ((s32)*(s16*)(player + 0xA8 +
                                 ((u32)D_80070B38[i] << 1)) *
                    e8) /
                   denom;
            func_80018ED0(e0, e2, e4, e6, (s16)(gval / 6), eA, tval, gval);
        }
    }

    if (D_800D4F40[0x20] != 0) {
        u8 w = g_playthrough_state[0x76] & 0x7F;
        emit_rect5(D_1F800100, D_1F800104,
                   0xC0, 0x30, 0xE0, 0x30,
                   0xC0, 0x38, 0xE0, 0x38);
        func_80018ED0(0xC0, 0x30, 0xC0, 0x38, (s16)w, 3, 0x40, (s32)w);
    }
    if (D_800D4F40[0x21] != 0) {
        u8 w = g_playthrough_state[0x77] & 0x7F;
        emit_rect5(D_1F800100, D_1F800104,
                   0xE8, 0x30, 0x108, 0x30,
                   0xE8, 0x38, 0x108, 0x38);
        func_80018ED0(0xE8, 0x30, 0xE8, 0x38, (s16)w, 3, 0x40, (s32)w);
    }
    if (D_800D4F40[0x22] != 0) {
        u8 w = g_playthrough_state[0x78] & 0x7F;
        emit_rect5(D_1F800100, D_1F800104,
                   0x110, 0x30, 0x130, 0x30,
                   0x110, 0x38, 0x130, 0x38);
        func_80018ED0(0x110, 0x30, 0x110, 0x38, (s16)w, 3, 0x40, (s32)w);
    }
}
