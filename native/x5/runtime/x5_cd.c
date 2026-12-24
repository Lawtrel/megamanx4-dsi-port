/* PSY-Q CD-ROM services: virtual disc drive for X5.
 *
 * Mirrors the HLE contract in native/x5/emulator.py exactly.  File access is
 * abstracted behind weak hooks (x5_cd_fs_*, x5_cd_disc_read_raw,
 * x5_cd_preload_overlay) so no game data is embedded here and the platform
 * layer can serve files from NitroFS or a host test provider.
 */
#include <stdint.h>
#include <stddef.h>
#include "x5_psx.h"
#include "memory_map.h"

#define CD_LBA_DAT          26u
#define CD_LBA_BIN          23693u
#define CD_LBA_CAPLOGO      24369u
#define CD_LBA_X5OP         25305u
#define CD_LBA_BGMXA        35289u
#define CD_SIZE_DAT         47935488u
#define CD_SIZE_BIN         1384448u
#define CD_SIZE_CAPLOGO     1916928u
#define CD_SIZE_X5OP        20447232u
#define CD_SIZE_BGMXA       397983744u
#define CD_BIN_MEMBERS      59u
#define CD_SECTOR_BYTES     2352u
#define CD_DATA_BYTES       2048u
#define CD_CACHE_SLOTS      4u

extern volatile uint32_t D_800E5A30;
extern volatile uint32_t D_800E5A24;
extern volatile uint32_t D_800E5A1C;
extern volatile uint8_t D_800E5BE9;
extern volatile uint32_t x5_slot_a_id;
extern volatile uint32_t x5_slot_b_id;

typedef struct {
    int active;
    int sector_valid;
    uint32_t sector_number;
    uint32_t getsector_count;
    uint8_t sector_buf[CD_SECTOR_BYTES];
    uint8_t last_intr;
    uint8_t last_result;
    uint8_t status;
    uint32_t pos_lba;
    uint8_t pos_raw[4];
    uint8_t mode;
    uint8_t filter[2];
    uint32_t last_com;
    uintptr_t cb;
    uintptr_t data_cb;

    int member_active;
    uint32_t member_idx;
    uint32_t member_lba;
    uint32_t member_msize;
    const uint8_t *member_blob;
    uint32_t member_blob_size;

    int toc_valid;
    int32_t toc_off[CD_BIN_MEMBERS];
    int32_t toc_size[CD_BIN_MEMBERS];
} X5CdState;

static X5CdState cd = {
    .last_intr = 2,
    .last_result = 0,
};

static uint8_t cd_cache_data[CD_CACHE_SLOTS][CD_SECTOR_BYTES];
static uint32_t cd_cache_lba[CD_CACHE_SLOTS];
static uint8_t cd_cache_valid[CD_CACHE_SLOTS];

/* ------------------------------------------------------------- helpers -- */

static void cd_zero(void *p, size_t n) {
    uint8_t *d = (uint8_t *)p;
    while (n--) *d++ = 0;
}

static void cd_copy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
}

static uint8_t cd_rd8(const void *p) {
    return *(const volatile uint8_t *)p;
}

static void cd_wr8(void *p, uint8_t v) {
    *(volatile uint8_t *)p = v;
}

static uint8_t cd_bcd_enc(uint32_t n) {
    n %= 100u;
    return (uint8_t)(((n / 10u) << 4) | (n % 10u));
}

static uint32_t cd_bcd_dec(uint8_t v) {
    return (uint32_t)(((v >> 4) & 0x0Fu) * 10u + (v & 0x0Fu));
}

static void cd_msf_bcd(uint64_t frames, uint8_t out[3]) {
    uint64_t f = frames % 75u;
    uint64_t s = (frames / 75u) % 60u;
    uint64_t m = (frames / 75u / 60u) % 100u;
    out[0] = cd_bcd_enc((uint32_t)m);
    out[1] = cd_bcd_enc((uint32_t)s);
    out[2] = cd_bcd_enc((uint32_t)f);
}

static void cd_pos_bcd(uint32_t lba, uint8_t out[4]) {
    cd_msf_bcd((uint64_t)lba + 150u, out);
    out[3] = 0;
}

static int32_t cd_pos_to_int_bytes(const uint8_t b[3]) {
    uint32_t m = cd_bcd_dec(b[0]);
    uint32_t s = cd_bcd_dec(b[1]);
    uint32_t f = cd_bcd_dec(b[2]);
    return (int32_t)((m * 60u + s) * 75u + f - 150u);
}

static const char *cd_strstr(const char *hay, const char *needle) {
    const char *p;
    if (!*needle) return hay;
    for (p = hay; *p; p++) {
        const char *a = p;
        const char *b = needle;
        while (*a && *b && *a == *b) {
            a++;
            b++;
        }
        if (!*b) return p;
    }
    return 0;
}

static uint32_t cd_size_or(const char *name, uint32_t fallback) {
    uint32_t sz = x5_cd_fs_size(name);
    return sz ? sz : fallback;
}

/* ---------------------------------------------------------- weak hooks -- */

__attribute__((weak))
uint32_t x5_cd_fs_size(const char *name) {
    (void)name;
    return 0;
}

__attribute__((weak))
int x5_cd_fs_read(const char *name, uint32_t offset, void *dst, uint32_t len) {
    (void)name;
    (void)offset;
    (void)dst;
    (void)len;
    return 0;
}

__attribute__((weak))
int x5_cd_disc_read_raw(uint32_t lba, void *dst_2352) {
    (void)lba;
    (void)dst_2352;
    return 0;
}

__attribute__((weak))
int x5_cd_preload_overlay(uint32_t idx, uint32_t dest,
                          const uint8_t **blob, uint32_t *blob_size) {
    (void)idx;
    (void)dest;
    if (blob) *blob = 0;
    if (blob_size) *blob_size = 0;
    return 0;
}

/* --------------------------------------------------------- sector I/O -- */

void x5_cd_cache_invalidate(void) {
    unsigned i;
    for (i = 0; i < CD_CACHE_SLOTS; i++) {
        cd_cache_valid[i] = 0;
        cd_cache_lba[i] = 0;
    }
}

static void cd_make_sector(uint32_t lba, const uint8_t data[CD_DATA_BYTES],
                           uint8_t sec[CD_SECTOR_BYTES]) {
    static const uint8_t subhdr[8] = { 0x00, 0x00, 0x08, 0x00,
                                       0x00, 0x00, 0x08, 0x00 };
    cd_zero(sec, CD_SECTOR_BYTES);
    cd_msf_bcd((uint64_t)lba + 150u, &sec[12]);
    sec[15] = 2;
    cd_copy(&sec[16], subhdr, sizeof(subhdr));
    cd_copy(&sec[24], data, CD_DATA_BYTES);
}

static int cd_load_toc(void) {
    static uint8_t toc[CD_BIN_MEMBERS * 8u];
    uint32_t i;
    if (cd.toc_valid) return 1;
    cd_zero(toc, sizeof(toc));
    if (!x5_cd_fs_read("ROCK_X5.BIN", 0, toc, sizeof(toc)))
        return 0;
    for (i = 0; i < CD_BIN_MEMBERS; i++) {
        const uint8_t *p = &toc[i * 8u];
        uint32_t off = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        uint32_t size = (uint32_t)p[4] | ((uint32_t)p[5] << 8) |
                        ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
        cd.toc_off[i] = (int32_t)off;
        cd.toc_size[i] = (int32_t)size;
    }
    cd.toc_valid = 1;
    return 1;
}

static void cd_build_raw_sector(uint32_t lba, uint8_t sec[CD_SECTOR_BYTES]) {
    uint8_t data[CD_DATA_BYTES];

    /* Preloaded ROCK_X5.BIN member: serve the native blob (zero-padded). */
    if (cd.member_active) {
        uint32_t msize = cd.member_msize;
        uint32_t nsec = (msize + 2047u) / 2048u;
        if (lba >= cd.member_lba && (lba - cd.member_lba) < nsec) {
            uint64_t off = (uint64_t)(lba - cd.member_lba) * CD_DATA_BYTES;
            cd_zero(data, sizeof(data));
            if (cd.member_blob && off < (uint64_t)cd.member_blob_size) {
                uint64_t left = (uint64_t)cd.member_blob_size - off;
                uint32_t copy = left > CD_DATA_BYTES ? CD_DATA_BYTES : (uint32_t)left;
                cd_copy(data, cd.member_blob + (uint32_t)off, copy);
            }
            cd_make_sector(lba, data, sec);
            return;
        }
    }

    /* ROCK_X5.DAT range. */
    {
        uint32_t dat_size = cd_size_or("ROCK_X5.DAT", CD_SIZE_DAT);
        uint64_t dat_end = (uint64_t)CD_LBA_DAT + ((uint64_t)dat_size / CD_DATA_BYTES);
        if (lba >= CD_LBA_DAT && (uint64_t)lba < dat_end) {
            uint32_t off = (lba - CD_LBA_DAT) * CD_DATA_BYTES;
            cd_zero(data, sizeof(data));
            (void)x5_cd_fs_read("ROCK_X5.DAT", off, data, CD_DATA_BYTES);
            cd_make_sector(lba, data, sec);
            return;
        }
    }

    /* ROCK_X5.BIN range. */
    {
        uint32_t bin_size = cd_size_or("ROCK_X5.BIN", CD_SIZE_BIN);
        uint64_t bin_end = (uint64_t)CD_LBA_BIN + ((uint64_t)bin_size / CD_DATA_BYTES);
        if (lba >= CD_LBA_BIN && (uint64_t)lba < bin_end) {
            uint32_t off = (lba - CD_LBA_BIN) * CD_DATA_BYTES;
            cd_zero(data, sizeof(data));
            (void)x5_cd_fs_read("ROCK_X5.BIN", off, data, CD_DATA_BYTES);
            cd_make_sector(lba, data, sec);
            return;
        }
    }

    /* Optional raw 2352-byte disc image fallback. */
    if (x5_cd_disc_read_raw(lba, sec))
        return;

    cd_zero(data, sizeof(data));
    cd_make_sector(lba, data, sec);
}

static void cd_raw_sector(uint32_t lba, uint8_t out[CD_SECTOR_BYTES]) {
    uint32_t slot = lba & (CD_CACHE_SLOTS - 1u);
    if (cd_cache_valid[slot] && cd_cache_lba[slot] == lba) {
        cd_copy(out, cd_cache_data[slot], CD_SECTOR_BYTES);
        return;
    }
    cd_build_raw_sector(lba, out);
    cd_copy(cd_cache_data[slot], out, CD_SECTOR_BYTES);
    cd_cache_lba[slot] = lba;
    cd_cache_valid[slot] = 1;
}

static void cd_raw_data(uint32_t lba, uint8_t out[CD_DATA_BYTES]) {
    uint8_t sec[CD_SECTOR_BYTES];
    cd_raw_sector(lba, sec);
    cd_copy(out, &sec[24], CD_DATA_BYTES);
}

/* ------------------------------------------------------- CD state logic -- */

static void cd_setloc(const void *param) {
    uint8_t b[4];
    unsigned i;
    for (i = 0; i < 4; i++) {
        b[i] = cd_rd8((const uint8_t *)param + i);
        cd.pos_raw[i] = b[i];
    }
    cd.pos_lba = (uint32_t)cd_pos_to_int_bytes(b);
}

static void cd_start_read(uint8_t com) {
    cd.last_com = com;
    cd.sector_number = cd.pos_lba;
    cd.sector_valid = 0;
    cd.getsector_count = 0;
    cd.active = 1;
    cd.status = (uint8_t)((cd.status | 0x60u) & 0xFFu);
    cd.last_intr = 2;
    cd.member_active = 0;

    if (D_800E5A30 == 0) {
        uint32_t idx = (uint32_t)D_800E5BE9;
        uint32_t lba = (uint32_t)D_800E5A24 + 1u;
        if (idx < CD_BIN_MEMBERS && cd_load_toc()) {
            uint32_t mlba = (uint32_t)((int32_t)CD_LBA_BIN + cd.toc_off[idx]);
            if (lba == mlba) {
                uint32_t dest = (uint32_t)D_800E5A1C;
                const uint8_t *blob = 0;
                uint32_t blob_size = 0;
                int loaded = x5_cd_preload_overlay(idx, dest, &blob, &blob_size);
                if (!loaded) {
                    blob = 0;
                    blob_size = 0;
                }
                if (dest == X5_SLOT_A_BASE) {
                    x5_slot_a_id = idx;
                } else if (dest == X5_SLOT_B_BASE) {
                    x5_slot_b_id = idx;
                }
                cd.member_active = 1;
                cd.member_idx = idx;
                cd.member_lba = mlba;
                cd.member_msize = cd.toc_size[idx] > 0 ?
                                   (uint32_t)cd.toc_size[idx] : 0u;
                cd.member_blob = blob;
                cd.member_blob_size = blob_size;
            }
        }
    }
    x5_cd_cache_invalidate();
}

static void cd_pause(void) {
    cd.active = 0;
    cd.sector_valid = 0;
    cd.status = (uint8_t)(cd.status & (uint8_t)~0x60u);
    cd.last_intr = 2;
    cd.last_com = 9;
}

static int cd_ready_impl(void *result) {
    if (!cd.active) return 0;
    if (!cd.sector_valid) {
        cd_raw_sector(cd.sector_number, cd.sector_buf);
        cd.sector_valid = 1;
        cd.getsector_count = 0;
    }
    if (result) cd_wr8(result, cd.status);
    return 1;
}

static int cd_getsector_impl(void *buf, uint32_t size_words) {
    uint32_t offset;
    uint32_t nbytes;
    uint32_t avail;
    uint32_t copy;
    uint8_t *dst;
    if (!cd.sector_valid || !buf) return 0;
    offset = (cd.getsector_count == 0) ? 12u : 24u;
    cd.getsector_count++;
    nbytes = (size_words > 0x10000u) ? 0x40000u : (size_words * 4u);
    avail = (offset < CD_SECTOR_BYTES) ? (CD_SECTOR_BYTES - offset) : 0u;
    copy = (nbytes < avail) ? nbytes : avail;
    dst = (uint8_t *)buf;
    if (copy) cd_copy(dst, &cd.sector_buf[offset], copy);
    if (nbytes > copy) cd_zero(dst + copy, nbytes - copy);
    if (offset == 24u) {
        cd.sector_valid = 0;
        cd.sector_number++;
        cd.getsector_count = 0;
    }
    return 1;
}

static int cd_sync_impl(void *result) {
    if (result) cd_wr8(result, cd.last_result);
    return cd.last_intr;
}

static int cd_cw(uint32_t cmd, const void *param, void *result) {
    uint8_t c = (uint8_t)cmd;
    cd.last_com = c;
    cd.last_intr = 2;

    switch (c) {
    case 0x01: /* CdlNop / get status */
        if (result) cd_wr8(result, cd.status);
        return 1;
    case 0x02: /* CdlSetloc */
        if (param) cd_setloc(param);
        return 1;
    case 0x06: /* CdlReadN */
    case 0x1B: /* CdlReadS */
        cd_start_read(c);
        return 1;
    case 0x09: /* CdlPause */
        cd_pause();
        if (result) cd_wr8(result, cd.status);
        return 1;
    case 0x0D: /* CdlSetfilter */
        if (param) {
            cd.filter[0] = cd_rd8(param);
            cd.filter[1] = cd_rd8((const uint8_t *)param + 1);
        }
        return 1;
    case 0x0E: /* CdlSetmode */
        if (param) cd.mode = cd_rd8(param);
        return 1;
    case 0x0F: /* CdlGetparam */
        if (result) {
            uint8_t *r = (uint8_t *)result;
            cd_wr8(r + 0, cd.mode);
            cd_wr8(r + 1, 0);
            cd_wr8(r + 2, 0);
            cd_wr8(r + 3, 0);
        }
        return 1;
    case 0x10: /* CdlGetlocL */
        if (result) {
            uint8_t *r = (uint8_t *)result;
            if (cd.sector_valid) {
                unsigned i;
                for (i = 0; i < 8; i++) cd_wr8(r + i, cd.sector_buf[12 + i]);
            } else {
                uint8_t msf[3];
                cd_msf_bcd((uint64_t)cd.pos_lba + 150u, msf);
                cd_wr8(r + 0, msf[0]);
                cd_wr8(r + 1, msf[1]);
                cd_wr8(r + 2, msf[2]);
                cd_wr8(r + 3, 2);
                cd_wr8(r + 4, 0);
                cd_wr8(r + 5, 0);
                cd_wr8(r + 6, 8);
                cd_wr8(r + 7, 0);
            }
        }
        return 1;
    case 0x11: { /* CdlGetlocP */
        if (result) {
            uint8_t *r = (uint8_t *)result;
            uint8_t rm[3], am[3];
            cd_msf_bcd((uint64_t)cd.pos_lba, rm);
            cd_msf_bcd((uint64_t)cd.pos_lba + 150u, am);
            cd_wr8(r + 0, 0x01);
            cd_wr8(r + 1, 0x01);
            cd_wr8(r + 2, rm[0]);
            cd_wr8(r + 3, rm[1]);
            cd_wr8(r + 4, rm[2]);
            cd_wr8(r + 5, am[0]);
            cd_wr8(r + 6, am[1]);
            cd_wr8(r + 7, am[2]);
        }
        return 1;
    }
    case 0x15: /* CdlSeekL */
        if (param) cd_setloc(param);
        return 1;
    case 0x00:
    default:
        return 1;
    }
}

void x5_cd_runtime_reset(void) {
    cd_zero(&cd, sizeof(cd));
    cd.last_intr = 2;
    x5_cd_cache_invalidate();
}

/* ------------------------------------------------------ exported PSY-Q -- */

int32_t CdInit(void) {
    cd.last_intr = 2;
    return 1;
}

int32_t CdReset(void) {
    cd.active = 0;
    cd.sector_valid = 0;
    cd.status = 0;
    cd.last_intr = 2;
    x5_cd_cache_invalidate();
    return 1;
}

int32_t CdControl(uint32_t cmd, const void *param, void *result) {
    return cd_cw(cmd, param, result);
}

int32_t CdControlF(uint32_t cmd, const void *param) {
    return cd_cw(cmd, param, 0);
}

int32_t CdControlB(uint32_t cmd, const void *param, void *result) {
    if (!cd_cw(cmd, param, result))
        return 0;
    return (cd_sync_impl(result) == 2) ? 1 : 0;
}

int32_t CdReady(int32_t mode, void *result) {
    (void)mode;
    return cd_ready_impl(result);
}

int32_t CdGetSector(void *buf, uint32_t size_words) {
    return cd_getsector_impl(buf, size_words);
}

int32_t CdSync(int32_t mode, void *result) {
    (void)mode;
    return cd_sync_impl(result);
}

int32_t CdLastCom(void) {
    return (int32_t)cd.last_com;
}

int32_t CdMix(void) {
    return 1;
}

int32_t CdRead(int32_t sectors, void *buf, int32_t mode) {
    uint32_t lba;
    int32_t n;
    (void)mode;
    n = sectors;
    if (n < 0) n = 0;
    if (n > 4096) n = 4096;
    lba = cd.pos_lba;
    if (buf) {
        uint8_t *dst = (uint8_t *)buf;
        int32_t i;
        for (i = 0; i < n; i++) {
            cd_raw_data(lba + (uint32_t)i, dst + (uint32_t)i * CD_DATA_BYTES);
        }
    }
    cd.pos_lba = lba + (uint32_t)n;
    cd.last_intr = 2;
    cd.last_com = 6;
    return 1;
}

int32_t CdRead2(int32_t mode) {
    (void)mode;
    cd.last_com = 6;
    cd.sector_number = cd.pos_lba;
    cd.sector_valid = 0;
    cd.getsector_count = 0;
    cd.active = 1;
    cd.member_active = 0;
    cd.status = (uint8_t)((cd.status | 0x60u) & 0xFFu);
    cd.last_intr = 2;
    x5_cd_cache_invalidate();
    return 1;
}

int32_t CdReadSync(int32_t mode, void *result) {
    (void)mode;
    if (result) cd_wr8(result, 0);
    return 0;
}

int32_t CdSearchFile(void *fp, const char *name) {
    typedef struct {
        const char *tag;
        uint32_t lba;
        uint32_t size;
        const char *fname;
    } CdFileEnt;
    static const CdFileEnt table[5] = {
        { "ROCK_X5.DAT", CD_LBA_DAT, CD_SIZE_DAT, "ROCK_X5.DAT;1" },
        { "ROCK_X5.BIN", CD_LBA_BIN, CD_SIZE_BIN, "ROCK_X5.BIN;1" },
        { "CAPLOGO.STR", CD_LBA_CAPLOGO, CD_SIZE_CAPLOGO, "CAPLOGO.STR;1" },
        { "X5OP.STR", CD_LBA_X5OP, CD_SIZE_X5OP, "X5OP.STR;1" },
        { "BGM.XA", CD_LBA_BGMXA, CD_SIZE_BGMXA, "BGM.XA;1" },
    };
    char key[129];
    unsigned i;
    const CdFileEnt *hit = 0;

    for (i = 0; i < 128; i++) {
        uint8_t c = cd_rd8(name + i);
        if (c == 0) break;
        if (c >= 'a' && c <= 'z') c = (uint8_t)(c - 32);
        if (c == '/') c = '\\';
        key[i] = (char)c;
    }
    key[i] = 0;

    for (i = 0; i < 5; i++) {
        if (cd_strstr(key, table[i].tag)) {
            hit = &table[i];
            break;
        }
    }
    if (!hit) return 0;

    if (fp) {
        uint8_t *f = (uint8_t *)fp;
        uint8_t posb[4];
        uint32_t size = cd_size_or(hit->tag, hit->size);
        unsigned n = 0;
        unsigned j;
        cd_pos_bcd(hit->lba, posb);
        for (j = 0; j < 4; j++) cd_wr8(f + j, posb[j]);
        cd_wr8(f + 4, (uint8_t)(size & 0xFFu));
        cd_wr8(f + 5, (uint8_t)((size >> 8) & 0xFFu));
        cd_wr8(f + 6, (uint8_t)((size >> 16) & 0xFFu));
        cd_wr8(f + 7, (uint8_t)((size >> 24) & 0xFFu));
        while (n < 15 && hit->fname[n]) {
            cd_wr8(f + 8 + n, (uint8_t)hit->fname[n]);
            n++;
        }
        while (n < 16) {
            cd_wr8(f + 8 + n, 0);
            n++;
        }
    }
    return 1;
}

void *CdIntToPos(int32_t i, void *pos) {
    uint8_t b[4];
    uint8_t *p = (uint8_t *)pos;
    cd_pos_bcd((uint32_t)i, b);
    cd_wr8(p + 0, b[0]);
    cd_wr8(p + 1, b[1]);
    cd_wr8(p + 2, b[2]);
    return pos;
}

int32_t CdPosToInt(const void *addr) {
    uint8_t b[3];
    const uint8_t *p = (const uint8_t *)addr;
    b[0] = cd_rd8(p + 0);
    b[1] = cd_rd8(p + 1);
    b[2] = cd_rd8(p + 2);
    return cd_pos_to_int_bytes(b);
}

uintptr_t CdReadyCallback(uintptr_t cb) {
    uintptr_t prev = cd.cb;
    cd.cb = cb;
    return prev;
}

uintptr_t CdDataCallback(uintptr_t cb) {
    uintptr_t prev = cd.data_cb;
    cd.data_cb = cb;
    return prev;
}

int x5_cd_callback_pending(void) {
    return (cd.active && cd.cb != 0) ? 1 : 0;
}

uintptr_t x5_cd_callback_get(void) {
    return cd.cb;
}
