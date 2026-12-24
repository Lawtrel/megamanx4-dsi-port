/* Native PSY-Q runtime services for Mega Man X5 (non-GPU/non-CD/non-thread).
 *
 * Every service is exported as x5svc_<PSY-Q name>, mirroring the HLE
 * behaviour in native/x5/emulator.py call_service():
 *
 *   PAD:
 *     PadInitDirect, PadStartCom, ChangeClearPAD, PadInfoMode, PadSetAct,
 *     PadSetActAlign, _padIntPad, _padIsVsync -> 0
 *     PadGetState -> 2
 *   Stream/DCT:
 *     StGetNext (fake header at 0x02F90100, unk8 at +8 = incremental counter,
 *       *r0 = DUMMY_RING_ADDR 0x02F90000 if r0!=0,
 *       *r1 = FAKE_HDR_ADDR 0x02F90100 if r1!=0, returns 0)
 *     StSetStream (resets str_frame, returns 0)
 *     StSetRing, StUnSetRing, StFreeRing, StCdInterrupt, DecDCTReset,
 *     DecDCTin, DecDCTout, DecDCToutCallback, DecDCTvlc -> 0
 *   SPU/Ss:
 *     SsVabTransCompleted -> 1
 *     SsVabTransBodyPartly -> r2
 *     SsUtGetVagAtr(r0,r1,r2,r3): if r3!=0 zero 0x20 bytes at r3, return 0
 *     SsInit/SsStart/SsEnd/SsQuit call the weak audio hooks and return 0
 *     SpuGetKeyStatus -> 0
 *     all other Ss*, Spu*, _Ss*, dmy_*, _Spu*, _spu_t, WaitEvent -> 0
 *   Events/card:
 *     OpenEvent -> incremental id starting at 1
 *     EnableEvent -> 1
 *     TestEvent -> 0
 *     ResetCallback, StopCallback, InitCARD, StartCARD, _bu_init,
 *     InitMemcards, _card_clear, _card_info, _card_load -> 0
 *   libc/math:
 *     memcpy/memset/strcpy (own implementations, return dst)
 *     printf, format, close, read, write, firstfile, nextfile -> 0
 *     open -> 0xFFFFFFFF (-1)
 *     rsin/rcos -> round(sin/cos(s32(a)*2*pi/4096)*4096) & 0xFFFFFFFF
 *     ratan2(y,x) -> round(atan2(s32(y),s32(x))*4096/(2*pi)) & 0xFFF
 *   misc:
 *     EnterCriticalSection, ExitCriticalSection, L_800EEFCC_ovl07 -> 0
 *
 * Almost all zero-returning services are simple wrappers around the same
 * `return 0` body.  If the bind table generator wants a single target, every
 * name listed above as -> 0 can be mapped to x5svc_ret0 (exported below);
 * individual x5svc_<Name> symbols are still provided for completeness.
 *
 * Weak platform hooks defined here (strong definitions in another TU win):
 *   x5_pad_read_buttons, x5_present_hook, x5_audio_hook_init/start/stop.
 * x5_cd_fs_* hooks live in x5_cd.c and are intentionally not defined here.
 */
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include "x5_psx.h"
#include "x5_services.h"
#include "memory_map.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* DSi extended-RAM scratch layout (also documented in memory_map.h when
 * present; keep local fallbacks so this file builds with older headers). */
#ifndef X5_CB_STACK_TOP
#define X5_CB_STACK_TOP 0x02F80000u
#endif
#ifndef X5_DUMMY_RING_ADDR
#define X5_DUMMY_RING_ADDR 0x02F90000u
#endif
#ifndef X5_FAKE_HDR_ADDR
#define X5_FAKE_HDR_ADDR 0x02F90100u
#endif

/* ------------------------------------------------------------- weak hooks -- */

__attribute__((weak))
uint32_t x5_pad_read_buttons(int port) {
    (void)port;
    return 0;
}

__attribute__((weak))
void x5_present_hook(uint32_t frame, int32_t mode) {
    (void)frame;
    (void)mode;
}

__attribute__((weak))
void x5_audio_hook_init(void) {
}

__attribute__((weak))
void x5_audio_hook_start(void) {
}

__attribute__((weak))
void x5_audio_hook_stop(void) {
}

/* Indirect calls keep strong platform overrides effective even though the
 * weak defaults are in this translation unit. */
static void x5_call_audio_init(void) {
    void (*volatile fn)(void) = x5_audio_hook_init;
    fn();
}
static void x5_call_audio_start(void) {
    void (*volatile fn)(void) = x5_audio_hook_start;
    fn();
}
static void x5_call_audio_stop(void) {
    void (*volatile fn)(void) = x5_audio_hook_stop;
    fn();
}

/* ------------------------------------------------------- service state --- */

static uint32_t x5_str_frame;
static uint32_t x5_event_next = 1;
static int x5_services_ready;

static void x5_write_fake_header(void) {
    volatile uint32_t *h =
        (volatile uint32_t *)(uintptr_t)X5_FAKE_HDR_ADDR;
    /* struct StHdr8130 layout from emulator.py:
     * pack("<IIIIHHII", 0, 0, 0x5A, 0, 0, 0x10, 0, 0)  (32 bytes) */
    h[0] = 0u;
    h[1] = 0u;
    h[2] = 0x5Au;
    h[3] = 0u;
    h[4] = 0x00100000u; /* u16 0 at +16, u16 0x10 at +18 (little endian) */
    h[5] = 0u;
    h[6] = 0u;
    h[7] = 0u;
}

static void x5_zero_dummy_ring(void) {
    volatile uint8_t *p =
        (volatile uint8_t *)(uintptr_t)X5_DUMMY_RING_ADDR;
    uint32_t i;
    for (i = 0; i < 0x100u; i++) p[i] = 0;
}

static void x5_services_state_init(void) {
    x5_str_frame = 0;
    x5_event_next = 1;
    x5_write_fake_header();
    x5_zero_dummy_ring();
    x5_services_ready = 1;
}

static void x5_services_ensure_init(void) {
    if (!x5_services_ready) x5_services_state_init();
}

void x5_services_reset(void) {
    x5_frame_reset();
    x5_services_state_init();
}

/* Common zero-return target (optional bind-table coalescing point). */
int32_t x5svc_ret0(void) {
    return 0;
}

#define X5_ZERO(name) \
    int32_t x5svc_##name(void) { return 0; }

/* --------------------------------------------------------------- PAD ----- */

X5_ZERO(PadInitDirect)
X5_ZERO(PadStartCom)
X5_ZERO(ChangeClearPAD)
X5_ZERO(PadInfoMode)
int32_t x5svc_PadGetState(void) { return 2; }
X5_ZERO(PadSetAct)
X5_ZERO(PadSetActAlign)
X5_ZERO(_padIntPad)
X5_ZERO(_padIsVsync)

/* ------------------------------------------------------- Stream / DCT ---- */

int32_t x5svc_StGetNext(uint32_t ring_ptr, uint32_t hdr_ptr) {
    x5_services_ensure_init();
    *(volatile uint32_t *)(uintptr_t)(X5_FAKE_HDR_ADDR + 8u) = x5_str_frame;
    x5_str_frame++;
    if (ring_ptr)
        *(volatile uint32_t *)(uintptr_t)ring_ptr = X5_DUMMY_RING_ADDR;
    if (hdr_ptr)
        *(volatile uint32_t *)(uintptr_t)hdr_ptr = X5_FAKE_HDR_ADDR;
    return 0;
}

int32_t x5svc_StSetStream(void) {
    x5_services_ensure_init();
    x5_str_frame = 0;
    return 0;
}

X5_ZERO(StSetRing)
X5_ZERO(StUnSetRing)
X5_ZERO(StFreeRing)
X5_ZERO(StCdInterrupt)
X5_ZERO(DecDCTReset)
X5_ZERO(DecDCTin)
X5_ZERO(DecDCTout)
X5_ZERO(DecDCToutCallback)
X5_ZERO(DecDCTvlc)

/* ----------------------------------------------------------- SPU / Ss ---- */

int32_t x5svc_SsVabTransCompleted(void) { return 1; }

int32_t x5svc_SsVabTransBodyPartly(uint32_t a, uint32_t b, uint32_t r2) {
    (void)a;
    (void)b;
    return (int32_t)r2;
}

int32_t x5svc_SsUtGetVagAtr(uint32_t a, uint32_t b, uint32_t c,
                            uint32_t r3) {
    (void)a;
    (void)b;
    (void)c;
    if (r3) {
        volatile uint8_t *p = (volatile uint8_t *)(uintptr_t)r3;
        uint32_t i;
        for (i = 0; i < 0x20u; i++) p[i] = 0;
    }
    return 0;
}

int32_t x5svc_SsInit(void) {
    x5_call_audio_init();
    return 0;
}
int32_t x5svc_SsStart(void) {
    x5_call_audio_start();
    return 0;
}
int32_t x5svc_SsEnd(void) {
    x5_call_audio_stop();
    return 0;
}
int32_t x5svc_SsQuit(void) {
    x5_call_audio_stop();
    return 0;
}

X5_ZERO(SpuGetKeyStatus)
X5_ZERO(SpuSetTransferMode)
X5_ZERO(SsIsEos)
X5_ZERO(SsSeqStop)
X5_ZERO(SsSepStop)
X5_ZERO(SsSepPlay)
X5_ZERO(SsSeqPlay)
X5_ZERO(SsSepClose)
X5_ZERO(SsSepOpenJ)
X5_ZERO(SsSepSetVol)
X5_ZERO(SsSeqCalledTbyT)
X5_ZERO(SsSetMVol)
X5_ZERO(SsSetMono)
X5_ZERO(SsSetSerialAttr)
X5_ZERO(SsSetSerialVol)
X5_ZERO(SsSetStereo)
X5_ZERO(SsSetTableSize)
X5_ZERO(SsSetTickMode)
X5_ZERO(SsUtKeyOffV)
X5_ZERO(SsUtKeyOnV)
X5_ZERO(SsUtReverbOff)
X5_ZERO(SsUtReverbOn)
X5_ZERO(SsUtSetReverbDepth)
X5_ZERO(SsUtSetReverbType)
X5_ZERO(SsUtSetVVol)
X5_ZERO(SsVabClose)
X5_ZERO(SsVabOpenHeadSticky)
X5_ZERO(WaitEvent)
X5_ZERO(_SpuIsInAllocateArea_)
X5_ZERO(_SsContMainVol)
X5_ZERO(_SsContRpn1)
X5_ZERO(_SsNoteOn)
X5_ZERO(_SsSetControlChange)
X5_ZERO(_SsSetProgramChange)
X5_ZERO(_spu_t)

X5_ZERO(dmy_SsContBankChange)
X5_ZERO(dmy_SsContDamper)
X5_ZERO(dmy_SsContDataEntry)
X5_ZERO(dmy_SsContExpression)
X5_ZERO(dmy_SsContExternal)
X5_ZERO(dmy_SsContNrpn1)
X5_ZERO(dmy_SsContNrpn2)
X5_ZERO(dmy_SsContPanpot)
X5_ZERO(dmy_SsContResetAll)
X5_ZERO(dmy_SsContRpn2)
X5_ZERO(dmy_SsGetMetaEvent)
X5_ZERO(dmy_SsSetNrpnVabAttr0)
X5_ZERO(dmy_SsSetNrpnVabAttr1)
X5_ZERO(dmy_SsSetNrpnVabAttr2)
X5_ZERO(dmy_SsSetNrpnVabAttr3)
X5_ZERO(dmy_SsSetNrpnVabAttr4)
X5_ZERO(dmy_SsSetNrpnVabAttr5)
X5_ZERO(dmy_SsSetNrpnVabAttr6)
X5_ZERO(dmy_SsSetNrpnVabAttr7)
X5_ZERO(dmy_SsSetNrpnVabAttr8)
X5_ZERO(dmy_SsSetNrpnVabAttr9)
X5_ZERO(dmy_SsSetNrpnVabAttr10)
X5_ZERO(dmy_SsSetNrpnVabAttr11)
X5_ZERO(dmy_SsSetNrpnVabAttr12)
X5_ZERO(dmy_SsSetNrpnVabAttr13)
X5_ZERO(dmy_SsSetNrpnVabAttr14)
X5_ZERO(dmy_SsSetNrpnVabAttr15)
X5_ZERO(dmy_SsSetNrpnVabAttr16)
X5_ZERO(dmy_SsSetNrpnVabAttr17)
X5_ZERO(dmy_SsSetNrpnVabAttr18)
X5_ZERO(dmy_SsSetNrpnVabAttr19)
X5_ZERO(dmy_SsSetPitchBend)

/* ---------------------------------------------------- Events / memory card */

int32_t x5svc_OpenEvent(void) {
    x5_services_ensure_init();
    return (int32_t)x5_event_next++;
}
int32_t x5svc_EnableEvent(void) { return 1; }
X5_ZERO(TestEvent)
X5_ZERO(ResetCallback)
X5_ZERO(StopCallback)
X5_ZERO(InitCARD)
X5_ZERO(StartCARD)
X5_ZERO(_bu_init)
X5_ZERO(InitMemcards)
X5_ZERO(_card_clear)
X5_ZERO(_card_info)
X5_ZERO(_card_load)

/* ----------------------------------------------------------- libc/math --- */

void *x5svc_memcpy(void *dst, const void *src, uint32_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    uint32_t i;
    for (i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *x5svc_memset(void *dst, int32_t c, uint32_t n) {
    uint8_t *d = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    uint32_t i;
    for (i = 0; i < n; i++) d[i] = v;
    return dst;
}

char *x5svc_strcpy(char *dst, const char *src) {
    uint32_t i;
    for (i = 0; i < 4096u; i++) {
        uint8_t c = (uint8_t)src[i];
        dst[i] = (char)c;
        if (c == 0) break;
    }
    return dst;
}

X5_ZERO(printf)
X5_ZERO(format)
X5_ZERO(close)
X5_ZERO(read)
X5_ZERO(write)
X5_ZERO(firstfile)
X5_ZERO(nextfile)

int32_t x5svc_open(void) {
    return -1; /* 0xFFFFFFFF */
}

int32_t x5svc_rsin(int32_t a) {
    double v = sin((double)a * 2.0 * M_PI / 4096.0) * 4096.0;
    return (int32_t)(uint32_t)(int64_t)round(v);
}

int32_t x5svc_rcos(int32_t a) {
    double v = cos((double)a * 2.0 * M_PI / 4096.0) * 4096.0;
    return (int32_t)(uint32_t)(int64_t)round(v);
}

int32_t x5svc_ratan2(int32_t y, int32_t x) {
    double v = atan2((double)y, (double)x) * 4096.0 / (2.0 * M_PI);
    int64_t r = (int64_t)round(v);
    return (int32_t)((uint32_t)r & 0xFFFu);
}

/* -------------------------------------------------------------- misc ----- */

X5_ZERO(EnterCriticalSection)
X5_ZERO(ExitCriticalSection)
X5_ZERO(L_800EEFCC_ovl07)
