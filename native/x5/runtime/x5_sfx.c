/* X5 native SFX transport: pre-baked PCM samples on Calico ARM7 channels 8..15. */
#include "x5_sfx.h"
#include <string.h>

#ifdef X5_AUDIO_HOST_TEST
#define X5_SFX_HOST 1
#else
#include <nds.h>
#include <calico/nds/nitrorom.h>
#include "x5_psx.h"
extern int iprintf(const char *, ...);
/* The ARM7 sound driver reads PCM via DMA; keep the cache in the first 4 MiB
 * shared RAM (runtime BSS at 0x020xxxxx), not in DSi extended RAM above
 * 0x02400000. 512 KiB covers the X5 SFX working set (max sample 56 KiB). */
#define X5_SFX_CACHE_BYTES 0x80000u
static uint8_t x5_sfx_cache_storage[X5_SFX_CACHE_BYTES] __attribute__((aligned(64)));
#endif
#if defined(X5_TRACE_STATE) && !defined(X5_AUDIO_HOST_TEST)
#define SFX_DBG(...) iprintf(__VA_ARGS__)
#else
#define SFX_DBG(...) ((void)0)
#endif

#define X5_SFX_HW 8u
#define X5_SFX_LOGICAL 24u
#define X5_SFX_CACHE_SLOTS 64u
#define X5_SFX_MAX_BANKS 64u

typedef struct {
    uint32_t off;       /* byte offset inside cache arena (32-byte aligned) */
    uint32_t bytes;     /* PCM byte count */
    uint32_t alloc;     /* aligned allocation size */
    uint32_t samples;
    uint32_t loop_start;
    uint32_t age;
    uint32_t pins;      /* active ARM7 voices still reading this buffer */
    uint32_t pend_pins; /* released pins waiting for ARM7 command latency */
    uint32_t pend_tick;
    int16_t bank;       /* -1 unused */
    int16_t vag;
    uint8_t loop;
    uint8_t used;
} CacheEntry;

static const X5SfxBackend *backend;
static const X5SfxManifest *override_manifest;
static uint8_t *cache_base;
static uint32_t cache_size;
static X5SfxResolve file_resolve;
static X5SfxRead file_read;
static int bank_file_id[X5_SFX_MAX_BANKS];
static CacheEntry cache[X5_SFX_CACHE_SLOTS];
static uint32_t age_counter;
static uint32_t cache_loads;
static uint32_t sfx_ticks;
static uint32_t main_l = 0x3FFFu, main_r = 0x3FFFu;
static int logical_hw[X5_SFX_LOGICAL];
static int hw_owner[X5_SFX_HW];
static int hw_cache[X5_SFX_HW];
static uint32_t hw_age[X5_SFX_HW];
static uint16_t hw_reg_l[X5_SFX_HW], hw_reg_r[X5_SFX_HW];
static uint8_t hw_started[X5_SFX_HW];

#if !defined(X5_SFX_HOST)
static int device_resolve(const char *name, uint32_t *size) {
    NitroRom *nr = x5_nitrorom_self();
    if (!nr || !name || !size) return -1;
    int id = nitroromResolvePath(nr, NITROROM_ROOT_DIR, name);
    if (id < 0 || id >= (int)NITROROM_ROOT_DIR) return -1;
    *size = (uint32_t)nitroromGetFileSize(nr, (u16)id);
    return id;
}
static int device_read(int id, uint32_t offset, void *dst, uint32_t len) {
    NitroRom *nr = x5_nitrorom_self();
    if (!nr || id < 0) return 0;
    return nitroromReadFile(nr, (u16)id, offset, dst, len) ? 1 : 0;
}
#endif

const X5SfxManifest *x5_sfx_manifest_get(void) __attribute__((weak));
const X5SfxManifest *x5_sfx_manifest_get(void) { return NULL; }

static const X5SfxManifest *active_manifest(void) {
#ifdef X5_AUDIO_HOST_TEST
    if (override_manifest) return override_manifest;
#endif
    return x5_sfx_manifest_get();
}

#ifdef X5_AUDIO_HOST_TEST
void x5_sfx_host_set_manifest(const X5SfxManifest *manifest) {
    override_manifest = manifest;
    x5_sfx_reset();
}
#endif

int x5_sfx_manifest_ready(void) {
    const X5SfxManifest *m = active_manifest();
    if (!m || !m->bank_count || m->bank_count > X5_SFX_MAX_BANKS) return 0;
    if (!backend || !backend->play) return 0;
    if (!cache_base || !cache_size) return 0;
    if (!file_resolve || !file_read) return 0;
    return 1;
}

int x5_sfx_find_bank(uint32_t header_hash, uint32_t body_hash) {
    const X5SfxManifest *m = active_manifest();
    if (!m || !m->bank_count || m->bank_count > X5_SFX_MAX_BANKS) return -1;
    for (uint32_t i = 0; i < m->bank_count; ++i) {
        if (m->banks[i].header_hash == header_hash &&
            m->banks[i].body_hash == body_hash)
            return (int)i;
    }
    return -1;
}

void x5_sfx_set_backend(const X5SfxBackend *b) {
    backend = b;
}

void x5_sfx_set_cache(void *base, uint32_t bytes) {
    cache_base = (uint8_t *)base;
    cache_size = bytes;
    memset(cache, 0, sizeof cache);
    for (unsigned i = 0; i < X5_SFX_CACHE_SLOTS; ++i) cache[i].bank = -1;
}

void x5_sfx_set_file_reader(X5SfxResolve resolve, X5SfxRead read) {
    file_resolve = resolve;
    file_read = read;
    for (unsigned i = 0; i < X5_SFX_MAX_BANKS; ++i) bank_file_id[i] = -2;
}

void x5_sfx_reset(void) {
    if (backend && backend->stop) {
        for (unsigned h = 0; h < X5_SFX_HW; ++h)
            if (hw_started[h]) backend->stop(h);
    }
    memset(cache, 0, sizeof cache);
    for (unsigned i = 0; i < X5_SFX_CACHE_SLOTS; ++i) cache[i].bank = -1;
    for (unsigned i = 0; i < X5_SFX_HW; ++i) {
        hw_owner[i] = -1;
        hw_cache[i] = -1;
        hw_age[i] = 0;
        hw_reg_l[i] = 0;
        hw_reg_r[i] = 0;
        hw_started[i] = 0;
    }
    for (unsigned i = 0; i < X5_SFX_LOGICAL; ++i) logical_hw[i] = -1;
    for (unsigned i = 0; i < X5_SFX_MAX_BANKS; ++i) bank_file_id[i] = -2;
    age_counter = 0;
    main_l = main_r = 0x3FFFu;
    cache_loads = 0;
#if !defined(X5_SFX_HOST)
    if (!cache_base) {
        cache_base = x5_sfx_cache_storage;
        cache_size = X5_SFX_CACHE_BYTES;
    }
    if (!file_resolve) {
        file_resolve = device_resolve;
        file_read = device_read;
    }
#endif
}

static uint32_t align32(uint32_t v) { return (v + 31u) & ~31u; }

static void release_hw(unsigned h) {
    int owner = hw_owner[h];
    int ci = hw_cache[h];
    /* The ARM7 backend is asynchronous in the X5 runtime (the game thread
     * runs with IRQ masked, so soundSynchronize() cannot be used here).
     * Keep the pin held for two frame ticks -- far longer than the ARM7
     * command-queue latency -- before the slot may be reused. */
    if (ci >= 0 && cache[ci].used && cache[ci].pins) {
        cache[ci].pend_pins++;
        cache[ci].pend_tick = sfx_ticks + 2u;
    }
    if (owner >= 0 && owner < (int)X5_SFX_LOGICAL &&
        logical_hw[owner] == (int)h)
        logical_hw[owner] = -1;
    hw_owner[h] = -1;
    hw_cache[h] = -1;
    hw_started[h] = 0;
}

void x5_sfx_tick(void) {
    sfx_ticks++;
    for (unsigned i = 0; i < X5_SFX_CACHE_SLOTS; ++i) {
        CacheEntry *e = &cache[i];
        if (e->used && e->pend_pins &&
            (int32_t)(sfx_ticks - e->pend_tick) >= 0) {
            uint32_t n = e->pend_pins;
            e->pend_pins = 0;
            e->pins = e->pins >= n ? e->pins - n : 0;
        }
    }
}

static void prune_hw(void) {
    if (!backend || !backend->active) return;
    for (unsigned h = 0; h < X5_SFX_HW; ++h) {
        if (hw_owner[h] < 0) continue;
        if (!backend->active(h)) release_hw(h);
    }
}

static int cache_gap(uint32_t need, uint32_t *out_off) {
    uint32_t cand = 0;
    for (;;) {
        uint32_t end = cand + need;
        if (end < cand || end > cache_size) return 0;
        int overlap = 0;
        uint32_t next = cand;
        for (unsigned i = 0; i < X5_SFX_CACHE_SLOTS; ++i) {
            CacheEntry *e = &cache[i];
            if (!e->used) continue;
            uint32_t s = e->off, ee = e->off + e->alloc;
            if (s < end && ee > cand) {
                overlap = 1;
                if (ee > next) next = ee;
            }
        }
        if (!overlap) {
            *out_off = cand;
            return 1;
        }
        cand = next;
    }
}

static int evict_one(void) {
    int best = -1;
    uint32_t oldest = 0xFFFFFFFFu;
    for (unsigned i = 0; i < X5_SFX_CACHE_SLOTS; ++i) {
        CacheEntry *e = &cache[i];
        if (!e->used || e->pins) continue;
        if (best < 0 || e->age < oldest) {
            best = (int)i;
            oldest = e->age;
        }
    }
    if (best < 0) return 0;
    memset(&cache[best], 0, sizeof cache[best]);
    cache[best].bank = -1;
    return 1;
}

static int cache_lookup(int bank_idx, int vag, X5SfxSample *meta_out) {
    const X5SfxManifest *m = active_manifest();
    if (!m || bank_idx < 0 || (uint32_t)bank_idx >= m->bank_count) return -1;
    const X5SfxBank *b = &m->banks[bank_idx];
    if (vag < 1 || vag > (int)b->sample_count) return -1;
    uint32_t si = (uint32_t)b->first_sample + (uint32_t)(vag - 1);
    if (si >= m->sample_count) return -1;
    const X5SfxSample *s = &m->samples[si];
    if (meta_out) *meta_out = *s;
    if (!s->samples) return -2;
    for (unsigned i = 0; i < X5_SFX_CACHE_SLOTS; ++i) {
        CacheEntry *e = &cache[i];
        if (e->used && e->bank == bank_idx && e->vag == vag) {
            e->age = ++age_counter;
            return (int)i;
        }
    }
    uint32_t bytes = s->samples * 2u;
    if (bytes > cache_size) return -1;
    int slot = -1;
    for (unsigned i = 0; i < X5_SFX_CACHE_SLOTS; ++i)
        if (!cache[i].used) { slot = (int)i; break; }
    if (slot < 0) {
        prune_hw();
        if (!evict_one()) return -1;
        for (unsigned i = 0; i < X5_SFX_CACHE_SLOTS; ++i)
            if (!cache[i].used) { slot = (int)i; break; }
        if (slot < 0) return -1;
    }
    uint32_t need = align32(bytes);
    uint32_t off = 0;
    while (!cache_gap(need, &off)) {
        prune_hw();
        if (!evict_one()) return -1;
    }
    int id = bank_file_id[bank_idx];
    if (id == -2) {
        uint32_t size = 0;
        id = file_resolve(b->path, &size);
        bank_file_id[bank_idx] = id;
    }
    if (id < 0) return -1;
    if (!file_read(id, s->offset, cache_base + off, bytes)) return -1;
    CacheEntry *e = &cache[slot];
    e->used = 1;
    e->bank = (int16_t)bank_idx;
    e->vag = (int16_t)vag;
    e->off = off;
    e->bytes = bytes;
    e->alloc = need;
    e->samples = s->samples;
    e->loop_start = s->loop_start;
    e->loop = (uint8_t)(s->flags & 1u);
    e->age = ++age_counter;
    e->pins = 0;
    e->pend_pins = 0;
    e->pend_tick = 0;
    if (backend && backend->prepare)
        backend->prepare((const int16_t *)(cache_base + off), bytes);
    ++cache_loads;
    return slot;
}

static uint16_t reg_from_vol(int v) {
    if (v < 0) v = 0;
    if (v > 127) v = 127;
    uint32_t x = (uint32_t)v * 129u;
    return (uint16_t)((x * x) / 16383u);
}

static void make_gain_pan(uint16_t reg_l, uint16_t reg_r,
                          unsigned *pan_out, unsigned *gain_out) {
    uint32_t l = (uint32_t)reg_l * main_l / 16383u;
    uint32_t r = (uint32_t)reg_r * main_r / 16383u;
    uint32_t amp = l > r ? l : r;
    uint32_t g = (amp * 128u + 8191u) / 16383u;
    unsigned pan;
    if (g > 128u) g = 128u;
    if (l == r) pan = 64u;
    else if (r < l) pan = l ? (unsigned)((r * 64u) / l) : 0u;
    else pan = r ? (unsigned)(127u - (l * 64u) / r) : 127u;
    *pan_out = pan;
    *gain_out = (unsigned)g;
}

static unsigned pitch_to_hz(uint16_t pitch) {
    uint32_t hz = (18900u * (uint32_t)pitch + 2048u) >> 12;
    if (hz < 600u) hz = 600u;
    if (hz > 131072u) hz = 131072u;
    return (unsigned)hz;
}

int x5_sfx_try_play(int voice, int vabid, uint32_t header_hash,
                    uint32_t body_hash, int vag, uint16_t pitch,
                    uint16_t reg_l, uint16_t reg_r) {
    (void)vabid;
    if (voice < 0 || voice >= (int)X5_SFX_LOGICAL) return 0;
    if (!x5_sfx_manifest_ready()) return 0;
    int bank_idx = x5_sfx_find_bank(header_hash, body_hash);
    if (bank_idx < 0) return -1;
    X5SfxSample meta;
    SFX_DBG("\x1b[19;0HSFX A  ");
    int ci = cache_lookup(bank_idx, vag, &meta);
    SFX_DBG("\x1b[19;0HSFX B  ");
    if (ci == -2) return 1; /* empty sample: silent no-op */
    if (ci < 0) return -1;
    prune_hw();
    int hw = logical_hw[voice];
    if (hw >= 0) {
        if (hw_started[hw] && backend->stop) backend->stop((unsigned)hw);
        release_hw((unsigned)hw);
    }
    hw = -1;
    for (unsigned h = 0; h < X5_SFX_HW; ++h) {
        if (hw_owner[h] < 0) { hw = (int)h; break; }
    }
    if (hw < 0) {
        uint32_t oldest = 0xFFFFFFFFu;
        for (unsigned h = 0; h < X5_SFX_HW; ++h) {
            if (hw_owner[h] >= 0 && hw_age[h] < oldest) {
                oldest = hw_age[h];
                hw = (int)h;
            }
        }
        if (hw < 0) return -1;
        if (hw_started[hw] && backend->stop) backend->stop((unsigned)hw);
        release_hw((unsigned)hw);
    }
    CacheEntry *e = &cache[ci];
    e->pins++;
    hw_owner[hw] = voice;
    hw_cache[hw] = ci;
    hw_reg_l[hw] = reg_l;
    hw_reg_r[hw] = reg_r;
    hw_age[hw] = ++age_counter;
    logical_hw[voice] = hw;
    unsigned pan, gain;
    make_gain_pan(reg_l, reg_r, &pan, &gain);
    unsigned hz = pitch_to_hz(pitch);
    SFX_DBG("\x1b[19;0HSFX C  ");
    SFX_DBG("\x1b[22;0HCn=%u L=%d lp=%u  ",
            (unsigned)e->samples, (int)e->loop, (unsigned)e->loop_start);
    if (backend->play((unsigned)hw, (const int16_t *)(cache_base + e->off),
                      e->samples, e->loop, e->loop_start, pan, gain, hz)) {
        release_hw((unsigned)hw);
        return -1;
    }
    hw_started[hw] = 1;
    SFX_DBG("\x1b[19;0HSFX D ok hw=%d  ", hw);
    return 1;
}

int x5_sfx_active(int voice) {
    if (voice < 0 || voice >= (int)X5_SFX_LOGICAL) return 0;
    int hw = logical_hw[voice];
    if (hw < 0) return 0;
    if (backend && backend->active && backend->active((unsigned)hw)) return 1;
    release_hw((unsigned)hw);
    return 0;
}

void x5_sfx_stop(int voice) {
    if (voice < 0 || voice >= (int)X5_SFX_LOGICAL) return;
    int hw = logical_hw[voice];
    if (hw < 0) return;
    if (hw_started[hw] && backend && backend->stop)
        backend->stop((unsigned)hw);
    release_hw((unsigned)hw);
}

void x5_sfx_stop_all(void) {
    for (unsigned h = 0; h < X5_SFX_HW; ++h) {
        if (hw_owner[h] < 0) continue;
        if (hw_started[h] && backend && backend->stop)
            backend->stop(h);
        release_hw(h);
    }
}

void x5_sfx_set_vvol(int voice, int vol_l, int vol_r) {
    if (voice < 0 || voice >= (int)X5_SFX_LOGICAL) return;
    int hw = logical_hw[voice];
    if (hw < 0) return;
    hw_reg_l[hw] = reg_from_vol(vol_l);
    hw_reg_r[hw] = reg_from_vol(vol_r);
    if (hw_started[hw] && backend && backend->set_volume) {
        unsigned pan, gain;
        make_gain_pan(hw_reg_l[hw], hw_reg_r[hw], &pan, &gain);
        backend->set_volume((unsigned)hw, pan, gain);
    }
}

void x5_sfx_set_main_vol(int vol_l, int vol_r) {
    if (vol_l < 0) vol_l = 0;
    if (vol_l > 127) vol_l = 127;
    if (vol_r < 0) vol_r = 0;
    if (vol_r > 127) vol_r = 127;
    main_l = (uint32_t)vol_l * 129u;
    main_r = (uint32_t)vol_r * 129u;
    if (!backend || !backend->set_volume) return;
    prune_hw();
    for (unsigned h = 0; h < X5_SFX_HW; ++h) {
        if (hw_owner[h] < 0 || !hw_started[h]) continue;
        unsigned pan, gain;
        make_gain_pan(hw_reg_l[h], hw_reg_r[h], &pan, &gain);
        backend->set_volume(h, pan, gain);
    }
}

uint32_t x5_sfx_active_count(void) {
    prune_hw();
    uint32_t n = 0;
    for (unsigned h = 0; h < X5_SFX_HW; ++h)
        if (hw_owner[h] >= 0) ++n;
    return n;
}

uint32_t x5_sfx_cache_loads(void) { return cache_loads; }
