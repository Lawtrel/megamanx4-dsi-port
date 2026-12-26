#!/usr/bin/env python3
"""Aplica a instrumentacao de benchmark nas COPIAIS dos fontes em
build/native/x5-bench/src (os fontes versionados nunca sao tocados)."""
from __future__ import annotations

from pathlib import Path


def _rep(text: str, old: str, new: str, tag: str) -> str:
    n = text.count(old)
    if n != 1:
        raise SystemExit(f"patch {tag}: esperado 1 match, encontrado {n}")
    return text.replace(old, new, 1)


def patch_main(path: Path) -> None:
    s = path.read_text()
    s = _rep(s,
             '#include "x5_layout.h"\n',
             '#include "x5_layout.h"\n#include "x5_bench.h"\n',
             "main include")

    s = _rep(s,
             'int x5_cd_fs_read(const char *name, uint32_t offset, void *dst, uint32_t len) {\n'
             '    int id = -1;\n'
             '    if (x5_name_is(name, "ROCK_X5.DAT")) id = g_file_id[X5_FILE_DAT];\n'
             '    else if (x5_name_is(name, "ROCK_X5.BIN")) id = g_file_id[X5_FILE_BIN];\n'
             '    if (id < 0 || !g_nr) return 0;\n'
             '    return x5_read_file_chunks(id, offset, dst, len);\n'
             '}\n',
             'int x5_cd_fs_read(const char *name, uint32_t offset, void *dst, uint32_t len) {\n'
             '    int id = -1;\n'
             '    int r;\n'
             '    uint32_t t0 = x5_bench_now();\n'
             '    if (x5_name_is(name, "ROCK_X5.DAT")) id = g_file_id[X5_FILE_DAT];\n'
             '    else if (x5_name_is(name, "ROCK_X5.BIN")) id = g_file_id[X5_FILE_BIN];\n'
             '    if (id < 0 || !g_nr) return 0;\n'
             '    r = x5_read_file_chunks(id, offset, dst, len);\n'
             '    x5_bench_add_cdread(x5_bench_now() - t0, len);\n'
             '    return r;\n'
             '}\n',
             "cd_fs_read")

    s = _rep(s,
             'int x5_cd_preload_overlay(uint32_t idx, uint32_t dest,\n'
             '                          const uint8_t **blob, uint32_t *blob_size) {\n'
             '    const uint8_t *src;\n'
             '    uint32_t size;\n'
             '    if (idx >= X5_OVL_COUNT || g_ovl_cache_off[idx] < 0) {\n'
             '        if (blob) *blob = 0;\n'
             '        if (blob_size) *blob_size = 0;\n'
             '        return 0;\n'
             '    }\n',
             'int x5_cd_preload_overlay(uint32_t idx, uint32_t dest,\n'
             '                          const uint8_t **blob, uint32_t *blob_size) {\n'
             '    const uint8_t *src;\n'
             '    uint32_t size;\n'
             '    uint32_t t0 = x5_bench_now();\n'
             '    if (idx >= X5_OVL_COUNT || g_ovl_cache_off[idx] < 0) {\n'
             '        if (blob) *blob = 0;\n'
             '        if (blob_size) *blob_size = 0;\n'
             '        x5_bench_add_preload(x5_bench_now() - t0, 0);\n'
             '        return 0;\n'
             '    }\n',
             "preload head")
    s = _rep(s,
             '    size = g_ovl_cache_size[idx];\n'
             '    src = (const uint8_t *)(uintptr_t)(X5_OVL_CACHE_BASE + (uint32_t)g_ovl_cache_off[idx]);\n'
             '    if (dest >= 0x02000000u && dest < 0x03000000u && size) {\n',
             '    size = g_ovl_cache_size[idx];\n'
             '    src = (const uint8_t *)(uintptr_t)(X5_OVL_CACHE_BASE + (uint32_t)g_ovl_cache_off[idx]);\n'
             '    if (dest >= 0x02000000u && dest < 0x03000000u && size) {\n',
             "preload fail-noop")
    s = _rep(s,
             '    if (blob) *blob = src;\n'
             '    if (blob_size) *blob_size = size;\n'
             '    return 1;\n'
             '}\n',
             '    if (blob) *blob = src;\n'
             '    if (blob_size) *blob_size = size;\n'
             '    x5_bench_add_preload(x5_bench_now() - t0, size);\n'
             '    return 1;\n'
             '}\n',
             "preload tail")

    s = _rep(s,
             '        if (f >= 5600u && f < 7000u) b |= 0x2000u; /* RIGHT */\n'
             '        if (f >= 6100u && f < 6103u) b |= 0x0080u; /* SQUARE */\n'
             '        if (f >= 6400u && f < 6403u) b |= 0x0040u; /* CROSS */\n'
             '        if (f >= 6600u && f < 6603u) b |= 0x0040u; /* CROSS */\n'
             '        if (f >= 6800u && f < 6803u) b |= 0x0040u; /* CROSS */\n'
             '        return b;\n',
             '        if (f >= 5600u && f < 7000u) b |= 0x2000u; /* RIGHT */\n'
             '        if (f >= 6100u && f < 6103u) b |= 0x0080u; /* SQUARE */\n'
             '        if (f >= 6400u && f < 6403u) b |= 0x0040u; /* CROSS */\n'
             '        if (f >= 6600u && f < 6603u) b |= 0x0040u; /* CROSS */\n'
             '        if (f >= 6800u && f < 6803u) b |= 0x0040u; /* CROSS */\n'
             '        if (f >= 7000u) {\n'
             '            uint32_t p = (f - 7000u) % 600u;\n'
             '            if (p < 400u) b |= 0x2000u; /* RIGHT */\n'
             '            if (p >= 100u && p < 103u) b |= 0x0080u; /* SQUARE */\n'
             '            if ((p >= 200u && p < 203u) || (p >= 300u && p < 303u))\n'
             '                b |= 0x0040u; /* CROSS */\n'
             '        }\n'
             '        return b;\n',
             "auto input")

    s = _rep(s,
             'int x5_runtime_entry(void) {\n'
             '#ifndef X5_INTEGRATED\n',
             'int x5_runtime_entry(void) {\n'
             '    x5_bench_early_init();\n'
             '#ifndef X5_INTEGRATED\n',
             "entry init")
    s = _rep(s,
             '    setExceptionHandler(crash_handler);\n'
             '    X5_LOG("X5 native DSi\\n");\n',
             '    setExceptionHandler(crash_handler);\n'
             '    x5_bench_print_env();\n'
             '    X5_LOG("X5 native DSi\\n");\n',
             "print env")
    s = _rep(s,
             '    setCpuClock(true);\n'
             '    X5_LOG("DSi=1 clk=%lu\\n", (unsigned long)REG_SCFG_CLK);\n'
             '\n'
             '    g_nr = nitroromGetSelf();\n'
             '    if (!g_nr) {\n'
             '        x5_runtime_fail("nitroromGetSelf falhou");\n'
             '    }\n'
             '    X5_LOG("nitroFS ok\\n");\n'
             '\n'
             '    x5_load_blobs();\n'
             '\n'
             '    /* Zero BSS and PS1 arenas before any game code runs. */\n',
             '    {\n'
             '        uint32_t _b = x5_bench_now();\n'
             '        setCpuClock(true);\n'
             '        x5_bench_boot_add(0, x5_bench_now() - _b);\n'
             '    }\n'
             '    X5_LOG("DSi=1 clk=%lu\\n", (unsigned long)REG_SCFG_CLK);\n'
             '\n'
             '    {\n'
             '        uint32_t _b = x5_bench_now();\n'
             '        g_nr = nitroromGetSelf();\n'
             '        x5_bench_boot_add(1, x5_bench_now() - _b);\n'
             '    }\n'
             '    if (!g_nr) {\n'
             '        x5_runtime_fail("nitroromGetSelf falhou");\n'
             '    }\n'
             '    X5_LOG("nitroFS ok\\n");\n'
             '\n'
             '    {\n'
             '        uint32_t _b = x5_bench_now();\n'
             '        x5_load_blobs();\n'
             '        x5_bench_boot_add(2, x5_bench_now() - _b);\n'
             '    }\n'
             '\n'
             '    {\n'
             '    uint32_t _b = x5_bench_now();\n'
             '    /* Zero BSS and PS1 arenas before any game code runs. */\n',
             "entry clk/nitro/load")
    s = _rep(s,
             '    x5_zero_region(0x02F90000u, 0x200u);\n'
             '\n'
             '    x5_apply_binds();\n'
             '\n'
             '    x5_cd_runtime_reset();\n'
             '    x5_tasks_reset();\n'
             '    x5_services_reset();\n'
             '    x5_gpu_init();\n'
             '\n'
             '    DC_FlushAll();\n'
             '    IC_InvalidateAll();\n'
             '\n'
             '    X5_LOG("iniciando main...\\n");\n',
             '    x5_zero_region(0x02F90000u, 0x200u);\n'
             '    x5_bench_boot_add(3, x5_bench_now() - _b);\n'
             '    }\n'
             '\n'
             '    {\n'
             '        uint32_t _b = x5_bench_now();\n'
             '        x5_apply_binds();\n'
             '        x5_bench_boot_add(4, x5_bench_now() - _b);\n'
             '    }\n'
             '\n'
             '    {\n'
             '        uint32_t _b = x5_bench_now();\n'
             '        x5_cd_runtime_reset();\n'
             '        x5_tasks_reset();\n'
             '        x5_services_reset();\n'
             '        x5_gpu_init();\n'
             '        x5_bench_boot_add(5, x5_bench_now() - _b);\n'
             '    }\n'
             '\n'
             '    {\n'
             '        uint32_t _b = x5_bench_now();\n'
             '        DC_FlushAll();\n'
             '        IC_InvalidateAll();\n'
             '        x5_bench_boot_add(6, x5_bench_now() - _b);\n'
             '    }\n'
             '\n'
             '    x5_bench_boot_report();\n'
             '    X5_LOG("iniciando main...\\n");\n',
             "entry zero/binds/init")
    path.write_text(s)


def patch_frame(path: Path) -> None:
    s = path.read_text()
    s = _rep(s, '#include "x5_services.h"\n',
             '#include "x5_services.h"\n#include "x5_bench.h"\n', "frame include")
    s = _rep(s,
             '    uint32_t frames;\n'
             '    uint32_t i;\n'
             '\n'
             '    if (mode < 0) return 0;\n'
             '    frames = (mode == 0) ? 1u : (uint32_t)mode;\n'
             '    if (frames == 0) return 0;\n'
             '\n'
             '    for (i = 0; i < frames; i++) {\n'
             '        x5_frame++;\n'
             '        x5_pad_update_frame(x5_frame);\n'
             '        x5_present_hook(x5_frame, mode);\n'
             '        x5_cb_budget++;\n'
             '    }\n',
             '    uint32_t frames;\n'
             '    uint32_t i;\n'
             '\n'
             '    x5_bench_count_vsync(mode);\n'
             '    if (mode < 0) return 0;\n'
             '    frames = (mode == 0) ? 1u : (uint32_t)mode;\n'
             '    if (frames == 0) return 0;\n'
             '\n'
             '    for (i = 0; i < frames; i++) {\n'
             '        x5_bench_frame_enter(mode);\n'
             '        x5_frame++;\n'
             '        x5_pad_update_frame(x5_frame);\n'
             '        x5_present_hook(x5_frame, mode);\n'
             '        x5_cb_budget++;\n'
             '        x5_bench_frame_exit();\n'
             '    }\n',
             "frame loop")
    path.write_text(s)


def patch_video(path: Path) -> None:
    s = path.read_text()
    s = _rep(s, '#include "x5_gpu.h"\n',
             '#include "x5_gpu.h"\n#include "x5_bench.h"\n', "video include")
    s = _rep(s,
             '    uint16_t *out = x5_present_buf;\n'
             '    int row;\n'
             '\n'
             '    if (!disp_on || !vram || w <= 0 || h <= 0) {\n',
             '    uint16_t *out = x5_present_buf;\n'
             '    int row;\n'
             '    uint32_t _b = x5_bench_now();\n'
             '\n'
             '    if (!disp_on || !vram || w <= 0 || h <= 0) {\n',
             "video start")
    s = _rep(s,
             '#ifndef X5_FAST_PRESENT\n'
             '    x5_wait_vblank();\n'
             '#endif\n'
             '    DC_FlushRange(x5_present_buf, sizeof(x5_present_buf));\n'
             '    if (x5_bg_id >= 0)\n'
             '        dmaCopy(x5_present_buf, bgGetGfxPtr(x5_bg_id),\n'
             '                sizeof(x5_present_buf));\n',
             '    x5_bench_pres_add(0, x5_bench_now() - _b);\n'
             '#ifndef X5_FAST_PRESENT\n'
             '    _b = x5_bench_now();\n'
             '    x5_wait_vblank();\n'
             '    x5_bench_pres_add(1, x5_bench_now() - _b);\n'
             '#endif\n'
             '    _b = x5_bench_now();\n'
             '    DC_FlushRange(x5_present_buf, sizeof(x5_present_buf));\n'
             '    x5_bench_pres_add(2, x5_bench_now() - _b);\n'
             '    _b = x5_bench_now();\n'
             '    if (x5_bg_id >= 0)\n'
             '        dmaCopy(x5_present_buf, bgGetGfxPtr(x5_bg_id),\n'
             '                sizeof(x5_present_buf));\n'
             '    x5_bench_pres_add(3, x5_bench_now() - _b);\n',
             "video parts")
    path.write_text(s)


def patch_gpu(path: Path) -> None:
    s = path.read_text()
    s = _rep(s,
             '#include "x5_gpu.h"\n#include "x5_psx.h"\n',
             '#include "x5_gpu.h"\n#include "x5_psx.h"\n#include "x5_bench.h"\n'
             'extern uint32_t x5_frame_count(void);\n',
             "gpu include")

    s = _rep(s,
             'void x5_gpu_present(uint32_t frame, int32_t mode) {\n'
             '    (void)frame;\n'
             '    if (mode != 0) return;\n',
             'void x5_gpu_present(uint32_t frame, int32_t mode) {\n'
             '    if (mode != 0) return;\n'
             '    if (x5_bench_skip_present(frame)) return;\n',
             "present skip")
    s = _rep(s,
             '    x5_platform_present(VRAM, display_area.x, display_area.y, display_size.x,\n'
             '                        display_size.y, disp_on);\n'
             '}\n',
             '    x5_bench_pres_enter();\n'
             '    x5_platform_present(VRAM, display_area.x, display_area.y, display_size.x,\n'
             '                        display_size.y, disp_on);\n'
             '    x5_bench_pres_exit();\n'
             '}\n',
             "present timing")

    s = _rep(s,
             'int32_t x5svc_ClearImage(const void *rect, int32_t r, int32_t g, int32_t b) {\n'
             '    const int16_t *rc = (const int16_t *)rect;\n'
             '    if (rc)\n'
             '        Draw_ClearImage(rc[0], rc[1], rc[2], rc[3], r & 0xff, g & 0xff,\n'
             '                        b & 0xff);\n'
             '    return 0;\n'
             '}\n'
             'int32_t x5svc_LoadImage(const void *rect, const void *data) {\n'
             '    const int16_t *rc = (const int16_t *)rect;\n'
             '    if (rc && data)\n'
             '        Draw_LoadImage(rc[0], rc[1], rc[2], rc[3], (const uint16_t *)data);\n'
             '    return 0;\n'
             '}\n'
             'int32_t x5svc_StoreImage(const void *rect, void *data) {\n'
             '    const int16_t *rc = (const int16_t *)rect;\n'
             '    if (rc && data) Draw_StoreImage(rc[0], rc[1], rc[2], rc[3], (uint16_t *)data);\n'
             '    return 0;\n'
             '}\n'
             'int32_t x5svc_MoveImage(const void *rect, int32_t x, int32_t y) {\n'
             '    const int16_t *rc = (const int16_t *)rect;\n'
             '    if (rc) Draw_MoveImage(rc[0], rc[1], rc[2], rc[3], x, y);\n'
             '    return 0;\n'
             '}\n',
             'int32_t x5svc_ClearImage(const void *rect, int32_t r, int32_t g, int32_t b) {\n'
             '    const int16_t *rc = (const int16_t *)rect;\n'
             '    uint32_t _t = x5_bench_now();\n'
             '    if (rc)\n'
             '        Draw_ClearImage(rc[0], rc[1], rc[2], rc[3], r & 0xff, g & 0xff,\n'
             '                        b & 0xff);\n'
             '    x5_bench_add_clearimage(x5_bench_now() - _t);\n'
             '    return 0;\n'
             '}\n'
             'int32_t x5svc_LoadImage(const void *rect, const void *data) {\n'
             '    const int16_t *rc = (const int16_t *)rect;\n'
             '    uint32_t _t = x5_bench_now();\n'
             '    if (rc && data)\n'
             '        Draw_LoadImage(rc[0], rc[1], rc[2], rc[3], (const uint16_t *)data);\n'
             '    x5_bench_add_loadimage(x5_bench_now() - _t);\n'
             '    return 0;\n'
             '}\n'
             'int32_t x5svc_StoreImage(const void *rect, void *data) {\n'
             '    const int16_t *rc = (const int16_t *)rect;\n'
             '    uint32_t _t = x5_bench_now();\n'
             '    if (rc && data) Draw_StoreImage(rc[0], rc[1], rc[2], rc[3], (uint16_t *)data);\n'
             '    x5_bench_add_storeimage(x5_bench_now() - _t);\n'
             '    return 0;\n'
             '}\n'
             'int32_t x5svc_MoveImage(const void *rect, int32_t x, int32_t y) {\n'
             '    const int16_t *rc = (const int16_t *)rect;\n'
             '    uint32_t _t = x5_bench_now();\n'
             '    if (rc) Draw_MoveImage(rc[0], rc[1], rc[2], rc[3], x, y);\n'
             '    x5_bench_add_moveimage(x5_bench_now() - _t);\n'
             '    return 0;\n'
             '}\n',
             "image services")

    s = _rep(s,
             'int32_t x5svc_ClearOTagR(void *ot, int32_t n) {\n'
             '    uint32_t *p = (uint32_t *)ot;\n'
             '    int32_t i;\n'
             '    if (!p || n <= 0) return 0;\n'
             '    p[0] = 0xFFFFFFu;\n'
             '    for (i = 1; i < n; i++)\n'
             '        p[i] = ((uint32_t)(uintptr_t)&p[i - 1]) & 0xFFFFFFu;\n'
             '    return 0;\n'
             '}\n',
             'int32_t x5svc_ClearOTagR(void *ot, int32_t n) {\n'
             '    uint32_t *p = (uint32_t *)ot;\n'
             '    int32_t i;\n'
             '    uint32_t _t = x5_bench_now();\n'
             '    if (!p || n <= 0) return 0;\n'
             '    p[0] = 0xFFFFFFu;\n'
             '    for (i = 1; i < n; i++)\n'
             '        p[i] = ((uint32_t)(uintptr_t)&p[i - 1]) & 0xFFFFFFu;\n'
             '    x5_bench_add_clearotag(x5_bench_now() - _t);\n'
             '    return 0;\n'
             '}\n',
             "clearotagr")

    s = _rep(s,
             'int32_t x5svc_DrawOTag(const void *ot) {\n'
             '    uintptr_t p = (uintptr_t)ot;\n'
             '    int guard;\n'
             '    if (!ot) return 0;\n'
             '#ifdef X5_SKIP_DRAW_BEFORE_FRAME\n'
             '    {\n'
             '        extern uint32_t x5_frame_count(void);\n'
             '        if (x5_frame_count() < (uint32_t)X5_SKIP_DRAW_BEFORE_FRAME) return 0;\n'
             '    }\n'
             '#endif\n'
             '    for (guard = 0; guard < 65536; guard++) {\n'
             '        uint32_t tag = *(const uint32_t *)p;\n'
             '        uintptr_t next = (uintptr_t)((tag & 0xFFFFFFu) | 0x02000000u);\n'
             '        int len = (int)(tag >> 24);\n'
             '#ifdef X5_TRACE_STATE\n'
             '        x5_gpu_dbg_nodes++;\n'
             '        if (len > 0) x5_gpu_dbg_prim++;\n'
             '#endif\n'
             '        if (len > 0) gp0_dispatch((const uint32_t *)(p + 4), len);\n'
             '        if ((tag & 0xFFFFFFu) == 0xFFFFFFu) break;\n'
             '        if (next == p) break;\n'
             '        p = next;\n'
             '    }\n'
             '    return 0;\n'
             '}\n',
             'int32_t x5svc_DrawOTag(const void *ot) {\n'
             '    uintptr_t p = (uintptr_t)ot;\n'
             '    int guard;\n'
             '    uint32_t t_all;\n'
             '    if (!ot) return 0;\n'
             '    if (x5_bench_skip_draw()) return 0;\n'
             '    t_all = x5_bench_now();\n'
             '    for (guard = 0; guard < 65536; guard++) {\n'
             '        uint32_t tag = *(const uint32_t *)p;\n'
             '        uintptr_t next = (uintptr_t)((tag & 0xFFFFFFu) | 0x02000000u);\n'
             '        int len = (int)(tag >> 24);\n'
             '        if (len > 0) {\n'
             '            uint32_t t_op = x5_bench_slow();\n'
             '            uint8_t opc = (uint8_t)(*(const uint32_t *)(p + 4) >> 24);\n'
             '            gp0_dispatch((const uint32_t *)(p + 4), len);\n'
             '            x5_bench_add_node(opc, (uint16_t)(x5_bench_slow() - t_op) * 64u);\n'
             '        }\n'
             '        if ((tag & 0xFFFFFFu) == 0xFFFFFFu) break;\n'
             '        if (next == p) break;\n'
             '        p = next;\n'
             '    }\n'
             '    x5_bench_add_drawotag(x5_bench_now() - t_all);\n'
             '    return 0;\n'
             '}\n',
             "drawotag")

    s = _rep(s,
             'int32_t x5svc_PutDispEnv(const void *envp) {\n'
             '    const uint8_t *env = (const uint8_t *)envp;\n'
             '    const int16_t *d;\n'
             '    if (!env) return 0;\n'
             '    d = (const int16_t *)env;\n'
             '    display_area.x = d[0];\n'
             '    display_area.y = d[1];\n'
             '    display_size.x = d[2];\n'
             '    display_size.y = d[3];\n'
             '    disp_inter = env[0x10] != 0;\n'
             '    disp_rgb24 = env[0x11] != 0;\n'
             '    return 0;\n'
             '}\n',
             'int32_t x5svc_PutDispEnv(const void *envp) {\n'
             '    const uint8_t *env = (const uint8_t *)envp;\n'
             '    const int16_t *d;\n'
             '    uint32_t _t = x5_bench_now();\n'
             '    if (!env) return 0;\n'
             '    d = (const int16_t *)env;\n'
             '    display_area.x = d[0];\n'
             '    display_area.y = d[1];\n'
             '    display_size.x = d[2];\n'
             '    display_size.y = d[3];\n'
             '    disp_inter = env[0x10] != 0;\n'
             '    disp_rgb24 = env[0x11] != 0;\n'
             '    x5_bench_add_dispenv(x5_bench_now() - _t);\n'
             '    return 0;\n'
             '}\n',
             "putdispenv")

    s = _rep(s,
             '    if (!env) return 0;\n'
             '#ifdef X5_SKIP_DRAW_BEFORE_FRAME\n'
             '    {\n'
             '        extern uint32_t x5_frame_count(void);\n'
             '        if (x5_frame_count() < (uint32_t)X5_SKIP_DRAW_BEFORE_FRAME) return 0;\n'
             '    }\n'
             '#endif\n'
             '    s = (const int16_t *)env;\n',
             '    if (!env) return 0;\n'
             '#ifdef X5_SKIP_DRAW_BEFORE_FRAME\n'
             '    {\n'
             '        extern uint32_t x5_frame_count(void);\n'
             '        if (x5_frame_count() < (uint32_t)X5_SKIP_DRAW_BEFORE_FRAME) return 0;\n'
             '    }\n'
             '#endif\n'
             '    if (x5_bench_skip_draw()) return 0;\n'
             '    {\n'
             '    uint32_t _t = x5_bench_now();\n'
             '    s = (const int16_t *)env;\n',
             "putdrawenv head")
    s = _rep(s,
             '    if (env[0x18]) {\n'
             '        int rx = clip_x, ry = clip_y;\n'
             '        int rw = clampi(clip_w, 0, (int)VRAM_W - 1);\n'
             '        int rh = clampi(clip_h, 0, (int)VRAM_H - 1);\n'
             '        Draw_ClearImage(rx, ry, rw, rh, env[0x19], env[0x1A], env[0x1B]);\n'
             '    }\n'
             '    return 0;\n'
             '}\n',
             '    if (env[0x18]) {\n'
             '        int rx = clip_x, ry = clip_y;\n'
             '        int rw = clampi(clip_w, 0, (int)VRAM_W - 1);\n'
             '        int rh = clampi(clip_h, 0, (int)VRAM_H - 1);\n'
             '        uint32_t _tc = x5_bench_now();\n'
             '        Draw_ClearImage(rx, ry, rw, rh, env[0x19], env[0x1A], env[0x1B]);\n'
             '        x5_bench_add_env_clear(x5_bench_now() - _tc);\n'
             '    }\n'
             '    x5_bench_add_env(x5_bench_now() - _t);\n'
             '    }\n'
             '    return 0;\n'
             '}\n',
             "putdrawenv tail")
    path.write_text(s)


def apply(rt_dir: Path, render_dir: Path) -> None:
    patch_main(rt_dir / "x5_main.c")
    patch_frame(rt_dir / "x5_frame.c")
    patch_video(render_dir / "x5_ds_video.c")
    patch_gpu(render_dir / "x5_gpu.c")
