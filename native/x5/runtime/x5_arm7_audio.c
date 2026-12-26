/* ARM9 control of Calico's ARM7 sound driver for X5: pre-baked PCM SFX on
 * channels 8..15, while Maxmod streams music on its own channels.
 *
 * Asynchronous like the original X5 backend: the game thread runs in SVC
 * with IRQ masked, so Calico's IRQ-driven soundSynchronize() ack can never
 * arrive there (it deadlocks on the first SFX -- verified in melonDS).
 * Cache-slot pins are therefore released two frame ticks later by
 * x5_sfx_tick(), far past the ARM7 command-queue latency. (X4 can afford
 * the synchronous contract: its game thread keeps IRQ enabled.)
 */
#include <nds.h>
#include <maxmod9.h>
#include <calico/nds/arm9/sound.h>
#include <stdint.h>
#include "x5_sfx.h"
#include "x5_arm7_audio.h"

static int muted;
static unsigned channel_gain[8];

static void prepare(const int16_t *pcm, size_t bytes) {
    DC_FlushRange(pcm, bytes);
}

static int play(unsigned voice, const int16_t *pcm, size_t samples,
                int loop, size_t loop_start, unsigned pan, unsigned gain,
                unsigned hz) {
    if (voice >= 8 || !pcm || samples < 8 || pan > 127 || gain > 128 ||
        ((uintptr_t)pcm & 31) || ((samples | loop_start) & 1) ||
        (!loop && loop_start) || loop_start >= samples ||
        loop_start / 2 > UINT16_MAX || hz == 0)
        return -1;
    channel_gain[voice] = gain;
    soundPreparePcm((8 + voice) | SOUND_START, muted ? 0 : 0x7f0 * gain / 128,
                    pan, soundTimerFromHz(hz),
                    loop ? SoundMode_Repeat : SoundMode_OneShot,
                    SoundFmt_Pcm16, pcm,
                    (unsigned)(loop_start / 2),
                    (unsigned)((samples - loop_start) / 2));
    return 0;
}

static void stop(unsigned voice) {
    if (voice < 8) soundStop(1u << (8 + voice));
}

static int active(unsigned voice) {
    return voice < 8 && !!(soundGetActiveChannels() & (1u << (8 + voice)));
}

static void set_volume(unsigned voice, unsigned pan, unsigned gain) {
    if (voice >= 8) return;
    if (gain > 128) gain = 128;
    channel_gain[voice] = gain;
    soundChSetVolume(8 + voice, muted ? 0 : 0x7f0 * gain / 128);
    soundChSetPan(8 + voice, pan > 127 ? 127 : pan);
}

void x5_arm7_audio_init(void) {
    static const X5SfxBackend backend = {
        play, stop, active, prepare, set_volume
    };
    for (unsigned i = 0; i < 8; ++i) channel_gain[i] = 128;
    /* Reserve channels 8..15 for X5 SFX; Maxmod keeps its own music channels. */
    mmLockChannels(0xff00);
    soundSetAutoUpdate(true);
    muted = 0;
    x5_sfx_set_backend(&backend);
}

void x5_arm7_audio_mute(int value) {
    muted = !!value;
    for (unsigned i = 0; i < 8; ++i)
        soundChSetVolume(8 + i, muted ? 0 : 0x7f0 * channel_gain[i] / 128);
}
