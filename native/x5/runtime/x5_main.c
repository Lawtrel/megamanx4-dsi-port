/* Native DSi entry point and platform hooks for Mega Man X5.
 *
 * Loads the linked X5 main module and native overlays from NitroFS into DSi
 * extended RAM, clears the game BSS/PS1 arenas, patches every DSi autostub
 * thunk with its native runtime service or b_dispatch target, then jumps to
 * the game's `main` with the same initial CPU state used by the validated
 * Unicorn harness (SP=0x02FF0000, Thumb/SVC, IRQ+FIQ off).
 */
#include <nds.h>
#include <stdio.h>
#include <string.h>
#include <calico/nds/nitrorom.h>
#include <calico/nds/env.h>
#include <calico/nds/ntrcard.h>
#include <fat.h>
#ifdef X5_SAVE_FAT
#include <sys/stat.h>
#endif

#include "x5_psx.h"
#include "x5_audio.h"
#include "x5_tasks.h"
#include "x5_gpu.h"
#include "x5_3d.h"
#include "x5_binds.h"
#include "memory_map.h"
#include "x5_layout.h"
#include "x5_save.h"
#include "x5_diag.h"

#ifdef X5_DEBUG_LOGS
#define X5_LOG(...) iprintf(__VA_ARGS__)
#else
#define X5_LOG(...) ((void)0)
#endif

extern const uint32_t x5_main_blob_size;
extern const uint32_t x5_main_bss_start;
extern const uint32_t x5_main_bss_size;
extern const uint32_t x5_ovl_blob_size[59];
extern const uint32_t x5_ovl_load_size[59];
extern const uint32_t x5_ovl_image_size[59];
extern const uint32_t x5_ovl_code_size[59];

void x5_start_game(uint32_t fn) __attribute__((noreturn));
void x5_services_reset(void);
uint32_t x5_frame_count(void);
extern volatile uint8_t g_playthrough_state[];
extern volatile uint8_t D_800D1F28[];

/* ------------------------------------------------------------------ state -- */

#define X5_OVL_COUNT        59u
#define X5_OVL_CACHE_BASE   0x02B00000u  /* free DSi RAM between PS1 VRAM and handle area */
#define X5_OVL_CACHE_LIMIT  0x02E10000u  /* x5_audio.c owns 0x02E10000..0x02F00000 */
#define X5_NITRO_CHUNK      0x10000u

#define X5_FILE_MAIN        0u
#define X5_FILE_DAT         (1u + X5_OVL_COUNT)
#define X5_FILE_BIN         (2u + X5_OVL_COUNT)
#define X5_FILE_COUNT       (3u + X5_OVL_COUNT)

static NitroRom *g_nr;
static NitroRom g_nr_obj;
static int g_nr_failed;
/* Diagnostics for the failure screen (hardware boot-source reporting). */
static int g_nr_boot_src = -1;
static int g_nr_argv_state; /* 0 none, 1 header but no argv0, 2 has argv0 */
static int g_nr_fat_tried, g_nr_fat_ok;
static int g_nr_card_tried, g_nr_card_open_ok, g_nr_card_table_ok;
static int g_file_id[X5_FILE_COUNT];
static uint32_t g_ovl_cache_size[X5_OVL_COUNT];
static int32_t g_ovl_cache_off[X5_OVL_COUNT];
static uint8_t g_ovl_loaded[X5_OVL_COUNT];
static int32_t g_ovl_last_idx = -1;
static uint32_t g_ovl_last_dest;
static uint32_t g_ovl_loads;

/* --- NitroFS self-access with hardware fallbacks -------------------------
 * nitroromGetSelf() picks exactly one mechanism: stdio open(argv[0]) when
 * the launcher passed argv, otherwise ntrcard when boot_src == Card. On
 * real hardware both can fail where the emulator succeeds: flashcart
 * launchers pass argv[0] (an SD path) but no FAT/libdvm driver is mounted
 * yet, and some cart kernels leave the card in a state ntrcardOpen()
 * rejects. Try, in order: the plain call; our own card open when booted
 * from Slot-1; FAT init + retry when argv[0] exists. The result is cached
 * for every other runtime user (CD blobs, audio, SFX). */
static bool x5_card_read(void *user, u32 offset, void *buf, u32 size) {
    (void)user;
    return ntrcardRomRead(-1, offset, buf, size);
}

static void x5_card_close(void *user) {
    (void)user;
    ntrcardClose();
}

static const NitroRomIface x5_card_iface = { x5_card_read, x5_card_close };

NitroRom *x5_nitrorom_self(void) {
    EnvNdsHeader *hdr;
    EnvNdsArgvHeader *ah;

    if (g_nr) return g_nr;
    if (g_nr_failed) return NULL;

    g_nr = nitroromGetSelf();
    if (g_nr) return g_nr;

    g_nr_boot_src = (int)g_envBootParam->boot_src;
    ah = g_envNdsArgvHeader;
    if (ah->magic == ENV_NDS_ARGV_MAGIC && ah->argc > 0 && ah->argv &&
        ah->argv[0] && ah->argv[0][0])
        g_nr_argv_state = 2;
    else if (ah->magic == ENV_NDS_ARGV_MAGIC)
        g_nr_argv_state = 1;

    /* Booted from a Slot-1 card: open the card ourselves and parse the
     * FNT/FAT from the application header copy. This bypasses the argv
     * branch of nitroromGetSelf() entirely. */
    if (g_nr_boot_src == (int)EnvBootSrc_Card) {
        g_nr_card_tried = 1;
        if (ntrcardOpen()) {
            NitroRomParams prm;
            hdr = g_envAppNdsHeader;
            memset(&prm, 0, sizeof(prm));
            prm.fat_offset = hdr->fat_rom_offset;
            prm.fat_sz = hdr->fat_size;
            prm.fnt_offset = hdr->fnt_rom_offset;
            prm.fnt_sz = hdr->fnt_size;
            prm.img_offset = 0;
            if (nitroromOpen(&g_nr_obj, &prm, &x5_card_iface, NULL)) {
                g_nr_card_open_ok = 1;
                if (nitroromResolvePath(&g_nr_obj, NITROROM_ROOT_DIR,
                                        "main.bin") >= 0) {
                    g_nr_card_table_ok = 1;
                    g_nr = &g_nr_obj;
                    return g_nr;
                }
                nitroromClose(&g_nr_obj);
            }
            ntrcardClose();
        }
    }

    /* Launcher passed argv[0] (typically an SD path): mount FAT/DLDI so
     * the stdio open inside nitroromGetSelf() can find the ROM file. */
    if (g_nr_argv_state == 2) {
        g_nr_fat_tried = 1;
        g_nr_fat_ok = fatInitDefault() ? 1 : 0;
        if (g_nr_fat_ok) {
            g_nr = nitroromGetSelf();
            if (g_nr) return g_nr;
        }
    }

    g_nr_failed = 1;
    return NULL;
}

void x5_overlay_info(int32_t *last_idx, uint32_t *last_dest,
                     uint32_t *loads) {
    if (last_idx) *last_idx = g_ovl_last_idx;
    if (last_dest) *last_dest = g_ovl_last_dest;
    if (loads) *loads = g_ovl_loads;
}

static void x5_fail_screen(const char *title, const char *detail) {
    iprintf("\x1b[2J\x1b[0;0H%s\n\n%s\n\nDesligue o console.\n",
            title, detail ? detail : "");
}

static void x5_halt_forever(void) {
    for (;;) {
    }
}

static void crash_handler(ExcptContext *ctx, unsigned flags) {
#ifdef X5_DIAG
    x5_diag_crash(ctx, flags);
    for (;;) __asm__ volatile("nop");
#else
    iprintf("\x1b[2J\x1b[0;0HX5 ARM9 EXCECAO %x\n"
            "PC=%08lx LR=%08lx SP=%08lx\n"
            "CPSR=%08lx\n",
            flags,
            (unsigned long)ctx->r[15], (unsigned long)ctx->r[14],
            (unsigned long)ctx->r[13], (unsigned long)ctx->cpsr);
    for (unsigned i = 0; i < 12; i += 2) {
        iprintf("R%02u=%08lx R%02u=%08lx\n", i,
                (unsigned long)ctx->r[i], i + 1,
                (unsigned long)ctx->r[i + 1]);
    }
    iprintf("F=%lu R12=%08lx\n", (unsigned long)x5_frame_count(), (unsigned long)ctx->r[12]);
    iprintf("G=%u,%u,%u,%u c=%u d=%u T=%u,%u\n", g_playthrough_state[0], g_playthrough_state[1], g_playthrough_state[2], g_playthrough_state[3], g_playthrough_state[0x0C], g_playthrough_state[0x0D], D_800D1F28[0], D_800D1F28[1]);
    {
        uint32_t spv = (uint32_t)ctx->r[13];
        if (spv >= 0x02000000u && spv < 0x03000000u) {
            const volatile uint32_t *st = (const volatile uint32_t *)(uintptr_t)spv;
            iprintf("STK %08lx %08lx %08lx %08lx\n", (unsigned long)st[0], (unsigned long)st[1], (unsigned long)st[2], (unsigned long)st[3]);
            iprintf("STK %08lx %08lx %08lx %08lx\n", (unsigned long)st[4], (unsigned long)st[5], (unsigned long)st[6], (unsigned long)st[7]);
        }
    }
    iprintf("Travado.\n");
    for (;;) __asm__ volatile("nop");
#endif
}

void x5_runtime_fail(const char *msg) {
    iprintf("\x1b[2J\x1b[0;0HX5 FALHA\n\n%s\n", msg ? msg : "?");
    for (;;) {
    }
}

/* Entry used when the game's main unexpectedly returns. */
void x5_game_exited(void) {
    x5_runtime_fail("main do jogo retornou");
}
/* x5_frame_asm.S x5_enter_main refers to this symbol as its return LR. */
void x5_main_returned(void) {
    x5_game_exited();
}

/* ------------------------------------------------------------- NitroFS I/O -- */

static void x5_make_ovl_name(char out[16], uint32_t idx) {
    out[0] = 'o'; out[1] = 'v'; out[2] = 'l';
    out[3] = (char)('0' + (idx / 10u) % 10u);
    out[4] = (char)('0' + (idx % 10u));
    out[5] = '.'; out[6] = 'b'; out[7] = 'i'; out[8] = 'n'; out[9] = 0;
}

static int x5_resolve_file(const char *name) {
    int id;
    if (!g_nr) return -1;
    id = nitroromResolvePath(g_nr, NITROROM_ROOT_DIR, name);
    if (id < 0 || id >= (int)NITROROM_ROOT_DIR) return -1;
    return id;
}

static int x5_read_file_chunks(int id, uint32_t offset, void *dst, uint32_t len) {
    uint8_t *out = (uint8_t *)dst;
    while (len) {
        uint32_t n = len > X5_NITRO_CHUNK ? X5_NITRO_CHUNK : len;
        if (!nitroromReadFile(g_nr, (u16)id, offset, out, n)) return 0;
        offset += n;
        out += n;
        len -= n;
    }
    return 1;
}

static int x5_name_is(const char *name, const char *want) {
    uint32_t i;
    for (i = 0; ; i++) {
        if (name[i] != want[i]) return 0;
        if (!want[i]) return 1;
    }
}

uint32_t x5_cd_fs_size(const char *name) {
    int id = -1;
    if (x5_name_is(name, "ROCK_X5.DAT")) id = g_file_id[X5_FILE_DAT];
    else if (x5_name_is(name, "ROCK_X5.BIN")) id = g_file_id[X5_FILE_BIN];
    if (id < 0 || !g_nr) return 0;
    return (uint32_t)nitroromGetFileSize(g_nr, (u16)id);
}

int x5_cd_fs_read(const char *name, uint32_t offset, void *dst, uint32_t len) {
    int id = -1;
    if (x5_name_is(name, "ROCK_X5.DAT")) id = g_file_id[X5_FILE_DAT];
    else if (x5_name_is(name, "ROCK_X5.BIN")) id = g_file_id[X5_FILE_BIN];
    if (id < 0 || !g_nr) return 0;
    return x5_read_file_chunks(id, offset, dst, len);
}

int x5_cd_disc_read_raw(uint32_t lba, void *dst_2352) {
    (void)lba;
    (void)dst_2352;
    /* The validated X5 flow never reads outside ROCK_X5.DAT / ROCK_X5.BIN;
     * the FMV/audio streams are handled by the fake STR/SPU HLE services. */
    return 0;
}

int x5_cd_preload_overlay(uint32_t idx, uint32_t dest,
                          const uint8_t **blob, uint32_t *blob_size) {
    const uint8_t *src;
    uint32_t size;
    if (idx >= X5_OVL_COUNT || g_ovl_cache_off[idx] < 0) {
        if (blob) *blob = 0;
        if (blob_size) *blob_size = 0;
        return 0;
    }
    size = g_ovl_cache_size[idx];
    src = (const uint8_t *)(uintptr_t)(X5_OVL_CACHE_BASE + (uint32_t)g_ovl_cache_off[idx]);
    if (!g_ovl_loaded[idx]) {
        if (!x5_read_file_chunks(g_file_id[1u + idx], 0, (void *)src, size)) {
            X5_LOG("falha lendo ovl%02lu\n", (unsigned long)idx);
            if (blob) *blob = 0;
            if (blob_size) *blob_size = 0;
            return 0;
        }
        g_ovl_loaded[idx] = 1;
    }
    {
        /* Overlay blobs are [data image][ARM code/rodata/data].  The image
         * lives in the 128 KiB slot window (the game uses RAM right after the
         * image as BSS/scratch); code is mapped to the slot's separate code
         * window so scratch buffers can never overwrite it. */
        uint32_t img_size = x5_ovl_image_size[idx];
        uint32_t code_size = x5_ovl_code_size[idx];
        uint32_t code_dest;
        if (img_size + code_size > size) {
            if (blob) *blob = 0;
            if (blob_size) *blob_size = 0;
            return 0;
        }
        if (dest == X5_SLOT_A_BASE && code_size <= X5_CODE_SLOT_SIZE) {
            code_dest = X5_SLOT_A_CODE;
        } else if (dest == X5_SLOT_B_BASE && code_size <= X5_CODE_SLOT_SIZE) {
            code_dest = X5_SLOT_B_CODE;
        } else {
            code_dest = 0;
        }
        if (dest >= 0x02000000u && dest < 0x03000000u && img_size && code_dest) {
            uint8_t *d = (uint8_t *)(uintptr_t)dest;
            uint8_t *c = (uint8_t *)(uintptr_t)code_dest;
            memcpy(d, src, img_size);
            DC_FlushRange(d, img_size);
            IC_InvalidateRange(d, img_size);
            if (code_size) {
                memcpy(c, src + img_size, code_size);
                DC_FlushRange(c, code_size);
                IC_InvalidateRange(c, code_size);
            }
        }
    }
    g_ovl_last_idx = (int32_t)idx;
    g_ovl_last_dest = dest;
    g_ovl_loads++;
    if (blob) *blob = src;
    if (blob_size) *blob_size = size;
    return 1;
}

/* --------------------------------------------------------------- platform -- */

uint32_t x5_pad_read_buttons(int port) {
    unsigned held;
    uint32_t b = 0;
    if (port != 0) return 0;
#ifdef X5_AUTO_INPUT
    {
        /* Deterministic playtest schedule mirrored from the Unicorn harness
         * (cd_probe.py): START, confirm menus, walk right and shoot/jump. */
        static uint32_t auto_frame;
        uint32_t f = ++auto_frame;
        if (f >= 2000u && f < 2002u) b |= 0x0800u; /* START */
        if (f >= 2300u && f < 2302u) b |= 0x0040u; /* CROSS */
        if (f >= 3000u && f < 3002u) b |= 0x0040u; /* CROSS */
        if (f >= 2000u && (f % 45u) < 3u) b |= 0x0040u; /* keep advancing */
        if (f >= 5600u) b |= 0x2000u; /* RIGHT */
        if (f >= 5800u && (f % 30u) < 3u) b |= 0x0080u; /* SQUARE */
        if (f >= 6400u && (f % 90u) < 3u) b |= 0x0020u; /* CIRCLE dash */
        return b;
    }
#endif
    scanKeys();
    held = keysHeld();
    if (held & KEY_A)      b |= 0x0040u; /* CROSS / confirm / jump */
    if (held & KEY_B)      b |= 0x0020u; /* CIRCLE / dash */
    if (held & KEY_Y)      b |= 0x0080u; /* SQUARE / shoot */
    if (held & KEY_X)      b |= 0x0010u; /* TRIANGLE / special */
    if (held & KEY_START)  b |= 0x0800u;
    if (held & KEY_SELECT) b |= 0x0100u;
    if (held & KEY_RIGHT)  b |= 0x2000u;
    if (held & KEY_LEFT)   b |= 0x8000u;
    if (held & KEY_UP)     b |= 0x1000u;
    if (held & KEY_DOWN)   b |= 0x4000u;
    if (held & KEY_L)      b |= 0x0004u; /* L1 */
    if (held & KEY_R)      b |= 0x0008u; /* R1 */
    return b;
}

void x5_present_hook(uint32_t frame, int32_t mode) {
    x5_gpu_present(frame, mode);
#ifdef X5_DIAG
    if (mode == 0) x5_diag_on_present(frame, mode);
#endif
}

/* ------------------------------------------------------------------ loader -- */

static void x5_load_blobs(void) {
    char name[16];
    uint32_t cache_cursor = X5_OVL_CACHE_BASE;
    uint32_t i;

    g_file_id[X5_FILE_MAIN] = x5_resolve_file("main.bin");
    g_file_id[X5_FILE_DAT] = x5_resolve_file("ROCK_X5.DAT");
    g_file_id[X5_FILE_BIN] = x5_resolve_file("ROCK_X5.BIN");
    for (i = 0; i < X5_OVL_COUNT; i++) {
        x5_make_ovl_name(name, i);
        g_file_id[1u + i] = x5_resolve_file(name);
        g_ovl_cache_off[i] = -1;
        g_ovl_cache_size[i] = 0;
        g_ovl_loaded[i] = 0;
    }
    if (g_file_id[X5_FILE_MAIN] < 0 || g_file_id[X5_FILE_DAT] < 0 ||
        g_file_id[X5_FILE_BIN] < 0) {
        x5_runtime_fail("NitroFS: main.bin / ROCK_X5.DAT / ROCK_X5.BIN ausente");
    }

    X5_LOG("main=%d id=%d size=%lu\n", g_file_id[X5_FILE_MAIN],
            (int)nitroromGetFileSize(g_nr, (u16)g_file_id[X5_FILE_MAIN]),
            (unsigned long)x5_main_blob_size);
    if (nitroromGetFileSize(g_nr, (u16)g_file_id[X5_FILE_MAIN]) != x5_main_blob_size) {
        x5_runtime_fail("main.bin com tamanho diferente do layout");
    }
    if (!x5_read_file_chunks(g_file_id[X5_FILE_MAIN], 0,
                             (void *)(uintptr_t)X5_MAIN_BASE,
                             x5_main_blob_size)) {
        x5_runtime_fail("falha lendo main.bin");
    }

    /* Reserve cache slots for all overlays, but only read each blob from
     * NitroFS on first preload; titles/boot do not touch most overlays. */
    for (i = 0; i < X5_OVL_COUNT; i++) {
        uint32_t sz = x5_ovl_blob_size[i];
        if (g_file_id[1u + i] < 0) {
            X5_LOG("ovl%02lu ausente\n", (unsigned long)i);
            continue;
        }
        if (sz != x5_ovl_load_size[i]) {
            X5_LOG("ovl%02lu load=%lu blob=%lu\n", (unsigned long)i,
                    (unsigned long)sz, (unsigned long)x5_ovl_load_size[i]);
        }
        if (nitroromGetFileSize(g_nr, (u16)g_file_id[1u + i]) != sz) {
            x5_runtime_fail("overlay com tamanho diferente do layout");
        }
        if (cache_cursor + sz >= X5_OVL_CACHE_LIMIT) {
            x5_runtime_fail("cache de overlays nao cabe na RAM");
        }
        g_ovl_cache_off[i] = (int32_t)(cache_cursor - X5_OVL_CACHE_BASE);
        g_ovl_cache_size[i] = sz;
        cache_cursor = (cache_cursor + sz + 15u) & ~15u;
    }
    X5_LOG("overlays em cache: %lu bytes\n",
            (unsigned long)(cache_cursor - X5_OVL_CACHE_BASE));
}

static void x5_zero_region(uint32_t base, uint32_t size) {
    volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)base;
    uint32_t n = size / 4u;
    uint32_t i;
    for (i = 0; i < n; i++) p[i] = 0;
}

static void x5_apply_binds(void) {
    uint32_t i;
    uint32_t patched = 0;
    uint32_t bad = 0;
    for (i = 0; i < x5_bind_count; i++) {
        const X5Bind *b = &x5_binds[i];
        uint32_t even = (b->literal - 12u);
        volatile uint32_t *lit = (volatile uint32_t *)(uintptr_t)b->literal;
        uint32_t first = *(volatile uint32_t *)(uintptr_t)even;
        if (first != 0x4C02B410u && first != 0x4770B410u) {
            /* Allow a few different-but-valid thunk encodings, just log. */
            if (bad < 5) {
                X5_LOG("thunk? %s @%08lx = %08lx\n", b->name,
                        (unsigned long)even, (unsigned long)first);
            }
            bad++;
        }
        *lit = b->target;
        patched++;
    }
    (void)patched;
    X5_LOG("binds: %lu/%lu patch (bad=%lu)\n", (unsigned long)patched,
            (unsigned long)x5_bind_count, (unsigned long)bad);
}

int x5_runtime_entry(void) {
    /* Keep the debug console on the sub-screen bank H so VRAM bank C stays
     * free for the X4-style 3D texture pool (A-D, slots 0..3). */
    videoSetModeSub(MODE_0_2D);
    vramSetBankH(VRAM_H_SUB_BG);
    consoleInit(NULL, 0, BgType_Text4bpp, BgSize_T_256x256, 15, 0, false,
                true);
#ifdef X5_DIAG
    x5_diag_reset();
#endif
    lcdMainOnTop();
    setExceptionHandler(crash_handler);
    X5_LOG("X5 native DSi\n");

    if (!isDSiMode()) {
        x5_fail_screen("MODO DSi NECESSARIO",
                       "RAM estendida indisponivel em modo DS");
        x5_halt_forever();
    }
    setCpuClock(true);
    X5_LOG("DSi=1 clk=%lu\n", (unsigned long)REG_SCFG_CLK);

    g_nr = x5_nitrorom_self();
    if (!g_nr) {
        char detail[256];
        EnvNdsArgvHeader *ah = g_envNdsArgvHeader;
        const char *a0 = (g_nr_argv_state == 2 && ah->argv && ah->argv[0])
                             ? ah->argv[0]
                             : "(sem argv)";
        snprintf(detail, sizeof(detail),
                 "nitroromGetSelf falhou\n"
                 "boot_src=%d (1=Slot1 4=RAM)\n"
                 "argv=%d fat=%d/%d card=%d/%d/%d\n"
                 "header fat=%08lx/%lx fnt=%08lx/%lx\n"
                 "unit=%d cap=%d argv0=%.48s",
                 g_nr_boot_src, g_nr_argv_state,
                 g_nr_fat_tried, g_nr_fat_ok,
                 g_nr_card_tried, g_nr_card_open_ok, g_nr_card_table_ok,
                 (unsigned long)g_envAppNdsHeader->fat_rom_offset,
                 (unsigned long)g_envAppNdsHeader->fat_size,
                 (unsigned long)g_envAppNdsHeader->fnt_rom_offset,
                 (unsigned long)g_envAppNdsHeader->fnt_size,
                 (int)g_envAppNdsHeader->unitcode,
                 (int)g_envAppNdsHeader->device_capacity, a0);
        x5_fail_screen("X5 FALHA", detail);
        x5_halt_forever();
    }
    X5_LOG("nitroFS ok\n");

    x5_load_blobs();

    /* Zero BSS and PS1 arenas before any game code runs. */
    x5_zero_region(x5_main_bss_start, x5_main_bss_size);
    x5_zero_region(X5_LOWRAM_BASE, X5_LOWRAM_SIZE);
    x5_zero_region(X5_HIGHRAM_BASE, X5_HIGHRAM_SIZE);
    x5_zero_region(X5_SCRATCHPAD_BASE, X5_SCRATCHPAD_SIZE);
    x5_zero_region(X5_TCB_BASE, X5_TCB_SIZE);
    /* Clear both overlay slots and their separate ARM code windows. */
    x5_zero_region(X5_SLOT_A_BASE, 0x40000u);
    x5_zero_region(X5_SLOT_A_CODE, 2u * X5_CODE_SLOT_SIZE);
    /* Free-range addresses used by the HLE stream/thread/callback emulation. */
    x5_zero_region(0x02F90000u, 0x200u);

    x5_apply_binds();

    x5_cd_runtime_reset();
    x5_tasks_reset();
    x5_services_reset();
    x5_audio_init();
    x5_audio_start();
    x5_save_reset();
#ifdef X5_SAVE_FAT
    X5_LOG("scfg_mc=%04x ", (unsigned)REG_SCFG_MC);
    if (fatInitDefault()) {
        static const char *const roots[] = { "sd:/mmx5", "fat:/mmx5" };
        unsigned d;
        for (d = 0; d < 2; d++) {
            if (FindDevice(roots[d]) < 0) continue;
            mkdir(roots[d], 0777);
            if (x5_save_set_root(roots[d]) == 0) break;
        }
    }
#endif
    x5_gpu_init();

    DC_FlushAll();
    IC_InvalidateAll();

    X5_LOG("iniciando main...\n");
    /* Do not use swiWaitForVBlank here: in integrated mode the X4 VBlank IRQ
     * may be disabled, and X5 runs with IRQs masked anyway. */
    x5_start_game(X5_MAIN_ENTRY);
    return 0;
}

#ifndef X5_INTEGRATED
int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    return x5_runtime_entry();
}
#else
void x5_launch_from_x4(void) {
    (void)x5_runtime_entry();
}
#endif
