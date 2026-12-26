#ifndef X5_BINDS_H
#define X5_BINDS_H

#include <stdint.h>

/* One entry per DSi autostub thunk in main.bin.  `literal` is the address of
 * the 32-bit literal slot inside the thunk (even_addr + 12); `target` is the
 * native runtime function or overlay function address to patch there. */
typedef struct {
    uint32_t literal;
    uint32_t target;
    const char *name;
} X5Bind;

extern const X5Bind x5_binds[];
extern const unsigned x5_bind_count;

#endif /* X5_BINDS_H */
