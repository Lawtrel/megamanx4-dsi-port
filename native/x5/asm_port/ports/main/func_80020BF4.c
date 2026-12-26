/* Ported from asm/us/main/game_80020BF4.s (func_80020BF4).
 * Playthrough state handler 11: clears the 16-byte stage/substate table,
 * saves/restores g_playthrough_state bytes around load_stage, and boots the
 * first stage.
 */
#include "types.h"

extern u8 g_playthrough_state[];
extern void load_stage(void);

void func_80020BF4(u8* arg0) {
    s8 saved;
    u32 i;

    saved = (s8)g_playthrough_state[0x27];
    arg0[0] = 0x0C;
    for (i = 0; i < 0x10; i++) {
        arg0[0x26 + i] = 0;
    }
    g_playthrough_state[0x27] = (u8)saved;
    g_playthrough_state[0x26] = arg0[0x0C];
    arg0[0x0C] = 0x0F;
    arg0[0x0D] = 0;
    arg0[0x1D] = 0;
    arg0[0x1F] = 0;
    arg0[0x24] = 0;
    load_stage();
}
