/* Ported from asm/us/main/game_80037E14.s (func_80038008).
 * Vertical dash/wall-cling movement helper for the player object.
 */
#include "types.h"

extern void stop_sound(s32 a0, s32 a1);
extern void player_clear_dash(u8* arg0);
extern void move_object(u8* arg0);
extern s32 func_800306E0(u8* arg0);

static s32 func_80038008_move(u8* arg0) {
    s32 tile;

    move_object(arg0);
    tile = func_800306E0(arg0);
    *(s32*)(arg0 + 0xC) = *(s32*)(arg0 + 0x1C);
    if (tile == 0x2E) {
        move_object(arg0);
        return 1;
    }
    return 0;
}

s32 func_80038008(u8* arg0) {
    u8 timer;
    s32 r;
    u16 flags;

    timer = (u8)(arg0[0x85] - 1);
    arg0[0x85] = timer;
    if (timer != 0) {
        s32 mask;

        flags = *(u16*)(arg0 + 0x7C);
        mask = (*(s32*)(arg0 + 0x24) < 0) ? 8 : 4;
        r = (flags & mask) == 0;
    } else {
        r = 1;
    }

    if (r != 0) {
        stop_sound(1, 5);
        player_clear_dash(arg0);
        flags = *(u16*)(arg0 + 0x7C);
        r = 0;
        if (flags & 0xC) {
            if (flags & 4) {
                r = 1;
                *(s32*)(arg0 + 0x24) = *(s32*)(arg0 + 0x138);
            } else {
                r = 2;
                *(s32*)(arg0 + 0x24) = -*(s32*)(arg0 + 0x138);
            }
            if (!func_80038008_move(arg0)) {
                r = 0;
            }
        }
        return r;
    }

    if (*(s32*)(arg0 + 0x24) > 0) {
        r = 1;
    } else {
        r = 2;
    }
    if (!func_80038008_move(arg0)) {
        r = 0;
    }
    if (r != 0) {
        return r;
    }

    stop_sound(1, 5);
    player_clear_dash(arg0);
    flags = *(u16*)(arg0 + 0x7C);
    r = 0;
    if (flags & 0xC) {
        if (flags & 4) {
            r = 1;
            *(s32*)(arg0 + 0x24) = *(s32*)(arg0 + 0x138);
        } else {
            r = 2;
            *(s32*)(arg0 + 0x24) = -*(s32*)(arg0 + 0x138);
        }
        if (!func_80038008_move(arg0)) {
            r = 0;
        }
    }
    return r;
}
