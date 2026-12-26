/* ARM/Thumb integration harness for VSync + CD callbacks + tasks, run under
 * Unicorn (tests/test_vsync_unicorn.py).  Uses only bare-metal constructs
 * (no libc), compiled as Thumb with devkitARM.
 */
#include <stdint.h>
#include "x5_psx.h"
#include "x5_tasks.h"
#include "x5_services.h"

/* Game-side globals/hooks expected by the runtime. */
volatile uint8_t D_800D51A0[4];
volatile uint32_t g_pad_buttons;
volatile uint32_t g_pad_calls;
volatile uint32_t g_present_calls;
volatile uint32_t g_present_frame_log[16];
volatile int32_t g_present_mode_log[16];

uint32_t x5_pad_read_buttons(int port) {
    (void)port;
    g_pad_calls++;
    return g_pad_buttons;
}

void x5_present_hook(uint32_t frame, int32_t mode) {
    uint32_t c = g_present_calls;
    if (c < 16) {
        g_present_frame_log[c] = frame;
        g_present_mode_log[c] = mode;
    }
    g_present_calls = c + 1;
}

volatile int32_t g_cd_pending;
volatile uintptr_t g_cd_cb;
int x5_cd_callback_pending(void) { return (int)g_cd_pending; }
uintptr_t x5_cd_callback_get(void) { return g_cd_cb; }

/* x5_frame_asm.S references this in x5_enter_main (unused here). */
void x5_main_returned(void) {
    for (;;) {
    }
}

extern uint32_t x5_vsync_stack_depth;

/* Test observations. */
volatile uint32_t g_done;
volatile uint32_t g_fail;
volatile uint32_t g_frame_a, g_frame_b, g_frame_c, g_frame_d;
volatile uint32_t g_step;
volatile uint32_t g_r0, g_r1, g_r2, g_r3, g_r4;

volatile uint32_t g_cb_calls;
volatile uint32_t g_cb_after;
volatile int32_t g_cb_ret;
volatile uint32_t g_thread_steps;
volatile uint32_t g_thread_handle;
volatile int32_t g_vsync_ret;

static uint32_t stack_t1[1024] __attribute__((aligned(8)));
static uint32_t stack_t2[1024] __attribute__((aligned(8)));

#define CHECK(cond, code) do { if (!(cond)) { g_fail = (code); g_done = 1; for (;;) {} } } while (0)

void cb_simple(void) {
    g_cb_calls++;
}

void cb_switch_exit(void) {
    g_cb_calls++;
    g_cb_ret = ChangeTh(g_thread_handle);
    g_cb_after = 2;
}

void cb_switch_yield(void) {
    g_cb_calls++;
    g_cb_ret = ChangeTh(g_thread_handle);
    g_cb_after = 1;
}

/* Callback invoked while a worker thread itself is inside VSync; it yields
 * back to main, suspending the thread inside the callback on the CB stack. */
void cb_yield_thread(void) {
    g_cb_calls++;
    g_cb_ret = ChangeTh(X5_YIELD_HANDLE);
    g_cb_after = 3;
}

void thread_exit_fn(void) {
    g_thread_steps |= 2u;
}

void thread_yield_fn(void) {
    g_thread_steps |= 1u;
    ChangeTh(X5_YIELD_HANDLE);
    g_thread_steps |= 4u;
}

void thread_vsync_cb_fn(void) {
    g_thread_steps |= 1u;
    g_vsync_ret = VSync(0);
    g_thread_steps |= 4u;
}

static int32_t call_vsync(int32_t mode) {
    return VSync(mode);
}

static void reset_obs(void) {
    g_pad_calls = 0;
    g_present_calls = 0;
    g_cb_calls = 0;
    g_cb_after = 0;
    g_cb_ret = 0;
}

__attribute__((used))
void test_main(void) {
    int32_t r;
    uint32_t h;

    x5_tasks_reset();
    x5_frame_reset();

    /* --- A: no callbacks, mode < 0 and mode 0 ---------------------------- */
    g_cd_pending = 0;
    g_cd_cb = 0;
    g_pad_buttons = 0x0800u; /* START */
    reset_obs();
    r = call_vsync(-1);
    CHECK(r == 0, 10);
    CHECK(x5_frame_count() == 0, 11);
    CHECK(g_present_calls == 0, 12);
    r = call_vsync(0);
    CHECK(r == 0, 13);
    CHECK(x5_frame_count() == 1, 14);
    CHECK(g_pad_calls == 1, 15);
    CHECK(D_800D51A0[0] == 0x00 && D_800D51A0[1] == 0x41, 16);
    CHECK(D_800D51A0[2] == (uint8_t)(~0x0800u >> 8), 17);
    CHECK(D_800D51A0[3] == (uint8_t)(~0x0800u), 18);
    CHECK(g_present_calls == 1 && g_present_frame_log[0] == 1 &&
          g_present_mode_log[0] == 0, 19);
    g_r0 = (uint32_t)r;

    /* --- B: pending callback, VSync(2) -> two callback invocations ------ */
    x5_frame_reset();
    g_cd_pending = 1;
    g_cd_cb = (uintptr_t)&cb_simple;
    reset_obs();
    g_pad_buttons = 0x2040u; /* RIGHT + CROSS */
    r = call_vsync(2);
    CHECK(r == 0, 20);
    CHECK(x5_frame_count() == 2, 21);
    CHECK(g_cb_calls == 2, 22);
    CHECK(g_present_calls == 2, 23);
    CHECK(g_present_frame_log[0] == 1 && g_present_mode_log[0] == 2, 24);
    CHECK(g_present_frame_log[1] == 2 && g_present_mode_log[1] == 2, 25);
    CHECK(D_800D51A0[2] == (uint8_t)(~0x2040u >> 8), 26);
    CHECK(D_800D51A0[3] == (uint8_t)(~0x2040u), 27);
    CHECK(x5_vsync_stack_depth == 0, 28);

    /* --- C: callback ChangeTh to a thread that exits immediately -------- */
    x5_tasks_reset();
    x5_frame_reset();
    x5_vsync_stack_depth = 0;
    g_thread_steps = 0;
    h = OpenTh((uint32_t)(uintptr_t)&thread_exit_fn | 1u, 0, 0);
    CHECK(h == 0xFFFFFFFFu, 29);
    h = OpenTh((uint32_t)(uintptr_t)&thread_exit_fn | 1u,
               (uint32_t)(uintptr_t)(stack_t1 + 1024), 0);
    CHECK(h == 0x02F00100u, 30);
    g_thread_handle = h;
    g_cd_pending = 1;
    g_cd_cb = (uintptr_t)&cb_switch_exit;
    reset_obs();
    r = call_vsync(0);
    CHECK(r == 0, 31);
    CHECK(g_cb_calls == 1, 32);
    CHECK(g_cb_after == 2, 33);
    CHECK(g_cb_ret == 1, 34);
    CHECK(g_thread_steps == 2, 35);
    CHECK(x5_frame_count() == 1, 36);
    CHECK(x5_vsync_stack_depth == 0, 37);

    /* --- D: callback ChangeTh -> thread yields back to callback; later
     *        main ChangeTh resumes thread -> thread exits back to main. --- */
    x5_tasks_reset();
    x5_frame_reset();
    x5_vsync_stack_depth = 0;
    g_thread_steps = 0;
    h = OpenTh((uint32_t)(uintptr_t)&thread_yield_fn | 1u,
               (uint32_t)(uintptr_t)(stack_t2 + 1024), 0);
    CHECK(h == 0x02F00100u, 40);
    g_thread_handle = h;
    g_cd_pending = 1;
    g_cd_cb = (uintptr_t)&cb_switch_yield;
    reset_obs();
    r = call_vsync(0);
    CHECK(r == 0, 41);
    CHECK(g_cb_calls == 1, 42);
    CHECK(g_cb_after == 1, 43);
    CHECK(g_cb_ret == 1, 44);
    CHECK(g_thread_steps == 1, 45);
    CHECK(x5_frame_count() == 1, 46);
    CHECK(x5_vsync_stack_depth == 0, 47);

    r = ChangeTh(h);
    CHECK(r == 1, 48);
    CHECK(g_thread_steps == 5, 49);

    /* --- E: mode < 0 returns the advanced frame count ------------------- */
    g_cd_pending = 0;
    g_cd_cb = 0;
    r = call_vsync(-1);
    CHECK(r == 1, 50);
    g_frame_a = (uint32_t)r;

    /* --- F: VSync(3) with pending callback pumps 3 callbacks ------------ */
    x5_frame_reset();
    g_cd_pending = 1;
    g_cd_cb = (uintptr_t)&cb_simple;
    reset_obs();
    r = call_vsync(3);
    CHECK(r == 0, 51);
    CHECK(x5_frame_count() == 3, 52);
    CHECK(g_cb_calls == 3, 53);
    CHECK(g_present_calls == 3, 54);
    CHECK(x5_vsync_stack_depth == 0, 55);
    g_frame_b = x5_frame_count();

    /* --- G: pending flag set but cb == 0 -> no callback, no budget use -- */
    x5_frame_reset();
    g_cd_pending = 1;
    g_cd_cb = 0;
    reset_obs();
    r = call_vsync(0);
    CHECK(r == 0, 56);
    CHECK(g_cb_calls == 0, 57);
    CHECK(x5_frame_count() == 1, 58);

    /* --- H: thread calls VSync; callback YIELDs back to main, leaving the
     *        thread suspended inside the callback on the CB stack; main
     *        resumes the thread later, callback returns and restores the
     *        thread's VSync continuation from vsync_stack. ---------------- */
    x5_tasks_reset();
    x5_frame_reset();
    x5_vsync_stack_depth = 0;
    g_thread_steps = 0;
    g_vsync_ret = -1;
    h = OpenTh((uint32_t)(uintptr_t)&thread_vsync_cb_fn | 1u,
               (uint32_t)(uintptr_t)(stack_t1 + 1024), 0);
    CHECK(h == 0x02F00100u, 60);
    g_thread_handle = h;
    g_cd_pending = 1;
    g_cd_cb = (uintptr_t)&cb_yield_thread;
    reset_obs();
    r = ChangeTh(h); /* starts thread; returns to main when callback yields */
    CHECK(r == 1, 61);
    CHECK(g_thread_steps == 1, 62);
    CHECK(g_cb_calls == 1, 63);
    CHECK(g_cb_after == 0, 64);
    CHECK(x5_frame_count() == 1, 65);
    CHECK(x5_vsync_stack_depth == 1, 66);
    r = ChangeTh(h); /* resume thread inside callback */
    CHECK(r == 1, 67);
    CHECK(g_thread_steps == 5, 68);
    CHECK(g_cb_after == 3, 69);
    CHECK(g_cb_ret == 1, 70);
    CHECK(g_vsync_ret == 0, 71);
    CHECK(x5_vsync_stack_depth == 0, 72);
    CHECK(x5_frame_count() == 1, 73);

    g_step = 0xA5A5;
    g_done = 1;
    for (;;) {
    }
}
