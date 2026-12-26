/* Host test for x5_services.c and the x5_frame.c VSync/CD-callback logic.
 *
 * The ARM/Thumb assembly (x5_frame_asm.S) cannot run on the host, so this
 * test exercises the C state machines directly:
 *   - service return values/constants, stream fake header/counter,
 *     SsUtGetVagAtr, libc/math, OpenEvent ids, reset state;
 *   - x5_vsync_step / x5_cb_next frame advancement, pad bytes D_800D51A0,
 *     presentation hook calls, callback budget and pending callback checks;
 *   - weak hook overrides (pad, present, audio) from this test TU.
 *
 * Fixed DSi addresses 0x02F80000..0x02FC0000 are mapped with mmap(MAP_FIXED)
 * so the 32-bit pointer writes in StGetNext/reset are valid on x86_64.
 *
 * Build (from native/x5/runtime/tests):
 *   gcc -O0 -fno-builtin -I.. test_services_host.c ../x5_services.c \
 *       ../x5_frame.c -lm -o test_services_host
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <sys/mman.h>
#include <unistd.h>

#include "x5_psx.h"
#include "x5_services.h"

#define FAKE_HDR_ADDR 0x02F90100u
#define DUMMY_RING_ADDR 0x02F90000u
#define TEST_SCRATCH 0x02F90300u

/* Game global normally provided by the linked main module. */
volatile uint8_t D_800D51A0[4];

/* Defined in x5_frame_asm.S on the target. */
uint32_t x5_vsync_stack_depth;

/* --- test hooks satisfying x5_frame.c / overriding weak x5_services.c --- */
static uint32_t test_buttons;
static uint32_t pad_calls;
uint32_t x5_pad_read_buttons(int port) {
    assert(port == 0);
    pad_calls++;
    return test_buttons;
}

static uint32_t present_calls;
static uint32_t present_frames[16];
static int32_t present_modes[16];
void x5_present_hook(uint32_t frame, int32_t mode) {
    if (present_calls < 16) {
        present_frames[present_calls] = frame;
        present_modes[present_calls] = mode;
    }
    present_calls++;
}

static int audio_init_calls, audio_start_calls, audio_stop_calls;
void x5_audio_hook_init(void) { audio_init_calls++; }
void x5_audio_hook_start(void) { audio_start_calls++; }
void x5_audio_hook_stop(void) { audio_stop_calls++; }

/* --- CD callback hooks (normally in x5_cd.c) --- */
static int cd_pending;
static uintptr_t cd_cb;
int x5_cd_callback_pending(void) { return cd_pending; }
uintptr_t x5_cd_callback_get(void) { return cd_cb; }

/* Prototypes not exposed in x5_services.h (all x5svc_* entry points). */
int32_t x5svc_ret0(void);
int32_t x5svc_PadInitDirect(void);
int32_t x5svc_PadStartCom(void);
int32_t x5svc_ChangeClearPAD(void);
int32_t x5svc_PadInfoMode(void);
int32_t x5svc_PadGetState(void);
int32_t x5svc_PadSetAct(void);
int32_t x5svc_PadSetActAlign(void);
int32_t x5svc__padIntPad(void);
int32_t x5svc__padIsVsync(void);
int32_t x5svc_StGetNext(uint32_t ring_ptr, uint32_t hdr_ptr);
int32_t x5svc_StSetStream(void);
int32_t x5svc_StSetRing(void);
int32_t x5svc_StUnSetRing(void);
int32_t x5svc_StFreeRing(void);
int32_t x5svc_StCdInterrupt(void);
int32_t x5svc_DecDCTReset(void);
int32_t x5svc_DecDCTin(void);
int32_t x5svc_DecDCTout(void);
int32_t x5svc_DecDCToutCallback(void);
int32_t x5svc_DecDCTvlc(void);
int32_t x5svc_SsVabTransCompleted(void);
int32_t x5svc_SsVabTransBodyPartly(uint32_t a, uint32_t b, uint32_t r2);
int32_t x5svc_SsUtGetVagAtr(uint32_t a, uint32_t b, uint32_t c, uint32_t r3);
int32_t x5svc_SsInit(void);
int32_t x5svc_SsStart(void);
int32_t x5svc_SsEnd(void);
int32_t x5svc_SsQuit(void);
int32_t x5svc_SpuGetKeyStatus(uint32_t mask);
int32_t x5svc_SpuSetTransferMode(int32_t mode);
int32_t x5svc_SsSetMVol(void);
int32_t x5svc_WaitEvent(void);
int32_t x5svc__SpuIsInAllocateArea_(void);
int32_t x5svc__spu_t(void);
int32_t x5svc_dmy_SsContBankChange(void);
int32_t x5svc_dmy_SsSetNrpnVabAttr19(void);
int32_t x5svc_ResetCallback(void);
int32_t x5svc_InitCARD(void);
int32_t x5svc_InitMemcards(void);
void *x5svc_memcpy(void *dst, const void *src, uint32_t n);
void *x5svc_memset(void *dst, int32_t c, uint32_t n);
char *x5svc_strcpy(char *dst, const char *src);
int32_t x5svc_printf(void);
int32_t x5svc_rsin(int32_t a);
int32_t x5svc_rcos(int32_t a);
int32_t x5svc_ratan2(int32_t y, int32_t x);
int32_t x5svc_EnterCriticalSection(void);
int32_t x5svc_ExitCriticalSection(void);
int32_t x5svc_L_800EEFCC_ovl07(void);

static uint32_t rd32(uint32_t a) {
    return *(volatile uint32_t *)(uintptr_t)a;
}
static uint16_t rd16(uint32_t a) {
    return *(volatile uint16_t *)(uintptr_t)a;
}

static void test_reset_and_state(void) {
    volatile uint8_t *ring = (volatile uint8_t *)(uintptr_t)DUMMY_RING_ADDR;
    int i;
    for (i = 0; i < 0x100; i++) ring[i] = 0xAA;
    x5_vsync_stack_depth = 7;
    x5_services_reset();
    assert(x5_frame_count() == 0);
    assert(x5_vsync_stack_depth == 0);
    for (i = 0; i < 0x100; i++) assert(ring[i] == 0);

    /* Fake StHdr8130: 0,0,0x5A,0, u16(0), u16(0x10), 0, 0 (32 bytes). */
    assert(rd32(FAKE_HDR_ADDR + 0) == 0);
    assert(rd32(FAKE_HDR_ADDR + 4) == 0);
    assert(rd32(FAKE_HDR_ADDR + 8) == 0x5A);
    assert(rd32(FAKE_HDR_ADDR + 12) == 0);
    assert(rd16(FAKE_HDR_ADDR + 16) == 0);
    assert(rd16(FAKE_HDR_ADDR + 18) == 0x10);
    assert(rd32(FAKE_HDR_ADDR + 20) == 0);
    assert(rd32(FAKE_HDR_ADDR + 24) == 0);

    /* Event/card/open services now live in native/x5/content/x5_save.c. */
    x5_services_reset();
    assert(x5svc_ResetCallback() == 0);
    assert(x5svc_InitCARD() == 0);
    assert(x5svc_InitMemcards() == 0);
    assert(x5svc_ret0() == 0);
    assert(x5svc_PadInitDirect() == 0);
    assert(x5svc_PadStartCom() == 0);
    assert(x5svc_ChangeClearPAD() == 0);
    assert(x5svc_PadInfoMode() == 0);
    assert(x5svc_PadGetState() == 2);
    assert(x5svc_PadSetAct() == 0);
    assert(x5svc_PadSetActAlign() == 0);
    assert(x5svc__padIntPad() == 0);
    assert(x5svc__padIsVsync() == 0);
    assert(x5svc_StSetRing() == 0);
    assert(x5svc_StUnSetRing() == 0);
    assert(x5svc_StFreeRing() == 0);
    assert(x5svc_StCdInterrupt() == 0);
    assert(x5svc_DecDCTReset() == 0);
    assert(x5svc_DecDCTin() == 0);
    assert(x5svc_DecDCTout() == 0);
    assert(x5svc_DecDCToutCallback() == 0);
    assert(x5svc_DecDCTvlc() == 0);
    assert(x5svc_SsVabTransCompleted() == 1);
    assert(x5svc_SsVabTransBodyPartly(1, 2, 0x12345678u) == -1);
    assert(x5svc_SpuGetKeyStatus(1) == 0);
    assert(x5svc_SpuSetTransferMode(0) == 0);
    assert(x5svc_SsSetMVol() == 0);
    assert(x5svc_WaitEvent() == 0);
    assert(x5svc__SpuIsInAllocateArea_() == 0);
    assert(x5svc__spu_t() == 0);
    assert(x5svc_dmy_SsContBankChange() == 0);
    assert(x5svc_dmy_SsSetNrpnVabAttr19() == 0);
    assert(x5svc_EnterCriticalSection() == 0);
    assert(x5svc_ExitCriticalSection() == 0);
    assert(x5svc_L_800EEFCC_ovl07() == 0);
}

static void test_stream(void) {
    uint32_t scratch = TEST_SCRATCH;
    *(volatile uint32_t *)(uintptr_t)(scratch + 0) = 0xDEADBEEFu;
    *(volatile uint32_t *)(uintptr_t)(scratch + 4) = 0xDEADBEEFu;

    x5_services_reset();
    assert(x5svc_StSetStream() == 0);
    assert(x5svc_StGetNext(scratch, scratch + 4) == 0);
    assert(rd32(scratch) == DUMMY_RING_ADDR);
    assert(rd32(scratch + 4) == FAKE_HDR_ADDR);
    assert(rd32(FAKE_HDR_ADDR + 8) == 0);
    assert(rd32(FAKE_HDR_ADDR + 8) == 0); /* sanity read */

    assert(x5svc_StGetNext(scratch, scratch + 4) == 0);
    assert(rd32(FAKE_HDR_ADDR + 8) == 1);
    /* r0/r1 == 0: don't write pointers, counter still advances. */
    *(volatile uint32_t *)(uintptr_t)(scratch + 0) = 0xCAFEBABEu;
    assert(x5svc_StGetNext(0, 0) == 0);
    assert(rd32(scratch) == 0xCAFEBABEu);
    assert(rd32(FAKE_HDR_ADDR + 8) == 2);

    /* StSetStream resets the counter. */
    assert(x5svc_StSetStream() == 0);
    assert(x5svc_StGetNext(0, 0) == 0);
    assert(rd32(FAKE_HDR_ADDR + 8) == 0);
    assert(x5svc_StGetNext(0, 0) == 0);
    assert(rd32(FAKE_HDR_ADDR + 8) == 1);
}

static void test_memcpy_bounds(void) {
    uint8_t ref[128], dst[128];
    char srcbuf[5000], dstbuf[5000];
    unsigned i, off, soff, len;

    /* All alignments and lengths, with guard bytes around dst. */
    for (i = 0; i < sizeof(ref); i++) ref[i] = (uint8_t)(i * 17u + 3u);
    for (soff = 0; soff < 8; soff++) {
        for (off = 0; off < 8; off++) {
            for (len = 0; len <= 72; len++) {
                for (i = 0; i < sizeof(dst); i++) dst[i] = 0xA5;
                assert(x5svc_memcpy(dst + off, ref + soff, len) == dst + off);
                for (i = 0; i < off; i++) assert(dst[i] == 0xA5);
                for (i = 0; i < len; i++) {
                    assert(dst[off + i] == ref[soff + i]);
                }
                for (i = off + len; i < sizeof(dst); i++)
                    assert(dst[i] == 0xA5);
            }
        }
    }

    /* Overlapping copies behave like the emulator snapshot / memmove. */
    for (off = 1; off <= 7; off++) {
        for (len = 1; len <= 96; len++) {
            uint8_t a[160], b[160];
            for (i = 0; i < sizeof(a); i++)
                a[i] = b[i] = (uint8_t)(i * 29u + 1u);
            memmove(a + off, a, len);
            assert(x5svc_memcpy(b + off, b, len) == b + off);
            assert(memcmp(a, b, sizeof(a)) == 0);

            for (i = 0; i < sizeof(a); i++)
                a[i] = b[i] = (uint8_t)(i * 31u + 2u);
            memmove(a, a + off, len);
            assert(x5svc_memcpy(b, b + off, len) == b);
            assert(memcmp(a, b, sizeof(a)) == 0);
        }
    }

    /* memset alignments/lengths including non-zero fill byte. */
    for (off = 0; off < 8; off++) {
        for (len = 0; len <= 72; len++) {
            for (i = 0; i < sizeof(dst); i++) dst[i] = 0x5A;
            assert(x5svc_memset(dst + off, 0x1234, len) == dst + off);
            for (i = 0; i < off; i++) assert(dst[i] == 0x5A);
            for (i = 0; i < len; i++) assert(dst[off + i] == 0x34);
            for (i = off + len; i < sizeof(dst); i++) assert(dst[i] == 0x5A);
        }
    }

    /* strcpy stops at NUL and caps at 4096 bytes when unterminated. */
    memset(dstbuf, 0xCC, sizeof(dstbuf));
    assert(x5svc_strcpy(dstbuf + 1, "ABCDEFGHIJKLMNOP") == dstbuf + 1);
    assert(memcmp(dstbuf + 1, "ABCDEFGHIJKLMNOP", 17) == 0);
    assert(dstbuf[0] == (char)0xCC);
    memset(srcbuf, 'Q', sizeof(srcbuf));
    memset(dstbuf, 0xCC, sizeof(dstbuf));
    assert(x5svc_strcpy(dstbuf, srcbuf) == dstbuf);
    for (i = 0; i < 4096; i++) assert(dstbuf[i] == 'Q');
    assert(dstbuf[4096] == (char)0xCC);
    /* Aligned fast path with NUL inside the first word. */
    {
        char cbuf[32];
        assert(x5svc_strcpy(cbuf, "abc") == cbuf);
        assert(strcmp(cbuf, "abc") == 0);
        assert(x5svc_strcpy(cbuf, "abcdefgh") == cbuf);
        assert(strcmp(cbuf, "abcdefgh") == 0);
    }
    /* Overlapping strcpy behaves like the emulator snapshot (memmove). */
    for (off = 1; off <= 7; off++) {
        char snap[64];
        unsigned k;
        for (k = 0; k < 48; k++) srcbuf[k] = (char)('A' + (k % 26u));
        srcbuf[32] = 0;
        for (k = 0; k < 64; k++) dstbuf[k] = (char)0xCC;
        memcpy(dstbuf, srcbuf, 48);
        memcpy(snap, dstbuf, sizeof(snap));
        memcpy(snap + off, srcbuf, 33);
        assert(x5svc_strcpy(dstbuf + off, dstbuf) == dstbuf + off);
        assert(memcmp(dstbuf, snap, sizeof(snap)) == 0);

        for (k = 0; k < 64; k++) dstbuf[k] = (char)0xCC;
        memcpy(dstbuf + off, srcbuf, 48);
        memcpy(snap, dstbuf, sizeof(snap));
        memcpy(snap, srcbuf, 33);
        assert(x5svc_strcpy(dstbuf, dstbuf + off) == dstbuf);
        assert(memcmp(dstbuf, snap, sizeof(snap)) == 0);
    }
}

static void test_ratan2_exhaustive(void) {
    int x, y;
    uint32_t seed = 0x12345678u;
    unsigned n;
    for (y = -64; y <= 64; y++) {
        for (x = -64; x <= 64; x++) {
            int32_t exp = (int32_t)((uint32_t)llround(
                atan2((double)y, (double)x) * 4096.0 / (2.0 * M_PI)) & 0xFFFu);
            assert(x5svc_ratan2(y, x) == exp);
        }
    }
    for (n = 0; n < 200000u; n++) {
        seed = seed * 1664525u + 1013904223u;
        y = (int32_t)seed;
        seed = seed * 1664525u + 1013904223u;
        x = (int32_t)seed;
        {
            int32_t exp = (int32_t)((uint32_t)llround(
                atan2((double)y, (double)x) * 4096.0 / (2.0 * M_PI)) & 0xFFFu);
            int32_t got = x5svc_ratan2(y, x);
            if (got != exp) {
                printf("ratan2 mismatch y=%d x=%d got=%d exp=%d\n", y, x, got, exp);
                assert(0);
            }
        }
    }
    assert(x5svc_ratan2(0, 0) == 0);
    assert(x5svc_ratan2(0, INT32_MIN) == 2048);
    assert(x5svc_ratan2(0, INT32_MAX) == 0);
    assert(x5svc_ratan2(INT32_MAX, 0) == 1024);
    assert(x5svc_ratan2(INT32_MIN, 0) == 3072);
    assert(x5svc_ratan2(INT32_MIN, INT32_MIN) == 2560); /* -135 deg */
    assert(x5svc_ratan2(INT32_MAX, INT32_MIN) == 1536); /* +135 deg */
    /* Near-boundary slope that forces the exact libm fallback. */
    assert(x5svc_ratan2(70, -187) == (int32_t)((uint32_t)llround(
        atan2((double)70, (double)-187) * 4096.0 / (2.0 * M_PI)) & 0xFFFu));
}

static void test_vag_and_libc_math(void) {
    volatile uint8_t *vag = (volatile uint8_t *)(uintptr_t)TEST_SCRATCH;
    uint8_t a[32], b[32];
    char s[32];
    int i;

    for (i = 0; i < 0x20; i++) vag[i] = 0x55;
    assert(x5svc_SsUtGetVagAtr(0, 0, 0, TEST_SCRATCH) == 0);
    for (i = 0; i < 0x20; i++) assert(vag[i] == 0);
    vag[0] = 0x77;
    assert(x5svc_SsUtGetVagAtr(1, 2, 3, 0) == 0);
    assert(vag[0] == 0x77);

    for (i = 0; i < 32; i++) a[i] = (uint8_t)(i * 3 + 1);
    memset(b, 0xEE, sizeof(b));
    assert(x5svc_memcpy(b, a, sizeof(a)) == b);
    assert(memcmp(a, b, sizeof(a)) == 0);
    memset(b, 0xAA, sizeof(b));
    assert(x5svc_memset(b, 0x1234, 16) == b);
    for (i = 0; i < 16; i++) assert(b[i] == 0x34);
    for (i = 16; i < 32; i++) assert(b[i] == 0xAA);
    memset(s, 'X', sizeof(s));
    assert(x5svc_strcpy(s, "Mega Man X5") == s);
    assert(strcmp(s, "Mega Man X5") == 0);
    test_memcpy_bounds();

    assert(x5svc_printf() == 0);

    assert(x5svc_rsin(0) == 0);
    assert(x5svc_rcos(0) == 4096);
    assert(x5svc_rsin(1024) == 4096);
    assert((uint32_t)x5svc_rcos(1024) == 0);
    assert(x5svc_rsin(2048) == 0);
    assert(x5svc_rcos(2048) == -4096);
    assert((uint32_t)x5svc_rsin(3072) == (uint32_t)(-4096));
    assert(x5svc_ratan2(0, 1) == 0);
    assert(x5svc_ratan2(1, 0) == 1024);
    assert(x5svc_ratan2(0, -1) == 2048);
    assert(x5svc_ratan2(-1, 0) == 3072);
    assert(x5svc_ratan2(1, 1) == 512);
    assert(x5svc_ratan2(-1, -1) == 2560); /* -1536 & 0xFFF */
    for (i = -20; i <= 20; i++) {
        int a_v = i * 97;
        int32_t exp_s = (int32_t)llround(sin((double)a_v * 2.0 * M_PI / 4096.0) * 4096.0);
        int32_t exp_c = (int32_t)llround(cos((double)a_v * 2.0 * M_PI / 4096.0) * 4096.0);
        int y = i * 13, xv = i * 7 + 3;
        int32_t exp_a = (int32_t)((uint32_t)llround(atan2((double)y, (double)xv) * 4096.0 / (2.0 * M_PI)) & 0xFFFu);
        assert((uint32_t)x5svc_rsin(a_v) == (uint32_t)exp_s);
        assert((uint32_t)x5svc_rcos(a_v) == (uint32_t)exp_c);
        assert(x5svc_ratan2(y, xv) == exp_a);
    }
    /* Full 4096-entry Q12 table parity with emulator.py math. */
    {
        int av;
        for (av = -4096; av <= 4096; av++) {
            int32_t es = (int32_t)llround(sin((double)av * 2.0 * M_PI / 4096.0) * 4096.0);
            int32_t ec = (int32_t)llround(cos((double)av * 2.0 * M_PI / 4096.0) * 4096.0);
            assert((uint32_t)x5svc_rsin(av) == (uint32_t)es);
            assert((uint32_t)x5svc_rcos(av) == (uint32_t)ec);
        }
        assert((uint32_t)x5svc_rsin(INT32_MIN) ==
               (uint32_t)x5svc_rsin(INT32_MIN & 4095));
        assert((uint32_t)x5svc_rcos(INT32_MAX) ==
               (uint32_t)x5svc_rcos(INT32_MAX & 4095));
    }
    test_ratan2_exhaustive();
}

static void reset_vsync_state(void) {
    test_buttons = 0;
    pad_calls = 0;
    present_calls = 0;
    memset(present_frames, 0, sizeof(present_frames));
    memset(present_modes, 0, sizeof(present_modes));
    cd_pending = 0;
    cd_cb = 0;
    x5_vsync_stack_depth = 0;
    x5_services_reset();
}

static void test_vsync_logic(void) {
    uint32_t cb = 0x02501235u;

    reset_vsync_state();
    test_buttons = 0x0800u; /* START */
    assert(x5_vsync_step(-1) == 0);
    assert(x5_frame_count() == 0);
    assert(present_calls == 0);
    assert(x5_vsync_step(0) == 0);
    assert(x5_frame_count() == 1);
    assert(pad_calls == 1);
    assert(D_800D51A0[0] == 0x00 && D_800D51A0[1] == 0x41);
    assert(D_800D51A0[2] == (uint8_t)~(0x0800u >> 8));
    assert(D_800D51A0[3] == (uint8_t)~0x0800u);
    assert(present_calls == 1);
    assert(present_frames[0] == 1 && present_modes[0] == 0);

    /* mode > 0 advances N frames, calling present per frame with mode. */
    test_buttons = 0x2040u; /* RIGHT + CROSS */
    assert(x5_vsync_step(2) == 0);
    assert(x5_frame_count() == 3);
    assert(present_calls == 3);
    assert(present_frames[1] == 2 && present_modes[1] == 2);
    assert(present_frames[2] == 3 && present_modes[2] == 2);
    assert(D_800D51A0[2] == (uint8_t)~(0x2040u >> 8));
    assert(D_800D51A0[3] == (uint8_t)~0x2040u);

    /* Callback pending: one callback consumed per budget unit. */
    reset_vsync_state();
    cd_pending = 1;
    cd_cb = cb;
    assert(x5_vsync_step(0) == cb);
    assert(x5_frame_count() == 1);
    /* Budget starts 0 -> +1 -> callback consumes 1 -> 0. */
    x5_vsync_stack_depth = 1;
    assert(x5_cb_next() == 0);

    /* After VSync(2), budget=2; the returned callback consumes one and
     * x5_cb_next consumes the remaining one. */
    assert(x5_vsync_step(2) == cb);
    assert(x5_frame_count() == 3);
    x5_vsync_stack_depth = 1;
    assert(x5_cb_next() == cb); /* budget 1->0 */
    assert(x5_cb_next() == 0);
    assert(x5_cb_next() == 0);

    /* Pending with cb==0: no callback dispatch, no budget consumed. */
    reset_vsync_state();
    cd_pending = 1;
    cd_cb = 0;
    assert(x5_vsync_step(0) == 0);
    assert(x5_frame_count() == 1);

    /* Pending but no vsync_stack continuation depth: x5_cb_next returns 0. */
    reset_vsync_state();
    cd_pending = 1;
    cd_cb = cb;
    assert(x5_vsync_step(0) == cb);
    x5_vsync_stack_depth = 0;
    assert(x5_cb_next() == 0);

    /* No pending callback: returns 0 even if cb set. */
    reset_vsync_state();
    cd_pending = 0;
    cd_cb = cb;
    assert(x5_vsync_step(0) == 0);
    assert(x5_frame_count() == 1);
}

static void test_audio_hooks(void) {
    audio_init_calls = audio_start_calls = audio_stop_calls = 0;
    assert(x5svc_SsInit() == 0);
    assert(audio_init_calls == 1);
    assert(x5svc_SsStart() == 0);
    assert(audio_start_calls == 1);
    assert(x5svc_SsEnd() == 0);
    assert(audio_stop_calls == 1);
    assert(x5svc_SsQuit() == 0);
    assert(audio_stop_calls == 2);
}

int main(void) {
    void *m = mmap((void *)(uintptr_t)0x02F80000u, 0x40000u,
                   PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (m == MAP_FAILED) {
        perror("mmap fixed 0x02F80000");
        return 1;
    }
    assert((uintptr_t)m == 0x02F80000u);

    test_reset_and_state();
    test_stream();
    test_vag_and_libc_math();
    test_vsync_logic();
    test_audio_hooks();

    printf("test_services_host: OK\n");
    return 0;
}
