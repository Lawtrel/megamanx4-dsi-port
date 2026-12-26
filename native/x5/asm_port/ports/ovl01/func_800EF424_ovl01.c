/* Ported from asm/us/rockx5/ovl01/ovl01_800EF424.s (func_800EF424_ovl01).
 * Initializes the stage-intro object and advances the intro sequence unless
 * the playthrough state has already reached the final intro step.
 */
#include "types.h"

extern u8 background_objects[];
extern u8 g_playthrough_state[];
extern void func_800EF158_ovl01(u8* arg0);

void func_800EF424_ovl01(u8* arg0) {
    arg0[0x1C] = 0xA0;
    *(s32*)(arg0 + 0x14) = 0x80000;
    arg0[0x18] = 0;
    arg0[4] = (u8)(arg0[4] + 1);
    background_objects[0xF5] = 2;
    background_objects[0xF6] = 3;
    arg0[0x1D] = 0;
    if ((s8)g_playthrough_state[0x1D] == 2) {
        background_objects[0xF5] = 4;
        background_objects[0xF6] = 5;
        arg0[0x1D] = 3;
    }
    if ((s8)g_playthrough_state[0x1D] >= 3) {
        arg0[4] = (u8)(arg0[4] + 1);
        return;
    }
    func_800EF158_ovl01(arg0);
}
