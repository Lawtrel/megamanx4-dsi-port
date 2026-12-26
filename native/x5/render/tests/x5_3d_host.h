/* Host-test shims for x5_3d.c (compiled with -DX5_3D_HOST_TEST). */
#ifndef X5_3D_HOST_H
#define X5_3D_HOST_H

#include <string.h>

enum {
    FIFO_COLOR = 0x20,
    FIFO_TEX_COORD = 0x22,
    FIFO_VERTEX16 = 0x23,
    FIFO_VERTEX_XY = 0x25,
    FIFO_POLY_FORMAT = 0x29,
    FIFO_TEX_FORMAT = 0x2A,
    FIFO_PAL_FORMAT = 0x2B,
    FIFO_BEGIN = 0x40
};
enum { GL_TRIANGLES = 0, GL_QUADS = 1 };

#define POLY_ALPHA(n) ((uint32_t)(n) << 16)
#define POLY_ID(n) ((uint32_t)(n) << 24)

uint8_t *x5_3d_test_arena_base(void);
const uint16_t *x5_3d_test_vram(void);
uint8_t *x5_3d_test_bank_ptr(unsigned bank);

void DC_FlushRange(const void *p, unsigned n);
void x5_3d_host_init(void);
void x5_3d_host_wait_window(void);
void x5_3d_host_upload(unsigned bank, const uint8_t *src, uint8_t *dst,
                       unsigned bytes);
void x5_3d_host_enter_3d(void);
void x5_3d_host_submit(uint16_t clear_color, const uint32_t *list,
                       unsigned words);

#endif
