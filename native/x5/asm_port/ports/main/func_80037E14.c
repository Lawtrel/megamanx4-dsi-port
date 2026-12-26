/* Ported from asm/us/main/game_80037E14.s (func_80037E14).
 * Horizontal dash/air-dash movement helper for the player object.
 */
#include "types.h"

extern void stop_sound(s32 a0, s32 a1);
extern void player_clear_dash(u8* arg0);
extern void move_object(u8* arg0);
extern s32 func_800306E0(u8* arg0);

static s32 func_80037E14_move(u8* arg0) {
    s32 tile;

    move_object(arg0);
    tile = func_800306E0(arg0);
    *(s32*)(arg0 + 0x8) = *(s32*)(arg0 + 0x18);
    if ((u32)((tile - 0x25) & 0xFF) < 0xB) {
        move_object(arg0);
        return 1;
    }
    return 0;
}

s32 func_80037E14(u8* arg0) {
    u8 timer;
    s32 r;
    u16 flags;

    timer = (u8)(arg0[0x85] - 1);
    arg0[0x85] = timer;
    if (timer != 0) {
        flags = *(u16*)(arg0 + 0x7C);
        if (flags & 0x103) {
            s32 mask = (arg0[0x15] != 0) ? 2 : 1;
            r = (flags & mask) != 0;
        } else {
            r = 1;
        }
    } else {
        r = 1;
    }

    if (r != 0) {
        stop_sound(1, 5);
        player_clear_dash(arg0);
        flags = *(u16*)(arg0 + 0x7C);
        r = 0;
        if (flags & 3) {
            if (flags & 2) {
                r = 1;
                *(s32*)(arg0 + 0x20) = -*(s32*)(arg0 + 0x134);
            } else {
                r = 2;
                *(s32*)(arg0 + 0x20) = *(s32*)(arg0 + 0x134);
            }
            if (!func_80037E14_move(arg0)) {
                r = 0;
            }
        }
        return r;
    }

    if (arg0[0x15] == 0) {
        r = 1;
        *(s32*)(arg0 + 0x20) = -*(s32*)(arg0 + 0x13C);
    } else {
        r = 2;
        *(s32*)(arg0 + 0x20) = *(s32*)(arg0 + 0x13C);
    }
    if (!func_80037E14_move(arg0)) {
        r = 0;
    }
    if (r != 0) {
        return r;
    }

    stop_sound(1, 5);
    player_clear_dash(arg0);
    flags = *(u16*)(arg0 + 0x7C);
    r = 0;
    if (flags & 3) {
        if (flags & 2) {
            r = 1;
            *(s32*)(arg0 + 0x20) = -*(s32*)(arg0 + 0x134);
        } else {
            r = 2;
            *(s32*)(arg0 + 0x20) = *(s32*)(arg0 + 0x134);
        }
        if (!func_80037E14_move(arg0)) {
            r = 0;
        }
    }
    return r;
}
