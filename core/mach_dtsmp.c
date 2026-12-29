/* BOB-OS V08 — M0: DT-SMP (Digitakt 4-bit IMA ADPCM + 256-sample int16_t SCW Sampler).
 *
 * Silicon Laws enforced:
 *  - Core 0 prefetches <= 48 B of ADPCM nibbles into VJob.adpcm[] (or caches the 256-sample SCW in
 *    SRAM scw_cache[]) BEFORE c2_run(). Core 2 performs ZERO XIP Flash reads.
 *  - IMA step/index tables live in SRAM (adpcm_steps_ram / adpcm_index_ram), never XIP .rodata.
 *  - dtsmp_render() is H1_RAM_DSP (.c1_text), uses strictly H1_INL mathx.h/dsp.h, zero bare <math.h>,
 *    and OVERWRITES out[i] = sig (never +=).
 *  - srr_phase is primed to 1.0f on trigger (zero 12-sample stale transient click).
 *  - SCW loops wrap via pos_q16 -= (256u << 16) preserving exact fractional pitch. */
#include "internal.h"
#include "dsp.h"

/* SRAM copies of IMA DVI ADPCM tables (186 B total) so Core 2 never touches XIP .rodata */
#if ADPCM_COUNT > 0
static int16_t adpcm_steps_ram[89];
static int8_t  adpcm_index_ram[8];
#endif
static uint8_t adpcm_ram_ready;

/* Content-addressed 8-slot SRAM SCW cache (4,096 B in .pool): poly voices sharing an SCW share 1 slot */
#define SCW_CACHE_SLOTS 8u
static int16_t scw_cache[SCW_CACHE_SLOTS][SCW_LEN] H1_POOL;
static uint8_t scw_cache_id[SCW_CACHE_SLOTS];
static uint8_t scw_cache_used;
static uint8_t scw_cache_rr;

#if ADPCM_COUNT > 0
static const int16_t IMA_STEPS_INIT[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
    11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767
};
static const int8_t IMA_INDEX_INIT[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
#endif

SMALL void dtsmp_dsp_init(void)
{
    uint32_t i;
#if ADPCM_COUNT > 0
    for (i = 0; i < 89u; i++)
        adpcm_steps_ram[i] = IMA_STEPS_INIT[i];
    for (i = 0; i < 8u; i++)
        adpcm_index_ram[i] = IMA_INDEX_INIT[i];
#endif
    for (i = 0; i < SCW_CACHE_SLOTS; i++)
        scw_cache_id[i] = 0xFFu;
    scw_cache_used = 0u;
    scw_cache_rr = 0u;
    adpcm_ram_ready = 1u;
}

void dtsmp_begin_block(void)
{
    scw_cache_used = 0u;
}

SMALL const char *dtsmp_sample_name(int sample_id)
{
    if (sample_id < 0 || sample_id >= (int)SMP_COUNT)
        return "-";
    if (sample_id < (int)ADPCM_COUNT)
        return adpcm_rom_tab[sample_id].name;
    return scw_rom_tab[sample_id - (int)ADPCM_COUNT].name;
}

SMALL uint8_t dtsmp_sample_cat(int sample_id)
{
    if (sample_id < 0 || sample_id >= (int)SMP_COUNT)
        return SMP_CAT_SCW;
    if (sample_id < (int)ADPCM_COUNT)
        return adpcm_rom_tab[sample_id].cat;
    return SMP_CAT_SCW;
}

SMALL const uint8_t *dtsmp_sample_wave(int sample_id)
{
#if ADPCM_COUNT > 0
    if (sample_id >= 0 && sample_id < (int)ADPCM_COUNT)
        return adpcm_rom_tab[sample_id].wave;
#else
    (void)sample_id;
#endif
    return adpcm_rom_tab[0].wave;
}

SMALL int dtsmp_sample_is_scw(int sample_id)
{
    return sample_id >= (int)ADPCM_COUNT && sample_id < (int)SMP_COUNT;
}

/* Hardening #1 (ENG_IS_DRUM per sample): hits & breaks = drum; stabs & SCWs = melodic */
SMALL int dtsmp_sample_is_drum(int sample_id)
{
    uint8_t cat;
    if (sample_id < 0 || sample_id >= (int)ADPCM_COUNT)
        return 0;
    cat = adpcm_rom_tab[sample_id].cat;
    return cat != SMP_CAT_STAB && cat != SMP_CAT_SCW;
}

SMALL float dtsmp_voice_progress(const Voice *v)
{
    if (!v || !v->stage)
        return 0.0f;
    if (v->flags & VF_IS_SCW)
        return (f32)(v->q[0] >> 16) * (1.0f / (f32)SCW_LEN);
    if (v->sample < ADPCM_COUNT) {
        uint32_t len = adpcm_rom_tab[v->sample].len;
        if (len > 0u)
            return clampf((f32)v->q[0] / (f32)len, 0.0f, 1.0f);
    }
    return 0.0f;
}

#if ADPCM_COUNT > 0
/* Inline IMA DVI 4-bit nibble step (runs on Core 0 for seek AND on Core 2 from SRAM tables) */
H1_INL f32 ima_step_sram(uint8_t nib, int32_t *pred, int32_t *idx)
{
    int32_t step = adpcm_steps_ram[*idx];
    int32_t q = step >> 3;
    int32_t p = *pred;
    int32_t ix = *idx;
    if (nib & 4u) q += step;
    if (nib & 2u) q += step >> 1;
    if (nib & 1u) q += step >> 2;
    p = (nib & 8u) ? (p - q) : (p + q);
    if (p > 32767) p = 32767;
    else if (p < -32768) p = -32768;
    ix += adpcm_index_ram[nib & 7u];
    if (ix < 0) ix = 0;
    else if (ix > 88) ix = 88;
    *pred = p;
    *idx = ix;
    return (f32)p * (1.0f / 32768.0f);
}

/* Core-0 helper: fetch one nibble at sample index `pos` from XIP ROM */
static inline uint8_t rom_nibble(const AdpcmEntry *e, uint32_t pos)
{
    uint8_t b = adpcm_rom_data[e->off + (pos >> 1)];
    return (pos & 1u) ? (uint8_t)((b >> 4) & 0x0Fu) : (uint8_t)(b & 0x0Fu);
}
#endif

/* Core-0 helper: compute tuning offset with exact 0-semitone center detent at K1 = 0.50 */
H1_INL f32 dtsmp_tune_st(f32 k0)
{
    f32 d = k0 - 0.5f;
    if (absf(d) < 0.006f)
        return 0.0f;
    return d * 48.0f;                            /* -24 .. +24 semitones */
}

static void dtsmp_block(const Blk *b)
{
    (void)b;
}

/* Per-SCW BS.1770 K-weighted trim in 0.5 dB steps (unpacked on Core 0 in dtsmp_note, zero Core-2 Flash reads) */
static const int8_t SCW_TRIM[SCW_COUNT] = {
      0,   3,   0,  -7,   0,   6,  -1,  -5,  -1,   0,   1,  -3,  -7,  -8,   2,   0,
      7,   6,   6,   0,  -2,  -2,  -7,   0,   2,  -1,   0,   0,   1,  -3,   0,   0,
};

/* Runs strictly on Core 0 inside voice_on_part(): seeks ADPCM via checkpoints & primes srr_phase = 1.0f */
static SMALL void dtsmp_note(Voice *v, const Blk *b)
{
    int sid = (b->algo >= 0 && b->algo < (int)SMP_COUNT) ? b->algo : 0;
    if (!adpcm_ram_ready)
        dtsmp_dsp_init();
    v->sample = (uint8_t)sid;
    v->flags &= (uint8_t)~(VF_IS_SCW | VF_LOOP);
    v->s[2] = 1.0f;                              /* CRITICAL: prime srr_phase = 1.0f so sample 0 grabs fresh transient */
    v->s[3] = 0.0f;
    v->s[4] = 1.0f;                              /* LEN decay gate gain */
    v->s[14] = 1.0f;                             /* ADPCM default unity; SCWs unpack SCW_TRIM below */

    if (sid >= (int)ADPCM_COUNT) {
        /* 256-sample bandlimited int16_t Single-Cycle Waveform synth (TUNE | DETUNE | SUB | BIT!) */
        v->s[14] = exp2fx((f32)SCW_TRIM[sid - (int)ADPCM_COUNT] * (0.5f / 6.0205999f));
        v->flags |= (VF_IS_SCW | VF_LOOP);
        v->flags &= (uint8_t)~VF_DRUM_BUS;       /* SCWs behave melodically unless overridden */
        v->q[0] = 0u;                            /* Osc 1 Q16 phase */
        v->q[1] = (SCW_LEN >> 2) << 16;          /* Osc 2 detuned unison phase (90 deg offset -> zero cancel click) */
        v->q[2] = SCW_LEN;
        v->q[3] = 0u;
        v->ph[0] = 0.0f;                         /* -1 octave pure sine sub-oscillator phase (0..1 turns) */
        v->s[0] = v->s[1] = 0.0f;
        v->u[0] = v->u[1] = v->u[2] = 0u;
        return;
    }

#if ADPCM_COUNT > 0
    /* 4-bit IMA ADPCM sample */
    {
        const AdpcmEntry *e = &adpcm_rom_tab[sid];
        uint32_t len = e->len;
        /* Linear 0..100 -> 0..95% (zero dead zone past 95%!) */
        uint32_t start = (b->k[1] < 0.005f) ? 0u : (uint32_t)(clampf(b->k[1], 0.0f, 1.0f) * 0.95f * (f32)len);
        uint32_t end_i = len;
        int32_t pred = 0, idx = (int32_t)e->idx0;
        int32_t start_pred = 0, start_idx = (int32_t)e->idx0;
        uint32_t pos = 0u;
        f32 s0 = 0.0f, s1 = 0.0f, s2 = 0.0f;
        if (start + 4u > len)
            start = len > 4u ? len - 4u : 0u;
        /* LEN 0..98 = 5%..99%, 99 = FULL (100% one-shot), 100 = LOOP */
        if (b->k[2] >= 0.995f) {
            v->flags |= VF_LOOP;
            end_i = len;
        } else if (b->k[2] < 0.985f) {
            f32 frac = 0.05f + 0.95f * clampf(b->k[2] * (1.0f / 0.99f), 0.0f, 1.0f);
            uint32_t rem = len - start;
            uint32_t span = (uint32_t)((f32)rem * frac);
            if (span < 32u) span = 32u;
            end_i = start + span;
            if (end_i > len) end_i = len;
        }
        if (start > 0u) {
            /* Fast checkpoint seek on Core 0 (decodes at most len/8 nibbles once on note-on) */
            uint32_t best_c = (start * SMP_SEEK_PTS) / len;
            if (best_c >= SMP_SEEK_PTS) best_c = SMP_SEEK_PTS - 1u;
            pos = (best_c * len) / SMP_SEEK_PTS;
            pred = e->ck_pred[best_c];
            idx = e->ck_idx[best_c];
            while (pos < start) {
                (void)ima_step_sram(rom_nibble(e, pos), &pred, &idx);
                pos++;
            }
            start_pred = pred;
            start_idx = idx;
        }
        if (pos < end_i) {
            s0 = ima_step_sram(rom_nibble(e, pos), &pred, &idx);
            pos++;
        }
        if (pos < end_i) {
            s1 = ima_step_sram(rom_nibble(e, pos), &pred, &idx);
            pos++;
        }
        if (pos < end_i) {
            s2 = ima_step_sram(rom_nibble(e, pos), &pred, &idx);
            pos++;
        }
        v->q[0] = pos;                           /* next ROM sample index to decode */
        v->q[1] = 0u;                            /* frac_q16 */
        v->q[2] = end_i;
        v->q[3] = start > 0u ? start : (e->loop_pt < end_i ? e->loop_pt : 0u);
        v->u[0] = (uint32_t)pred;
        v->u[1] = (uint32_t)idx;
        v->u[2] = len;
        v->s[0] = s0;                            /* Hermite y1 */
        v->s[1] = s1;                            /* Hermite y2 */
        v->s[10] = s0;                           /* Hermite y0 (primed to y1 for zero startup transient) */
        v->s[11] = s2;                           /* Hermite y3 (lookahead) */
        v->s[12] = 0.0f;                         /* SP-1200 crush reconstruction LP state */
        v->s[13] = 0.0f;                         /* loop declick offset */
        v->s[3] = s0;                            /* srr_hold primed to sample 0 */
        v->s[5] = (f32)start_pred;               /* IMA pred at START (for clickless [START..END] looping) */
        v->s[6] = (f32)start_idx;                /* IMA idx at START */
        v->s[7] = start > 0u ? 0.0f : 1.0f;      /* 2-ms anti-click fade-in when starting mid-sample */
        v->s[8] = start > 0u ? 1.0f : 0.0f;      /* flag: loop wraps to user START instead of ROM loop_pt */
        v->s[9] = (f32)start;                    /* remember trigger START for live LEN updates while held */
    }
#endif
}

/* Core-0 per-CTRL-block prefetch (runs BEFORE c2_run()): populates VJob SRAM buffers so Core 2
 * never touches XIP Flash! */
SMALL void dtsmp_prefetch(Voice *v, const Blk *b, VJob *j, int slot)
{
    int sid = (v->sample < SMP_COUNT) ? (int)v->sample : 0;
    f32 tune = dtsmp_tune_st(b->k[0]);
    (void)slot;
    if (!adpcm_ram_ready)
        dtsmp_dsp_init();
    j->scw = 0;
#if ADPCM_COUNT > 0
    j->adpcm_avail = 0u;
    j->adpcm_loop_at = 0xFFu;
    j->adpcm_loop_pred = 0;
    j->adpcm_loop_idx = 0u;
#endif

    if (v->flags & VF_IS_SCW) {
        int scw_i = sid >= (int)ADPCM_COUNT ? sid - (int)ADPCM_COUNT : 0;
        uint32_t k, cache_s = SCW_CACHE_SLOTS;
        f32 freq = mtof(v->pitch + tune + b->bend);
        /* 256 samples/cycle * 65536 Q16 = 16777216.0f */
        f32 inc_f = clampf(freq * b->isr * 16777216.0f, 1024.0f, 128.0f * 65536.0f);
        for (k = 0; k < SCW_CACHE_SLOTS; k++) {
            if (scw_cache_id[k] == (uint8_t)scw_i) {
                cache_s = k;
                break;
            }
        }
        if (cache_s == SCW_CACHE_SLOTS) {
            for (k = 0; k < SCW_CACHE_SLOTS; k++) {
                uint32_t cand = (scw_cache_rr + k) & (SCW_CACHE_SLOTS - 1u);
                if (!(scw_cache_used & (uint8_t)(1u << cand))) {
                    cache_s = cand;
                    scw_cache_rr = (uint8_t)((cand + 1u) & (SCW_CACHE_SLOTS - 1u));
                    break;
                }
            }
            if (cache_s < SCW_CACHE_SLOTS) {
                const int16_t *src = scw_rom_pcm[scw_i];
                int16_t *dst = scw_cache[cache_s];
                for (k = 0; k < SCW_LEN; k++)
                    dst[k] = src[k];
                scw_cache_id[cache_s] = (uint8_t)scw_i;
            }
        }
        if (cache_s < SCW_CACHE_SLOTS) {
            scw_cache_used |= (uint8_t)(1u << cache_s);
            j->scw = scw_cache[cache_s];
        } else {
            j->scw = scw_rom_pcm[scw_i];
        }
        j->adpcm_inc = (uint32_t)inc_f;
        return;
    }

#if ADPCM_COUNT > 0
    {
        const AdpcmEntry *e = &adpcm_rom_tab[sid];
        f32 st_off = (v->pitch - 60.0f) + tune + b->bend;
        f32 ratio = exp2fx(clampf(st_off * (1.0f / 12.0f), -4.0f, 2.0f));
        uint32_t inc_q16 = (uint32_t)((f32)e->base_inc_q16 * ratio);
        uint32_t max_nibs = ADPCM_PREFETCH_BYTES * 2u;
        uint32_t need;
        uint32_t pos = v->q[0];
        uint32_t start_i = (uint32_t)v->s[9];
        uint32_t end_i = e->len;
        /* Unsmoothed integer LEN == 100 loop flag (zero 1-pole slew race vs 99 FULL!) */
        int loop_on = j->dtsmp_loop_req != 0u;
        uint32_t loop_pt = v->q[3];
        uint32_t k;

        if (inc_q16 < 256u) inc_q16 = 256u;
        if (inc_q16 > 190000u) inc_q16 = 190000u; /* <= 93 nibbles per CTRL=32 block (fits in 48 B!) */
        need = ((v->q[1] + inc_q16 * (uint32_t)CTRL) >> 16) + 2u;
        if (need > max_nibs) need = max_nibs;

        j->adpcm_inc = inc_q16;
        if (loop_on) {
            v->flags |= VF_LOOP;
            end_i = e->len;
            v->q[2] = end_i;
            if (v->s[8] > 0.5f) {
                j->adpcm_loop_pred = (int16_t)(int32_t)v->s[5];
                j->adpcm_loop_idx = (uint8_t)iclamp((int)v->s[6], 0, 88);
            } else {
                j->adpcm_loop_pred = e->loop_pred;
                j->adpcm_loop_idx = e->loop_idx;
            }
        } else {
            v->flags &= (uint8_t)~VF_LOOP;
            if (start_i >= e->len) start_i = 0u;
            if (!j->dtsmp_full_req && b->k[2] < 0.985f) {
                f32 frac = 0.05f + 0.95f * clampf(b->k[2] * (1.0f / 0.99f), 0.0f, 1.0f);
                uint32_t rem = e->len - start_i;
                uint32_t span = (uint32_t)((f32)rem * frac);
                if (span < 32u) span = 32u;
                end_i = start_i + span;
                if (end_i > e->len) end_i = e->len;
            } else {
                end_i = e->len;
            }
            v->q[2] = end_i;
        }

        for (k = 0; k < need; k++) {
            uint8_t nib;
            if (pos >= end_i) {
                if (loop_on && end_i > loop_pt + 2u) {
                    pos = loop_pt;
                } else {
                    break;
                }
            }
            nib = rom_nibble(e, pos);
            pos++;
            if ((k & 1u) == 0u)
                j->adpcm[k >> 1] = nib;
            else
                j->adpcm[k >> 1] |= (uint8_t)(nib << 4);
        }
        j->adpcm_avail = (uint8_t)k;
    }
#endif
}

/* Core-2-safe .c1_text DSP renderer: strictly SRAM + H1_INL mathx/dsp, overwrites out[i] = sig */
static H1_RAM_DSP void dtsmp_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const VJob *j = &vj_tab[v->idx];
    uint32_t inc = j->adpcm_inc;
    f32 bit_k = b->k[3];
    int use_crush = bit_k > 0.01f;
    f32 srr_inc = 1.0f;
    f32 q_steps = 4096.0f, iq_steps = 1.0f / 4096.0f;
    f32 srr_ph = v->s[2];
    f32 srr_hold = v->s[3];
    f32 srr_lp = v->s[12];
    f32 smp_trim = v->s[14];
    f32 srr_lpk = use_crush ? clampf(0.18f + 0.72f * srr_inc, 0.18f, 0.92f) : 1.0f;
    int i;

    if (use_crush) {
        /* K4 BIT: 12 bits down to 6, and the rate from full down to 10 kHz. Below that a kick's own
         * images fall in the 2..4 kHz band and squeak. */
        f32 bits = 12.0f - bit_k * 6.0f;
        q_steps = exp2fx(bits);
        iq_steps = 1.0f / q_steps;
        srr_inc = exp2fx(-bit_k * 2.14f);        /* 1.0 down to 0.227x the sample rate */
        srr_lpk = clampf(0.22f + 0.68f * srr_inc, 0.22f, 0.92f);
    }

    if (v->flags & VF_IS_SCW) {
        const int16_t *tbl = j->scw;
        uint32_t pos = v->q[0];
        uint32_t pos2 = v->q[1];
        f32 sub_ph = v->ph[0];
        f32 det_k = clampf(b->k[1], 0.0f, 1.0f); /* K2 DETUNE: 2nd unison SCW oscillator (0..+28.5 cents) */
        f32 sub_k = clampf(b->k[2], 0.0f, 1.0f); /* K3 SUB: warm -1 octave sine sub-oscillator */
        int use_det = det_k > 0.01f;
        int use_sub = sub_k > 0.01f;
        uint32_t inc2 = inc + (uint32_t)((f32)inc * (det_k * 0.0165f));
        f32 det_w = clampf(det_k * 1.35f, 0.0f, 0.92f);
        f32 det_norm = 1.0f / (1.0f + det_w * 0.55f);
        f32 sub_inc = (f32)inc * (0.5f / 16777216.0f);
        f32 sub_w = sub_k * 0.48f;
        f32 sub_norm = 1.0f / (1.0f + sub_k * 0.28f);
        if (!tbl) {
            for (i = 0; i < n; i++) out[i] = 0.0f;
            return;
        }
        for (i = 0; i < n; i++) {
            uint32_t i0 = (pos >> 16) & (SCW_LEN - 1u);
            uint32_t im1 = (i0 - 1u) & (SCW_LEN - 1u);
            uint32_t i1 = (i0 + 1u) & (SCW_LEN - 1u);
            uint32_t i2 = (i0 + 2u) & (SCW_LEN - 1u);
            f32 fr = (f32)(pos & 0xFFFFu) * (1.0f / 65536.0f);
            f32 sig = hermite4((f32)tbl[im1] * (1.0f / 32768.0f), (f32)tbl[i0] * (1.0f / 32768.0f),
                               (f32)tbl[i1] * (1.0f / 32768.0f), (f32)tbl[i2] * (1.0f / 32768.0f), fr);
            pos += inc;
            while (pos >= (SCW_LEN << 16))
                pos -= (SCW_LEN << 16);          /* exact fractional wrap */
            if (use_det) {
                uint32_t j0 = (pos2 >> 16) & (SCW_LEN - 1u);
                uint32_t jm1 = (j0 - 1u) & (SCW_LEN - 1u);
                uint32_t j1 = (j0 + 1u) & (SCW_LEN - 1u);
                uint32_t j2 = (j0 + 2u) & (SCW_LEN - 1u);
                f32 fr2 = (f32)(pos2 & 0xFFFFu) * (1.0f / 65536.0f);
                f32 s2 = hermite4((f32)tbl[jm1] * (1.0f / 32768.0f), (f32)tbl[j0] * (1.0f / 32768.0f),
                                  (f32)tbl[j1] * (1.0f / 32768.0f), (f32)tbl[j2] * (1.0f / 32768.0f), fr2);
                sig = (sig + det_w * s2) * det_norm;
                pos2 += inc2;
                while (pos2 >= (SCW_LEN << 16))
                    pos2 -= (SCW_LEN << 16);
            }
            if (use_sub) {
                sub_ph += sub_inc;
                if (sub_ph >= 1.0f) sub_ph -= 1.0f;
                sig = (sig + sub_w * tsin(sub_ph)) * sub_norm;
            }
            if (use_crush) {
                srr_ph += srr_inc;
                if (srr_ph >= 1.0f) {
                    srr_ph -= (f32)ifloor(srr_ph);
                    srr_hold = (f32)ifloor(sig * q_steps + 0.5f) * iq_steps;
                }
                srr_lp += (srr_hold - srr_lp) * srr_lpk;
                sig = srr_lp;
            }
            out[i] = sig * smp_trim;             /* overwrite vt[i], never += */
        }
        v->q[0] = pos;
        v->q[1] = pos2;
        v->ph[0] = sub_ph;
        v->s[2] = srr_ph;
        v->s[3] = srr_hold;
        v->s[12] = absf(srr_lp) < 1.0e-7f ? 0.0f : srr_lp;
        return;
    }

#if ADPCM_COUNT > 0
    /* 4-bit IMA ADPCM decode strictly from SRAM VJob.adpcm[] w/ 4-point Cubic Hermite interpolation */
    {
        uint32_t pos = v->q[0];
        uint32_t frac = v->q[1];
        uint32_t end_i = v->q[2];
        uint32_t loop_pt = v->q[3];
        int32_t pred = (int32_t)v->u[0];
        int32_t idx = (int32_t)v->u[1];
        f32 y0 = v->s[10], y1 = v->s[0], y2 = v->s[1], y3 = v->s[11];
        f32 len_g = v->s[4], fin = v->s[7];
        uint32_t avail = j->adpcm_avail;
        uint32_t rd = 0u;
        int loop_on = (v->flags & VF_LOOP) != 0u;
        f32 step = v->s[13];                     /* what the last loop jump would have clicked by, fading out */

        for (i = 0; i < n; i++) {
            f32 fr = (f32)(frac & 0xFFFFu) * (1.0f / 65536.0f);
            f32 sig = hermite4(y0, y1, y2, y3, fr) * len_g * fin;
            if (fin < 1.0f) {
                fin += 0.032f;
                if (fin > 1.0f) fin = 1.0f;
            }
            frac += inc;
            while (frac >= 65536u) {
                frac -= 65536u;
                y0 = y1;
                y1 = y2;
                y2 = y3;
                if (rd < avail) {
                    uint8_t byte = j->adpcm[rd >> 1];
                    uint8_t nib = (rd & 1u) ? (uint8_t)((byte >> 4) & 0x0Fu) : (uint8_t)(byte & 0x0Fu);
                    int jump = pos >= end_i && loop_on && end_i > loop_pt + 2u;
                    if (jump) {
                        pred = j->adpcm_loop_pred;
                        idx = j->adpcm_loop_idx;
                        pos = loop_pt;
                    }
                    y3 = ima_step_sram(nib, &pred, &idx);
                    if (jump) step = y2 - y3;    /* carry on from the level it was at: no click */
                    y3 += step;
                    step *= 0.985f;
                    rd++;
                    pos++;
                } else {
                    y3 = 0.0f;
                    len_g *= 0.94f;
                    if (len_g < 1e-4f) {
                        len_g = 0.0f;
                        y0 = y1 = y2 = 0.0f;
                    }
                }
            }
            /* Short fade at end of truncated non-looping sample */
            if (!loop_on && pos + 64u >= end_i && end_i > 64u) {
                len_g *= 0.96f;
                if (len_g < 1e-4f) len_g = 0.0f;
            }
            if (use_crush) {
                srr_ph += srr_inc;
                if (srr_ph >= 1.0f) {
                    srr_ph -= (f32)ifloor(srr_ph);
                    srr_hold = (f32)ifloor(sig * q_steps + 0.5f) * iq_steps;
                }
                srr_lp += (srr_hold - srr_lp) * srr_lpk;
                sig = srr_lp;
            }
            out[i] = sig * smp_trim;             /* overwrite vt[i], never += */
        }
        v->q[0] = pos;
        v->q[1] = frac;
        v->u[0] = (uint32_t)pred;
        v->u[1] = (uint32_t)idx;
        v->s[10] = y0;
        v->s[0] = y1;
        v->s[1] = y2;
        v->s[11] = y3;
        v->s[2] = srr_ph;
        v->s[3] = srr_hold;
        v->s[4] = len_g;
        v->s[7] = fin;
        v->s[13] = absf(step) < 1.0e-6f ? 0.0f : step;
        v->s[12] = absf(srr_lp) < 1.0e-7f ? 0.0f : srr_lp;
        if (!loop_on && rd >= avail && len_g == 0.0f && y1 == 0.0f && y2 == 0.0f) {
            v->gate = 0;
            v->stage = 4;
            v->env = 0.0f;
        }
    }
#else
    for (i = 0; i < n; i++) out[i] = 0.0f;
#endif
}

static void dtsmp_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_dt_smp = {
    "SAMPLER",
    {240, 240, 240},
    {"TUNE", "START", "LEN", "BIT"},
    {"BD", "SD", "CP", "CH", "OH", "CYM", "PERC", "SCW"},
    {
        {50, 0, 99, 0},       /* knob0: TUNE=0st, START=0, LEN=99 (FULL one-shot; 100=LOOP), BIT=0% clean */
        0,                    /* algo: sample 0 = 909 PUNCH */
        {0, 96, 22, 0},       /* env: ATK=0, DEC=96(INF), REL=22, DRIVE=0 */
        {0, 40, 50, 0},       /* lfo: SINE, SPEED=40, DEPTH=50(0), DEST=CUTOFF */
        {0, 3, 0, 50},        /* fx */
        {0, 3, 1, 75},        /* arp */
        {0, 0, 0}             /* mix: 100% vol */
    },
    0.26f,
    dtsmp_block,
    dtsmp_note,
    dtsmp_render,
    0,
    dtsmp_draw,
    0
};
