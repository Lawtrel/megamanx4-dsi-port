/* Host test for the cooperative X5 scheduler logic (x5_tasks.c).
 * The ARM context-switch assembly is not executed here; the test drives
 * x5_sched_change/x5_sched_exit directly and checks the saved frame layout
 * built by x5_make_new_frame().
 *
 * Build (from native/x5/runtime/tests):
 *   gcc -no-pie -O0 -I.. test_tasks_host.c ../x5_tasks.c -o test_tasks_host
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "x5_tasks.h"

/* x5_tasks.c only takes the address of this symbol in new frames. */
void x5_thread_exit_trampoline(void) {}

static uint8_t stack_main[4096] __attribute__((aligned(8)));
static uint8_t stack_t1[4096] __attribute__((aligned(8)));
static uint8_t stack_t2[4096] __attribute__((aligned(8)));

static uint32_t addr32(const void *p) {
    uintptr_t v = (uintptr_t)p;
    assert(v <= 0xFFFFFFFFu);
    return (uint32_t)v;
}

static uint32_t dummy_fn1(void) { return 11; }
static uint32_t dummy_fn2(void) { return 22; }

static void check_new_frame(const X5SwitchResult *r, uint32_t sp_init,
                            uint32_t fn) {
    uint32_t expect_sp = (sp_init - 40u) & ~3u;
    uint32_t expect_lr =
        ((uint32_t)(uintptr_t)&x5_thread_exit_trampoline) | 1u;
    const uint32_t *frame;
    int i;
    assert(r != NULL);
    assert(r->sp == expect_sp);
    assert(r->launch_pc == (fn | 1u));
    assert(r->retval == 0u);
    frame = (const uint32_t *)(uintptr_t)expect_sp;
    for (i = 0; i < 8; i++) assert(frame[i] == 0u);
    assert(frame[8] == expect_lr);
    assert(frame[9] == 0u);
}

static uint8_t stack_pool[80][64] __attribute__((aligned(8)));

static void test_scheduler_hash_and_reuse(void) {
    uint32_t handles[63];
    uint32_t persistent, hnew;
    uint32_t sp;
    X5SwitchResult *r;
    unsigned i;

    x5_tasks_reset();
    persistent = OpenTh(addr32((const void *)&dummy_fn1),
                        addr32(stack_pool[79] + 64), 0);
    assert(persistent == 0x02F00100u);

    /* Fill every remaining slot (main + 63 threads = 64 slots). */
    for (i = 0; i < 62; i++) {
        sp = addr32(stack_pool[i] + 64);
        handles[i] = OpenTh(addr32((const void *)&dummy_fn2), sp, 0);
        assert(handles[i] == 0x02F00200u + i * 0x100u);
    }
    /* One more OpenTh fails after consuming its TID. */
    assert(OpenTh(addr32((const void *)&dummy_fn2),
                  addr32(stack_pool[62] + 64), 0) == X5_INVALID_HANDLE);
    /* Free slot of tid 2 (not persistent tid 1); next TID is 65. */
    assert(CloseTh(handles[0]) == 1);
    assert(CloseTh(handles[0]) == 0);
    hnew = OpenTh(addr32((const void *)&dummy_fn1),
                  addr32(stack_pool[62] + 64), 0);
    assert(hnew == 0x02F00000u + 65u * 0x100u);
    /* tid 1 and tid 65 coexist (would collide in a mod-64 table). */
    {
        uint32_t saved_main = addr32(stack_main + 1024);
        uint32_t saved_t1 = addr32(stack_pool[79] + 32);
        r = x5_sched_change(persistent, saved_main);
        assert(r->launch_pc == (addr32((const void *)&dummy_fn1) | 1u));
        r = x5_sched_change(X5_MAIN_HANDLE, saved_t1);
        assert(r->sp == saved_main && r->retval == 1u);
        r = x5_sched_change(hnew, saved_main);
        assert(r->launch_pc == (addr32((const void *)&dummy_fn1) | 1u));
        r = x5_sched_change(X5_MAIN_HANDLE, saved_t1);
        assert(r->sp == saved_main && r->retval == 1u);
    }
    assert(CloseTh(hnew) == 1);
    /* Heavy open/close churn with persistent slot alive (one free slot). */
    for (i = 0; i < 300; i++) {
        uint32_t h = OpenTh(addr32((const void *)&dummy_fn2),
                            addr32(stack_pool[63] + 64), 0);
        assert(h == 0x02F00000u + (66u + i) * 0x100u);
        assert(CloseTh(h) == 1);
        assert(CloseTh(h) == 0);
    }
    /* Every original handle is still resolvable except the freed ones. */
    assert(CloseTh(persistent) == 1);
    assert(CloseTh(persistent) == 0);
    for (i = 1; i < 62; i++) assert(CloseTh(handles[i]) == 1);
    for (i = 0; i < 62; i++) assert(CloseTh(handles[i]) == 0);
}

int main(void) {
    uint32_t sp_t1 = addr32(stack_t1 + sizeof(stack_t1));
    uint32_t sp_t2 = addr32(stack_t2 + sizeof(stack_t2));
    uint32_t saved_main_a = addr32(stack_main + 1024);
    uint32_t saved_main_b = addr32(stack_main + 2048);
    uint32_t saved_t1_a = addr32(stack_t1 + 1024);
    uint32_t saved_t1_b = addr32(stack_t1 + 2048);
    uint32_t fn1 = addr32((const void *)&dummy_fn1);
    uint32_t fn2 = addr32((const void *)&dummy_fn2);
    X5SwitchResult *r;
    uint32_t h1, h2, h3;

    x5_tasks_reset();

    /* OpenTh validation and sequential handles. */
    assert(OpenTh(0, sp_t1, 0) == X5_INVALID_HANDLE);
    assert(OpenTh(fn1, 0, 0) == X5_INVALID_HANDLE);
    assert(OpenTh(0, 0, 0) == X5_INVALID_HANDLE);
    h1 = OpenTh(fn1, sp_t1, 0);
    assert(h1 == 0x02F00100u);
    h2 = OpenTh(fn2, sp_t2, 0x12345678u);
    assert(h2 == 0x02F00200u);

    /* Main -> t1: new thread frame is materialised on t1's stack. */
    r = x5_sched_change(h1, saved_main_a);
    check_new_frame(r, sp_t1, fn1);

    /* ChangeTh to self (t1) returns 1 and the caller's saved SP untouched. */
    r = x5_sched_change(h1, saved_t1_a);
    assert(r->sp == saved_t1_a);
    assert(r->launch_pc == 0u);
    assert(r->retval == 1u);

    /* Invalid handle returns 0. */
    r = x5_sched_change(0x02F0FF00u, saved_t1_a);
    assert(r->sp == saved_t1_a);
    assert(r->launch_pc == 0u);
    assert(r->retval == 0u);

    /* CloseTh on an unknown handle returns 0; t1 is still open. */
    assert(CloseTh(0x02F0FF00u) == 0);
    assert(CloseTh(h1) == 1);
    /* Now t1 is CLOSED (not current): ChangeTh to it returns 0. */
    r = x5_sched_change(h1, saved_t1_b);
    assert(r->sp == saved_t1_b);
    assert(r->retval == 0u);
    /* Reopen? TIDs are never reused; a new OpenTh gets tid 3. */
    h3 = OpenTh(fn1, sp_t1, 0);
    assert(h3 == 0x02F00300u);

    /* Fresh reset for the complete scheduling flow. */
    x5_tasks_reset();
    h1 = OpenTh(fn1, sp_t1, 0);
    h2 = OpenTh(fn2, sp_t2, 0);
    assert(h1 == 0x02F00100u && h2 == 0x02F00200u);

    /* Main -> t1 (new). */
    r = x5_sched_change(h1, saved_main_a);
    check_new_frame(r, sp_t1, fn1);

    /* t1 YIELD -> resumes main at saved_main_a with r0=1. */
    r = x5_sched_change(X5_YIELD_HANDLE, saved_t1_a);
    assert(r->sp == saved_main_a);
    assert(r->launch_pc == 0u);
    assert(r->retval == 1u);

    /* main ChangeTh(t1) -> resumes t1 at saved_t1_a with r0=1. */
    r = x5_sched_change(h1, saved_main_b);
    assert(r->sp == saved_t1_a);
    assert(r->launch_pc == 0u);
    assert(r->retval == 1u);

    /* t1 ChangeTh(t2) -> t2 is new; frame on t2 stack; resumer = t1. */
    r = x5_sched_change(h2, saved_t1_b);
    check_new_frame(r, sp_t2, fn2);

    /* t2 exits -> resumes t1 at saved_t1_b with r0=1; t2 slot freed. */
    r = x5_sched_exit();
    assert(r->sp == saved_t1_b);
    assert(r->launch_pc == 0u);
    assert(r->retval == 1u);
    /* t2 handle is now invalid. */
    r = x5_sched_change(h2, saved_t1_a);
    assert(r->sp == saved_t1_a);
    assert(r->launch_pc == 0u);
    assert(r->retval == 0u);

    /* t1 exits -> resumes main at saved_main_b. */
    r = x5_sched_exit();
    assert(r->sp == saved_main_b);
    assert(r->launch_pc == 0u);
    assert(r->retval == 1u);

    /* Closed handles return 0 from CloseTh. */
    assert(CloseTh(h1) == 0);
    assert(CloseTh(h2) == 0);

    /* Reset restores TID allocation and main running state. */
    x5_tasks_reset();
    h1 = OpenTh(fn1, sp_t1, 0);
    assert(h1 == 0x02F00100u);
    /* Main is current and running: ChangeTh(MAIN_HANDLE) is self -> 1. */
    r = x5_sched_change(X5_MAIN_HANDLE, saved_main_a);
    assert(r->sp == saved_main_a);
    assert(r->retval == 1u);

    test_scheduler_hash_and_reuse();

    /* Reset leaves the scheduler usable again after all churn. */
    x5_tasks_reset();
    assert(OpenTh(fn1, sp_t1, 0) == 0x02F00100u);

    printf("test_tasks_host: OK\n");
    return 0;
}
