/* Ported from asm/us/main/game_80046608.s (func_80046608). */
#include "types.h"
#include "addr.h"

extern u8 D_8007B40C[];
extern u8 D_80076F8C[];
extern u8 D_80076F90[];
extern u8 g_Player[];

extern s32 random_byte(void);
extern s32 play_sound(s32, s32, s32);
extern void func_80045D44(u8*, u8*, s8);
extern void set_velocity_from_angle(u8*, s32);
extern void set_animation(u8*, s32);
extern u8* player_spawn_visual(s8, s8, s8, s32);

void func_80046608(u8* arg0) {
    u8* base;
    u8* child;
    s32 r;
    u32 vx;
    u32 vy;

    arg0[3] = 1;
    base = D_1F800014;
    *(u8**)(arg0 + 0x38) = base + *(s32*)(base + 8);
    base = D_1F80001C.bytes;
    *(u8**)(arg0 + 0x30) = D_8007B40C;
    *(u16*)(arg0 + 0x40) = 0x520;
    *(u16*)(arg0 + 0x42) = 0x7801;
    arg0[0x16] = 0;
    *(u8**)(arg0 + 0x3C) = base + *(s32*)(base + 0x28);
    *(u8**)(arg0 + 0x68) = D_80076F90;
    *(u8**)(arg0 + 0x50) = D_80076F8C;
    arg0[0x64] = 1;
    arg0[0x15] = g_Player[0x15];
    func_80045D44(arg0, g_Player, (s8)arg0[1]);
    r = random_byte() & 0xF;
    if (r < 5) {
        set_velocity_from_angle(arg0, 2);
    } else if (r < 0xB) {
        set_velocity_from_angle(arg0, 0);
    } else {
        set_velocity_from_angle(arg0, 0x1E);
    }
    vx = (u32)*(s32*)(arg0 + 0x20) << 3;
    vy = (u32)*(s32*)(arg0 + 0x24) << 3;
    *(s32*)(arg0 + 0x20) = (s32)vx;
    *(s32*)(arg0 + 0x24) = (s32)vy;
    if (arg0[0x15] == 0) {
        *(s32*)(arg0 + 0x20) = (s32)(0u - vx);
    }
    *(s32*)(arg0 + 0x28) = 0;
    *(s32*)(arg0 + 0x2C) = 0;
    set_animation(arg0, 0);
    play_sound(1, 0x15, (s32)arg0);
    arg0[4] = (u8)(arg0[4] + 1);
    child = player_spawn_visual(1, 5, 0, (s32)arg0);
    if (child != 0) {
        child[3] = 1;
        *(u32*)(child + 0x38) = *(u32*)(arg0 + 0x38);
        *(u32*)(child + 0x3C) = *(u32*)(arg0 + 0x3C);
        *(u32*)(child + 0x30) = *(u32*)(arg0 + 0x30);
        *(u16*)(child + 0x40) = *(u16*)(arg0 + 0x40);
        *(u16*)(child + 0x42) = *(u16*)(arg0 + 0x42);
        child[0x16] = arg0[0x16];
        set_animation(child, 1);
    }
}
