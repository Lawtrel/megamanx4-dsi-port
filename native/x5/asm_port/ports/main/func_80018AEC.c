/* Ported from asm/us/main/game_80018AEC.s (func_80018AEC).
 * Sprite batch builder using either the high-RAM object table (arg5 == -1)
 * or the pointer table at scratchpad 0x3C. Emits 3- or 9-word polygon packets
 * and TPAGE tags, then links the whole batch into D_80091C50 slot 0x14.
 */
#include "types.h"
#include "addr.h"

extern X4_P_TAG* D_80091C50[2][4][8];

void func_80018AEC(u8 arg0, s16 arg1, s16 arg2, s32 arg3, s32 arg4, s32 arg5) {
    u8* base;
    u8* ent;
    u8* f;
    u8* poly;
    u8* tpage;
    u8* slotp;
    u8* old;
    u16 count;
    s32 q;
    u32 palette;
    u32 tile_base;

    if (arg5 == -1) {
        base = D_801F3000 + D_801F300C;
    } else {
        u8* table = *(u8**)(x5_scratchpad + 0x3C);
        base = table + *(u32*)(table + ((u32)arg5 << 2));
    }

    ent = base + (((u32)arg0 & 0xFF) << 2);
    count = *(u16*)ent;
    f = base + ((u32)*(u16*)(ent + 2) << 2);

    q = arg3;
    if (q < 0) {
        q += 0xF;
    }
    q >>= 4;
    palette = (u32)((arg3 - (q << 4)) | ((q + 0x1E0) << 6));
    tile_base = (u32)(((arg4 << 8) + 0x1D00) & 0xFFFF);

    poly = D_1F800100;
    tpage = D_1F800104;

    if (count != 0) {
        do {
            u8 attr;
            s8 fx;
            s8 fy;
            s16 x0;
            s16 x1;
            s16 y0;
            s16 y1;
            u32 tile;
            u16 clut;
            u32 code;

            attr = f[0];
            fx = (s8)f[2];
            fy = (s8)f[3];
            x0 = (s16)(fx + arg1);
            x1 = (s16)(fx + 0x10 + arg1);
            y0 = (s16)(fy + arg2);
            y1 = (s16)(fy + 0x10 + arg2);
            tile = ((u32)(f[1] | ((attr & 3) << 8)) + tile_base) & 0xFFFF;
            clut = (u16)(palette + ((attr & 0xC) >> 2));

            if (attr & 0x80) {
                u8 vb = (u8)((tile & 0xF0) - 1);
                u8 vt = (u8)(vb + 0x10);
                u8 ul;
                u8 ur;

                poly[3] = 9;
                poly[7] = 0x2D;
                *(u16*)(poly + 0xE) = clut;
                *(u16*)(poly + 0x16) = (u16)((tile >> 8) | 0x20);
                if (vb == 0xFF) {
                    vb = 0;
                    y1 = (s16)(y1 - 1);
                }
                if (!(attr & 0x40)) {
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
                poly[0x1D] = vb;
                poly[0x24] = ur;
                poly[0x25] = vb;
                code = 0xE1000020;
            } else {
                u8 vt = (u8)(tile & 0xF0);

                if (attr & 0x40) {
                    u8 ur = (u8)((tile << 4) - 1);
                    u8 ul = (u8)(ur + 0x10);
                    u8 vb = (u8)(vt + 0x10);

                    poly[3] = 9;
                    poly[7] = 0x2D;
                    *(u16*)(poly + 0x16) = (u16)((tile >> 8) | 0x20);
                    *(u16*)(poly + 0xE) = clut;
                    if (ur == 0xFF) {
                        ur = 0;
                        x1 = (s16)(x1 - 1);
                    }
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
                } else {
                    poly[3] = 3;
                    poly[7] = 0x7D;
                    poly[0xC] = (u8)(tile << 4);
                    poly[0xD] = vt;
                    *(u16*)(poly + 0xE) = clut;
                    *(u16*)(poly + 0x8) = x0;
                    *(u16*)(poly + 0xA) = y0;
                    code = (tile >> 8) | 0xE1000020;
                }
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
        } while (count != 0);
    }

    slotp = (u8*)D_80091C50 + ((u32)D_1F800000 << 7) + 0x14;
    old = *(u8**)slotp;
    *(u32*)old = (*(u32*)old & 0xFF000000) |
                 ((u32)D_1F800104 & 0xFFFFFF);
    *(u8**)slotp = poly - 0x28;
    D_1F800100 = poly;
    D_1F800104 = tpage;
}
