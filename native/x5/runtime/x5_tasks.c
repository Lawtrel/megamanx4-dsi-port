/* Cooperative PSY-Q task scheduler for the X5 native runtime.
 *
 * Semantics mirror native/x5/emulator.py exactly:
 *   - TIDs are allocated sequentially (never reused); handle = 0x02F00000+tid*0x100.
 *   - OpenTh rejects fn==0 or sp==0 with 0xFFFFFFFF and creates a NEW thread
 *     (context is only materialised on the first ChangeTh to it).
 *   - ChangeTh changes to a NEW/SUSPENDED thread; saves the caller with r0=1
 *     and PC=caller's LR; sets target->resumer = cur->tid.  Self and invalid
 *     handles return to the caller (r0=1 / r0=0 respectively).
 *   - YIELD_HANDLE switches to cur->resumer without changing the target resumer.
 *   - Thread exit closes the thread, drops its handle and resumes cur->resumer.
 *
 * Saved context frames live on each thread's own stack, created by the ARM
 * assembly in x5_tasks_asm.S.  Frame layout (40 bytes):
 *   [r4..r11] (32 bytes), lr (4 bytes), pad (4 bytes).
 *
 * Lookup optimization: TIDs are sequential and handles encode the TID, so
 * ChangeTh runs thousands of times per run.  Instead of scanning all 64
 * slots for the current thread / target TID / target handle, active slots
 * are indexed in a 128-bucket hash by TID (handle lookup extracts the TID
 * and verifies the stored handle) and the current slot is cached directly.
 */
#include <stdint.h>
#include <stddef.h>
#include "x5_tasks.h"

#define ST_FREE      0
#define ST_NEW       1
#define ST_SUSPENDED 2
#define ST_RUNNING   3
#define ST_CLOSED    4

#define X5_TID_HASH_SIZE 128u

typedef struct {
    uint32_t tid;
    uint32_t handle;
    uint32_t fn;
    uint32_t sp_init;
    uint32_t gp;
    uint32_t ctx_sp;      /* top of saved frame while suspended */
    int32_t  state;
    int32_t  resumer;     /* tid or -1 */
    int8_t   hash_next;   /* next slot in TID hash chain, or -1 */
} X5Thread;

#define X5_FRAME_WORDS 10u
#define X5_FRAME_BYTES (X5_FRAME_WORDS * 4u)

static X5Thread x5_threads[X5_MAX_THREADS];
static int8_t x5_tid_head[X5_TID_HASH_SIZE];
static X5Thread *x5_current_slot;
static uint32_t x5_next_tid;
static int32_t  x5_current_tid;
static int       x5_tasks_ready;
static X5SwitchResult x5_switch_result;

static inline uint32_t x5_tid_hash(uint32_t tid) {
    return ((tid * 2654435761u) >> 25) & (X5_TID_HASH_SIZE - 1u);
}

static inline uint32_t x5_slot_index(const X5Thread *t) {
    return (uint32_t)(t - x5_threads);
}

static void x5_tid_map_insert(X5Thread *t) {
    uint32_t idx = x5_slot_index(t);
    uint32_t h = x5_tid_hash(t->tid);
    t->hash_next = x5_tid_head[h];
    x5_tid_head[h] = (int8_t)idx;
}

static void x5_tid_map_remove(X5Thread *t) {
    uint32_t idx = x5_slot_index(t);
    uint32_t h = x5_tid_hash(t->tid);
    int8_t *link = &x5_tid_head[h];
    while (*link >= 0) {
        if ((uint32_t)(uint8_t)*link == idx) {
            *link = t->hash_next;
            break;
        }
        link = &x5_threads[(uint8_t)*link].hash_next;
    }
    t->hash_next = -1;
}

void x5_tasks_reset(void) {
    uint32_t i;
    for (i = 0; i < X5_TID_HASH_SIZE; i++) x5_tid_head[i] = -1;
    for (i = 0; i < X5_MAX_THREADS; i++) {
        x5_threads[i].tid = 0;
        x5_threads[i].handle = 0;
        x5_threads[i].fn = 0;
        x5_threads[i].sp_init = 0;
        x5_threads[i].gp = 0;
        x5_threads[i].ctx_sp = 0;
        x5_threads[i].state = ST_FREE;
        x5_threads[i].resumer = -1;
        x5_threads[i].hash_next = -1;
    }
    x5_threads[0].tid = X5_MAIN_TID;
    x5_threads[0].handle = X5_MAIN_HANDLE;
    x5_threads[0].state = ST_RUNNING;
    x5_threads[0].resumer = -1;
    x5_tid_map_insert(&x5_threads[0]);
    x5_current_slot = &x5_threads[0];
    x5_next_tid = 1;
    x5_current_tid = (int32_t)X5_MAIN_TID;
    x5_tasks_ready = 1;
}

static void x5_tasks_ensure_init(void) {
    if (__builtin_expect(!x5_tasks_ready, 0)) x5_tasks_reset();
}

static X5Thread *x5_find_by_tid_u32(uint32_t tid) {
    int8_t cur = x5_tid_head[x5_tid_hash(tid)];
    while (cur >= 0) {
        X5Thread *t = &x5_threads[(uint8_t)cur];
        if (t->state != ST_FREE && t->tid == tid) return t;
        cur = t->hash_next;
    }
    return NULL;
}

static inline X5Thread *x5_find_by_tid(int32_t tid) {
    if (tid < 0) return NULL;
    return x5_find_by_tid_u32((uint32_t)tid);
}

static inline X5Thread *x5_slot_of_current(void) {
    X5Thread *t = x5_current_slot;
    if (!t) t = &x5_threads[0];
    return t;
}

static X5Thread *x5_find_by_handle(uint32_t handle) {
    uint32_t off;
    X5Thread *t;
    if (handle < X5_HANDLE_BASE) return NULL;
    off = handle - X5_HANDLE_BASE;
    if (off & 0xFFu) return NULL;
    t = x5_find_by_tid_u32(off >> 8);
    if (!t || t->state == ST_CLOSED || t->handle != handle) return NULL;
    return t;
}

static void x5_clear_slot(X5Thread *t) {
    if (t->state != ST_FREE) x5_tid_map_remove(t);
    t->state = ST_FREE;
    t->tid = 0;
    t->handle = 0;
    t->fn = 0;
    t->sp_init = 0;
    t->gp = 0;
    t->ctx_sp = 0;
    t->resumer = -1;
    t->hash_next = -1;
}

static X5Thread *x5_alloc_slot(uint32_t tid, uint32_t handle) {
    uint32_t i;
    X5Thread *fallback = NULL;
    for (i = 0; i < X5_MAX_THREADS; i++) {
        X5Thread *t = &x5_threads[i];
        if (t->state == ST_FREE) {
            x5_clear_slot(t);
            t->tid = tid;
            t->handle = handle;
            t->state = ST_NEW;
            x5_tid_map_insert(t);
            return t;
        }
        if (!fallback && t->state == ST_CLOSED &&
            t->tid != (uint32_t)x5_current_tid)
            fallback = t;
    }
    if (fallback) {
        x5_clear_slot(fallback);
        fallback->tid = tid;
        fallback->handle = handle;
        fallback->state = ST_NEW;
        x5_tid_map_insert(fallback);
    }
    return fallback;
}

uint32_t OpenTh(uint32_t fn, uint32_t sp, uint32_t gp) {
    uint32_t tid;
    uint32_t handle;
    X5Thread *t;

    x5_tasks_ensure_init();
    if (fn == 0 || sp == 0) return X5_INVALID_HANDLE;
    tid = x5_next_tid++;
    handle = X5_HANDLE_BASE + tid * 0x100u;
    t = x5_alloc_slot(tid, handle);
    if (!t) return X5_INVALID_HANDLE;
    t->fn = fn;
    t->sp_init = sp;
    t->gp = gp;
    t->state = ST_NEW;
    t->ctx_sp = 0;
    t->resumer = -1;
    return handle;
}

int32_t CloseTh(uint32_t handle) {
    X5Thread *t;
    x5_tasks_ensure_init();
    t = x5_find_by_handle(handle);
    if (!t) return 0;
    t->handle = 0;
    if (t->tid == (uint32_t)x5_current_tid) {
        /* Self-close: the thread keeps running until it switches/exits. */
        t->state = ST_CLOSED;
    } else {
        x5_clear_slot(t);
    }
    return 1;
}

/* Build the initial saved frame for a NEW thread on its own stack. */
static uint32_t x5_make_new_frame(X5Thread *t) {
    uint32_t *frame;
    uint32_t sp = (t->sp_init - X5_FRAME_BYTES) & ~3u;
    unsigned i;
    frame = (uint32_t *)(uintptr_t)sp;
    for (i = 0; i < 8; i++) frame[i] = 0;           /* r4..r11 */
    frame[8] = ((uint32_t)(uintptr_t)&x5_thread_exit_trampoline) | 1u;
    frame[9] = 0;                                    /* pad */
    return sp;
}

static void x5_log_fail(const char *msg) {
    extern void x5_runtime_fail(const char *msg) __attribute__((weak));
    if (x5_runtime_fail) x5_runtime_fail(msg);
}

X5SwitchResult *x5_sched_change(uint32_t handle, uint32_t saved_sp) {
    X5Thread *cur;
    X5Thread *target;
    int32_t next_tid;

    x5_tasks_ensure_init();
    cur = x5_slot_of_current();

    if (handle == X5_YIELD_HANDLE) {
        next_tid = cur->resumer;
        if (next_tid < 0) {
            x5_log_fail("yield with no resumer");
            x5_switch_result.sp = saved_sp;
            x5_switch_result.launch_pc = 0;
            x5_switch_result.retval = 1;
            return &x5_switch_result;
        }
        target = x5_find_by_tid(next_tid);
        if (!target || target->ctx_sp == 0 ||
            target->state == ST_NEW || target->state == ST_CLOSED) {
            x5_log_fail("yield target invalid");
            x5_switch_result.sp = saved_sp;
            x5_switch_result.launch_pc = 0;
            x5_switch_result.retval = 1;
            return &x5_switch_result;
        }
        if (cur->state != ST_CLOSED) {
            cur->ctx_sp = saved_sp;
            cur->state = ST_SUSPENDED;
        } else {
            x5_clear_slot(cur);
        }
        target->state = ST_RUNNING;
        x5_current_tid = (int32_t)target->tid;
        x5_current_slot = target;
        x5_switch_result.sp = target->ctx_sp;
        x5_switch_result.launch_pc = 0;
        x5_switch_result.retval = 1;
        return &x5_switch_result;
    }

    target = x5_find_by_handle(handle);
    if (!target) {
        x5_switch_result.sp = saved_sp;
        x5_switch_result.launch_pc = 0;
        x5_switch_result.retval = 0;
        return &x5_switch_result;
    }
    if (target == cur) {
        x5_switch_result.sp = saved_sp;
        x5_switch_result.launch_pc = 0;
        x5_switch_result.retval = 1;
        return &x5_switch_result;
    }
    if (target->state == ST_RUNNING) {
        x5_log_fail("ChangeTh to running thread");
        x5_switch_result.sp = saved_sp;
        x5_switch_result.launch_pc = 0;
        x5_switch_result.retval = 0;
        return &x5_switch_result;
    }

    if (cur->state != ST_CLOSED) {
        cur->ctx_sp = saved_sp;
        cur->state = ST_SUSPENDED;
    } else {
        x5_clear_slot(cur);
    }

    target->resumer = (int32_t)cur->tid;

    if (target->state == ST_NEW) {
        uint32_t frame = x5_make_new_frame(target);
        target->ctx_sp = frame;
        target->state = ST_RUNNING;
        x5_current_tid = (int32_t)target->tid;
        x5_current_slot = target;
        x5_switch_result.sp = frame;
        x5_switch_result.launch_pc = target->fn | 1u;
        x5_switch_result.retval = 0;
        return &x5_switch_result;
    }

    if (target->state == ST_SUSPENDED) {
        target->state = ST_RUNNING;
        x5_current_tid = (int32_t)target->tid;
        x5_current_slot = target;
        x5_switch_result.sp = target->ctx_sp;
        x5_switch_result.launch_pc = 0;
        x5_switch_result.retval = 1;
        return &x5_switch_result;
    }

    x5_log_fail("ChangeTh target bad state");
    x5_switch_result.sp = saved_sp;
    x5_switch_result.launch_pc = 0;
    x5_switch_result.retval = 0;
    return &x5_switch_result;
}

X5SwitchResult *x5_sched_exit(void) {
    X5Thread *cur;
    X5Thread *target;
    int32_t next_tid;

    x5_tasks_ensure_init();
    cur = x5_slot_of_current();
    cur->state = ST_CLOSED;
    cur->ctx_sp = 0;
    cur->handle = 0;
    next_tid = cur->resumer;

    if (next_tid < 0) {
        x5_log_fail("thread exit with no resumer");
        for (;;) {
        }
    }
    target = x5_find_by_tid(next_tid);
    if (!target || target->ctx_sp == 0 ||
        target->state == ST_CLOSED) {
        x5_log_fail("thread exit target invalid");
        for (;;) {
        }
    }
    x5_clear_slot(cur);

    target->state = ST_RUNNING;
    x5_current_tid = (int32_t)target->tid;
    x5_current_slot = target;
    x5_switch_result.sp = target->ctx_sp;
    x5_switch_result.launch_pc = 0;
    x5_switch_result.retval = 1;
    return &x5_switch_result;
}
