#ifndef X5_REF_SOFT_H
#define X5_REF_SOFT_H

#include <stdint.h>

/* Test-only literal port of psyz sdl3_software.c + libgpu.c dispatch. */
uint16_t *ref_vram(void);
void ref_reset(void);
void ref_clear_image(int x, int y, int w, int h, int r, int g, int b);
void ref_load_image(int x, int y, int w, int h, const uint16_t *src);
void ref_store_image(int x, int y, int w, int h, uint16_t *dst);
void ref_move_image(int x, int y, int w, int h, int dx, int dy);
void ref_draw_otag(const void *ot);
void ref_dispatch(const uint32_t *buf, int len);

/* Direct state setters matching GP0 E1..E6 / Draw_Reset. */
void ref_set_texpage_mode(uint32_t op);
void ref_set_texture_window(unsigned mask_x, unsigned mask_y, unsigned off_x,
                            unsigned off_y);
void ref_set_area_start(int x, int y);
void ref_set_area_end(int x, int y);
void ref_set_offset(int x, int y);
void ref_set_mask(int bit0, int bit1);
void ref_set_grid(unsigned source_width, unsigned target_width);

#endif
