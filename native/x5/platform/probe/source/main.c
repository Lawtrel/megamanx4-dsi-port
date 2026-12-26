#include <nds.h>
#include <filesystem.h>
#include <fat.h>
#include <stdio.h>
#include <string.h>
#include <calico/nds/nitrorom.h>
#include <calico/nds/env.h>
#include <calico/nds/ntrcard.h>
#include <calico/nds/scfg.h>

static void dump_hdr(const char *tag, EnvNdsHeader *h) {
    char title[13];
    memcpy(title, h->title, 12); title[12] = 0;
    iprintf("%s title=%.12s unit=%d cap=%d\n", tag, title,
            (int)h->unitcode, (int)h->device_capacity);
    iprintf("%s fnt=%08lx/%lx fat=%08lx/%lx\n", tag,
            (unsigned long)h->fnt_rom_offset, (unsigned long)h->fnt_size,
            (unsigned long)h->fat_rom_offset, (unsigned long)h->fat_size);
    iprintf("%s arm9 off=%08lx entry=%08lx addr=%08lx sz=%lx\n", tag,
            (unsigned long)h->arm9_rom_offset,
            (unsigned long)h->arm9_entrypoint,
            (unsigned long)h->arm9_ram_address,
            (unsigned long)h->arm9_size);
}

static bool my_card_read(void *user, u32 offset, void *buf, u32 size) {
    (void)user;
    return ntrcardRomRead(-1, offset, buf, size);
}
static void my_card_close(void *user) { (void)user; ntrcardClose(); }
static const NitroRomIface my_card_iface = { my_card_read, my_card_close };

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    consoleDemoInit();
    iprintf("X5 DSi probe3\n");
    int dsi = isDSiMode();
    iprintf("isDSiMode=%d scfg_clk=%04x\n", dsi, (unsigned)REG_SCFG_CLK);
    if (dsi) setCpuClock(true);
    iprintf("boot_src=%d (1=card 4=ram)\n", (int)g_envBootParam->boot_src);
    {
        EnvNdsArgvHeader *ah = g_envNdsArgvHeader;
        iprintf("argv magic=%08lx argc=%d\n", (unsigned long)ah->magic,
                ah->magic == ENV_NDS_ARGV_MAGIC ? ah->argc : -1);
        if (ah->magic == ENV_NDS_ARGV_MAGIC && ah->argc > 0 && ah->argv &&
            ah->argv[0])
            iprintf("argv0=%.52s\n", ah->argv[0]);
        else
            iprintf("argv0=(none)\n");
    }
    dump_hdr("APP", g_envAppNdsHeader);
    dump_hdr("CARD", g_envCardNdsHeader);

    iprintf("nitroromGetSelf...\n");
    NitroRom *nr = nitroromGetSelf();
    iprintf("nr=%p\n", (void*)nr);
    if (nr) {
        int id = nitroromResolvePath(nr, NITROROM_ROOT_DIR, "probe.txt");
        iprintf("resolve=%d\n", id);
        if (id >= 0) {
            char buf[32] = {0};
            bool ok = nitroromReadFile(nr, id, 0, buf, 11);
            iprintf("read=%d data=%s\n", ok ? 1 : 0, buf);
        }
    }

    iprintf("ntrcardOpen...\n");
    if (ntrcardOpen()) {
        NtrChipId chip;
        memset(&chip, 0, sizeof(chip));
        iprintf("card open OK mode=%d\n", (int)ntrcardGetMode());
        if (ntrcardGetChipId(&chip))
            iprintf("chip id=%08lx size=%08lx\n",
                    (unsigned long)chip.raw,
                    (unsigned long)ntrcardCalcChipSize(chip));
        else
            iprintf("chip id FAIL\n");
        static unsigned char hdrbuf[512];
        memset(hdrbuf, 0, sizeof(hdrbuf));
        if (ntrcardRomRead(-1, 0, hdrbuf, sizeof(hdrbuf))) {
            char title[13]; memcpy(title, hdrbuf, 12); title[12] = 0;
            unsigned fnt_off, fnt_sz, fat_off, fat_sz;
            memcpy(&fnt_off, hdrbuf + 0x40, 4);
            memcpy(&fnt_sz, hdrbuf + 0x44, 4);
            memcpy(&fat_off, hdrbuf + 0x48, 4);
            memcpy(&fat_sz, hdrbuf + 0x4C, 4);
            iprintf("card hdr title=%.12s unit=%d\n", title, (int)hdrbuf[0x12]);
            iprintf("card hdr fnt=%08x/%x fat=%08x/%x\n",
                    fnt_off, fnt_sz, fat_off, fat_sz);
            /* Own nitroromOpen via card with card-read header params. */
            {
                static NitroRom my_nr;
                NitroRomParams prm;
                memset(&prm, 0, sizeof(prm));
                prm.fat_offset = fat_off; prm.fat_sz = fat_sz;
                prm.fnt_offset = fnt_off; prm.fnt_sz = fnt_sz;
                prm.img_offset = 0;
                if (nitroromOpen(&my_nr, &prm, &my_card_iface, NULL)) {
                    int id = nitroromResolvePath(&my_nr, NITROROM_ROOT_DIR,
                                                 "probe.txt");
                    iprintf("own card open OK resolve=%d\n", id);
                    nitroromClose(&my_nr);
                } else {
                    iprintf("own card open FAIL\n");
                }
            }
        } else {
            iprintf("card read hdr FAIL\n");
        }
        ntrcardClose();
    } else {
        iprintf("card open FAIL\n");
    }

    iprintf("fatInitDefault (may hang)...\n");
    {
        bool ok = fatInitDefault();
        iprintf("fatInit=%d\n", ok ? 1 : 0);
        if (ok) {
            NitroRom *nr2 = nitroromGetSelf();
            iprintf("nr after fat=%p\n", (void*)nr2);
            if (nr2) {
                int id = nitroromResolvePath(nr2, NITROROM_ROOT_DIR, "probe.txt");
                iprintf("resolve2=%d\n", id);
            }
        }
    }
    iprintf("END probe3\n");
    for (;;) swiWaitForVBlank();
}
