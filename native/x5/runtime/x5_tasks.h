#ifndef X5_TASKS_H
#define X5_TASKS_H

#include <stdint.h>

#define X5_HANDLE_BASE     0x02F00000u
#define X5_MAIN_HANDLE     0x02F00000u
#define X5_YIELD_HANDLE    0xFF000000u
#define X5_INVALID_HANDLE  0xFFFFFFFFu
#define X5_MAIN_TID        0u
#define X5_MAX_THREADS     64

/* Result of a scheduler decision, consumed by x5_tasks_asm.S.
 * Layout is part of the assembly contract: sp @0, launch_pc @4, retval @8. */
typedef struct {
    uint32_t sp;
    uint32_t launch_pc;   /* 0: resume saved call; else Thumb entry (bit0 set) */
    uint32_t retval;      /* r0 delivered on resume */
} X5SwitchResult;

/* PSY-Q thread API (ARM, interworking with Thumb game modules). */
uint32_t OpenTh(uint32_t fn, uint32_t sp, uint32_t gp);
int32_t CloseTh(uint32_t handle);
int32_t ChangeTh(uint32_t handle);

/* Called by boot code to clear all task state. */
void x5_tasks_reset(void);

/* Scheduler entry points called from x5_tasks_asm.S. */
X5SwitchResult *x5_sched_change(uint32_t handle, uint32_t saved_sp);
X5SwitchResult *x5_sched_exit(void);

/* Provided by x5_tasks_asm.S. */
extern void x5_thread_exit_trampoline(void);

#endif /* X5_TASKS_H */
