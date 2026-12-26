#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "x5_diag.h"

static void fill_sample(X5DiagSnapshot *s) {
    memset(s, 0, sizeof *s);
    s->frame = 12345;
    s->present_frames = 12340;
    s->fps_x10 = 599;
    s->frame_ms_x10 = 167;
    s->max_ms_x10 = 546;
    s->gpu.quads = 1234;
    s->gpu.fallback_frames = 2;
    s->gpu.upload_runs = 77;
    s->gpu.upload_bytes = 123456;
    s->gpu.upload_waits = 3;
    s->gpu.upload_late = 1;
    s->gpu.cache_hits = 5000;
    s->gpu.cache_misses = 42;
    s->audio.music_starts = 4;
    s->audio.last_track = 7;
    s->audio.music_underruns = 2;
    s->audio.vab_opens = 12;
    s->audio.key_ons = 34;
    s->audio.sep_plays = 5;
    s->audio.active_voices = 0;
    s->audio.sfx_active = 3;
    s->audio.sfx_loads = 9;
    s->music_active = 1;
    s->music_pos = 19000;
    s->state[0] = 10;
    s->state[1] = 0;
    s->state[2] = 0;
    s->state[3] = 0;
    s->scene_c = 3;
    s->scene_d = 0;
    s->bss_start = 0x0250EB80u;
    s->bss_size = 0x54D0u;
    s->overlay = 7;
    s->overlay_dest = 0x02600000u;
    s->overlay_loads = 2;
}

int main(void) {
    X5DiagSnapshot s;
    char rows[X5_DIAG_ROWS][X5_DIAG_LINE];
    char prev[X5_DIAG_ROWS][X5_DIAG_LINE];
    unsigned char changed[X5_DIAG_ROWS];
    unsigned i;

    fill_sample(&s);
    x5_diag_compose(&s, rows);
    for (i = 0; i < X5_DIAG_ROWS; i++) {
        assert(strlen(rows[i]) == X5_DIAG_COLS);
        assert(rows[i][X5_DIAG_COLS] == '\0');
    }
    assert(strstr(rows[0], "MMX5 DSi") != NULL);
    assert(strstr(rows[1], "FPS  59.9") != NULL);
    assert(strstr(rows[1], "12345") != NULL);
    assert(strstr(rows[2], "MS  16.7") != NULL);
    assert(strstr(rows[2], "MAX  54.6") != NULL);
    assert(strstr(rows[3], "EST 10/0/0/0") != NULL);
    assert(strstr(rows[3], "C/D 03/00") != NULL);
    assert(strstr(rows[5], "QUADS   1234") != NULL);
    assert(strstr(rows[5], "FB      2") != NULL);
    assert(strstr(rows[6], "UPLOAD    77") != NULL);
    assert(strstr(rows[6], "120KB") != NULL);
    assert(strstr(rows[7], "WAIT     3") != NULL);
    assert(strstr(rows[7], "LATE     1") != NULL);
    assert(strstr(rows[8], "CACHE H  5000") != NULL);
    assert(strstr(rows[8], "M    42") != NULL);
    assert(strstr(rows[10], "MUS ON") != NULL);
    assert(strstr(rows[10], "TR   7") != NULL);
    assert(strstr(rows[11], "POS  19000") != NULL);
    assert(strstr(rows[12], "VAB   12") != NULL);
    assert(strstr(rows[12], "SEP   5") != NULL);
    assert(strstr(rows[13], "SPU  0") != NULL);
    assert(strstr(rows[13], "SFX  3") != NULL);
    assert(strstr(rows[16], "0250EB80") != NULL);
    assert(strstr(rows[17], "OVL 07 02600000") != NULL);

    /* Saturated/unknown values stay inside the 31-column cell. */
    memset(&s, 0, sizeof s);
    s.overlay = -1;
    s.audio.last_track = -1;
    s.fps_x10 = s.frame_ms_x10 = s.max_ms_x10 = 0xFFFFFFFFu;
    s.frame = s.present_frames = 0xFFFFFFFFu;
    s.audio.music_starts = s.audio.sep_plays = 0xFFFFFFFFu;
    s.gpu.upload_runs = s.gpu.upload_waits = s.gpu.upload_late = 0xFFFFFFFFu;
    s.gpu.cache_hits = s.gpu.cache_misses = 0xFFFFFFFFu;
    s.audio.vab_opens = s.audio.key_ons = s.audio.active_voices = 0xFFFFFFFFu;
    s.audio.sfx_active = s.audio.sfx_loads = 0xFFFFFFFFu;
    s.bss_start = 0xFFFFFFFFu;
    s.bss_size = 0xFFFFFFFFu;
    s.overlay_dest = 0xFFFFFFFFu;
    s.overlay_loads = 0xFFFFFFFFu;
    x5_diag_compose(&s, rows);
    for (i = 0; i < X5_DIAG_ROWS; i++)
        assert(strlen(rows[i]) == X5_DIAG_COLS);
    assert(strstr(rows[10], "MUS OFF") != NULL);
    assert(strstr(rows[10], "TR  -1") != NULL);
    assert(strstr(rows[17], "OVL -- --------") != NULL);

    /* Diff reports only changed rows. */
    memcpy(prev, rows, sizeof prev);
    assert(x5_diag_diff(rows, prev, changed) == 0);
    for (i = 0; i < X5_DIAG_ROWS; i++) assert(changed[i] == 0);
    prev[5][5] = 'X';
    prev[17][0] = 'Y';
    assert(x5_diag_diff(rows, prev, changed) == 2);
    for (i = 0; i < X5_DIAG_ROWS; i++)
        assert(changed[i] == ((i == 5 || i == 17) ? 1 : 0));

    x5_diag_compose(NULL, rows);
    printf("test_x5_diag_host: OK\n");
    return 0;
}
