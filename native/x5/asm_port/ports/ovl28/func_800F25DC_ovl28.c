/* Ported from asm/us/rockx5/ovl28/ovl28_800F25DC.s (func_800F25DC_ovl28). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern s8 g_rematch_progress;
extern u8 D_800FDC10_ovl28[];
extern u8 D_800FDC14_ovl28[];
extern u8 D_800FE104_ovl28[];
extern u8 D_800764C0[];

extern void start_player_event(s32 arg0, s32 arg1);
extern void set_animation(u8* obj, s32 idx);
extern u8* find_free_visual_obj(void);
extern void load_palette(s32 idx, void* src, s32 count);

void func_800F25DC_ovl28(u8* arg0) {
    s32 i;
    s32 pal_a;
    s32 pal_b;
    s32 pal_off;
    s32 v0;
    s32 v1;
    u8* p;
    u8* prev;

    arg0[0] = 0x61;
    arg0[0x60] = 0x0A;
    arg0[0x67] = 0xFF;
    arg0[0x16] = 5;
    *(u8**)(arg0 + 0x30) = D_800FE104_ovl28;
    arg0[0x5C] = 0;
    arg0[0x62] = 0;
    *(u16*)(arg0 + 0x40) = 0;
    *(u8**)(arg0 + 0x54) = D_800FDC10_ovl28;
    arg0[0x15] = 0;
    arg0[0x3] = 0;
    *(u8**)(arg0 + 0x50) = D_800FDC14_ovl28;
    *(s32*)(arg0 + 0x68) = 0;
    *(u8**)(arg0 + 0x58) = D_800764C0;
    arg0[0x61] = 0;
    arg0[0x14] = g_Player[0x14];
    start_player_event(0x14, 0x40);
    *(u16*)(arg0 + 0xA) = 0x19D0;
    *(u16*)(arg0 + 0xE) = 0x240;
    *(u32*)(arg0 + 0x18) = *(u32*)(arg0 + 0x8);
    *(u32*)(arg0 + 0x1C) = *(u32*)(arg0 + 0xC);

    D_1F80004C.bytes[0x87] = 0;
    D_1F80004C.bytes[0x89] = 0;
    D_1F80004C.bytes[0x8A] = 0;
    D_1F80004C.bytes[0x8C] = 0;
    D_1F80004C.bytes[0x8D] = 0;

    if (g_rematch_progress != 0) {
        set_animation(arg0, 0x1F);
    } else {
        set_animation(arg0, 2);
    }

    pal_a = 0x130;
    pal_b = 0x131;
    pal_off = 0x260;
    *(s32*)(arg0 + 0x24) = (s32)0xFFF80000;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[4] = 1;
    arg0[5] = 2;
    arg0[6] = 0;
    arg0[7] = 0;
    arg0[0x9A] = 0;

    i = 0;
    prev = 0;
    do {
        p = find_free_visual_obj();
        if (p != 0) {
            p[0] = 0x71;
            p[1] = 0x13;
            p[2] = (u8)i;
            p[0x14] = arg0[0x14];
            *(u32*)(p + 0x38) = *(u32*)(arg0 + 0x38);
            *(u32*)(p + 0x3C) = *(u32*)(arg0 + 0x3C);
            *(u16*)(p + 0x40) = *(u16*)(arg0 + 0x40);
            load_palette(pal_a, D_1F800030 + pal_off, 1);
            load_palette(pal_b, D_1F800030 + pal_off, 1);
            v0 = pal_a;
            if (pal_a < 0) {
                v0 = i * 2 + 0x13F;
            }
            v1 = i + 0x98;
            if (v1 < 0) {
                v1 = i + 0x9F;
            }
            *(u16*)(p + 0x42) =
                (u16)((pal_a - ((v0 >> 4) * 0x10)) |
                      (((v1 >> 3) + 0x1E0) << 6));
            p[0x16] = 6;
            *(u8**)(p + 0x50) = arg0;
            if (i != 0) {
                *(u8**)(p + 0x5C) = prev;
            } else {
                *(u8**)(p + 0x5C) = arg0;
            }
            prev = p;
        }
        pal_a += 2;
        pal_b += 2;
        i++;
        pal_off += 0x40;
    } while (i < 3);
}
