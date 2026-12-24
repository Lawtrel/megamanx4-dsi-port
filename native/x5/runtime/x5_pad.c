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
__attribute__((weak))
uint32_t x5_pad_read_buttons(int port) {
    uint32_t k;
    uint32_t b = 0;
    if (port != 0) return 0;
    k = (uint32_t)(~REG_KEYINPUT) & 0xFFFu;
    if (k & (1u << 0)) b |= 0x40u;   /* A -> CROSS */
    if (k & (1u << 1)) b |= 0x20u;   /* B -> CIRCLE */
    if (k & (1u << 2)) b |= 0x100u;  /* SELECT */
    if (k & (1u << 3)) b |= 0x800u;  /* START */
    if (k & (1u << 4)) b |= 0x2000u; /* RIGHT */
    if (k & (1u << 5)) b |= 0x8000u; /* LEFT */
    if (k & (1u << 6)) b |= 0x1000u; /* UP */
    if (k & (1u << 7)) b |= 0x4000u; /* DOWN */
    if (k & (1u << 8)) b |= 0x08u;   /* R -> R1 */
    if (k & (1u << 9)) b |= 0x04u;   /* L -> L1 */
    if (k & (1u << 10)) b |= 0x80u;  /* X -> SQUARE */
    if (k & (1u << 11)) b |= 0x10u;  /* Y -> TRIANGLE */
    return b;
}
