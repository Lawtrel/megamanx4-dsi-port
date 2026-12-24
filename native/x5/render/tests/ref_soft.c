/* Literal port of psyz sdl3_software.c rasterizer + libgpu.c dispatch, used
 * only as a host-test oracle.  Do not compile for ARM9. */
#include "ref_soft.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define VRAM_W 1024
#define VRAM_H 512
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))

typedef struct { int x, y; } Point;
typedef struct {
    int x, y;
    int u, v;
    int r, g, b;
} SwVertex;

#define SEMITRANSP 0x02
#define TEXTURED 0x04
#define EXTRA_VERTEX 0x08
#define GOURAUD 0x10
#define TRIANGLE 0x20

static uint16_t vram[VRAM_W * VRAM_H];
static Point draw_offset;
static Point draw_area_start;
static Point draw_area_end = {VRAM_W - 1, VRAM_H - 1};
static uint16_t cur_tpage;
static uint8_t twin_and_x = 0xff;
static uint8_t twin_and_y = 0xff;
static uint8_t twin_or_x;
static uint8_t twin_or_y;
static bool set_mask_bit;
static bool preserve_masked;
static unsigned grid_source = 1;
static unsigned grid_target = 1;
static bool ref_dither;

uint16_t *ref_vram(void) { return vram; }

static int Sign11(int value) {
    value &= 0x7ff;
    return (value ^ 0x400) - 0x400;
}
static int Min3(int a, int b, int c) {
    int m = a < b ? a : b;
    return m < c ? m : c;
}
static int Max3(int a, int b, int c) {
    int m = a > b ? a : b;
    return m > c ? m : c;
}
static int Clamp5(int value) { return CLAMP(value, 0, 31); }

static uint16_t PackColor(int r, int g, int b, bool mask) {
    return (uint16_t)(Clamp5(r) | (Clamp5(g) << 5) | (Clamp5(b) << 10) |
                      (mask ? 0x8000 : 0));
}

static void WritePixel(int x, int y, uint16_t src, bool semi, int abr) {
    if (x < draw_area_start.x || x > draw_area_end.x ||
        y < draw_area_start.y || y > draw_area_end.y || x < 0 ||
        x >= VRAM_W || y < 0 || y >= VRAM_H) {
        return;
    }
    {
        uint16_t *out = &vram[y * VRAM_W + x];
        if (preserve_masked && (*out & 0x8000)) {
            return;
        }
        if (semi) {
            uint16_t dst = *out;
            int sr = src & 31;
            int sg = (src >> 5) & 31;
            int sb = (src >> 10) & 31;
            int dr = dst & 31;
            int dg = (dst >> 5) & 31;
            int db = (dst >> 10) & 31;
            switch (abr & 3) {
            case 0:
                sr = (sr + dr) >> 1;
                sg = (sg + dg) >> 1;
                sb = (sb + db) >> 1;
                break;
            case 1:
                sr += dr;
                sg += dg;
                sb += db;
                break;
            case 2:
                sr = dr - sr;
                sg = dg - sg;
                sb = db - sb;
                break;
            case 3:
                sr = dr + sr / 4;
                sg = dg + sg / 4;
                sb = db + sb / 4;
                break;
            }
            src = PackColor(sr, sg, sb, (src & 0x8000) != 0);
        }
        *out = (uint16_t)((src & 0x7fff) |
                          ((src | (set_mask_bit ? 0x8000 : 0)) & 0x8000));
    }
}

static uint16_t SampleTexture(int u, int v, uint16_t tpage, uint16_t clut) {
    int tx, ty, depth;
    u = ((u & twin_and_x) | twin_or_x) & 0xff;
    v = ((v & twin_and_y) | twin_or_y) & 0xff;
    tx = (tpage & 0xf) * 64;
    ty = ((tpage >> 4) & 1) * 256 + v;
    depth = (tpage >> 7) & 3;
    if (depth == 0) {
        uint16_t packed = vram[ty * VRAM_W + ((tx + u / 4) & 1023)];
        int index = (packed >> ((u & 3) * 4)) & 15;
        int cx = ((clut & 0x3f) * 16 + index) & 1023;
        int cy = (clut >> 6) & 511;
        return vram[cy * VRAM_W + cx];
    }
    if (depth == 1) {
        uint16_t packed = vram[ty * VRAM_W + ((tx + u / 2) & 1023)];
        int index = (packed >> ((u & 1) * 8)) & 255;
        int cx = ((clut & 0x3f) * 16 + index) & 1023;
        int cy = (clut >> 6) & 511;
        return vram[cy * VRAM_W + cx];
    }
    return vram[ty * VRAM_W + ((tx + u) & 1023)];
}

static const int dither[4][4] = {
    {-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};

static uint16_t ShadeTexel(uint16_t texel, int r, int g, int b, bool raw, int x,
                           int y, bool do_dither) {
    int tr = texel & 31;
    int tg = (texel >> 5) & 31;
    int tb = (texel >> 10) & 31;
    if (raw) {
        return texel;
    }
    if (do_dither) {
        int d = dither[y & 3][x & 3];
        tr = Clamp5((CLAMP((tr * r) >> 4, 0, 255) + d) >> 3);
        tg = Clamp5((CLAMP((tg * g) >> 4, 0, 255) + d) >> 3);
        tb = Clamp5((CLAMP((tb * b) >> 4, 0, 255) + d) >> 3);
    } else {
        tr = CLAMP((tr * r) >> 7, 0, 31);
        tg = CLAMP((tg * g) >> 7, 0, 31);
        tb = CLAMP((tb * b) >> 7, 0, 31);
    }
    return PackColor(tr, tg, tb, (texel & 0x8000) != 0);
}

static int64_t Edge(const SwVertex *a, const SwVertex *b, int px2, int py2) {
    return (int64_t)(px2 - a->x * 2) * (b->y - a->y) -
           (int64_t)(py2 - a->y * 2) * (b->x - a->x);
}

static bool IsTopLeft(const SwVertex *a, const SwVertex *b) {
    int dy = b->y - a->y;
    int dx = b->x - a->x;
    return dy < 0 || (dy == 0 && dx > 0);
}

static void RasterTriangle(SwVertex a, SwVertex b, SwVertex c, bool textured,
                           bool raw_texture, bool semi, bool gouraud,
                           uint16_t tpage, uint16_t clut) {
    int64_t area = (int64_t)(b.x - a.x) * (c.y - a.y) -
                   (int64_t)(b.y - a.y) * (c.x - a.x);
    int min_x, max_x, min_y, max_y, abr, y;
    if (!area) {
        return;
    }
    if (area < 0) {
        SwVertex swap = b;
        b = c;
        c = swap;
        area = -area;
    }
    min_x = CLAMP(Min3(a.x, b.x, c.x), draw_area_start.x, draw_area_end.x);
    max_x = CLAMP(Max3(a.x, b.x, c.x), draw_area_start.x, draw_area_end.x);
    min_y = CLAMP(Min3(a.y, b.y, c.y), draw_area_start.y, draw_area_end.y);
    max_y = CLAMP(Max3(a.y, b.y, c.y), draw_area_start.y, draw_area_end.y);
    min_x = CLAMP(min_x, 0, VRAM_W - 1);
    max_x = CLAMP(max_x, 0, VRAM_W - 1);
    min_y = CLAMP(min_y, 0, VRAM_H - 1);
    max_y = CLAMP(max_y, 0, VRAM_H - 1);
    abr = (tpage >> 5) & 3;
    for (y = min_y; y <= max_y; y++) {
        for (int x = min_x; x <= max_x; x++) {
            int64_t wa = Edge(&b, &c, x * 2, y * 2);
            int64_t wb = Edge(&c, &a, x * 2, y * 2);
            int64_t wc = Edge(&a, &b, x * 2, y * 2);
            if (wa > 0 || (wa == 0 && !IsTopLeft(&b, &c)) || wb > 0 ||
                (wb == 0 && !IsTopLeft(&c, &a)) || wc > 0 ||
                (wc == 0 && !IsTopLeft(&a, &b))) {
                continue;
            }
            wa = -wa;
            wb = -wb;
            wc = -wc;
            int denom = (int)(area * 2);
            int r = gouraud ? (int)((wa * a.r + wb * b.r + wc * c.r) / denom)
                            : a.r;
            int g = gouraud ? (int)((wa * a.g + wb * b.g + wc * c.g) / denom)
                            : a.g;
            int blue = gouraud
                           ? (int)((wa * a.b + wb * b.b + wc * c.b) / denom)
                           : a.b;
            uint16_t color;
            bool blend = semi;
            if (textured) {
                int u = (int)((wa * a.u + wb * b.u + wc * c.u) / denom);
                int v = (int)((wa * a.v + wb * b.v + wc * c.v) / denom);
                uint16_t texel = SampleTexture(u, v, tpage, clut);
                if (texel == 0) {
                    continue;
                }
                blend = semi && (texel & 0x8000);
                color = ShadeTexel(texel, r, g, blue, raw_texture, x, y,
                                   ref_dither && !raw_texture);
            } else {
                int d = ref_dither && gouraud ? dither[y & 3][x & 3] : 0;
                color = PackColor((r + d) >> 3, (g + d) >> 3, (blue + d) >> 3,
                                  false);
            }
            WritePixel(x, y, color, blend, abr);
        }
    }
}

static SwVertex VertexXY(uint32_t word, uint32_t color) {
    SwVertex v = {0};
    v.x = Sign11(word) + draw_offset.x;
    v.y = Sign11(word >> 16) + draw_offset.y;
    if (grid_source != grid_target) {
        v.x = draw_offset.x +
              (v.x - draw_offset.x) * (int)grid_target / (int)grid_source;
    }
    v.r = color & 0xff;
    v.g = (color >> 8) & 0xff;
    v.b = (color >> 16) & 0xff;
    return v;
}

static void DrawLine(SwVertex a, SwVertex b, bool semi, uint16_t tpage) {
    int dx = abs(b.x - a.x);
    int dy = abs(b.y - a.y);
    int ox, oy, ex, ey;
    if (!dx && !dy) {
        WritePixel(a.x, a.y, PackColor(a.r >> 3, a.g >> 3, a.b >> 3, false),
                   semi, (tpage >> 5) & 3);
        return;
    }
    if (dx >= dy) {
        ox = 0;
        oy = 1;
        ex = b.x >= a.x ? 1 : -1;
        ey = 0;
    } else {
        ox = 1;
        oy = 0;
        ex = 0;
        ey = b.y >= a.y ? 1 : -1;
    }
    SwVertex q0 = a;
    SwVertex q1 = b;
    SwVertex q2 = b;
    SwVertex q3 = a;
    q1.x += ex;
    q1.y += ey;
    q2.x += ex + ox;
    q2.y += ey + oy;
    q3.x += ox;
    q3.y += oy;
    RasterTriangle(q0, q1, q2, false, false, semi, true, tpage, 0);
    RasterTriangle(q0, q2, q3, false, false, semi, true, tpage, 0);
}

static void RasterSprite(const SwVertex *origin, int w, int source_w, int h,
                         int u, int v, bool textured, bool raw_texture,
                         bool semi, uint16_t clut) {
    int abr = (cur_tpage >> 5) & 3;
    for (int py = 0; py < h; py++) {
        int y = origin->y + py;
        if (y < draw_area_start.y || y > draw_area_end.y || y < 0 ||
            y >= VRAM_H) {
            continue;
        }
        for (int px = 0; px < w; px++) {
            int x = origin->x + px;
            if (x < draw_area_start.x || x > draw_area_end.x || x < 0 ||
                x >= VRAM_W) {
                continue;
            }
            uint16_t color;
            bool blend = semi;
            if (textured) {
                int sample_x = w ? px * source_w / w : 0;
                uint16_t texel =
                    SampleTexture(u + sample_x, v + py, cur_tpage, clut);
                if (texel == 0) {
                    continue;
                }
                blend = semi && (texel & 0x8000);
                color = ShadeTexel(texel, origin->r, origin->g, origin->b,
                                   raw_texture, x, y, false);
            } else {
                color = PackColor(origin->r >> 3, origin->g >> 3,
                                  origin->b >> 3, false);
            }
            WritePixel(x, y, color, blend, abr);
        }
    }
}

static int Draw_PushPrim(const uint32_t *words, int max_len) {
    if (max_len <= 0) {
        return 0;
    }
    int code = (int)(words[0] >> 24);
    bool textured = (code & TEXTURED) != 0;
    bool gouraud = (code & GOURAUD) != 0;
    bool semi = (code & SEMITRANSP) != 0;
    bool raw_texture = textured && (code & 1);
    bool polygon = !(code & 0x40);
    bool line = (code & 0x40) && !(code & 0x20);
    int at = 1;
    if (polygon && (code & TRIANGLE)) {
        int count = (code & EXTRA_VERTEX) ? 4 : 3;
        SwVertex v[4] = {0};
        uint16_t clut = 0;
        uint16_t tpage = cur_tpage;
        uint32_t color = words[0];
        for (int i = 0; i < count && at < max_len; i++) {
            v[i] = VertexXY(words[at++], color);
            if (textured && at < max_len) {
                uint32_t uv = words[at++];
                v[i].u = uv & 0xff;
                v[i].v = (uv >> 8) & 0xff;
                if (i == 0) {
                    clut = uv >> 16;
                } else if (i == 1) {
                    tpage = uv >> 16;
                }
            }
            if (gouraud && i + 1 < count && at < max_len) {
                color = words[at++];
            }
        }
        RasterTriangle(v[0], v[1], v[2], textured, raw_texture, semi, gouraud,
                       tpage, clut);
        if (count == 4) {
            RasterTriangle(v[1], v[3], v[2], textured, raw_texture, semi,
                           gouraud, tpage, clut);
        }
        return at;
    }
    if (line) {
        int points = ((code >> 2) & 3) + 1;
        bool padding = points != 1;
        if (points == 1) {
            points = 2;
        }
        SwVertex prev = {0};
        uint32_t color = words[0];
        for (int i = 0; i < points && at < max_len; i++) {
            SwVertex cur = VertexXY(words[at++], color);
            if (i) {
                DrawLine(prev, cur, semi, cur_tpage);
            }
            prev = cur;
            if (gouraud && i + 1 < points && at < max_len) {
                color = words[at++];
            }
        }
        if (padding && at < max_len) {
            at++;
        }
        return at;
    }
    if ((code & 0x60) == 0x60) {
        SwVertex origin = VertexXY(words[at++], words[0]);
        uint16_t clut = 0;
        int u = 0, v = 0;
        if (textured && at < max_len) {
            uint32_t uv = words[at++];
            u = uv & 0xff;
            v = (uv >> 8) & 0xff;
            clut = uv >> 16;
        }
        int w, h;
        switch (code & ~3) {
        case 0x60:
        case 0x64:
            w = (short)(words[at] & 0xffff);
            h = (short)(words[at++] >> 16);
            break;
        case 0x68:
        case 0x6c:
            w = h = 1;
            break;
        case 0x70:
        case 0x74:
            w = h = 8;
            break;
        default:
            w = h = 16;
            break;
        }
        int source_w = w;
        if (grid_source != grid_target) {
            w = w * (int)grid_target / (int)grid_source;
        }
        RasterSprite(&origin, w, source_w, h, u, v, textured, raw_texture,
                     semi, clut);
        return at;
    }
    return 1;
}

void ref_reset(void) {
    cur_tpage = 0;
    draw_offset = (Point){0, 0};
    draw_area_start = (Point){0, 0};
    draw_area_end = (Point){VRAM_W - 1, VRAM_H - 1};
    set_mask_bit = preserve_masked = false;
    twin_and_x = 0xff;
    twin_and_y = 0xff;
    twin_or_x = 0;
    twin_or_y = 0;
    grid_source = grid_target = 1;
    ref_dither = false;
}

void ref_set_texpage_mode(uint32_t op) {
    uint16_t mode = (uint16_t)op;
    cur_tpage = mode & 0x1ff;
    ref_dither = (mode & 0x200) != 0;
}
void ref_set_texture_window(unsigned mask_x, unsigned mask_y, unsigned off_x,
                            unsigned off_y) {
    mask_x &= 31;
    mask_y &= 31;
    twin_and_x = (uint8_t)~(mask_x * 8);
    twin_and_y = (uint8_t)~(mask_y * 8);
    twin_or_x = (uint8_t)((off_x & mask_x) * 8);
    twin_or_y = (uint8_t)((off_y & mask_y) * 8);
}
void ref_set_area_start(int x, int y) {
    draw_area_start = (Point){x, y};
}
void ref_set_area_end(int x, int y) { draw_area_end = (Point){x, y}; }
void ref_set_offset(int x, int y) {
    draw_offset = (Point){Sign11(x), Sign11(y)};
}
void ref_set_mask(int bit0, int bit1) {
    set_mask_bit = bit0 != 0;
    preserve_masked = bit1 != 0;
}
void ref_set_grid(unsigned source_width, unsigned target_width) {
    grid_source = source_width;
    grid_target = target_width;
}

void ref_clear_image(int x, int y, int w, int h, int r, int g, int b) {
    uint16_t color = PackColor((r & 0xff) >> 3, (g & 0xff) >> 3,
                               (b & 0xff) >> 3, set_mask_bit);
    int x0 = CLAMP(x, 0, VRAM_W);
    int y0 = CLAMP(y, 0, VRAM_H);
    int x1 = CLAMP(x + w, 0, VRAM_W);
    int y1 = CLAMP(y + h, 0, VRAM_H);
    for (int yy = y0; yy < y1; yy++) {
        for (int xx = x0; xx < x1; xx++) {
            uint16_t *p = &vram[yy * VRAM_W + xx];
            if (!preserve_masked || !(*p & 0x8000)) {
                *p = color;
            }
        }
    }
}

void ref_load_image(int x, int y, int w, int h, const uint16_t *src) {
    if (w <= 0 || h <= 0) return;
    if (x >= 0 && y >= 0 && x + w <= VRAM_W && y + h <= VRAM_H) {
        for (int yy = 0; yy < h; yy++) {
            memcpy(&vram[(y + yy) * VRAM_W + x], &src[yy * w],
                   (size_t)w * sizeof(uint16_t));
        }
        return;
    }
    for (int yy = 0; yy < h; yy++) {
        for (int xx = 0; xx < w; xx++) {
            int vx = x + xx;
            int vy = y + yy;
            if ((unsigned)vx < VRAM_W && (unsigned)vy < VRAM_H) {
                vram[vy * VRAM_W + vx] = src[yy * w + xx];
            }
        }
    }
}

void ref_store_image(int x, int y, int w, int h, uint16_t *dst) {
    if (w <= 0 || h <= 0) return;
    for (int yy = 0; yy < h; yy++) {
        for (int xx = 0; xx < w; xx++) {
            int vx = x + xx;
            int vy = y + yy;
            dst[yy * w + xx] = ((unsigned)vx < VRAM_W && (unsigned)vy < VRAM_H)
                                   ? vram[vy * VRAM_W + vx]
                                   : 0;
        }
    }
}

void ref_move_image(int x, int y, int w, int h, int dx, int dy) {
    int src_x = CLAMP(x, 0, VRAM_W - 1);
    int src_y = CLAMP(y, 0, VRAM_H - 1);
    int dst_x = CLAMP(dx, 0, VRAM_W - 1);
    int dst_y = CLAMP(dy, 0, VRAM_H - 1);
    int max_w = VRAM_W - src_x < VRAM_W - dst_x ? VRAM_W - src_x
                                                : VRAM_W - dst_x;
    int max_h = VRAM_H - src_y < VRAM_H - dst_y ? VRAM_H - src_y
                                                : VRAM_H - dst_y;
    int ww = CLAMP(w, 0, max_w);
    int hh = CLAMP(h, 0, max_h);
    uint16_t *temp = malloc((size_t)ww * sizeof(uint16_t));
    if (!temp) return;
    for (int row = 0; row < hh; row++) {
        memcpy(temp, &vram[(src_y + row) * VRAM_W + src_x],
               (size_t)ww * sizeof(uint16_t));
        memcpy(&vram[(dst_y + row) * VRAM_W + dst_x], temp,
               (size_t)ww * sizeof(uint16_t));
    }
    free(temp);
}

void ref_dispatch(const uint32_t *buf, int len) {
    for (int i = 0; i < len; i++) {
        uint32_t op = buf[i];
        int code = (int)(op >> 24) & 0xFF;
        switch (code) {
        case 0x00:
        case 0x01:
            break;
        case 0x02: {
            int x = (short)(buf[i + 1] & 0xFFFF);
            int y = (short)((buf[i + 1] >> 16) & 0xFFFF);
            int w = (short)(buf[i + 2] & 0xFFFF);
            int h = (short)((buf[i + 2] >> 16) & 0xFFFF);
            ref_clear_image(x, y, w, h, op & 0xFF, (op >> 8) & 0xFF,
                            (op >> 16) & 0xFF);
            i += 2;
            break;
        }
        case 0x80: {
            int x = (short)(buf[i + 1] & 0xFFFF);
            int y = (short)((buf[i + 1] >> 16) & 0xFFFF);
            int w = (short)(buf[i + 3] & 0xFFFF);
            int h = (short)((buf[i + 3] >> 16) & 0xFFFF);
            unsigned int dx = (short)(buf[i + 2] & 0xFFFF);
            unsigned int dy = (short)((buf[i + 2] >> 16) & 0xFFFF);
            ref_move_image(x, y, w, h, (int)dx, (int)dy);
            i += 3;
            break;
        }
        case 0xA0:
        case 0xC0:
            break;
        case 0xE1:
            ref_set_texpage_mode(op);
            break;
        case 0xE2:
            ref_set_texture_window(op & 0x1F, (op >> 5) & 0x1F,
                                   (op >> 10) & 0x1F, (op >> 15) & 0x1F);
            break;
        case 0xE3:
            ref_set_area_start((int)op & 0x3FF, (int)(op >> 10) & 0x3FF);
            break;
        case 0xE4:
            ref_set_area_end((int)op & 0x3FF, (int)(op >> 10) & 0x3FF);
            break;
        case 0xE5:
            ref_set_offset((int)op & 0x7FF, (int)(op >> 11) & 0x7FF);
            break;
        case 0xE6:
            ref_set_mask(!!(op & 1), !!(op & 2));
            break;
        default:
            if (code >= 0x20 && code < 0x80) {
                i += Draw_PushPrim((uint32_t *)&buf[i], len - i) - 1;
            }
            break;
        }
    }
}

void ref_draw_otag(const void *ot) {
    uintptr_t p = (uintptr_t)ot;
    for (;;) {
        uint32_t tag = *(const uint32_t *)p;
        int len = (int)(tag >> 24);
        if (len > 0) ref_dispatch((const uint32_t *)(p + 4), len);
        if ((tag & 0xFFFFFFu) == 0xFFFFFFu) break;
        p = (uintptr_t)((tag & 0xFFFFFFu) | 0x02000000u);
    }
}
