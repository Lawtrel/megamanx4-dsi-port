/* Ported from asm/us/main/game_80026CAC.s (func_80026CAC).
 * Sprite/tile batch builder for background objects: writes 2D polygons and
 * TPAGE primitives into the per-buffer scratchpad list.
 */
#include "types.h"
#include "addr.h"
#include "mmx5/globals.h"

extern X4_P_TAG* D_80091C50[2][4][8];
extern u16 D_800718D0[];

void func_80026CAC(u8* p, s32 n) {
    s16 dx;
    s16 dy;
    u8 flip;
    u16 base_tile;
    u8* pbase;
    u8* base;
    u8* ent;
    u8* f;
    u16 count;
    u8* poly;
    u8* tpage;
    u32 layer;
    u32 slot_off;
    X4_P_TAG** slot;
    X4_P_TAG* old;

    if (((s8*)p)[0x14] < 0) {
        dx = *(s16*)(p + 0xA);
        dy = *(s16*)(p + 0xE);
    } else {
        u8* bg = (u8*)&background_objects.bg[((s8*)p)[0x14]];
        dx = (s16)(*(u16*)(p + 0xA) - *(u16*)(bg + 0xA));
        dy = (s16)(*(u16*)(p + 0xE) - *(u16*)(bg + 0xE));
    }

    poly = D_1F800100;
    tpage = D_1F800104;
    pbase = D_1F80001C.bytes;
    base = pbase + *(u32*)(pbase + ((u32)n << 2));
    ent = base + ((u32)p[0x47] << 2);
    count = *(u16*)ent;
    f = base + ((u32)(*(u16*)(ent + 2)) << 2);
    flip = p[0x15];
    base_tile = *(u16*)(p + 0x40);

    while (count != 0) {
        u8 attr = f[0];
        s16 fx = (s8)f[2];
        s16 x0;
        s16 x1;
        s16 y0;
        s16 y1;
        u32 tile;
        u16 clut;
        u32 code;

        if (flip == 0) {
            x0 = (s16)(fx + dx);
            x1 = (s16)(fx + 16 + dx);
        } else {
            x0 = (s16)(-(fx + 16) + dx);
            x1 = (s16)(-fx + dx);
        }
        y0 = (s16)(dy + (s8)f[3]);
        y1 = (s16)(y0 + 16);
        tile = (u16)((((attr & 3) << 8) | f[1]) + base_tile);
        clut = D_800718D0[(attr & 0xC) >> 2];

        if (attr & 0x80) {
            u32 vb;
            u8 vt;
            u8 ul;
            u8 ur;

            poly[3] = 9;
            poly[7] = (p[0] & 0x10) ? 0x2F : 0x2D;
            vb = ((tile & 0xF0) - 1) & 0xFF;
            vt = (u8)(vb + 0x10);
            *(u16*)(poly + 0xE) = clut;
            *(u16*)(poly + 0x16) = (u16)((tile >> 8) | 0x20);
            if (vb == 0xFF) {
                vb = 0;
                y1 = (s16)(y1 - 1);
            }
            if ((attr & 0x40) == flip) {
                ul = (u8)(tile << 4);
                ur = (u8)(ul + 0x10);
                if (ur == 0) {
                    ur = 0xFF;
                    x1 = (s16)(x1 - 1);
                }
            } else {
                ur = (u8)((tile << 4) - 1);
                ul = (u8)(ur + 0x10);
                if (ur == 0xFF) {
                    ur = 0;
                    x1 = (s16)(x1 - 1);
                }
            }
            *(u16*)(poly + 0x8) = x0;
            *(u16*)(poly + 0xA) = y0;
            *(u16*)(poly + 0x10) = x1;
            *(u16*)(poly + 0x12) = y0;
            *(u16*)(poly + 0x18) = x0;
            *(u16*)(poly + 0x1A) = y1;
            *(u16*)(poly + 0x20) = x1;
            *(u16*)(poly + 0x22) = y1;
            poly[0xC] = ul;
            poly[0xD] = vt;
            poly[0x14] = ur;
            poly[0x15] = vt;
            poly[0x1C] = ul;
            poly[0x1D] = (u8)vb;
            poly[0x24] = ur;
            poly[0x25] = (u8)vb;
            code = 0xE1000020;
        } else if ((attr & 0x40) == flip) {
            u8 vt = (u8)(tile & 0xF0);

            poly[3] = 3;
            poly[7] = (p[0] & 0x10) ? 0x7F : 0x7D;
            poly[0xC] = (u8)(tile << 4);
            *(u16*)(poly + 0xE) = clut;
            *(u16*)(poly + 0x8) = x0;
            *(u16*)(poly + 0xA) = y0;
            poly[0xD] = vt;
            code = (tile >> 8) | 0xE1000020;
        } else {
            u8 vt = (u8)(tile & 0xF0);
            u8 ul;
            u8 ur;
            u8 vb;

            poly[3] = 9;
            poly[7] = (p[0] & 0x10) ? 0x2F : 0x2D;
            ur = (u8)((tile << 4) - 1);
            ul = (u8)(ur + 0x10);
            *(u16*)(poly + 0x16) = (u16)((tile >> 8) | 0x20);
            *(u16*)(poly + 0xE) = clut;
            if (ur == 0xFF) {
                ur = 0;
                x1 = (s16)(x1 - 1);
            }
            vb = (u8)(vt + 0x10);
            if (vb == 0) {
                vb = 0xFF;
                y1 = (s16)(y1 - 1);
            }
            *(u16*)(poly + 0x8) = x0;
            *(u16*)(poly + 0xA) = y0;
            *(u16*)(poly + 0x10) = x1;
            *(u16*)(poly + 0x12) = y0;
            *(u16*)(poly + 0x18) = x0;
            *(u16*)(poly + 0x1A) = y1;
            *(u16*)(poly + 0x20) = x1;
            *(u16*)(poly + 0x22) = y1;
            poly[0xC] = ul;
            poly[0xD] = vt;
            poly[0x14] = ur;
            poly[0x15] = vt;
            poly[0x1C] = ul;
            poly[0x1D] = vb;
            poly[0x24] = ur;
            poly[0x25] = vb;
            code = 0xE1000020;
        }

        *(u32*)(tpage + 4) = code;
        tpage[3] = 1;
        *(u32*)tpage = (*(u32*)tpage & 0xFF000000) |
                       ((u32)poly & 0xFFFFFF);
        *(u32*)poly = (*(u32*)poly & 0xFF000000) |
                      ((u32)(tpage + 8) & 0xFFFFFF);
        poly += 0x28;
        tpage += 8;
        count--;
        f += 4;
    }

    layer = p[0x16];
    slot_off = ((layer & 0xF) << 2) + ((layer >> 4) << 5) +
               ((u32)D_1F800000 << 7);
    slot = (X4_P_TAG**)((u8*)D_80091C50 + slot_off);
    old = *slot;
    old->tag = (old->tag & 0xFF000000) | ((u32)D_1F800104 & 0xFFFFFF);
    *slot = (X4_P_TAG*)(poly - 0x28);
    D_1F800100 = poly;
    D_1F800104 = tpage;
}
