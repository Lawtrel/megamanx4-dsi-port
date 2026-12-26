/* Build-time XA track decoder for Mega Man X5's XA/BGM.XA.
 *
 * X5 stores 8 interleaved CD-XA audio channels in BGM.XA; a game track is
 * selected by a sector range [start,end) and a channel number (0..7) written
 * to the CdlSetfilter register.  The disc drive reads at 2x and the CD-XA
 * decoder emits one PCM frame per channel-sector at 18.9 kHz (stereo source,
 * decimated/averaged exactly like native/xa_to_pcm.c used by the X4 port).
 *
 * Usage:
 *   x5_xa_decode <source> <format> <start> <end> <channel> <out.pcm>
 *     format: raw   = raw 2352-byte MODE2/2352 disc sectors
 *             xa    = 2336-byte XA sectors (sync+header stripped, as in the
 *                     decomp's extracted/us/XA/BGM.XA)
 * Output: PCM16LE mono @ 18900 Hz.
 */
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

static int previous[2], older[2];

static int clamp(int s) {
    return s < -32768 ? -32768 : s > 32767 ? 32767 : s;
}

int main(int argc, char **argv) {
    if (argc != 7) {
        fprintf(stderr, "usage: %s <source> <raw|xa> <start> <end> <channel> <out.pcm>\n",
                argv[0]);
        return 2;
    }
    const char *format = argv[2];
    int stride = 0, hdr_off = 0;
    if (!strcmp(format, "raw")) {
        stride = 2352;
        hdr_off = 12; /* sector header: file at +4, channel +5, submode +6, coding +7 */
    } else if (!strcmp(format, "xa")) {
        stride = 2336;
        hdr_off = 0;  /* subheader only: file +0, channel +1, submode +2, coding +3 */
    } else {
        fprintf(stderr, "unknown format %s\n", format);
        return 2;
    }
    unsigned long start = strtoul(argv[3], 0, 0);
    unsigned long end = strtoul(argv[4], 0, 0);
    unsigned channel = strtoul(argv[5], 0, 0);
    if (end <= start || channel > 7) {
        fprintf(stderr, "invalid range/channel\n");
        return 2;
    }
    FILE *in = fopen(argv[1], "rb");
    FILE *out = fopen(argv[6], "wb");
    if (!in || !out) {
        fprintf(stderr, "cannot open input/output\n");
        return 3;
    }
    static const int pos[4] = {0, 60, 115, 98};
    static const int neg[4] = {0, 0, -52, -55};
    unsigned char sector[2352];
    unsigned long sectors = 0, samples = 0;
    previous[0] = previous[1] = older[0] = older[1] = 0;
    for (unsigned long s = start; s < end; ++s) {
        if (fseeko(in, (off_t)s * stride, SEEK_SET) || fread(sector, 1, stride, in) != (size_t)stride) {
            fprintf(stderr, "short read at sector %lu\n", s);
            return 4;
        }
        const unsigned char *h = sector + hdr_off;
        unsigned file = h[0], ch = h[1], submode = h[2], coding = h[3];
        if (file != 1 || ch != channel || (submode & 0x44) != 0x44)
            continue;
        if (coding & 0x30) {
            fprintf(stderr, "unsupported XA width %02x at sector %lu\n", coding, s);
            return 6;
        }
        unsigned channels = (coding & 1) ? 2 : 1;
        unsigned decimation = (coding & 4) ? 1 : 2;
        const unsigned char *base = sector + hdr_off + 8;
        for (unsigned group = 0; group < 18; ++group) {
            const unsigned char *b = base + group * 128;
            int pcm[2][28];
            for (unsigned unit = 0; unit < 8; ++unit) {
                unsigned c = unit % channels;
                unsigned hdr = b[4 + unit];
                int shift = (hdr & 15) > 12 ? 9 : 12 - (hdr & 15);
                int filter = (hdr >> 4) & 3;
                for (unsigned j = 0; j < 28; ++j) {
                    int nibble = (b[16 + unit / 2 + j * 4] >> ((unit & 1) * 4)) & 15;
                    if (nibble & 8) nibble -= 16;
                    int v = previous[c] * pos[filter] + older[c] * neg[filter] + 32;
                    int smp = nibble * (1 << shift) + v / 64;
                    older[c] = previous[c];
                    previous[c] = smp;
                    pcm[c][j] = clamp(smp);
                }
                if (c + 1 == channels) {
                    for (unsigned j = 0; j < 28; j += decimation) {
                        int sum = 0;
                        for (unsigned cc = 0; cc < channels; ++cc)
                            for (unsigned k = 0; k < decimation; ++k)
                                sum += pcm[cc][j + k];
                        int denom = (int)(channels * decimation);
                        int value = sum >= 0 ? sum / denom
                                             : -((-sum + denom - 1) / denom);
                        uint16_t u = (uint16_t)(int16_t)value;
                        unsigned char bytes[2] = {(unsigned char)u, (unsigned char)(u >> 8)};
                        if (fwrite(bytes, 1, 2, out) != 2) return 7;
                        ++samples;
                    }
                }
            }
        }
        ++sectors;
    }
    fclose(in);
    if (fclose(out)) return 7;
    printf("%lu sectors, %lu samples\n", sectors, samples);
    return 0;
}
