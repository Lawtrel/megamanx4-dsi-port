/* Compact PS1 SPU + VAB + SEP implementation for the native X5 runtime.
 *
 * This is an HLE of the PSY-Q libsnd/libspu subset used by Mega Man X5. It
 * does not emulate the MIPS CPU or the PSY-Q binaries. The SPU ADPCM decoder,
 * ADSR rate model, VAB layout handling and pitch table follow the documented
 * PS1 SPU/PSY-Q behaviour and the MIT-licensed psyz/decomp libsnd sources
 * (vm_n2p.c, vm_nowon.c, vs_vh.c, sepinit.c). Rendering runs at the DS stream
 * rate (18900 Hz) so no separate 44.1 kHz buffer is required.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "x5_spu.h"
#include "x5_sfx.h"

#define X5_SPU_VOICES       24u
#define X5_VAB_SLOTS        16u
#define X5_VAB_HDR_CAP      0x3000u
#define X5_SPU_RAM_SIZE     0x80000u
#define X5_SEP_ACCESSES     4u
#define X5_SEP_SEQS         16u
#define X5_SEQ_MAX_EVENTS   200u
#define X5_SEP_MEM_SIZE     0x20000u

static uint8_t *x5_ram;
static uint8_t *x5_vab_mem;
static uint8_t *x5_sep_mem;
static uint32_t x5_vab_cap = X5_VAB_HDR_CAP;
struct X5SepAccessFwd;
typedef struct X5SepAccessFwd X5SepAccess;
static X5SepAccess *x5_sep;

static inline uint16_t x5_le16(const void *p) {
    const uint8_t *b = (const uint8_t *)p;
    return (uint16_t)((uint16_t)b[0] | ((uint16_t)b[1] << 8));
}
static inline uint32_t x5_le32(const void *p) {
    const uint8_t *b = (const uint8_t *)p;
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
           ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}
static inline uint32_t x5_be32(const uint8_t *b) {
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
           ((uint32_t)b[2] << 8) | (uint32_t)b[3];
}
static inline int32_t x5_clamp(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : v > hi ? hi : v;
}
static inline int16_t x5_clamp16(int32_t v) {
    return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
}

/* ------------------------------------------------------------- stats ----- */

static X5AudioStats x5_stats;
static uint8_t x5_status_of(unsigned v);

typedef struct {
    uint8_t used; /* 0 none, 1 ready, 2 transferring body */
    uint8_t ver;
    uint8_t max_progs;
    uint8_t pad;
    uint16_t ps, ts, vs;
    uint32_t body_total;
    uint32_t spu_addr;
    uint32_t transfer_off;
    uint32_t header_hash;
    uint32_t body_hash;
    uint32_t body_hash_tmp;
    uint8_t *hdr;
    uint8_t *pg;
    uint8_t *tn;
    uint8_t *vaglen;
} X5Vab;

static X5Vab x5_vabs[X5_VAB_SLOTS];

uint32_t x5_spu_vab_header_hash(int32_t vabid) {
    if (vabid < 0 || vabid >= (int32_t)X5_VAB_SLOTS) return 0;
    return x5_vabs[vabid].header_hash;
}

uint32_t x5_spu_vab_body_hash(int32_t vabid) {
    if (vabid < 0 || vabid >= (int32_t)X5_VAB_SLOTS) return 0;
    return x5_vabs[vabid].body_hash;
}

void x5_spu_get_stats(X5AudioStats *out) {
    if (!out) return;
    X5AudioStats s = x5_stats;
    s.active_voices = 0;
    for (unsigned v = 0; v < X5_SPU_VOICES; ++v) {
        if (x5_status_of(v)) s.active_voices++;
    }
    *out = s;
}

/* ------------------------------------------------------------- SPU ------- */

typedef enum {
    X5_ADSR_ATTACK = 0,
    X5_ADSR_DECAY,
    X5_ADSR_SUSTAIN,
    X5_ADSR_RELEASE,
    X5_ADSR_OFF
} X5AdsrState;

typedef struct {
    uint32_t cur_addr, repeat_addr;
    int16_t hist1, hist2;
    int16_t samples[28];
    int16_t cur_sample, next_sample;
    uint8_t sample_idx, block_flags;
    uint8_t active, key_off, needs_decode, next_valid;
    uint8_t hardware; /* active on ARM7 PCM backend */
    uint8_t env_state, delay_ticks, env_phase;
    int32_t env_vol;
    uint32_t env_counter;
    uint32_t phase; /* 16.16 fractional sample position */
    uint32_t sinc;  /* 16.16 input samples per 18.9 kHz output frame */
    uint16_t adsr_lo, adsr_hi;
    uint16_t volume_l, volume_r;
    uint16_t pitch;
} X5Voice;

static X5Voice x5_voices[X5_SPU_VOICES];
static uint32_t x5_main_vol_l = 0x3FFF;
static uint32_t x5_main_vol_r = 0x3FFF;
static uint32_t x5_serial_vol_l = 127;
static uint32_t x5_serial_vol_r = 127;
static int x5_serial_mix_on;
static int x5_stereo_mode = 1;

static const int x5_adpcm_pos[5] = {0, 60, 115, 98, 122};
static const int x5_adpcm_neg[5] = {0, 0, -52, -55, -60};

static uint8_t x5_status_of(unsigned v) {
    if (v >= X5_SPU_VOICES) return 0;
    X5Voice *vs = &x5_voices[v];
    if (vs->hardware) {
        if (!vs->active) return 0;
        if (!x5_sfx_active((int)v)) {
            memset(vs, 0, sizeof(*vs));
            vs->env_state = (uint8_t)X5_ADSR_OFF;
            return 0;
        }
        return 1;
    }
    if (!vs->active || vs->env_state == (uint8_t)X5_ADSR_OFF) return 0;
    return vs->key_off ? 2 : 1;
}

int x5_spu_has_software_voice(void) {
    for (unsigned v = 0; v < X5_SPU_VOICES; ++v) {
        if (x5_voices[v].active && !x5_voices[v].hardware) return 1;
    }
    return 0;
}

static int x5_voice_is_active(unsigned v) {
    if (v >= X5_SPU_VOICES) return 0;
    X5Voice *vs = &x5_voices[v];
    if (vs->hardware) {
        if (!vs->active) return 0;
        if (!x5_sfx_active((int)v)) {
            memset(vs, 0, sizeof(*vs));
            vs->env_state = (uint8_t)X5_ADSR_OFF;
            return 0;
        }
        return 1;
    }
    return vs->active && vs->env_state != (uint8_t)X5_ADSR_OFF;
}

void x5_spu_init(uint8_t *spu_ram, uint8_t *vab_mem, uint8_t *sep_mem,
                 uint32_t vab_hdr_cap) {
    x5_ram = spu_ram;
    x5_vab_mem = vab_mem;
    x5_sep_mem = sep_mem;
    x5_sep = (X5SepAccess *)(void *)sep_mem;
    if (vab_hdr_cap) x5_vab_cap = vab_hdr_cap;
    x5_spu_reset();
}

void x5_spu_reset(void) {
    memset(x5_voices, 0, sizeof(x5_voices));
    memset(&x5_stats, 0, sizeof(x5_stats));
    x5_main_vol_l = x5_main_vol_r = 0x3FFF;
    x5_serial_vol_l = x5_serial_vol_r = 127;
    x5_serial_mix_on = 0;
    x5_stereo_mode = 1;
    if (x5_ram) memset(x5_ram, 0, X5_SPU_RAM_SIZE);
    memset(x5_vabs, 0, sizeof(x5_vabs));
    if (x5_sep_mem) memset(x5_sep_mem, 0, X5_SEP_MEM_SIZE);
}

static void x5_spu_block_read(uint32_t addr, uint8_t block[16]) {
    addr &= (X5_SPU_RAM_SIZE - 1u);
    for (unsigned i = 0; i < 16; ++i)
        block[i] = x5_ram[(addr + i) & (X5_SPU_RAM_SIZE - 1u)];
}

static void x5_spu_decode_block(const uint8_t block[16], int16_t *hist1,
                                int16_t *hist2, int16_t out[28],
                                uint8_t *flags_out) {
    int shift_in = block[0] & 0x0F;
    int shift = (shift_in > 12) ? 9 : (12 - shift_in);
    int filter = (block[0] >> 4) & 0x07;
    if (filter > 4) filter = 4;
    int f0 = x5_adpcm_pos[filter];
    int f1 = x5_adpcm_neg[filter];
    *flags_out = block[1];
    int prev = *hist1, prev2 = *hist2;
    for (int i = 0; i < 14; ++i) {
        unsigned byte = block[2 + i];
        for (int n = 0; n < 2; ++n) {
            int nib = (int)((byte >> (n * 4)) & 0x0F);
            if (nib & 8) nib -= 16;
            int s = nib * (1 << shift) + ((prev * f0) >> 6) +
                    ((prev2 * f1) >> 6);
            int16_t fin = x5_clamp16(s);
            out[i * 2 + n] = fin;
            prev2 = prev;
            prev = fin;
        }
    }
    *hist1 = (int16_t)prev;
    *hist2 = (int16_t)prev2;
}

static int x5_spu_decode_next(X5Voice *v, int16_t *out) {
    if (v->sample_idx >= 28) {
        if (!v->needs_decode && (v->block_flags & 1)) {
            if (!(v->block_flags & 2)) {
                *out = 0;
                return 0;
            }
            v->cur_addr = v->repeat_addr;
        }
        v->needs_decode = 1;
        v->sample_idx = 0;
    }
    if (v->needs_decode) {
        uint8_t block[16];
        x5_spu_block_read(v->cur_addr, block);
        x5_spu_decode_block(block, &v->hist1, &v->hist2, v->samples,
                            &v->block_flags);
        if (v->block_flags & 4) v->repeat_addr = v->cur_addr;
        v->cur_addr = (v->cur_addr + 16u) & (X5_SPU_RAM_SIZE - 1u);
        v->needs_decode = 0;
    }
    *out = v->samples[v->sample_idx++];
    return 1;
}

static inline uint32_t x5_adsr_den(int rate) {
    return rate < 48 ? 1u : (1u << ((uint32_t)(rate >> 2) - 11u));
}
static inline int x5_adsr_inc(int rate) {
    return rate < 48 ? (7 - (rate & 3)) << (11 - (rate >> 2))
                     : (7 - (rate & 3));
}
static inline int x5_adsr_dec(int rate) {
    return rate < 48 ? (-8 + (rate & 3)) * (1 << (11 - (rate >> 2)))
                     : (-8 + (rate & 3));
}
static inline int x5_adsr_fires(uint32_t ctr, int rate) {
    uint32_t den = x5_adsr_den(rate);
    return den == 1u || (ctr & (den - 1u)) == 0u;
}

static void x5_env_step(X5Voice *v) {
    if (v->delay_ticks) {
        v->delay_ticks--;
        return;
    }
    if (v->key_off && v->env_state != (uint8_t)X5_ADSR_OFF)
        v->env_state = (uint8_t)X5_ADSR_RELEASE;
    uint32_t ctr = ++v->env_counter;
    switch (v->env_state) {
    case X5_ADSR_ATTACK: {
        int attack_rate = (v->adsr_lo >> 8) & 0x7F;
        int attack_exp = (v->adsr_lo >> 15) & 1;
        int rate = attack_rate;
        if (attack_exp && v->env_vol >= 0x6000) rate += 8;
        if (x5_adsr_fires(ctr, rate)) {
            v->env_vol += x5_adsr_inc(rate);
            if (v->env_vol >= 0x7FFF) {
                v->env_vol = 0x7FFF;
                v->env_state = (uint8_t)X5_ADSR_DECAY;
            }
        }
        break;
    }
    case X5_ADSR_DECAY: {
        int decay_rate = (v->adsr_lo >> 4) & 0x0F;
        int rate = decay_rate * 4;
        if (x5_adsr_fires(ctr, rate)) {
            v->env_vol += (x5_adsr_dec(rate) * v->env_vol) >> 15;
            if (v->env_vol < 0) v->env_vol = 0;
            int sustain_level = v->adsr_lo & 0x0F;
            if (((v->env_vol >> 11) & 0xF) <= sustain_level)
                v->env_state = (uint8_t)X5_ADSR_SUSTAIN;
        }
        break;
    }
    case X5_ADSR_SUSTAIN: {
        int sustain_rate = (v->adsr_hi >> 6) & 0x7F;
        int sustain_dec = (v->adsr_hi >> 14) & 1;
        int sustain_exp = (v->adsr_hi >> 15) & 1;
        int rate = sustain_rate;
        if (!sustain_dec) {
            if (sustain_exp && v->env_vol >= 0x6000) rate += 8;
            if (x5_adsr_fires(ctr, rate)) {
                v->env_vol += x5_adsr_inc(rate);
                if (v->env_vol > 0x7FFF) v->env_vol = 0x7FFF;
            }
        } else if (x5_adsr_fires(ctr, rate)) {
            if (sustain_exp)
                v->env_vol += (x5_adsr_dec(rate) * v->env_vol) >> 15;
            else
                v->env_vol += x5_adsr_dec(rate);
            if (v->env_vol < 0) v->env_vol = 0;
        }
        break;
    }
    case X5_ADSR_RELEASE: {
        int release_rate = v->adsr_hi & 0x1F;
        int rate = release_rate * 4;
        if (x5_adsr_fires(ctr, rate)) {
            int release_exp = (v->adsr_hi >> 5) & 1;
            if (release_exp)
                v->env_vol += (x5_adsr_dec(rate) * v->env_vol) >> 15;
            else
                v->env_vol += x5_adsr_dec(rate);
            if (v->env_vol <= 0) {
                v->env_vol = 0;
                v->env_state = (uint8_t)X5_ADSR_OFF;
                v->active = 0;
            }
        }
        break;
    }
    default:
        break;
    }
}

static void x5_spu_key_on_raw(unsigned voice, uint32_t addr, uint32_t pitch,
                              uint16_t adsr1, uint16_t adsr2, uint16_t vol_l,
                              uint16_t vol_r) {
    if (voice >= X5_SPU_VOICES) return;
    X5Voice *v = &x5_voices[voice];
    memset(v, 0, sizeof(*v));
    v->cur_addr = addr & (X5_SPU_RAM_SIZE - 1u);
    v->repeat_addr = v->cur_addr;
    v->sample_idx = 28;
    v->needs_decode = 1;
    v->active = 1;
    v->env_state = (uint8_t)X5_ADSR_ATTACK;
    v->delay_ticks = 6;
    v->adsr_lo = adsr1;
    v->adsr_hi = adsr2;
    v->volume_l = vol_l;
    v->volume_r = vol_r;
    v->pitch = (uint16_t)pitch;
    /* SPU pitch 0x1000 = 1 input sample per 44.1 kHz frame; at 18.9 kHz
     * each output frame spans 7/3 input frames -> sinc = pitch*16*7/3. */
    v->sinc = ((pitch * 7u) << 4) / 3u;
    if (!v->sinc) v->sinc = 1;
    if (!x5_spu_decode_next(v, &v->cur_sample)) {
        v->active = 0;
        return;
    }
    if (x5_spu_decode_next(v, &v->next_sample)) {
        v->next_valid = 1;
    } else {
        v->next_sample = v->cur_sample;
        v->next_valid = 0;
    }
}

static int32_t x5_voice_step(X5Voice *v) {
    if (!v->active) return 0;
    uint32_t frac = v->phase & 0xFFFFu;
    int32_t diff = (int32_t)v->next_sample - (int32_t)v->cur_sample;
    int32_t s = (int32_t)v->cur_sample + ((diff * (int32_t)frac) >> 16);
    v->phase += v->sinc;
    while (v->phase >= 0x10000u) {
        v->phase -= 0x10000u;
        if (!v->next_valid) {
            v->active = 0;
            return 0;
        }
        v->cur_sample = v->next_sample;
        if (x5_spu_decode_next(v, &v->next_sample)) {
            v->next_valid = 1;
        } else {
            v->next_sample = v->cur_sample;
            v->next_valid = 0;
        }
    }
    return s;
}

void x5_spu_render_add(int16_t *out, uint32_t frames) {
    for (uint32_t i = 0; i < frames; ++i) {
        int32_t left = 0, right = 0;
        for (unsigned v = 0; v < X5_SPU_VOICES; ++v) {
            X5Voice *vs = &x5_voices[v];
            if (!vs->active || vs->hardware) continue;
            int32_t s = x5_voice_step(vs);
            vs->env_phase += 7;
            while (vs->env_phase >= 3) {
                vs->env_phase -= 3;
                x5_env_step(vs);
            }
            if (!vs->active || vs->env_state == (uint8_t)X5_ADSR_OFF)
                continue;
            s = (s * vs->env_vol) >> 15;
            left += (s * (int32_t)vs->volume_l) >> 14;
            right += (s * (int32_t)vs->volume_r) >> 14;
        }
        left = x5_clamp(left, -32768, 32767);
        right = x5_clamp(right, -32768, 32767);
        left = (left * (int32_t)x5_main_vol_l) >> 14;
        right = (right * (int32_t)x5_main_vol_r) >> 14;
        int32_t l = (int32_t)out[2 * i] + left;
        int32_t r = (int32_t)out[2 * i + 1] + right;
        out[2 * i] = x5_clamp16(l);
        out[2 * i + 1] = x5_clamp16(r);
    }
}

void x5_spu_set_main_vol(int32_t vol_l, int32_t vol_r) {
    x5_main_vol_l = (uint32_t)x5_clamp(vol_l, 0, 127) * 129u;
    x5_main_vol_r = (uint32_t)x5_clamp(vol_r, 0, 127) * 129u;
}
void x5_spu_set_serial_vol(int32_t serial, int32_t vol_l, int32_t vol_r) {
    if (serial == 0) {
        x5_serial_vol_l = (uint32_t)x5_clamp(vol_l, 0, 127);
        x5_serial_vol_r = (uint32_t)x5_clamp(vol_r, 0, 127);
    }
}
void x5_spu_set_serial_attr(int32_t serial, int32_t attr, int32_t mode) {
    if (serial == 0 && attr == 0) x5_serial_mix_on = mode ? 1 : 0;
}
void x5_spu_set_serial_mix_on(int on) { x5_serial_mix_on = on ? 1 : 0; }
int x5_spu_serial_mix_on(void) { return x5_serial_mix_on; }
void x5_spu_set_stereo(int stereo) { x5_stereo_mode = stereo ? 1 : 0; }
void x5_spu_serial_volumes(uint32_t *l, uint32_t *r) {
    if (l) *l = x5_serial_vol_l;
    if (r) *r = x5_serial_vol_r;
}
int x5_spu_stereo_mode(void) { return x5_stereo_mode; }

/* ------------------------------------------------------------- VAB ------- */

static const uint16_t x5_pitch_table[196] = {
    0x1000, 0x100E, 0x101D, 0x102C, 0x103B, 0x104A, 0x1059, 0x1068, 0x1078, 0x1087, 0x1096, 0x10A5,
    0x10B5, 0x10C4, 0x10D4, 0x10E3, 0x10F3, 0x1103, 0x1113, 0x1122, 0x1132, 0x1142, 0x1152, 0x1162,
    0x1172, 0x1182, 0x1193, 0x11A3, 0x11B3, 0x11C4, 0x11D4, 0x11E5, 0x11F5, 0x1206, 0x1216, 0x1227,
    0x1238, 0x1249, 0x125A, 0x126B, 0x127C, 0x128D, 0x129E, 0x12AF, 0x12C1, 0x12D2, 0x12E3, 0x12F5,
    0x1306, 0x1318, 0x132A, 0x133C, 0x134D, 0x135F, 0x1371, 0x1383, 0x1395, 0x13A7, 0x13BA, 0x13CC,
    0x13DE, 0x13F1, 0x1403, 0x1416, 0x1428, 0x143B, 0x144E, 0x1460, 0x1473, 0x1486, 0x1499, 0x14AC,
    0x14BF, 0x14D3, 0x14E6, 0x14F9, 0x150D, 0x1520, 0x1534, 0x1547, 0x155B, 0x156F, 0x1583, 0x1597,
    0x15AB, 0x15BF, 0x15D3, 0x15E7, 0x15FB, 0x1610, 0x1624, 0x1638, 0x164D, 0x1662, 0x1676, 0x168B,
    0x16A0, 0x16B5, 0x16CA, 0x16DF, 0x16F4, 0x170A, 0x171F, 0x1734, 0x174A, 0x175F, 0x1775, 0x178B,
    0x17A1, 0x17B6, 0x17CC, 0x17E2, 0x17F9, 0x180F, 0x1825, 0x183B, 0x1852, 0x1868, 0x187F, 0x1896,
    0x18AC, 0x18C3, 0x18DA, 0x18F1, 0x1908, 0x191F, 0x1937, 0x194E, 0x1965, 0x197D, 0x1995, 0x19AC,
    0x19C4, 0x19DC, 0x19F4, 0x1A0C, 0x1A24, 0x1A3C, 0x1A55, 0x1A6D, 0x1A85, 0x1A9E, 0x1AB7, 0x1ACF,
    0x1AE8, 0x1B01, 0x1B1A, 0x1B33, 0x1B4C, 0x1B66, 0x1B7F, 0x1B98, 0x1BB2, 0x1BCC, 0x1BE5, 0x1BFF,
    0x1C19, 0x1C33, 0x1C4D, 0x1C67, 0x1C82, 0x1C9C, 0x1CB7, 0x1CD1, 0x1CEC, 0x1D07, 0x1D22, 0x1D3D,
    0x1D58, 0x1D73, 0x1D8E, 0x1DA9, 0x1DC5, 0x1DE0, 0x1DFC, 0x1E18, 0x1E34, 0x1E50, 0x1E6C, 0x1E88,
    0x1EA4, 0x1EC1, 0x1EDD, 0x1EFA, 0x1F16, 0x1F33, 0x1F50, 0x1F6D, 0x1F8A, 0x1FA7, 0x1FC5, 0x1FE2,
    0x2000, 0x0000, 0x0000, 0x0000,
};

static uint16_t x5_note2pitch2(int note, int fine, const uint8_t *tone) {
    int step = (fine + (int)tone[5]) / 8;
    int octave_base = 0;
    if (step >= 16) {
        octave_base = 1;
        step -= 16;
    }
    if (step < 0) step = 0;
    if (step > 15) step = 15;
    int semitones = octave_base + (note + 60 - (int)tone[4]);
    int octave;
    if (semitones >= 0)
        octave = semitones / 12;
    else
        octave = -((-semitones + 11) / 12);
    int rem = semitones - octave * 12;
    int idx = rem * 16 + step;
    if (idx < 0) idx = 0;
    if (idx > 191) idx = 191;
    uint32_t pitch = x5_pitch_table[idx];
    int shift = octave - 5;
    if (shift > 0)
        pitch <<= shift;
    else if (shift < 0)
        pitch >>= -shift;
    if (pitch > 0x3FFF) pitch = 0x3FFF;
    return (uint16_t)pitch;
}

static int x5_vab_dense_prog(const X5Vab *v, int prog) {
    if (prog < 0 || prog >= (int)v->max_progs) return -1;
    if (v->pg[prog * 16] == 0) return -1;
    int dense = 0;
    for (int i = 0; i < prog; ++i)
        if (v->pg[i * 16] != 0) dense++;
    return dense;
}

static const uint8_t *x5_vab_tone_ptr(const X5Vab *v, int dense, int tone) {
    if (dense < 0 || tone < 0 || tone >= 16) return 0;
    return v->tn + (uint32_t)dense * 512u + (uint32_t)tone * 32u;
}

int32_t x5_spu_vab_open(uint32_t addr, int32_t vabid, uint32_t sbaddr) {
    if (!x5_ram || !addr) return -1;
    const uint8_t *src = (const uint8_t *)(uintptr_t)addr;
    uint32_t magic = x5_le32(src);
    if ((magic >> 8) != 0x00564142u) return -1; /* "*BAV" little-endian */
    int is_p = (magic & 0xFFu) == 0x70u;
    uint32_t ver = x5_le32(src + 4);
    uint32_t fsize = x5_le32(src + 12);
    uint32_t ps = x5_le16(src + 18);
    uint32_t ts = x5_le16(src + 20);
    uint32_t vs = x5_le16(src + 22);
    uint32_t maxp = (is_p && ver >= 5) ? 128u : 64u;
    if (ver > 0xFFFFu || ps > maxp || vs > 255u) return -1;
    if ((sbaddr & 7u) != 0u || sbaddr >= X5_SPU_RAM_SIZE) return -1;

    int slot = vabid;
    if (slot == -1) {
        slot = -1;
        for (int i = 0; i < (int)X5_VAB_SLOTS; ++i)
            if (!x5_vabs[i].used) {
                slot = i;
                break;
            }
    }
    if (slot < 0 || slot >= (int)X5_VAB_SLOTS || x5_vabs[slot].used) return -1;

    uint32_t vagtab_off = 32u + maxp * 16u + ps * 512u;
    uint32_t structural = vagtab_off + (vs + 1u) * 2u;
    if (structural > x5_vab_cap) return -1;

    uint32_t unit = ver >= 5 ? 8u : 4u;
    uint32_t total = 0;
    for (uint32_t i = 0; i <= vs; ++i) {
        uint32_t len = x5_le16(src + vagtab_off + i * 2u);
        total += len * unit;
    }
    if (!total || total > X5_SPU_RAM_SIZE || sbaddr + total > X5_SPU_RAM_SIZE)
        return -1;

    uint32_t hdr_copy = structural;
    if (fsize > total) {
        uint32_t hdrlen = fsize - total;
        if (hdrlen >= structural && hdrlen <= x5_vab_cap) hdr_copy = hdrlen;
    }
    uint8_t *dst = x5_vab_mem + (uint32_t)slot * x5_vab_cap;
    memcpy(dst, src, hdr_copy);

    X5Vab *v = &x5_vabs[slot];
    memset(v, 0, sizeof(*v));
    v->used = 2;
    v->ver = (uint8_t)ver;
    v->max_progs = (uint8_t)maxp;
    v->ps = (uint16_t)ps;
    v->ts = (uint16_t)ts;
    v->vs = (uint16_t)vs;
    v->body_total = total;
    v->spu_addr = sbaddr;
    v->transfer_off = 0;
    {
        uint32_t h = 2166136261u;
        for (uint32_t i = 0; i < hdr_copy; ++i) {
            h ^= dst[i];
            h *= 16777619u;
        }
        v->header_hash = h;
    }
    v->body_hash_tmp = 2166136261u;
    v->hdr = dst;
    v->pg = dst + 32;
    v->tn = dst + 32u + maxp * 16u;
    v->vaglen = dst + vagtab_off;
    x5_stats.vab_opens++;
    return slot;
}

int32_t x5_spu_vab_trans_body(uint32_t addr, uint32_t size, int32_t vabid) {
    if (vabid < 0 || vabid >= (int32_t)X5_VAB_SLOTS) return -1;
    X5Vab *v = &x5_vabs[vabid];
    if (v->used != 2) return -1;
    uint32_t rem = v->body_total - v->transfer_off;
    uint32_t n = size < rem ? size : rem;
    if (n && addr) {
        const uint8_t *src = (const uint8_t *)(uintptr_t)addr;
        uint32_t h = v->body_hash_tmp;
        for (uint32_t i = 0; i < n; ++i) {
            h ^= src[i];
            h *= 16777619u;
        }
        v->body_hash_tmp = h;
        /* When the ARM7 PCM manifest is active the ADPCM body is not needed
         * in emulated SPU RAM; that 512 KiB region becomes the PCM cache. */
        if (!x5_sfx_manifest_ready())
            memcpy(x5_ram + v->spu_addr + v->transfer_off, src, n);
    }
    v->transfer_off += n;
    x5_stats.body_bytes += n;
    if (v->transfer_off < v->body_total) return -2;
    v->body_hash = v->body_hash_tmp;
    v->used = 1;
    return vabid;
}

void x5_spu_vab_close(int32_t vabid) {
    if (vabid < 0 || vabid >= (int32_t)X5_VAB_SLOTS) return;
    if (x5_vabs[vabid].used) x5_stats.vab_closes++;
    memset(&x5_vabs[vabid], 0, sizeof(x5_vabs[vabid]));
}

int32_t x5_spu_vagatr(int32_t vabid, int32_t prog, int32_t tone, uint32_t out) {
    uint8_t *dst = (uint8_t *)(uintptr_t)out;
    if (!dst) return 0;
    memset(dst, 0, 32);
    if (vabid < 0 || vabid >= (int32_t)X5_VAB_SLOTS) return 0;
    const X5Vab *v = &x5_vabs[vabid];
    if (v->used != 1) return 0;
    int dense = x5_vab_dense_prog(v, prog);
    const uint8_t *tp = x5_vab_tone_ptr(v, dense, tone);
    if (!tp) return 0;
    memcpy(dst, tp, 32);
    return 0;
}

static int x5_play_tone_voice(int voice, int vabid, int prog, int tone,
                              int note, int fine, int voll, int volr) {
    if (voice < 0 || voice >= (int)X5_SPU_VOICES) return -1;
    if (vabid < 0 || vabid >= (int)X5_VAB_SLOTS) return -1;
    X5Vab *v = &x5_vabs[vabid];
    if (v->used != 1) return -1;
    int dense = x5_vab_dense_prog(v, prog);
    const uint8_t *tp = x5_vab_tone_ptr(v, dense, tone);
    if (!tp) return -1;
    int vag = (int)x5_le16(tp + 22);
    if (vag <= 0 || vag >= 0xFF || vag > (int)v->vs) return -1;
    uint32_t unit = v->ver >= 5 ? 8u : 4u;
    uint32_t off = 0;
    for (int i = 1; i < vag; ++i)
        off += (uint32_t)x5_le16(v->vaglen + i * 2u) * unit;
    uint32_t addr = v->spu_addr + off;
    if (addr >= X5_SPU_RAM_SIZE) return -1;
    uint16_t pitch = x5_note2pitch2(note, fine, tp);

    int vl = x5_clamp(voll, 0, 127);
    int vr = x5_clamp(volr, 0, 127);
    int volume, pan = 64;
    if (vl == vr) {
        volume = vl;
        pan = 64;
    } else if (vr < vl) {
        volume = vl;
        pan = (vr * 64) / vl;
    } else {
        volume = vr;
        pan = 127 - ((vl * 64) / vr);
    }
    const uint8_t *pg = v->pg + (uint32_t)prog * 16u;
    int pmvol = x5_clamp(pg[1], 0, 127);
    int pmpan = x5_clamp(pg[4], 0, 127);
    int tvol = x5_clamp(tp[2], 0, 127);
    int tpan = x5_clamp(tp[3], 0, 127);
    int vab_mvol = x5_clamp(v->hdr[24], 0, 127);
    /* _SsVmKeyOnNow volume/pan chain: VAB mvol, program mvol, tone vol,
     * pan of tone, program and note, then squared to a SPU volume register. */
    uint32_t seed = (uint32_t)volume * ((uint32_t)vab_mvol * 16383u) / 16129u;
    seed = seed * (uint32_t)pmvol * (uint32_t)tvol / 16129u;
    int32_t ch_l = (int32_t)seed;
    int32_t ch_r = (int32_t)seed;
    if (tpan < 64) ch_l = (ch_r * tpan) / 63;
    else           ch_r = (ch_l * (127 - tpan)) / 63;
    if (pmpan < 64) ch_l = (ch_r * pmpan) / 63;
    else            ch_r = (ch_l * (127 - pmpan)) / 63;
    if (pan < 64) ch_l = (ch_r * pan) / 63;
    else          ch_r = (ch_l * (127 - pan)) / 63;
    ch_l = x5_clamp(ch_l, 0, 16383);
    ch_r = x5_clamp(ch_r, 0, 16383);
    ch_l = (ch_l * ch_l) / 16383;
    ch_r = (ch_r * ch_r) / 16383;
    uint16_t reg_l = (uint16_t)ch_l;
    uint16_t reg_r = (uint16_t)ch_r;
    uint16_t adsr1 = x5_le16(tp + 16);
    uint16_t adsr2 = x5_le16(tp + 18);
    {
        int hres = x5_sfx_try_play((int)voice, (int)vabid, v->header_hash,
                                   v->body_hash, vag, pitch, reg_l, reg_r);
        if (hres > 0) {
            X5Voice *hv = &x5_voices[voice];
            memset(hv, 0, sizeof(*hv));
            hv->active = 1;
            hv->hardware = 1;
            hv->env_state = (uint8_t)X5_ADSR_SUSTAIN;
            hv->pitch = pitch;
            hv->adsr_lo = adsr1;
            hv->adsr_hi = adsr2;
            hv->volume_l = reg_l;
            hv->volume_r = reg_r;
            x5_stats.key_ons++;
            return voice;
        }
        if (hres < 0) {
            if (x5_voices[voice].hardware) {
                x5_sfx_stop((int)voice);
                memset(&x5_voices[voice], 0, sizeof(x5_voices[voice]));
            }
            return -1;
        }
    }
    x5_spu_key_on_raw((unsigned)voice, addr, pitch, adsr1, adsr2, reg_l, reg_r);
    x5_stats.key_ons++;
    return voice;
}

int32_t x5_spu_key_on_v(int32_t voice, int32_t vabid, int32_t prog,
                        int32_t tone, int32_t note, int32_t fine,
                        int32_t vol_l, int32_t vol_r) {
    return x5_play_tone_voice((int)voice, (int)vabid, (int)prog, (int)tone,
                              (int)note, (int)fine, (int)vol_l, (int)vol_r);
}

int32_t x5_spu_key_off_v(int32_t voice) {
    if (voice < 0 || voice >= (int32_t)X5_SPU_VOICES) return -1;
    if (x5_voices[voice].hardware) {
        x5_sfx_stop((int)voice);
        memset(&x5_voices[voice], 0, sizeof(x5_voices[voice]));
        x5_voices[voice].env_state = (uint8_t)X5_ADSR_OFF;
        x5_stats.key_offs++;
        return 0;
    }
    x5_voices[voice].key_off = 1;
    x5_stats.key_offs++;
    return 0;
}

int32_t x5_spu_set_vvol(int32_t voice, int32_t vol_l, int32_t vol_r) {
    if (voice < 0 || voice >= (int32_t)X5_SPU_VOICES) return -1;
    uint32_t vl = (uint32_t)x5_clamp(vol_l, 0, 127) * 129u;
    uint32_t vr = (uint32_t)x5_clamp(vol_r, 0, 127) * 129u;
    x5_voices[voice].volume_l = (uint16_t)((vl * vl) / 16383u);
    x5_voices[voice].volume_r = (uint16_t)((vr * vr) / 16383u);
    if (x5_voices[voice].hardware)
        x5_sfx_set_vvol((int)voice, (int)vol_l, (int)vol_r);
    return 0;
}

int32_t x5_spu_get_key_status(uint32_t mask) {
    for (unsigned v = 0; v < 32; ++v) {
        if (mask & (1u << v)) {
            if (v >= X5_SPU_VOICES) return 0;
            return (int32_t)x5_status_of(v);
        }
    }
    return -1;
}

/* ------------------------------------------------------------- SEP ------- */

typedef struct {
    uint32_t time; /* output samples from sequence start */
    uint8_t kind, ch, a, b;
} X5SeqEvent;

#define X5_SEQ_EV_NOTE_OFF 8
#define X5_SEQ_EV_NOTE_ON  9
#define X5_SEQ_EV_CC       11
#define X5_SEQ_EV_PROG     12
#define X5_SEQ_EV_END      15

typedef struct {
    uint8_t loaded, playing, vab_id, pad0;
    uint16_t resolution, tempo;
    uint16_t event_count, next_event;
    uint32_t start_time;
    uint32_t pass_len;
    uint8_t loop_count, pass_count, pad1, pad2;
    uint8_t program[16];
    uint8_t cvol[16];
    int16_t vol_l, vol_r;
    uint8_t slot_used[24], slot_ch[24], slot_note[24], slot_voice[24];
    X5SeqEvent events[X5_SEQ_MAX_EVENTS];
} X5SepSeq;

struct X5SepAccessFwd {
    uint8_t open, vab_id, count;
    X5SepSeq seq[X5_SEP_SEQS];
};

static X5SepAccess *x5_sep;

typedef char x5_sep_size_check[
    (sizeof(X5SepAccess) * X5_SEP_ACCESSES <= X5_SEP_MEM_SIZE) ? 1 : -1];

static void x5_sep_release_note(X5SepSeq *q, int ch, int note) {
    for (int i = 0; i < 24; ++i) {
        if (q->slot_used[i] && q->slot_ch[i] == ch && q->slot_note[i] == note) {
            x5_spu_key_off_v((int32_t)q->slot_voice[i]);
            q->slot_used[i] = 0;
        }
    }
}

static void x5_sep_release_all(X5SepSeq *q) {
    for (int i = 0; i < 24; ++i) {
        if (q->slot_used[i]) {
            x5_spu_key_off_v((int32_t)q->slot_voice[i]);
            q->slot_used[i] = 0;
        }
    }
}

static int32_t x5_sep_open_seq(X5SepAccess *acc, int index, const uint8_t *base,
                               uint32_t maxlen, int first, uint32_t *out_len) {
    uint32_t pos = 0;
    if (first) {
        if (maxlen < 8) return -1;
        if (!(base[0] == 0x70 || base[0] == 0x53) || base[5] != 0) return -1;
        pos = 8;
    } else {
        pos = 2;
    }
    if (pos + 11u > maxlen) return -1;
    uint32_t res = ((uint32_t)base[pos] << 8) | base[pos + 1];
    uint32_t tempo = ((uint32_t)base[pos + 2] << 16) |
                     ((uint32_t)base[pos + 3] << 8) | base[pos + 4];
    pos += 5;
    /* rhythm_n/rhythm_d */
    pos += 2;
    uint32_t size = x5_be32(base + pos);
    pos += 4;
    if (!res || !tempo || size > maxlen - pos) return -1;
    const uint8_t *data = base + pos;
    pos += size;
    *out_len = pos;

    X5SepSeq *q = &acc->seq[index];
    memset(q, 0, sizeof(*q));
    q->loaded = 1;
    q->vab_id = acc->vab_id;
    q->resolution = (uint16_t)res;
    q->tempo = (uint16_t)(tempo > 0xFFFFu ? 0xFFFFu : tempo);
    for (int c = 0; c < 16; ++c) {
        q->program[c] = (uint8_t)c;
        q->cvol[c] = 127;
    }
    q->vol_l = 127;
    q->vol_r = 127;

    uint64_t factor = ((uint64_t)tempo * 18900ULL << 16) /
                      ((uint64_t)res * 1000000ULL);
    uint64_t time_q16 = 0;
    uint32_t p = 0, running = 0, count = 0;
    uint32_t end_time = 0;
    int saw_end = 0;
    while (p < size) {
        uint32_t delta = 0;
        int ok = 0;
        for (int i = 0; i < 4; ++i) {
            if (p >= size) break;
            uint8_t n = data[p++];
            delta = (delta << 7) | (uint32_t)(n & 0x7F);
            if (!(n & 0x80)) {
                ok = 1;
                break;
            }
        }
        if (!ok) break;
        time_q16 += (uint64_t)delta * factor;
        uint32_t now = (uint32_t)((time_q16 + 32768ULL) >> 16);
        if (p >= size) {
            end_time = now;
            break;
        }
        uint8_t status = data[p++];
        if (status < 0x80) {
            if (!running) break;
            p--;
            status = (uint8_t)running;
        } else {
            running = status;
        }
        if (status == 0xFF) {
            if (p >= size) break;
            uint8_t kind = data[p++];
            uint32_t len = 0;
            ok = 0;
            for (int i = 0; i < 4; ++i) {
                if (p >= size) break;
                uint8_t n = data[p++];
                len = (len << 7) | (uint32_t)(n & 0x7F);
                if (!(n & 0x80)) {
                    ok = 1;
                    break;
                }
            }
            if (!ok || len > size - p) break;
            if (kind == 0x2F) {
                if (count < X5_SEQ_MAX_EVENTS) {
                    X5SeqEvent *ev = &q->events[count++];
                    ev->time = now;
                    ev->kind = X5_SEQ_EV_END;
                    ev->ch = ev->a = ev->b = 0;
                }
                end_time = now;
                saw_end = 1;
                break;
            }
            if (kind == 0x51 && len == 3) {
                tempo = ((uint32_t)data[p] << 16) |
                        ((uint32_t)data[p + 1] << 8) | data[p + 2];
                if (tempo)
                    factor = ((uint64_t)tempo * 18900ULL << 16) /
                             ((uint64_t)res * 1000000ULL);
            }
            p += len;
            continue;
        }
        int kind = status >> 4;
        int ch = status & 15;
        if (kind < 8 || kind > 14 || p >= size) break;
        uint8_t a = data[p++];
        uint8_t b = 0;
        if (kind != 12 && kind != 13) {
            if (p >= size) break;
            b = data[p++];
        }
        if (count < X5_SEQ_MAX_EVENTS) {
            X5SeqEvent *ev = &q->events[count++];
            ev->time = now;
            ev->kind = (uint8_t)kind;
            ev->ch = (uint8_t)ch;
            ev->a = a;
            ev->b = b;
        }
        end_time = now;
    }
    if (!saw_end && count < X5_SEQ_MAX_EVENTS) {
        X5SeqEvent *ev = &q->events[count++];
        ev->time = end_time + 1u;
        ev->kind = X5_SEQ_EV_END;
        ev->ch = ev->a = ev->b = 0;
        end_time += 1u;
    }
    if (!end_time) end_time = 1;
    q->pass_len = end_time;
    q->event_count = (uint16_t)count;
    q->next_event = 0;
    q->playing = 0;
    return 0;
}

int32_t x5_spu_sep_open(uint32_t addr, int32_t vabid, int32_t seq_cnt) {
    if (!x5_sep || !addr || vabid < 0 || vabid >= (int32_t)X5_VAB_SLOTS)
        return -1;
    if (seq_cnt <= 0 || seq_cnt > (int32_t)X5_SEP_SEQS) return -1;
    int access = -1;
    for (int i = 0; i < (int)X5_SEP_ACCESSES; ++i)
        if (!x5_sep[i].open) {
            access = i;
            break;
        }
    if (access < 0) return -1;
    X5SepAccess *acc = &x5_sep[access];
    memset(acc, 0, sizeof(*acc));
    acc->vab_id = (uint8_t)vabid;
    const uint8_t *cur = (const uint8_t *)(uintptr_t)addr;
    uint32_t remaining = 0x10000u;
    for (int i = 0; i < seq_cnt; ++i) {
        uint32_t used = 0;
        if (x5_sep_open_seq(acc, i, cur, remaining, i == 0, &used) != 0) {
            memset(acc, 0, sizeof(*acc));
            return -1;
        }
        cur += used;
        if (used > remaining) remaining = 0;
        else remaining -= used;
    }
    acc->open = 1;
    acc->count = (uint8_t)seq_cnt;
    return access;
}

void x5_spu_sep_close(int32_t access) {
    if (!x5_sep || access < 0 || access >= (int32_t)X5_SEP_ACCESSES) return;
    X5SepAccess *acc = &x5_sep[access];
    if (acc->open) {
        for (int i = 0; i < (int)X5_SEP_SEQS; ++i) {
            if (acc->seq[i].loaded) x5_sep_release_all(&acc->seq[i]);
        }
    }
    memset(acc, 0, sizeof(*acc));
}

void x5_spu_sep_play(int32_t access, int32_t seq, int32_t mode, int32_t count) {
    if (!x5_sep || access < 0 || access >= (int32_t)X5_SEP_ACCESSES) return;
    X5SepAccess *acc = &x5_sep[access];
    if (!acc->open || seq < 0 || seq >= (int32_t)acc->count) return;
    X5SepSeq *q = &acc->seq[seq];
    if (!q->loaded) return;
    x5_sep_release_all(q);
    q->next_event = 0;
    q->pass_count = 0;
    /* PSY-Q count: 0 = loop forever, 1 = play once, N = play N times. */
    q->loop_count = (uint8_t)x5_clamp(count, 0, 255);
    q->playing = mode ? 1 : 0;
    q->start_time = x5_audio_clock_now();
    x5_stats.sep_plays++;
    for (int c = 0; c < 16; ++c) {
        q->program[c] = (uint8_t)c;
        q->cvol[c] = 127;
    }
}

void x5_spu_sep_stop(int32_t access, int32_t seq) {
    if (!x5_sep || access < 0 || access >= (int32_t)X5_SEP_ACCESSES) return;
    X5SepAccess *acc = &x5_sep[access];
    if (!acc->open || seq < 0 || seq >= (int32_t)acc->count) return;
    X5SepSeq *q = &acc->seq[seq];
    if (!q->loaded) return;
    x5_sep_release_all(q);
    q->playing = 0;
}

void x5_spu_sep_set_vol(int32_t access, int32_t seq, int32_t vol_l,
                        int32_t vol_r) {
    if (!x5_sep || access < 0 || access >= (int32_t)X5_SEP_ACCESSES) return;
    X5SepAccess *acc = &x5_sep[access];
    if (!acc->open || seq < 0 || seq >= (int32_t)acc->count) return;
    X5SepSeq *q = &acc->seq[seq];
    q->vol_l = (int16_t)x5_clamp(vol_l, 0, 127);
    q->vol_r = (int16_t)x5_clamp(vol_r, 0, 127);
}

int32_t x5_spu_sep_is_eos(int32_t access, int32_t seq) {
    if (!x5_sep || access < 0 || access >= (int32_t)X5_SEP_ACCESSES) return 0;
    X5SepAccess *acc = &x5_sep[access];
    if (!acc->open || seq < 0 || seq >= (int32_t)acc->count) return 0;
    X5SepSeq *q = &acc->seq[seq];
    if (!q->loaded) return 0;
    return q->playing ? 1 : 0;
}

static void x5_sep_note_on(X5SepSeq *q, int ch, int note, int vel) {
    int vabid = (int)q->vab_id;
    if (vabid < 0 || vabid >= (int)X5_VAB_SLOTS) return;
    X5Vab *v = &x5_vabs[vabid];
    if (v->used != 1) return;
    int prog = (int)q->program[ch & 15];
    int dense = x5_vab_dense_prog(v, prog);
    if (dense < 0) return;
    int vel_cc = vel * (int)q->cvol[ch & 15] / 127;
    int vl = vel_cc * (int)q->vol_l / 127;
    int vr = vel_cc * (int)q->vol_r / 127;
    for (int tone = 0; tone < 16; ++tone) {
        const uint8_t *tp = x5_vab_tone_ptr(v, dense, tone);
        if (!tp) continue;
        if (x5_le16(tp + 22) == 0) continue;
        int mn = tp[6], mx = tp[7];
        if (note < mn || note > mx) continue;
        int voice = -1;
        for (int cand = (int)X5_SPU_VOICES - 1; cand >= 0; --cand) {
            if (!x5_voice_is_active((unsigned)cand)) {
                voice = cand;
                break;
            }
        }
        if (voice < 0) return;
        int slot = -1;
        for (int s = 0; s < 24; ++s)
            if (!q->slot_used[s]) {
                slot = s;
                break;
            }
        if (slot < 0) return;
        if (x5_play_tone_voice(voice, vabid, prog, tone, note, 0, vl, vr) >= 0) {
            q->slot_used[slot] = 1;
            q->slot_ch[slot] = (uint8_t)ch;
            q->slot_note[slot] = (uint8_t)note;
            q->slot_voice[slot] = (uint8_t)voice;
        }
        return;
    }
}

void x5_spu_sep_advance(uint32_t audio_clock) {
    if (!x5_sep) return;
    for (int a = 0; a < (int)X5_SEP_ACCESSES; ++a) {
        X5SepAccess *acc = &x5_sep[a];
        if (!acc->open) continue;
        for (int s = 0; s < (int)acc->count; ++s) {
            X5SepSeq *q = &acc->seq[s];
            if (!q->loaded || !q->playing) continue;
            if (!q->event_count) {
                q->playing = 0;
                continue;
            }
            while (q->playing) {
                if (q->next_event >= q->event_count) {
                    q->playing = 0;
                    x5_sep_release_all(q);
                    break;
                }
                X5SeqEvent *ev = &q->events[q->next_event];
                uint32_t when = q->start_time + ev->time;
                if ((int32_t)(when - audio_clock) > 0) break;
                q->next_event++;
                if (ev->kind == X5_SEQ_EV_END) {
                    q->pass_count++;
                    if (q->loop_count == 0 || q->pass_count < q->loop_count) {
                        x5_sep_release_all(q);
                        q->next_event = 0;
                        uint32_t len = q->pass_len ? q->pass_len : 1u;
                        if (q->loop_count == 0) {
                            uint32_t elapsed = audio_clock - q->start_time;
                            uint32_t skip = elapsed / len;
                            if (skip < 1u) skip = 1u;
                            q->start_time += skip * len;
                        } else {
                            q->start_time += len;
                        }
                        continue;
                    }
                    q->playing = 0;
                    x5_sep_release_all(q);
                    break;
                } else if (ev->kind == X5_SEQ_EV_PROG) {
                    q->program[ev->ch & 15] = ev->a & 0x7F;
                } else if (ev->kind == X5_SEQ_EV_CC) {
                    if (ev->a == 7) q->cvol[ev->ch & 15] = ev->b & 0x7F;
                } else if (ev->kind == X5_SEQ_EV_NOTE_OFF ||
                           (ev->kind == X5_SEQ_EV_NOTE_ON && ev->b == 0)) {
                    x5_sep_release_note(q, ev->ch & 15, ev->a & 0x7F);
                } else if (ev->kind == X5_SEQ_EV_NOTE_ON && ev->b != 0) {
                    x5_sep_note_on(q, ev->ch & 15, ev->a & 0x7F, ev->b);
                }
            }
        }
    }
}
