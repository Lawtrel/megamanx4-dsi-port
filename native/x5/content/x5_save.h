/* Native PSY-Q memory-card / save backend for the Mega Man X5 DSi port.
 *
 * Storage is a single virtual memory-card file "BASLUS-01334" (0x2000 bytes,
 * the size written by memcard_write_save_file_ovl24).  It is persisted in two
 * journalled files per port under a caller-provided FAT directory:
 *     <root>/mmx5_save<port>_a.dat
 *     <root>/mmx5_save<port>_b.dat
 * Same design as the X4 DSi backend (native/dsi/n05_save.c): a 24-byte header
 * with magic, generation, payload size, payload CRC32 and header CRC32.
 *
 * The module exports the PSY-Q symbols expected by the X5 autostub bind table
 * (x5svc_OpenEvent, x5svc_TestEvent, x5svc_open, ...).  Integration requires
 * removing the matching zero stubs from native/x5/runtime/x5_services.c.
 *
 * If the FAT directory is unavailable (for example melonDS DSi HLE without an
 * SD image, or when the platform deliberately skips fatInitDefault), the card
 * stays fully functional in RAM for the session; tests can still create,
 * list, read, write and format the save file.
 */
#ifndef X5_SAVE_H
#define X5_SAVE_H

#include <stdint.h>

#define X5_SAVE_CAPACITY 0x2000u
#define X5_SAVE_FILENAME "BASLUS-01334"

/* Call before the game starts.  root may be NULL/"" for RAM-only mode
 * (equivalent to never calling it, as all state is static/zeroed). */
void x5_save_reset(void);
int x5_save_set_root(const char *root);
const char *x5_save_root(void);
/* 1 when the most recent commit reached a journal file on FAT. */
int x5_save_last_commit_ok(void);

/* Platform glue used by the PSY-Q bind stubs below. */
int x5_save_card_present(int port);
int x5_save_card_clear(int port);
int x5_save_file_read(int port, void *dst, uint32_t len, uint32_t *out_len);
int x5_save_file_write(int port, const void *src, uint32_t len);

#endif /* X5_SAVE_H */
