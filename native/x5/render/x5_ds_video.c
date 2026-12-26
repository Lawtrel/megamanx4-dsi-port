/* DS/DSi Mode 5 bitmap presentation for the X5 PS1 GPU framebuffer.
 *
 * PS1 VRAM pixels and DS BMP16 pixels are both 15-bit RGB laid out as
 * 0bbbbbgggggrrrrr (libnds RGB15(r,g,b) = r | g<<5 | b<<10), so no channel
 * swap is needed; only bit 15 is masked off.  The captured DISPENV rectangle
 * (normally 320x240 at y=0 or y=240) is nearest-neighbour scaled to the DS's
 * 256x192 visible bitmap area.
 *
 * The game runs with CPU IRQs masked, so VBlank is awaited by polling
 * REG_VCOUNT instead of swiWaitForVBlank().  Glitch-free presentation: the
 * frame is converted into the static pixel buffer first, then VBlank is
 * awaited and the DMA copy to VRAM happens at the start of VBlank.
 */
#include <nds.h>
#include <stdint.h>
#include "x5_gpu.h"
#include "x5_3d.h"

#if defined(__arm__) && !defined(X5_GPU_NO_ARM_ATTR)
#define X5_VID_HOT __attribute__((target("arm"), optimize("O3")))
#else
#define X5_VID_HOT
#endif

#define X5_DS_W 256
#define X5_DS_H 192

static int x5_bg_id = -1;
static uint16_t x5_present_buf[X5_DS_W * X5_DS_H] __attribute__((aligned(32)));
static int16_t x5_xmap[X5_DS_W];
static int16_t x5_ymap[X5_DS_H];
static int x5_map_valid;
static int x5_map_dx, x5_map_dy, x5_map_sw, x5_map_sh;
static int x5_buf_blank = 1;
static int x5_hw_blank = 1;

typedef uint32_t x5_vid_u32a __attribute__((may_alias));

static void x5_wait_vblank(void);

static void x5_fill_present_blank(void) {
    x5_vid_u32a *p = (x5_vid_u32a *)x5_present_buf;
    int n = X5_DS_W * X5_DS_H / 2;
    while (n >= 4) {
        p[0] = 0x80008000u;
        p[1] = 0x80008000u;
        p[2] = 0x80008000u;
        p[3] = 0x80008000u;
        p += 4;
        n -= 4;
    }
    while (n--) *p++ = 0x80008000u;
}

void x5_platform_video_init(void) {
    int i;
    videoSetMode(MODE_5_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    x5_bg_id = bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    for (i = 0; i < X5_DS_W * X5_DS_H; i++) x5_present_buf[i] = 0x8000u;
    x5_map_valid = 0;
    x5_buf_blank = 1;
    x5_hw_blank = 1;
    x5_wait_vblank();
    DC_FlushRange(x5_present_buf, sizeof(x5_present_buf));
    if (x5_bg_id >= 0)
        dmaCopyWords(3, x5_present_buf, bgGetGfxPtr(x5_bg_id),
                     sizeof(x5_present_buf));
}

static void x5_wait_vblank(void) {
    /* Wait for the next transition into VBlank without relying on IRQs. */
    while (REG_VCOUNT >= 192) {
    }
    while (REG_VCOUNT < 192) {
    }
}

static void x5_build_maps(int dx, int dy, int sw, int sh) {
    int i;
    for (i = 0; i < X5_DS_W; i++) {
        int sx = dx + (i * sw) / X5_DS_W;
        x5_xmap[i] = ((unsigned)sx < X5_VRAM_W) ? (int16_t)sx : (int16_t)-1;
    }
    for (i = 0; i < X5_DS_H; i++) {
        int sy = dy + (i * sh) / X5_DS_H;
        x5_ymap[i] = ((unsigned)sy < X5_VRAM_H) ? (int16_t)sy : (int16_t)-1;
    }
    x5_map_dx = dx;
    x5_map_dy = dy;
    x5_map_sw = sw;
    x5_map_sh = sh;
    x5_map_valid = 1;
}

static void x5_clear_present(void) {
    x5_fill_present_blank();
}

/* Common DISPENV geometry (320x240 at x=0, y=0 or 240): both axes use the
 * same nearest-neighbour pattern floor(5*i/4), so 8 output pixels consume
 * 9 source pixels (10 source pixel slots, one skipped).  Reading aligned
 * 32-bit words and writing two pixels per 32-bit store keeps the conversion
 * close to memory-copy speed. */
static X5_VID_HOT void x5_present_320x240(const uint16_t *vram, int y) {
    int row;
    for (row = 0; row < X5_DS_H; row++) {
        int sy = y + ((row * 5) >> 2);
        const uint16_t *s =
            vram + (unsigned)sy * X5_VRAM_W;
        x5_vid_u32a *d =
            (x5_vid_u32a *)(x5_present_buf + row * X5_DS_W);
        int m;
        for (m = 0; m < 32; m++) {
            const x5_vid_u32a *sw = (const x5_vid_u32a *)s;
            uint32_t A = sw[0], B = sw[1], C = sw[2], D = sw[3], E = sw[4];
            d[0] = A | 0x80008000u;
            d[1] = B | 0x80008000u;
            d[2] = (C >> 16) | (D << 16) | 0x80008000u;
            d[3] = (D >> 16) | (E << 16) | 0x80008000u;
            s += 10;
            d += 4;
        }
    }
}

void x5_platform_present(const uint16_t *vram, int x, int y, int w, int h,
                         int disp_on) {
    uint16_t *out = x5_present_buf;
    int row;
    int blank_now;

    if (!disp_on || !vram || w <= 0 || h <= 0) {
        if (!x5_buf_blank) {
            x5_clear_present();
            x5_buf_blank = 1;
        }
        blank_now = 1;
    } else if (x == 0 && w == 320 && h == 240 && y >= 0 &&
               y + 238 < (int)X5_VRAM_H &&
               (((uintptr_t)vram) & 3u) == 0) {
        x5_present_320x240(vram, y);
        x5_buf_blank = 0;
        blank_now = 0;
    } else {
        /* fall through to conversion */
        if (!x5_map_valid || x5_map_dx != x || x5_map_dy != y ||
            x5_map_sw != w || x5_map_sh != h) {
            x5_build_maps(x, y, w, h);
        }
        for (row = 0; row < X5_DS_H; row++) {
            int sy = x5_ymap[row];
            uint16_t *dst = out + row * X5_DS_W;
            int col;
            if (sy < 0) {
                for (col = 0; col < X5_DS_W; col++) dst[col] = 0x8000u;
                continue;
            }
            {
                const uint16_t *src = vram + (unsigned)sy * X5_VRAM_W;
                for (col = 0; col < X5_DS_W; col++) {
                    int sx = x5_xmap[col];
                    dst[col] = (uint16_t)(0x8000u | (sx >= 0 ? (src[sx] & 0x7FFFu) : 0));
                }
            }
        }
        x5_buf_blank = 0;
        blank_now = 0;
    }

#ifndef X5_FAST_PRESENT
    x5_wait_vblank();
#endif
#if X5_GPU_3D
    if (x5_3d_video_leave()) x5_hw_blank = 0;
#endif
    if (!(blank_now && x5_hw_blank)) {
        DC_FlushRange(x5_present_buf, sizeof(x5_present_buf));
        if (x5_bg_id >= 0)
            dmaCopyWords(3, x5_present_buf, bgGetGfxPtr(x5_bg_id),
                         sizeof(x5_present_buf));
        x5_hw_blank = blank_now;
    }
#ifdef X5_TRACE_STATE
    {
        extern int iprintf(const char *, ...);
        extern uint32_t x5_frame_count(void);
        static uint32_t last_dbg;
        uint32_t f = x5_frame_count();
        if (f - last_dbg >= 60u) {
            uint32_t nz = 0;
            int i;
            last_dbg = f;
            for (i = 0; i < X5_DS_W * X5_DS_H; i++)
                if (x5_present_buf[i] & 0x7fff) nz++;
            iprintf("\x1b[18;0Hv bg=%d nz=%lu p=%04x,%04x\n",
                    x5_bg_id, (unsigned long)nz,
                    (unsigned)x5_present_buf[0],
                    (unsigned)(x5_bg_id >= 0 ? ((uint16_t *)bgGetGfxPtr(x5_bg_id))[0] : 0));
        }
    }
#endif
}
