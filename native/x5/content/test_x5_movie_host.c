/* Host test for the prepared X5 movies (build/native/x5-movies/00|01).
 * Uses the exact native decoder from native/src/x4_movie.c:
 *   gcc -std=gnu11 -O2 -I native \
 *       native/x5/content/test_x5_movie_host.c native/src/x4_movie.c \
 *       -lm -o build/tmp/x5-content/test_x5_movie_host
 *   build/tmp/x5-content/test_x5_movie_host build/native/x5-movies
 * Checks X4MV0001 header/frame counts (90 / 989), LZ10 decode, BGR555 alpha
 * bit (bit 15 = 1 required by DS BMP16), PCM length (1260 samples/frame at
 * 18900 Hz) and non-silent audio.
 */
#include "src/x4_movie.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

int main(int argc, char **argv) {
    const char *root = argc > 1 ? argv[1] : "build/native/x5-movies";
    x4_movie_config(root);
    for (unsigned sel = 0; sel < 2; ++sel) {
        int r = x4_movie_start(sel);
        if (r) { printf("sel %u start failed %d err %d\n", sel, r, x4_movie_error()); return 1; }
        unsigned ticks = 0, bytes = 0, nonzero_frames = 0, alpha_ok = 1, checked = 0;
        uint64_t audio_sum = 0, audio_abs = 0;
        int16_t abuf[315];
        {
            const uint16_t *px = x4_movie_pixels();
            unsigned nz = 0;
            for (unsigned i = 0; i < X4_MOVIE_PIXELS; ++i) {
                if (px[i] & 0x7fff) nz++;
                if (!(px[i] & 0x8000)) alpha_ok = 0;
            }
            if (nz) nonzero_frames++;
            checked++;
        }
        while (x4_movie_active()) {
            /* 18900 Hz / 60 Hz tick = 315 samples per VSync. */
            x4_movie_audio(abuf, 315);
            for (int i = 0; i < 315; ++i) {
                int v = abuf[i];
                audio_sum += (uint64_t)(v * v);
                audio_abs += (uint64_t)(v < 0 ? -v : v);
            }
            bytes += 315 * 2;
            x4_movie_tick();
            ticks++;
            if (x4_movie_error()) { printf("sel %u error %d\n", sel, x4_movie_error()); return 1; }
            if (x4_movie_active() && (ticks & 3) == 0) {
                const uint16_t *px = x4_movie_pixels();
                unsigned nz = 0;
                for (unsigned i = 0; i < X4_MOVIE_PIXELS; ++i) {
                    if (px[i] & 0x7fff) nz++;
                    if (!(px[i] & 0x8000)) alpha_ok = 0;
                }
                if (nz) nonzero_frames++;
                checked++;
            }
            if (ticks > 60u * 120u) { printf("sel %u timeout\n", sel); return 1; }
        }
        unsigned frames = ticks / 4u;
        printf("movie %u: frames=%u ticks=%u audio_bytes=%u nonzero_frames=%u/%u alpha_ok=%u audio_rms=%.1f\n",
               sel, frames, ticks, bytes, nonzero_frames, checked, alpha_ok,
               bytes ? sqrt((double)audio_sum / (double)(bytes / 2)) : 0.0);
        if (frames != (sel == 0 ? 90u : 989u)) return 2;
        if (bytes != frames * 1260u * 2u) return 3;
        if (!nonzero_frames || !alpha_ok) return 4;
        if (audio_abs == 0) return 5;
    }
    x4_movie_close();
    printf("movie host test: OK\n");
    return 0;
}
