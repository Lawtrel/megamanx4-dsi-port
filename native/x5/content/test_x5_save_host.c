/* Host test for native/x5/content/x5_save.c.  Build/run from the repo root:
 *   mkdir -p build/tmp/x5-content/test_save_root
 *   gcc -std=gnu11 -O2 -Wall -Wextra -I native/x5/content \
 *       native/x5/content/x5_save.c native/x5/content/test_x5_save_host.c \
 *       -o build/tmp/x5-content/test_x5_save && build/tmp/x5-content/test_x5_save
 * The test cleans its own journal files at startup so it can be re-run.
 */
#include "x5_save.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>

int32_t x5svc_OpenEvent(uint32_t, uint32_t, uint32_t, uint32_t);
int32_t x5svc_EnableEvent(int32_t);
int32_t x5svc_TestEvent(int32_t);
int32_t x5svc__card_info(int32_t);
int32_t x5svc__card_load(int32_t);
int32_t x5svc__card_clear(int32_t);
int32_t x5svc_open(const char *, int32_t);
int32_t x5svc_read(int32_t, void *, int32_t);
int32_t x5svc_write(int32_t, const void *, int32_t);
int32_t x5svc_close(int32_t);
int32_t x5svc_format(const char *);
int32_t x5svc_firstfile(const char *, void *);
int32_t x5svc_nextfile(void *);

static void init_events(int ids[7]) {
    ids[0] = x5svc_OpenEvent(0xF4000001, 4, 0x2000, 0);
    ids[1] = x5svc_OpenEvent(0xF4000001, 0x100, 0x2000, 0);
    ids[2] = x5svc_OpenEvent(0xF4000001, 0x2000, 0x2000, 0);
    ids[3] = x5svc_OpenEvent(0xF4000001, 0x8000, 0x2000, 0);
    ids[4] = x5svc_OpenEvent(0xF0000011, 4, 0x2000, 0);
    ids[5] = x5svc_OpenEvent(0xF0000011, 0x100, 0x2000, 0);
    ids[6] = x5svc_OpenEvent(0xF0000011, 0x8000, 0x2000, 0);
    for (int i = 0; i < 7; ++i) assert(ids[i] >= 1);
    for (int i = 0; i < 7; ++i) assert(x5svc_EnableEvent(ids[i]) == 1);
}

static int poll_ioe(const int ids[7], int hw) {
    int base = hw ? 4 : 0;
    /* Same order as func_8001DA18 / func_8001D90C_wait. */
    assert(x5svc_TestEvent(ids[base + 1]) == 0);
    assert(x5svc_TestEvent(ids[base + 2]) == 0);
    assert(x5svc_TestEvent(ids[base + 3]) == 0);
    return x5svc_TestEvent(ids[base + 0]);
}

static void clean_root(const char *root) {
    static const char *names[] = {
        "mmx5_save0_a.dat", "mmx5_save0_b.dat",
        "mmx5_save1_a.dat", "mmx5_save1_b.dat",
    };
    char path[512];
    mkdir(root, 0777);
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; ++i) {
        snprintf(path, sizeof path, "%s/%s", root, names[i]);
        remove(path);
    }
}

static void corrupt_payload(const char *root, const char *name) {
    char path[512];
    unsigned char b;
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", root, name);
    f = fopen(path, "r+b");
    assert(f != NULL);
    assert(fseek(f, 24 + 123, SEEK_SET) == 0);
    assert(fread(&b, 1, 1, f) == 1);
    b ^= 0x5Au;
    assert(fseek(f, 24 + 123, SEEK_SET) == 0);
    assert(fwrite(&b, 1, 1, f) == 1);
    assert(fclose(f) == 0);
}

int main(int argc, char **argv) {
    const char *root = argc > 1 ? argv[1] : "build/tmp/x5-content/test_save_root";
    int ids[7];
    uint8_t data[0x2000], data2[0x2000], out[0x2000], head[0x200];
    int fd, i;
    uint8_t dir[40];

    clean_root(root);
    x5_save_reset();
    assert(x5_save_set_root(root) == 0);
    x5_save_reset();
    init_events(ids);
    /* Polling before any command returns 0. */
    assert(x5svc_TestEvent(ids[0]) == 0);

    /* Card queries issue a command and complete with EvSpIOE (bit 4). */
    assert(x5svc__card_info(0 << 4) == 1);
    assert(poll_ioe(ids, 0) != 0);
    assert(poll_ioe(ids, 0) == 0);
    assert(x5svc__card_load(1 << 4) == 1);
    assert(poll_ioe(ids, 0) != 0);

    /* No save yet: both empty-all list and name list fail. */
    assert(x5svc_firstfile("bu00:", dir) == 0);
    assert(x5svc_firstfile("bu00:BASLUS-01334", dir) == 0);
    assert(x5svc_open("bu00:BASLUS-01334", 1) == -1);

    /* Create exactly as memcard_write_save_file_ovl24 does. */
    fd = x5svc_open("bu00:BASLUS-01334", (1 << 16) | 0x200);
    assert(fd >= 0);
    assert(x5svc_close(fd) == 0);
    fd = x5svc_open("bu00:BASLUS-01334", 2);
    assert(fd >= 0);
    for (i = 0; i < 0x2000; ++i) data[i] = (uint8_t)(i * 37 + 11);
    assert(x5svc_write(fd, data, 0x2000) == 0x2000);
    assert(x5svc_write(fd, data, 1) == 0); /* at capacity */
    assert(x5svc_close(fd) == 0);
    /* Read-back check in the writer: open mode 1, read 0x200 bytes. */
    fd = x5svc_open("bu00:BASLUS-01334", 1);
    assert(fd >= 0);
    assert(x5svc_read(fd, head, 0x200) == 0x200);
    assert(memcmp(head, data, 0x200) == 0);
    assert(x5svc_close(fd) == 0);

    /* Directory listing as memcard_list_files expects (name at 0, attr at
     * 0x14, size at 0x18, 40-byte struct). */
    memset(dir, 0xAA, sizeof dir);
    assert(x5svc_firstfile("bu00:", dir) == (int32_t)(uintptr_t)dir);
    assert(memcmp(dir, "BASLUS-01334", 12) == 0);
    assert(*(uint32_t *)(dir + 0x14) == 0);
    assert(*(uint32_t *)(dir + 0x18) == 0x2000);
    assert(x5svc_nextfile(dir) == 0);
    assert(x5svc_firstfile("bu00:BASLUS-01334", dir) == (int32_t)(uintptr_t)dir);
    assert(x5svc_nextfile(dir) == 0);
    assert(x5svc_firstfile("bu00:OTHER", dir) == 0);

    /* Port 1 is independent and empty. */
    assert(x5svc_firstfile("bu10:", dir) == 0);
    assert(x5svc_open("bu10:BASLUS-01334", 1) == -1);

    /* memcard_read_save_file path: 0x1000 bytes. */
    assert(x5_save_file_read(0, out, 0x1000, NULL) == 1);
    assert(memcmp(out, data, 0x1000) == 0);

    /* Persistence: simulate a reboot from the same directory. */
    assert(x5_save_last_commit_ok() == 1);
    x5_save_reset();
    init_events(ids);
    assert(x5_save_card_present(0) == 1);
    fd = x5svc_open("bu00:BASLUS-01334", 1);
    assert(fd >= 0);
    assert(x5svc_read(fd, out, 0x2000) == 0x2000);
    assert(x5svc_close(fd) == 0);
    if (memcmp(out, data, 0x2000) != 0) {
        int k;
        for (k = 0; k < 0x2000; ++k) if (out[k] != data[k]) break;
        fprintf(stderr, "persistence mismatch at %d: got %02x want %02x (out0=%02x data0=%02x)\n",
                k, out[k], data[k], out[0], data[0]);
        assert(0);
    }

    /* Two-generation journal rotation + fallback on corrupt newest bank. */
    for (i = 0; i < 0x2000; ++i) data2[i] = (uint8_t)(i * 13 + 5);
    fd = x5svc_open("bu00:BASLUS-01334", 2);
    assert(fd >= 0);
    assert(x5svc_write(fd, data2, 0x2000) == 0x2000);
    assert(x5svc_close(fd) == 0);
    assert(x5_save_last_commit_ok() == 1);
    assert(x5_save_file_read(0, out, 0x2000, NULL) == 1);
    assert(memcmp(out, data2, 0x2000) == 0);
    corrupt_payload(root, "mmx5_save0_a.dat"); /* newest bank (gen 3) */
    x5_save_reset();
    init_events(ids);
    assert(x5_save_file_read(0, out, 0x2000, NULL) == 1);
    assert(memcmp(out, data, 0x2000) == 0); /* falls back to bank b (gen 2) */

    /* _card_clear / format: commands complete via HwCARD IOE and wipe file. */
    assert(x5svc__card_clear(0 << 4) == 1);
    assert(poll_ioe(ids, 1) != 0);
    assert(x5svc_firstfile("bu00:", dir) == 0);
    assert(x5svc__card_info(0) == 1);
    assert(poll_ioe(ids, 0) != 0);
    fd = x5svc_open("bu00:BASLUS-01334", (1 << 16) | 0x200);
    assert(fd >= 0);
    assert(x5svc_close(fd) == 0);
    assert(x5svc_format("bu00:") == 1);
    assert(x5svc_firstfile("bu00:", dir) == 0);
    assert(x5svc_format("bu99:") == 0);
    /* Invalid path forms / oversized allocation do not disturb the card. */
    assert(x5svc_open("bu20:BASLUS-01334", 1) == -1);
    assert(x5svc_open("bu00:OTHER", 1) == -1);
    assert(x5svc_open("bu00:BASLUS-01334", (2 << 16) | 0x200) == -1);
    assert(x5svc_open("notacard", 1) == -1);
    assert(x5svc_firstfile("bu00:", NULL) == 0);

    /* Port 1 write lands in port 1's journals. */
    fd = x5svc_open("bu10:BASLUS-01334", (1 << 16) | 0x200);
    assert(fd >= 0);
    assert(x5svc_close(fd) == 0);
    fd = x5svc_open("bu10:BASLUS-01334", 2);
    assert(fd >= 0);
    memset(data, 0x5A, 0x2000);
    assert(x5svc_write(fd, data, 0x2000) == 0x2000);
    assert(x5svc_close(fd) == 0);
    assert(x5svc_firstfile("bu10:", dir) == (int32_t)(uintptr_t)dir);
    assert(*(uint32_t *)(dir + 0x18) == 0x2000);

    /* RAM-only mode (root NULL/empty, e.g. DSi HLE without SD image):
     * full card API works for the session, but never persists. */
    x5_save_reset();
    assert(x5_save_set_root(NULL) == 0);
    assert(x5_save_root()[0] == 0);
    x5_save_reset();
    init_events(ids);
    assert(x5svc__card_info(0) == 1);
    assert(poll_ioe(ids, 0) != 0);
    fd = x5svc_open("bu00:BASLUS-01334", (1 << 16) | 0x200);
    assert(fd >= 0);
    assert(x5svc_close(fd) == 0);
    fd = x5svc_open("bu00:BASLUS-01334", 2);
    assert(fd >= 0);
    assert(x5svc_write(fd, data, 0x2000) == 0x2000);
    assert(x5svc_close(fd) == 0);
    assert(x5_save_last_commit_ok() == 0);
    assert(x5_save_file_read(0, out, 0x2000, NULL) == 1);
    assert(memcmp(out, data, 0x2000) == 0);
    assert(x5svc_format("bu00:") == 1);
    assert(x5svc_firstfile("bu00:", dir) == 0);
    x5_save_reset();
    init_events(ids);
    assert(x5svc_open("bu00:BASLUS-01334", 1) == -1);
    assert(x5_save_file_write(0, data, 0x2001) == 0);
    assert(x5_save_file_write(0, NULL, 16) == 0);
    assert(x5_save_file_read(0, NULL, 16, NULL) == 0);

    /* Too-long root is rejected without clobbering the previous value. */
    {
        char big[400];
        memset(big, 'a', sizeof big - 1);
        big[sizeof big - 1] = 0;
        assert(x5_save_set_root(big) == -1);
        assert(x5_save_set_root(root) == 0);
    }

    printf("x5_save host tests: OK (root=%s)\n", root);
    return 0;
}
