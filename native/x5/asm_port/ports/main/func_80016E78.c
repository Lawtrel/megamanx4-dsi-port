/* Ported from asm/us/main/game_80016E78.s (func_80016E78).
 * Sprite batch builder: walks a 4-byte-per-entry tile table in the high-RAM
 * object area and emits 3- or 9-word polygon packets plus TPAGE tags into the
 * current scratchpad list, linking each primitive into D_8009E794->0x9C.
 */
#include "types.h"
#include "addr.h"

extern u8* D_8009E794;

void func_80016E78(u32 arg0, s16 arg1, s16 arg2, u32 arg3, u8* limit) {
    u8* base;
    u8* ent;
    u8* f;
    u8* poly;
    u8* tpage;
    u16 count;
    u32 palette;

    poly = D_1F800100;
    tpage = D_1F800104;

    base = D_801F3000 + D_801F300C;
    ent = base + ((arg0 & 0xFF) << 2);
    count = *(u16*)ent;
    f = base + ((u32)*(u16*)(ent + 2) << 2);

    palette = (arg3 & 0xF) |
              ((((arg3 & 0xFF) >> 4) + 0x1E0) << 6);

    if (count != 0) {
        for (;;) {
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

            if ((u32)poly >= (u32)limit) {
                return;
            }

            attr = f[0];
            fx = (s8)f[2];
            fy = (s8)f[3];
            x0 = (s16)(fx + arg1);
            x1 = (s16)(fx + 0x10 + arg1);
            y0 = (s16)(fy + arg2);
            y1 = (s16)(fy + 0x10 + arg2);
            tile = (u32)(f[1] | ((attr & 3) << 8)) + 0x1D00;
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
            *(u32*)poly = (*(u32*)poly & 0xFF000000) |
                          (*(u32*)(D_8009E794 + 0x9C) & 0xFFFFFF);
            *(u32*)(D_8009E794 + 0x9C) =
                (*(u32*)(D_8009E794 + 0x9C) & 0xFF000000) |
                ((u32)tpage & 0xFFFFFF);

            tpage += 8;
            poly += 0x28;
            f += 4;
            count--;
            if (count == 0) {
                break;
            }
        }
    }

    D_1F800100 = poly;
    D_1F800104 = tpage;
}
