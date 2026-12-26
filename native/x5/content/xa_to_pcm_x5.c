/* Build-time XA -> PCM16LE mono 18900 Hz converter for Mega Man X5 BGM.XA.
 *
 * Derived from native/xa_to_pcm.c (X4). Difference: X5's BGM.XA track table
 * (D_800705DC) stores absolute sector ranges inside the file.  Sectors are
 * interleaved across 8 channels (sector % 8 == channel), and a track uses
 * only the sectors of its own channel in [start, end).  Null sectors inside
 * the range are treated as silence of the same duration.
 *
 * Usage:
 *   xa_to_pcm_x5 <disc.bin> <bgm_lba> <channel> <start> <end> <out.pcm>
 *   xa_to_pcm_x5 --extracted <BGM.XA> <ignore_lba> <channel> <start> <end> <out.pcm>
 *
 * <disc.bin> is the raw MODE2/2352 image; sectors are read at LBA bgm_lba+n.
 * In --extracted mode the input is the 2336-byte/sector payload layout used by
 * referencias/mmx5-decomp/extracted/us/XA/BGM.XA (subheader at +0, data +8).
 */
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

static int previous[2], older[2];
static int clamp(int s) { return s < -32768 ? -32768 : s > 32767 ? 32767 : s; }
static void output(FILE *f, int s) {
    uint16_t v = (uint16_t)(int16_t)clamp(s);
    unsigned char b[2] = { (unsigned char)v, (unsigned char)(v >> 8) };
    if (fwrite(b, 1, 2, f) != 2) exit(3);
}

int main(int argc, char **argv) {
    int extracted = 0, ai = 1;
    if (argc > 1 && !strcmp(argv[1], "--extracted")) {
        extracted = 1;
        ai = 2;
    }
    /* argv[ai] input, [ai+1] lba, [ai+2] channel, [ai+3] start, [ai+4] end,
     * [ai+5] output */
    if (argc < ai + 6) {
        fprintf(stderr, "usage: %s [--extracted] <input> <lba> <channel> <start> <end> <out.pcm>\n", argv[0]);
        return 2;
    }
    FILE *in = fopen(argv[ai], "rb");
    FILE *out = fopen(argv[ai + 5], "wb");
    if (!in || !out) return 3;
    previous[0] = previous[1] = older[0] = older[1] = 0;
    unsigned long lba = strtoul(argv[ai + 1], 0, 0);
    unsigned long channel = strtoul(argv[ai + 2], 0, 0);
    unsigned long start = strtoul(argv[ai + 3], 0, 0);
    unsigned long end = strtoul(argv[ai + 4], 0, 0);
    static const int pos[4] = { 0, 60, 115, 98 }, neg[4] = { 0, 0, -52, -55 };
    unsigned char raw[2352];
    unsigned count = 0, nulls = 0, samples = 0;
    if (channel > 7 || start > end || end - start > 0x7FFFFFFul) return 5;
    for (unsigned long sector = start; sector < end; ++sector) {
        if ((sector & 7ul) != channel) continue;
        unsigned char *hdr; /* points at raw[16] (subheader): file,ch,sub,coding */
        unsigned char *data; /* points at 18 sound groups (2304 bytes) */
        if (extracted) {
            if (fseeko(in, (off_t)sector * 2336, SEEK_SET) ||
                fread(raw, 1, 2336, in) != 2336) {
                fprintf(stderr, "short read at sector %lu\n", sector);
                return 4;
            }
            hdr = raw;
            data = raw + 8;
        } else {
            if (fseeko(in, (off_t)(lba + sector) * 2352, SEEK_SET) ||
                fread(raw, 1, 2352, in) != 2352) {
                fprintf(stderr, "short read at sector %lu\n", sector);
                return 4;
            }
            hdr = raw + 16;
            data = raw + 24;
        }
        unsigned char file = hdr[0], ch = hdr[1], submode = hdr[2], coding = hdr[3];
        if (file != 1 || ch != channel) {
            fprintf(stderr, "XA sector header mismatch at %lu (file=%u ch=%u)\n",
                    sector, file, ch);
            return 5;
        }
        if (submode == 0x00) {
            /* Null sector: 1/75 s of silence for this channel.  An XA audio
             * sector (stereo, 37800 Hz, coding 1) decodes to 1008 samples at
             * 18900 Hz mono; use the same duration for a null sector. */
            nulls++;
            for (unsigned i = 0; i < 1008; ++i) {
                output(out, 0);
                ++samples;
            }
            continue;
        }
        if ((submode & 0x64) != 0x64) {
            fprintf(stderr, "non-audio sector at %lu submode %02x\n", sector, submode);
            return 6;
        }
        if (coding & 0x30) {
            fprintf(stderr, "Unsupported XA width %02x\n", coding);
            return 6;
        }
        unsigned channels = (coding & 1) ? 2 : 1;
        unsigned decimation = (coding & 4) ? 1 : 2;
        for (unsigned group = 0; group < 18; ++group) {
            const unsigned char *b = data + group * 128;
            int pcm[2][28];
            for (unsigned unit = 0; unit < 8; ++unit) {
                unsigned chn = unit % channels;
                unsigned h = b[4 + unit];
                unsigned shift = (h & 15) > 12 ? 9 : 12 - (h & 15);
                unsigned filter = (h >> 4) & 3;
                for (unsigned j = 0; j < 28; ++j) {
                    int nibble = (b[16 + unit / 2 + j * 4] >> ((unit & 1) * 4)) & 15;
                    if (nibble & 8) nibble -= 16;
                    int v = previous[chn] * pos[filter] + older[chn] * neg[filter] + 32;
                    int s = nibble * (1 << shift) + v / 64;
                    older[chn] = previous[chn];
                    previous[chn] = s;
                    pcm[chn][j] = clamp(s);
                }
                if (chn + 1 == channels) {
                    for (unsigned j = 0; j < 28; j += decimation) {
                        int sum = 0;
                        for (unsigned c = 0; c < channels; ++c)
                            for (unsigned k = 0; k < decimation; ++k)
                                sum += pcm[c][j + k];
                        int denominator = (int)(channels * decimation);
                        int value = sum >= 0 ? sum / denominator
                                             : -((-sum + denominator - 1) / denominator);
                        output(out, value);
                        ++samples;
                    }
                }
            }
        }
        ++count;
    }
    fclose(in);
    if (fclose(out)) return 7;
    printf("%u audio sectors %u null sectors %u samples\n", count, nulls, samples);
    return 0;
}
