/* NDS hardware PAD hook for the native X5 runtime.
 *
 * The PSY-Q PAD service entry points (x5svc_PadInitDirect, PadStartCom,
 * ChangeClearPAD, PadInfoMode, PadGetState, PadSetAct, PadSetActAlign,
 * _padIntPad, _padIsVsync) and the weak default x5_pad_read_buttons() live in
 * x5_services.c.  This translation unit provides a weak NDS key-input
 * implementation for standalone builds; x5_main.c defines the strong
 * platform hook (including X5_AUTO_INPUT) for the DSi package.
 */
#include <nds.h>
#include <stdint.h>
#include "x5_psx.h"

/* Raw NDS key register is active-low, one bit per key:
 * A B SELECT START RIGHT LEFT UP DOWN R L X Y */
static const uint16_t x5_pad_lo[16] = {
    0x0000, 0x0040, 0x0020, 0x0060, 0x0100, 0x0140, 0x0120, 0x0160,
    0x0800, 0x0840, 0x0820, 0x0860, 0x0900, 0x0940, 0x0920, 0x0960
};
static const uint16_t x5_pad_mid[16] = {
    0x0000, 0x2000, 0x8000, 0xA000, 0x1000, 0x3000, 0x9000, 0xB000,
    0x4000, 0x6000, 0xC000, 0xE000, 0x5000, 0x7000, 0xD000, 0xF000
};
static const uint16_t x5_pad_hi[16] = {
    0x0000, 0x0008, 0x0004, 0x000C, 0x0080, 0x0088, 0x0084, 0x008C,
    0x0010, 0x0018, 0x0014, 0x001C, 0x0090, 0x0098, 0x0094, 0x009C
};

__attribute__((weak))
uint32_t x5_pad_read_buttons(int port) {
    uint32_t k;
    if (port != 0) return 0;
    k = (uint32_t)(~REG_KEYINPUT) & 0xFFFu;
    return (uint32_t)x5_pad_lo[k & 15u] |
           (uint32_t)x5_pad_mid[(k >> 4) & 15u] |
           (uint32_t)x5_pad_hi[(k >> 8) & 15u];
}
