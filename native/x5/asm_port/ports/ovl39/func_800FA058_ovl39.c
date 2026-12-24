/* Ported from asm/us/rockx5/ovl39/130858.s (func_800FA058_ovl39). */
#include "types.h"
#include "addr.h"

extern u8 g_Player[];
extern u8 D_800766A0[];
extern u8 D_800FEAC4_ovl39[];
extern u8 D_800D1C31;
extern void load_palette(s32 idx, void* src, s32 count);
extern void start_player_event(s32 arg0, s32 arg1);
extern s32 random_byte(void);

void func_800FA058_ovl39(u8* arg0) {
    u8* ctx;
    s32 r;

    arg0[0x5C] = 0;
    arg0[0x16] = 5;
    arg0[3] = 0;
    arg0[0x63] = 0;
    *(u8**)(arg0 + 0x58) = D_800766A0;
    arg0[0] = 0x61;
    *(u16*)(arg0 + 0x40) = 0;
    arg0[0x14] = g_Player[0x14];
    load_palette(0x13C, D_1F800030 + 0x180, 4);
    *(u8**)(arg0 + 0x30) = D_800FEAC4_ovl39;
    *(u16*)(arg0 + 0x42) = 0x7CCC;
    *(u16*)(arg0 + 0xA) = 0x122E;
    *(u16*)(arg0 + 0xE) = 0x79C;
    arg0[0x61] = 0;
    *(u32*)(arg0 + 0x54) = 0;
    arg0[0x47] = 0x1E;
    D_800D1C31 = 2;
    ctx = D_1F80004C.bytes;
    ctx[0x85] = 0;
    start_player_event(0x14, g_Player[0x15]);
    arg0[4] = 1;
    arg0[5] = 2;
    arg0[6] = 0;
    arg0[7] = 0;
    ctx = D_1F80004C.bytes;
    ctx[0x86] = 0;
    ctx[0x87] = 0;
    ctx[0x88] = 0;
    ctx[0x89] = 0;
    ctx[0x8A] = 0;
    ctx[0x84] = 0;
    ctx[0x8F] = 0;
    ctx[0x8C] = 0;
    ctx[0x90] = 0;
    r = (random_byte() & 1) + 2;
    ctx = D_1F80004C.bytes;
    ctx[0x8E] = (u8)r;
    ctx[0x8D] = (u8)r;
}
