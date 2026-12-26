/* Host test for the optimized virtual CD services (x5_cd.c).
 *
 * Exercises sector construction (header/data/tail), raw cache reuse,
 * preloaded BIN member overlay path, size/TOC caching, CdRead/CdRead2,
 * CdReady/CdGetSector, location commands and file search against expected
 * values computed independently in this file.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "x5_psx.h"
#include "x5_services.h"
#include "memory_map.h"

/* Exported PSY-Q CD services from x5_cd.c (installed in the bind table). */
int32_t CdInit(void);
int32_t CdReset(void);
int32_t CdControl(uint32_t cmd, const void *param, void *result);
int32_t CdControlF(uint32_t cmd, const void *param);
int32_t CdControlB(uint32_t cmd, const void *param, void *result);
int32_t CdReady(int32_t mode, void *result);
int32_t CdGetSector(void *buf, uint32_t size_words);
int32_t CdSync(int32_t mode, void *result);
int32_t CdLastCom(void);
int32_t CdMix(const uint8_t *vol);
int32_t CdRead(int32_t sectors, void *buf, int32_t mode);
int32_t CdRead2(int32_t mode);
int32_t CdReadSync(int32_t mode, void *result);
int32_t CdSearchFile(void *fp, const char *name);
void *CdIntToPos(int32_t i, void *pos);
int32_t CdPosToInt(const void *addr);
uintptr_t CdReadyCallback(uintptr_t cb);
uintptr_t CdDataCallback(uintptr_t cb);

/* Globals normally provided by the main module. */
volatile uint32_t D_800E5A30;
volatile uint32_t D_800E5A24;
volatile uint32_t D_800E5A1C;
volatile uint8_t D_800E5BE9;
volatile uint32_t x5_slot_a_id;
volatile uint32_t x5_slot_b_id;
volatile uint8_t D_800D51A0[4];
uint32_t x5_vsync_stack_depth;

#define DAT_SECTORS 8u
#define BIN_SECTORS 64u
#define CD_LBA_DAT 26u
#define CD_LBA_BIN 23693u
#define CD_SECTOR_BYTES 2352u
#define CD_DATA_BYTES 2048u
#define TOC_BYTES (59u * 8u)

static uint8_t dat_file[DAT_SECTORS * CD_DATA_BYTES];
static uint8_t bin_file[BIN_SECTORS * CD_DATA_BYTES];
static uint8_t overlay_blob[3000];
static uint32_t dat_size_calls, bin_size_calls;
static uint32_t dat_read_calls, bin_read_calls;
static uint32_t preload_calls, preload_idx, preload_dest;

static void test_bcd_enc(uint32_t n, uint8_t out[3]) {
    uint32_t f = (n + 150u) % 75u;
    uint32_t t = (n + 150u) / 75u;
    uint32_t s = t % 60u;
    uint32_t m = (t / 60u) % 100u;
    out[0] = (uint8_t)(((m / 10u) << 4) | (m % 10u));
    out[1] = (uint8_t)(((s / 10u) << 4) | (s % 10u));
    out[2] = (uint8_t)(((f / 10u) << 4) | (f % 10u));
}

static void test_msf_bcd(uint32_t frames, uint8_t out[3]) {
    uint32_t f = frames % 75u;
    uint32_t t = frames / 75u;
    uint32_t s = t % 60u;
    uint32_t m = (t / 60u) % 100u;
    out[0] = (uint8_t)(((m / 10u) << 4) | (m % 10u));
    out[1] = (uint8_t)(((s / 10u) << 4) | (s % 10u));
    out[2] = (uint8_t)(((f / 10u) << 4) | (f % 10u));
}

static void expect_sector(uint32_t lba, const uint8_t *data,
                          uint8_t out[CD_SECTOR_BYTES]) {
    memset(out, 0, CD_SECTOR_BYTES);
    test_bcd_enc(lba, &out[12]);
    out[15] = 2;
    out[16] = 0x00; out[17] = 0x00; out[18] = 0x08; out[19] = 0x00;
    out[20] = 0x00; out[21] = 0x00; out[22] = 0x08; out[23] = 0x00;
    if (data) memcpy(&out[24], data, CD_DATA_BYTES);
}

/* Required globals/hooks from other runtime modules. */
void x5_present_hook(uint32_t frame, int32_t mode) {
    (void)frame; (void)mode;
}
void x5_audio_hook_init(void) {}
void x5_audio_hook_start(void) {}
void x5_audio_hook_stop(void) {}

uint32_t x5_cd_fs_size(const char *name) {
    if (!strcmp(name, "ROCK_X5.DAT")) {
        dat_size_calls++;
        return sizeof(dat_file);
    }
    if (!strcmp(name, "ROCK_X5.BIN")) {
        bin_size_calls++;
        return sizeof(bin_file);
    }
    return 0;
}

int x5_cd_fs_read(const char *name, uint32_t offset, void *dst, uint32_t len) {
    uint8_t *out = (uint8_t *)dst;
    if (!strcmp(name, "ROCK_X5.DAT")) {
        dat_read_calls++;
        if (offset >= sizeof(dat_file)) return 0;
        if (offset + len > sizeof(dat_file)) return 0;
        memcpy(out, dat_file + offset, len);
        return 1;
    }
    if (!strcmp(name, "ROCK_X5.BIN")) {
        bin_read_calls++;
        if (offset >= sizeof(bin_file)) return 0;
        if (offset + len > sizeof(bin_file)) return 0;
        memcpy(out, bin_file + offset, len);
        return 1;
    }
    return 0;
}

int x5_cd_disc_read_raw(uint32_t lba, void *dst_2352) {
    (void)lba; (void)dst_2352;
    return 0;
}

int x5_cd_preload_overlay(uint32_t idx, uint32_t dest,
                          const uint8_t **blob, uint32_t *blob_size) {
    preload_calls++;
    preload_idx = idx;
    preload_dest = dest;
    if (idx != 5u) {
        if (blob) *blob = 0;
        if (blob_size) *blob_size = 0;
        return 0;
    }
    if (blob) *blob = overlay_blob;
    if (blob_size) *blob_size = sizeof(overlay_blob);
    return 1;
}

static void init_files(void) {
    unsigned i;
    for (i = 0; i < sizeof(dat_file); i++) dat_file[i] = (uint8_t)(i * 7u + 1u);
    for (i = 0; i < sizeof(bin_file); i++) bin_file[i] = (uint8_t)(i * 11u + 5u);
    memset(bin_file, 0, TOC_BYTES);
    /* TOC entry 5: offset 10 sectors, size 3000 bytes. */
    bin_file[5 * 8 + 0] = 10;
    bin_file[5 * 8 + 4] = (uint8_t)(3000 & 0xFF);
    bin_file[5 * 8 + 5] = (uint8_t)((3000 >> 8) & 0xFF);
    for (i = 0; i < sizeof(overlay_blob); i++)
        overlay_blob[i] = (uint8_t)(i * 13u + 9u);
}

static void test_search_and_sizes(void) {
    uint8_t fp[64];
    uint8_t pos[4];
    const char *name;
    CdSearchFile(fp, "rock_x5.dat;1");

    memset(fp, 0xEE, sizeof(fp));
    assert(CdSearchFile(fp, "rock_x5.dat;1") == 1);
    test_bcd_enc(CD_LBA_DAT, pos);
    assert(memcmp(fp, pos, 4) == 0);
    {
        uint32_t sz = (uint32_t)fp[4] | ((uint32_t)fp[5] << 8) |
                      ((uint32_t)fp[6] << 16) | ((uint32_t)fp[7] << 24);
        assert(sz == sizeof(dat_file));
    }
    name = "ROCK_X5.DAT;1";
    assert(memcmp(fp + 8, name, strlen(name) + 1) == 0);
    assert(fp[8 + 15] == 0);

    assert(CdSearchFile(fp, "dir/rock_x5.bin") == 1);
    test_bcd_enc(CD_LBA_BIN, pos);
    assert(memcmp(fp, pos, 4) == 0);
    {
        uint32_t sz = (uint32_t)fp[4] | ((uint32_t)fp[5] << 8) |
                      ((uint32_t)fp[6] << 16) | ((uint32_t)fp[7] << 24);
        assert(sz == sizeof(bin_file));
    }
    assert(CdSearchFile(fp, "CAPLOGO.STR") == 1);
    assert(CdSearchFile(fp, "NOT_THERE") == 0);

    /* Sizes of DAT/BIN were fetched once and then cached. */
    assert(dat_size_calls == 1u && bin_size_calls == 1u);
    assert(CdSearchFile(fp, "ROCK_X5.DAT") == 1);
    assert(CdSearchFile(fp, "ROCK_X5.BIN") == 1);
    assert(dat_size_calls == 1u && bin_size_calls == 1u);
    CdReset();
    assert(CdSearchFile(fp, "ROCK_X5.DAT") == 1);
    assert(dat_size_calls == 1u && bin_size_calls == 1u);
}

static void test_member_preload_sectors(void) {
    uint8_t pos[4];
    uint8_t got1[CD_DATA_BYTES], got2[CD_DATA_BYTES];
    uint8_t out[CD_DATA_BYTES];
    uint8_t expected[CD_DATA_BYTES];
    uint8_t expsec[CD_SECTOR_BYTES];
    uint32_t mlba = CD_LBA_BIN + 10u;
    uint8_t res;
    uint32_t before_dat = dat_read_calls, before_bin = bin_read_calls;

    x5_cd_runtime_reset();
    preload_calls = preload_idx = preload_dest = 0;
    test_bcd_enc(mlba, pos);
    pos[3] = 0;
    D_800E5A30 = 0;
    D_800E5A24 = mlba - 1u;
    D_800E5BE9 = 5;
    D_800E5A1C = X5_SLOT_A_BASE;
    x5_slot_a_id = 0xDEADBEEFu;
    x5_slot_b_id = 0xDEADBEEFu;

    assert(CdControl(0x02, pos, 0) == 1); /* CdlSetloc */
    assert(CdControl(0x06, 0, 0) == 1);   /* CdlReadN -> preload */
    assert(preload_calls == 1u && preload_idx == 5u &&
           preload_dest == X5_SLOT_A_BASE);
    assert(x5_slot_a_id == 5u && x5_slot_b_id == 0xDEADBEEFu);

    assert(CdReady(0, &res) == 1 && res == 0x60u);
    /* First GETSECTOR: 2048 bytes from offset 12 (12 header + 2036 data). */
    memset(got1, 0xAA, sizeof(got1));
    memset(got2, 0xAA, sizeof(got2));
    assert(CdGetSector(got1, 512) == 1);
    assert(CdReady(0, &res) == 1 && res == 0x60u);
    assert(CdGetSector(got2, 512) == 1);
    expect_sector(mlba, overlay_blob, expsec);
    assert(memcmp(got1, expsec + 12, 2048) == 0);
    assert(memcmp(got2, expsec + 24, 2048) == 0);

    /* Second member sector: blob has 952 bytes then zero padding. */
    assert(CdReady(0, &res) == 1 && res == 0x60u);
    assert(CdGetSector(got1, 512) == 1);
    assert(CdReady(0, &res) == 1 && res == 0x60u);
    assert(CdGetSector(got2, 512) == 1);
    memset(expected, 0, sizeof(expected));
    memcpy(expected, overlay_blob + 2048, sizeof(overlay_blob) - 2048);
    expect_sector(mlba + 1u, expected, expsec);
    assert(memcmp(got1, expsec + 12, 2048) == 0);
    assert(memcmp(got2, expsec + 24, 2048) == 0);

    /* Third sector is beyond the member size: falls through to BIN file
     * contents (since the member LBA range ended). */
    assert(CdReady(0, &res) == 1 && res == 0x60u);
    assert(CdGetSector(got1, 512) == 1);
    assert(CdGetSector(got2, 512) == 1);
    expect_sector(mlba + 2u,
                  bin_file + (mlba + 2u - CD_LBA_BIN) * CD_DATA_BYTES, expsec);
    assert(memcmp(got2, expsec + 24, 2048) == 0);
    (void)out;
    (void)before_dat;
    (void)before_bin;

    /* CdControl GetlocP reflects pos_lba (unchanged until CdRead/Setloc). */
    assert(CdControl(0x11, 0, out) == 1);
    {
        uint8_t rm[3], am[3];
        test_msf_bcd(mlba, rm);
        test_msf_bcd(mlba + 150u, am);
        assert(out[0] == 1 && out[1] == 1);
        assert(memcmp(out + 2, rm, 3) == 0);
        assert(memcmp(out + 5, am, 3) == 0);
    }

    /* CdlPause clears active/status and callback pending. */
    assert(CdControl(0x09, 0, 0) == 1);
    assert(CdReady(0, 0) == 0);
    assert(CdLastCom() == 9);
}

static void test_dat_cdread_and_cache(void) {
    uint8_t pos[4], pos2[8];
    uint8_t buf[3 * CD_DATA_BYTES];
    uint8_t buf2[2 * CD_DATA_BYTES];
    uint8_t expsec[CD_SECTOR_BYTES];
    uint32_t lba = 27u;
    uint32_t reads_before;

    x5_cd_runtime_reset();
    D_800E5A30 = 1; /* disable overlay preload path */
    test_bcd_enc(lba, pos);
    pos[3] = 0;
    assert(CdControl(0x02, pos, 0) == 1);
    assert(CdPosToInt(pos) == (int32_t)lba);
    assert(CdIntToPos(lba, pos2) == pos2);
    assert(CdPosToInt(pos2) == (int32_t)lba);

    reads_before = dat_read_calls;
    assert(CdRead(3, buf, 0) == 1);
    assert(CdLastCom() == 6);
    assert(CdPosToInt(pos2) == (int32_t)lba);
    {
        uint8_t advanced[4];
        assert(CdIntToPos((int32_t)(lba + 3u), advanced) == advanced);
        /* pos_lba is internal; verify via GetlocP. */
        assert(CdControl(0x11, 0, pos2) == 1);
        uint8_t rm[3], am[3];
        test_msf_bcd(lba + 3u, rm);
        test_msf_bcd(lba + 3u + 150u, am);
        assert(memcmp(pos2 + 2, rm, 3) == 0);
        assert(memcmp(pos2 + 5, am, 3) == 0);
    }
    for (uint32_t i = 0; i < 3u; i++) {
        uint32_t off = (lba + i - CD_LBA_DAT) * CD_DATA_BYTES;
        expect_sector(lba + i, dat_file + off, expsec);
        assert(memcmp(buf + i * CD_DATA_BYTES, expsec + 24,
                      CD_DATA_BYTES) == 0);
    }
    assert(dat_read_calls == reads_before + 3u);

    /* Re-read the same sectors: served from the raw sector cache. */
    test_bcd_enc(lba, pos);
    pos[3] = 0;
    assert(CdControl(0x02, pos, 0) == 1);
    assert(CdRead(2, buf2, 0) == 1);
    assert(dat_read_calls == reads_before + 3u);
    assert(memcmp(buf2, buf, 2u * CD_DATA_BYTES) == 0);

    /* Out-of-range LBA (below ROCK_X5.DAT) -> zero-filled data sector. */
    {
        uint8_t posz[4];
        uint8_t one[CD_DATA_BYTES];
        test_bcd_enc(1u, posz);
        posz[3] = 0;
        assert(CdControl(0x02, posz, 0) == 1);
        assert(CdRead(1, one, 0) == 1);
        for (unsigned i = 0; i < CD_DATA_BYTES; i++) assert(one[i] == 0);
        assert(CdControl(0x11, 0, pos2) == 1);
        uint8_t rm[3], am[3];
        test_msf_bcd(2u, rm);
        test_msf_bcd(2u + 150u, am);
        assert(memcmp(pos2 + 2, rm, 3) == 0);
        assert(memcmp(pos2 +5, am, 3) == 0);
    }

    /* CdReady/CdGetSector after CdRead2, including zero-padded large read. */
    x5_cd_runtime_reset();
    D_800E5A30 = 1;
    test_bcd_enc(CD_LBA_DAT, pos);
    pos[3] = 0;
    assert(CdControl(0x02, pos, 0) == 1);
    assert(CdRead2(0) == 1);
    assert(CdGetSector(buf, 512) == 0); /* sector not materialised yet */
    assert(CdReady(0, 0) == 1);
    {
        uint8_t big[2344];
        memset(big, 0xCC, sizeof(big));
        assert(CdGetSector(big, sizeof(big) / 4u) == 1); /* offset 12, 2340 bytes + 4 zero */
        expect_sector(CD_LBA_DAT, dat_file, expsec);
        assert(memcmp(big, expsec + 12, 2340) == 0);
        assert(big[2340] == 0 && big[2341] == 0 && big[2342] == 0 &&
               big[2343] == 0);
        assert(CdReady(0, 0) == 1);
        assert(CdGetSector(buf, 512) == 1); /* offset 24, advances */
        assert(memcmp(buf, expsec + 24, 2048) == 0);
    }
}

static void test_callbacks_misc(void) {
    uint8_t buf[8];
    uintptr_t prev;
    x5_cd_runtime_reset();
    assert(CdInit() == 1);
    {
        const uint8_t mixvol[4] = {0x39, 0x39, 0x39, 0x39};
        assert(CdMix(mixvol) == 1);
        assert(CdMix(0) == 1);
    }
    assert(CdLastCom() == 0);
    prev = CdReadyCallback(0x12345679u);
    assert(prev == 0);
    assert(CdReadyCallback(0) == 0x12345679u);
    prev = CdDataCallback(0x00001235u);
    assert(prev == 0);
    assert(CdDataCallback(0) == 0x00001235u);

    /* CdSync returns last_intr and copies the 8-byte PSY-Q result buffer,
     * CdReadSync writes 0 and returns 0. */
    memset(buf, 0xAA, sizeof(buf));
    assert(CdReadSync(0, buf) == 0 && buf[0] == 0);
    memset(buf, 0xAA, sizeof(buf));
    assert(CdSync(0, buf) == 2);
    assert(buf[0] == 0 && buf[7] == 0);

    /* CdControlF(0x11) updates PSY-Q internal result; CdSync copies all 8
     * bytes so func_80017C94 can read CdPosToInt(buf + 5). */
    {
        uint8_t pos[4], syncbuf[8], rm[3], am[3];
        test_bcd_enc(100u, pos);
        pos[3] = 0;
        assert(CdControl(0x02, pos, 0) == 1);
        assert(CdControlF(0x11, 0) == 1);
        memset(syncbuf, 0xAA, sizeof(syncbuf));
        assert(CdSync(1, syncbuf) == 2);
        test_msf_bcd(100u, rm);
        test_msf_bcd(100u + 150u, am);
        assert(syncbuf[0] == 0x01 && syncbuf[1] == 0x01);
        assert(memcmp(syncbuf + 2, rm, 3) == 0);
        assert(memcmp(syncbuf + 5, am, 3) == 0);
    }

    /* CdlGetlocL without sector_valid uses pos_lba + 150 header. */
    {
        uint8_t pos[4], out[8];
        test_bcd_enc(100u, pos);
        pos[3] = 0;
        assert(CdControl(0x02, pos, 0) == 1);
        memset(out, 0xAA, sizeof(out));
        assert(CdControl(0x10, 0, out) == 1);
        uint8_t msf[3];
        test_bcd_enc(100u, msf);
        assert(out[0] == msf[0] && out[1] == msf[1] && out[2] == msf[2]);
        assert(out[3] == 2 && out[4] == 0 && out[5] == 0 &&
               out[6] == 8 && out[7] == 0);
    }

    /* CdlNop returns status, CdlSetfilter/Setmode/Getparam. */
    {
        uint8_t param[2] = {0x42, 0x24};
        uint8_t out[4];
        uint8_t st = 0xAA;
        assert(CdControl(0x01, 0, &st) == 1);
        assert(st == 0);
        assert(CdControl(0x0D, param, 0) == 1);
        param[0] = 0xE0;
        assert(CdControl(0x0E, param, 0) == 1);
        memset(out, 0xAA, sizeof(out));
        assert(CdControl(0x0F, 0, out) == 1);
        assert(out[0] == 0xE0 && out[1] == 0 && out[2] == 0 && out[3] == 0);
    }

    /* CdControlF suppresses result pointer; CdControlB syncs and returns 1. */
    assert(CdControlF(0x01, 0) == 1);
    assert(CdControlB(0x01, 0, 0) == 1);
    assert(CdControlB(0x01, 0, &buf[0]) == 1);
    assert(CdControl(0x99, 0, 0) == 1);
}

static void test_music_state_machine_results(void) {
    uint8_t mode = 0xC8;
    uint8_t filt[2] = {1, 6};
    uint8_t pos[4], res[8], rm[3], am[3];

    x5_cd_runtime_reset();
    /* func_80018258: CdlSetmode result byte is drive status (shell-open bit
     * 0x10, play bit 0x40 clear), not the mode value 0xC8. */
    memset(res, 0xAA, sizeof(res));
    assert(CdControl(0x0E, &mode, res) == 1);
    assert(res[0] == 0);
    /* func_80018208: CdlSetfilter */
    assert(CdControl(0x0D, filt, 0) == 1);
    /* func_80018188: CdlSeekL to BGM track position */
    test_bcd_enc(100u, pos);
    pos[3] = 0;
    assert(CdControl(0x15, pos, 0) == 1);
    /* func_80017F30: CdSync(1,&buf) must report status with bit 0x40 clear,
     * then CdlReadS starts XA streaming. */
    memset(res, 0xAA, sizeof(res));
    assert(CdSync(1, res) == 2);
    assert((res[0] & 0x40) == 0);
    assert(CdControl(0x1B, 0, res) == 1);
    assert(CdLastCom() == 0x1B);
    /* func_80017C94: fire-and-forget CdlGetlocP, then next frame CdSync
     * copies all 8 bytes so CdPosToInt(buf+5) yields the current LBA. */
    assert(CdControlF(0x11, 0) == 1);
    assert(CdLastCom() == 0x11);
    memset(res, 0xAA, sizeof(res));
    assert(CdSync(1, res) == 2);
    test_msf_bcd(100u, rm);
    test_msf_bcd(100u + 150u, am);
    assert(res[0] == 0x01 && res[1] == 0x01);
    assert(memcmp(res + 2, rm, 3) == 0);
    assert(memcmp(res + 5, am, 3) == 0);
    /* Loop restart path: SeekL keeps a result byte with bit 0x40 clear. */
    assert(CdControl(0x15, pos, 0) == 1);
    memset(res, 0xAA, sizeof(res));
    assert(CdSync(1, res) == 2);
    assert((res[0] & 0x40) == 0);
    assert(CdControl(0x1B, 0, 0) == 1);
    x5_cd_runtime_reset();
}

int main(void) {
    init_files();
    x5_cd_runtime_reset();
    dat_size_calls = bin_size_calls = 0;
    dat_read_calls = bin_read_calls = 0;
    test_search_and_sizes();
    test_member_preload_sectors();
    test_dat_cdread_and_cache();
    test_callbacks_misc();
    test_music_state_machine_results();
    printf("test_cd_host: OK\n");
    return 0;
}
