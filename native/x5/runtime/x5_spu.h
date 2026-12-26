#ifndef X5_SPU_H
#define X5_SPU_H

/* Compact PS1 SPU/SS/VAB/SEP emulation used by the native X5 runtime.
 * Renders directly at 18900 Hz stereo and owns the 512 KiB emulated SPU RAM,
 * VAB header copies and SEP event tables inside the audio arena. */
#include <stdint.h>
#include "x5_audio.h"

#ifdef __cplusplus
extern "C" {
#endif

void x5_spu_init(uint8_t *spu_ram, uint8_t *vab_mem, uint8_t *sep_mem,
                 uint32_t vab_hdr_cap);
void x5_spu_reset(void);
void x5_spu_get_stats(X5AudioStats *out);

/* Mix active voices into interleaved stereo output (adds with saturation). */
void x5_spu_render_add(int16_t *out, uint32_t frames);
/* True when any active voice still needs ARM9 software SPU mixing (i.e. not
 * handed to the ARM7 PCM SFX backend). */
int x5_spu_has_software_voice(void);
uint32_t x5_spu_vab_header_hash(int32_t vabid);
uint32_t x5_spu_vab_body_hash(int32_t vabid);

/* VAB / voice services (PSY-Q HLE). */
int32_t x5_spu_vab_open(uint32_t addr, int32_t vabid, uint32_t sbaddr);
int32_t x5_spu_vab_trans_body(uint32_t addr, uint32_t size, int32_t vabid);
void x5_spu_vab_close(int32_t vabid);
int32_t x5_spu_vagatr(int32_t vabid, int32_t prog, int32_t tone, uint32_t out);
int32_t x5_spu_key_on_v(int32_t voice, int32_t vabid, int32_t prog,
                        int32_t tone, int32_t note, int32_t fine,
                        int32_t vol_l, int32_t vol_r);
int32_t x5_spu_key_off_v(int32_t voice);
int32_t x5_spu_set_vvol(int32_t voice, int32_t vol_l, int32_t vol_r);
int32_t x5_spu_get_key_status(uint32_t mask);
void x5_spu_set_main_vol(int32_t vol_l, int32_t vol_r);
void x5_spu_set_serial_vol(int32_t serial, int32_t vol_l, int32_t vol_r);
void x5_spu_set_serial_attr(int32_t serial, int32_t attr, int32_t mode);
void x5_spu_set_serial_mix_on(int on);
int x5_spu_serial_mix_on(void);
void x5_spu_set_stereo(int stereo);
void x5_spu_serial_volumes(uint32_t *l, uint32_t *r);
int x5_spu_stereo_mode(void);
uint32_t x5_audio_clock_now(void);

/* SEP sequence services. */
int32_t x5_spu_sep_open(uint32_t addr, int32_t vabid, int32_t seq_cnt);
void x5_spu_sep_close(int32_t access);
void x5_spu_sep_play(int32_t access, int32_t seq, int32_t mode, int32_t count);
void x5_spu_sep_stop(int32_t access, int32_t seq);
void x5_spu_sep_set_vol(int32_t access, int32_t seq, int32_t vol_l,
                        int32_t vol_r);
int32_t x5_spu_sep_is_eos(int32_t access, int32_t seq);
/* Fire due SEP note events relative to the global output clock. */
void x5_spu_sep_advance(uint32_t audio_clock);

#ifdef __cplusplus
}
#endif
#endif
