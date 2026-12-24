/* Ported from asm/us/rockx5/ovl28/ovl28_800F7578.s (func_800F7578_ovl28). */
#include "types.h"
#include "addr.h"

extern u8 g_playthrough_state[];
extern u8 background_objects[];
extern u8 g_Player[];
extern u8 D_800FE63C_ovl28[];
extern u8 D_800FE37C_ovl28[];
extern u8 D_800FE380_ovl28[];
extern u8 D_80076560[];
extern void load_palette(s32 idx, void* src, s32 count);
extern void func_80024548(s32 arg0);
extern void start_player_event(s32 arg0, s32 arg1);
extern u8* find_free_visual_obj(void);

void func_800F7578_ovl28(u8* arg0) {
    s32 i;
    s32 tile;
    s32 q;
    u8* child;
    u8* prev;

    load_palette(0x13C, D_1F800030, 3);
    *(u16*)(arg0 + 0x40) = 0x140;
    *(u8**)(arg0 + 0x30) = D_800FE63C_ovl28;
    arg0[0x16] = 5;
    *(u8**)(arg0 + 0x50) = D_800FE37C_ovl28;
    *(u8**)(arg0 + 0x54) = D_800FE380_ovl28;
    *(u8**)(arg0 + 0x58) = D_80076560;
    *(u16*)(arg0 + 0xA) = 0x1A00;
    arg0[0x15] = 0;
    arg0[0x67] = 0;
    arg0[3] = 0;
    *(s32*)(arg0 + 0x68) = 0;
    arg0[0x62] = 0;
    arg0[0x61] = 0;
    *(u16*)(arg0 + 0xE) = 0x220;
    *(s32*)(arg0 + 0x20) = 0;
    *(s32*)(arg0 + 0x24) = 0;
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    arg0[0x5C] = 0;
    arg0[0x14] = g_Player[0x14];
    arg0[0x60] = ((s8)arg0[2] != 0) ? 0xC : 0xA;
    g_playthrough_state[0x25] = 0;
    *(u8**)(g_playthrough_state + 0x20) = arg0;
    g_playthrough_state[0xA2] = ((s8)arg0[2] != 0) ? 0x60 : 0x30;
    func_80024548(1);
    arg0[0x84] = 0;
    *(s32*)(arg0 + 0x88) = 0;
    *(s32*)(arg0 + 0x8C) = 0;
    start_player_event(0x14, 0x40);
    *(s32*)(arg0 + 0x90) = (s8)background_objects[0x48];
    background_objects[0x48] = 1;
    arg0[5] = 2;
    arg0[0x9A] = 0;
    arg0[4] = (u8)(arg0[4] + 1);

    prev = 0;
    tile = 0x130;
    for (i = 0; i < 3; i++) {
        child = find_free_visual_obj();
        if (child != 0) {
            child[0] = 0x51;
            child[1] = 0x14;
            child[2] = (u8)i;
            child[0x14] = arg0[0x14];
            *(s32*)(child + 0x38) = *(s32*)(arg0 + 0x38);
            *(s32*)(child + 0x3C) = *(s32*)(arg0 + 0x3C);
            *(u16*)(child + 0x40) = *(u16*)(arg0 + 0x40);
            load_palette(tile, D_1F800030 + (i << 5), 1);
            q = (tile < 0) ? (i + 0x13F) : tile;
            q >>= 4;
            *(u16*)(child + 0x42) =
                (u16)((tile - (q << 4)) | ((q + 0x1E0) << 6));
            child[0x16] = 6;
            *(u8**)(child + 0x50) = arg0;
            *(u8**)(child + 0x5C) = (i != 0) ? prev : arg0;
            prev = child;
        }
        tile += 1;
    }
}
