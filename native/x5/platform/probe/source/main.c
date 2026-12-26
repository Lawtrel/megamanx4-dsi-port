#include <nds.h>
#include <filesystem.h>
#include <stdio.h>
#include <string.h>
#include <calico/nds/nitrorom.h>
#include <calico/nds/scfg.h>

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    consoleDemoInit();
    iprintf("X5 DSi probe2\n");
    int dsi = isDSiMode();
    iprintf("isDSiMode=%d\n", dsi);
    if (dsi) setCpuClock(true);
    if (dsi) {
        volatile unsigned *p = (volatile unsigned *)0x02400000;
        unsigned old = *p; *p = 0xA5C3F00D; unsigned r = *p; *p = old;
        iprintf("02400000 r=%08x\n", r);
    }
    iprintf("nitroromGetSelf...\n");
    NitroRom *nr = nitroromGetSelf();
    iprintf("nr=%p\n", (void*)nr);
    if (nr) {
        int id = nitroromResolvePath(nr, NITROROM_ROOT_DIR, "probe.txt");
        iprintf("resolve=%d off=%lu size=%lu\n", id, (unsigned long)(id >= 0 ? nitroromGetFileOffset(nr, id) : 0), (unsigned long)(id >= 0 ? nitroromGetFileSize(nr, id) : 0));
        if (id >= 0) {
            char buf[32] = {0};
            bool ok = nitroromReadFile(nr, id, 0, buf, 11);
            iprintf("read=%d data=%s\n", ok ? 1 : 0, buf);
        }
    }
    iprintf("Press START to halt\n");
    for (;;) swiWaitForVBlank();
}
