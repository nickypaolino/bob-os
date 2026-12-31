/* SPDX-License-Identifier: GPL-3.0-only */
/* FM-106's voice, cut from firmware/src/fm106_engine.h (PatttF, GPL-3.0-only; commit in THIRD_PARTY_NOTICES.md).
 * Changed for bobOS: the engine's one panel is a struct a voice points at, the LFO buffer is an argument, output is one
 * voice as floats of the same whole numbers, pitch arrives with the bend in it, no hold pedal; and three additions that
 * do nothing at their neutral values: KR-106's oscillator, its per-voice trims, and a cutoff between slider steps.
 * And fm106_render_voice does each stage for the whole block before the next (the FM-1 has 16 registers, and a taken
 * branch costs 8 cycles), with what cannot change in a block decided once: the same sums in the same order, so the same
 * numbers. tests/juno/run.sh compares it with the untouched engine. */
#pragma once
#include <stdint.h>
#include "fm106_tables.h"
#include "fm106_osc.h"
#include "fm106_vcf.h"
#include "fm106_adsr.h"
#include "fm106_chorus.h"
#include "../kr106/kr106_osc.h"
#ifndef FM106_KR_OSC
#define FM106_KR_OSC 1
#endif

typedef struct {
    uint8_t note;               /* MIDI note (0..127), 255 = unassigned */
    uint8_t gate;               /* 1 = held, 0 = released */
    uint8_t vel;                /* velocity (1..127) */
    uint8_t gliding;            /* 1 = exponential legato portamento curr_inc -> base_inc */
    uint8_t seq_vel;            /* 0 = non-seq (pure Juno invariant), 1..127 = seq step vel */
    uint8_t seq_accent;         /* 1 = seq ACCENT step (Roland VCF+VCA emphasis) */
    uint32_t age;               /* note-on age for voice stealing */
    uint32_t base_inc;          /* target pitch phase step */
    uint32_t curr_inc;          /* live slewed pitch phase step during legato slide */
    fm106_dco_t dco;
#if FM106_KR_OSC
    kr106_osc_t kr;             /* bobOS: the second oscillator */
#endif
    fm106_vcf_t vcf;
    fm106_adsr_t adsr;
    float dc_post_osc;
    float dc_post_vcf;
    float vca_slew;             /* Smooth float VCA RC slew filter state (tau = 687 us) */
    int32_t vcf_slew;           /* 14-bit VCF cutoff CV RC slew state (tau = 522 us) */
} fm106_voice_t;

typedef struct {
    uint16_t vcf_cutoff14;      /* cutoff slider << 7 */
    uint8_t vcf_resonance, vcf_env_mod, vcf_env_polarity, vcf_lfo_mod, vcf_kbd_track;
    uint8_t dco_lfo_depth, dco_pwm_depth, dco_pwm_mode;
    uint8_t vca_mode;
    uint8_t osc_kr;             /* 0 = fm-106's oscillator, 1 = KR-106's */
    float trim_vca, trim_width, trim_freq;   /* 1, 1, 0 = none */
    int32_t trim_pw_lo;         /* 0 = none: pulse width at slider 0, off 50%, in 2^-32 turns */
    uint32_t pw_step;           /* FM106_PW_STEP = none: pulse width per slider step */
} fm106_panel_t;

/* Calculate phase step inc for MIDI note and octave range */
static inline __attribute__((always_inline)) uint32_t fm106_calc_inc(uint32_t note, int8_t oct_shift, uint8_t range)
{
    int32_t n = (int32_t)note + (oct_shift * 12);
    if (range == 0) n -= 12;        /* 16' (-1 oct) */
    else if (range == 2) n += 12;   /* 4'  (+1 oct) */

    if (n < 0) n = 0;
    if (n > 127) n = 127;

    uint32_t semi = (uint32_t)n % 12u;
    uint32_t oct = (uint32_t)n / 12u;
    uint32_t inc = FM106_INC_C9[semi];
    if (oct < 10u) {
        inc >>= (10u - oct);
    } else if (oct > 10u) {
        inc <<= (oct - 10u);
    }
    return inc;
}

/* A key, as fm106_note_on has it for POLY I (retrigger: the voice still sounds). base_inc comes from the caller. */
static void fm106_voice_on(fm106_voice_t *v, const fm106_panel_t *e, uint32_t note, int is_retrigger)
{
    v->note = (uint8_t)note;
    v->gate = 1;
    v->gliding = 0;
    v->curr_inc = v->base_inc;
    if (!is_retrigger) {
        fm106_dco_reset(&v->dco);
#if FM106_KR_OSC
        kr106_osc_reset(&v->kr, &v->dco);
#endif
        v->vca_slew = 0.0f;
    }
    if (!v->dco.saw_on && !v->dco.pulse_on && !v->dco.sub_on && v->dco.noise_level == 0 && e->vcf_resonance > 80) {
        if (v->vcf.z[0] == 0.0f && v->vcf.z[1] == 0.0f) v->vcf.z[0] = 50.0f * (1.0f / 32768.0f);
    }
    fm106_adsr_gate_on(&v->adsr);
}

/* A slide, as fm106_note_slide_voice */
static void fm106_voice_slide(fm106_voice_t *v, const fm106_panel_t *e, uint32_t new_note, uint32_t base_inc, uint8_t accent)
{
    if (!v->curr_inc) v->curr_inc = v->base_inc;
    v->note = (uint8_t)new_note;
    v->gate = 1;
    v->base_inc = base_inc;
    v->gliding = (v->curr_inc != v->base_inc) ? 1u : 0u;
    if (v->adsr.stage == FM106_ENV_IDLE || v->adsr.stage == FM106_ENV_RELEASE ||
        accent || (e->vca_mode == 0u && v->adsr.env14 < 1024u)) {
        fm106_adsr_gate_on(&v->adsr);
    }
}

#if defined(__clang__) && !defined(__OPTIMIZE_SIZE__)
#define FM106_UNROLL _Pragma("clang loop unroll_count(4)")
#else
#define FM106_UNROLL
#endif
#define FM106_BLOCK 32u
#define FM106_SEED32_A 0x1CD62D81u      /* 32 steps of the filter's noise seed (x * 196314165 + 907633515) at once */
#define FM106_SEED32_C 0xADFD5DA0u

/* fm106_adsr_process and the VCA's slew: env = the envelope (14 bits), amp = the VCA's gain */
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_env_block(fm106_voice_t *v, int vca_mode, float vca_norm, int16_t *env, float *amp)
{
    fm106_adsr_t *e = &v->adsr;
    uint32_t i = 0, acc = e->tick_accum;
    float slew = v->vca_slew;
    const float gate = v->gate ? 32767.0f : 0.0f;
    const float k_slew = 1064.0f * (1.0f / 32768.0f);
    while (i < FM106_BLOCK) {
        uint32_t k = (65535u - acc) / 351u, end;         /* the samples before the next tick */
        int32_t prev, diff;
        if (k == 0u) {
            e->env_prev = e->env_next;
            fm106_adsr_tick(e);
            e->env_next = e->env14;
            acc -= 65536u;                               /* (under 0 until the loop adds its 351) */
            k = (65535u - acc) / 351u;
        }
        end = i + k < FM106_BLOCK ? i + k : FM106_BLOCK;
        prev = e->env_prev;
        diff = (int32_t)e->env_next - prev;              /* (between two levels of 0..16383, so are the ones between) */
        if (vca_mode == 1) {
            for (; i < end; i++) {
                acc += 351u;
                env[i] = (int16_t)(prev + ((diff * (int32_t)acc) >> 16));
                slew += (gate - slew) * k_slew;
                amp[i] = slew * vca_norm;
            }
        } else if (diff == 0) {
            const uint32_t idx0 = (uint32_t)prev >> 6;
            const uint32_t idx1 = idx0 < 255u ? idx0 + 1u : 255u;
            const float h0 = (float)FM106_VCA_HW[idx0];
            const float hw = h0 + ((float)FM106_VCA_HW[idx1] - h0) * ((float)((uint32_t)prev & 63u) * (1.0f / 64.0f));
            acc += 351u * (end - i);
            FM106_UNROLL
            for (; i < end; i++) {
                env[i] = (int16_t)prev;
                slew += (hw - slew) * k_slew;
                amp[i] = slew * vca_norm;
            }
        } else {
            FM106_UNROLL
            for (; i < end; i++) {
                int32_t x;
                uint32_t idx0, idx1;
                float h0, hw;
                acc += 351u;
                x = prev + ((diff * (int32_t)acc) >> 16);
                env[i] = (int16_t)x;
                idx0 = (uint32_t)x >> 6;
                idx1 = idx0 < 255u ? idx0 + 1u : 255u;
                h0 = (float)FM106_VCA_HW[idx0];
                hw = h0 + ((float)FM106_VCA_HW[idx1] - h0) * ((float)((uint32_t)x & 63u) * (1.0f / 64.0f));
                slew += (hw - slew) * k_slew;
                amp[i] = slew * vca_norm;
            }
        }
    }
    if (!v->gate && e->stage == FM106_ENV_IDLE && slew < 0.02f)
        slew = 0.0f;
    e->tick_accum = acc;
    v->vca_slew = slew;
}

/* fm106_dco_process_fast: the phase and its PolyBLEP, then each wave onto the mix. inc: every sample's step, or 0 and
 * inc0 for all of them */
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_dco_block(fm106_dco_t *d, uint32_t inc0, const uint32_t *inc, const fm106_panel_t *e,
                                                                    const int16_t *lfo, int32_t *out)
{
    uint32_t ph[FM106_BLOCK], i, p = d->ph;
    int32_t blep[FM106_BLOCK];
    uint8_t sub[FM106_BLOCK];
    uint8_t st = d->sub_state;
    if (inc) {
        for (i = 0; i < FM106_BLOCK; i++) {
            const uint32_t s = inc[i], was = p, b = s < 2u ? 0u : s;
            int32_t r = 0;
            p += s;
            if (p < was) st = !st;
            if (__builtin_expect(p < b || p > 0xFFFFFFFFu - b, 0)) r = fm106_poly_blep_f(p, b, 1.0f / (float)b);
            ph[i] = p; blep[i] = r; sub[i] = st;
        }
    } else {
        const uint32_t b = inc0 < 2u ? 0u : inc0;
        const float inv = b ? 1.0f / (float)b : 0.0f;
        for (i = 0; i < FM106_BLOCK; i++) {
            const uint32_t was = p;
            int32_t r = 0;
            p += inc0;
            if (p < was) st = !st;
            if (__builtin_expect(p < b || p > 0xFFFFFFFFu - b, 0)) r = fm106_poly_blep_f(p, b, inv);
            ph[i] = p; blep[i] = r; sub[i] = st;
        }
    }
    d->ph = p;
    d->sub_state = st;

    if (d->saw_on) {
        FM106_UNROLL
        for (i = 0; i < FM106_BLOCK; i++) out[i] = ((((int32_t)(ph[i] >> 16) - 32768) - blep[i]) * 19660) >> 15;
    } else {
        FM106_UNROLL
        for (i = 0; i < FM106_BLOCK; i++) out[i] = 0;
    }
    if (d->pulse_on) {
        const uint32_t step = e->pw_step, lo = (uint32_t)e->trim_pw_lo;
        const int32_t depth = e->dco_pwm_depth, moves = e->dco_pwm_mode == 0 && depth != 0;
        int32_t m = depth > 105 ? 105 : depth;
        uint32_t off = (uint32_t)m * step + lo, pw = 0x7FFFFFFFu - off;
        for (i = 0; i < FM106_BLOCK; i++) {
            const uint32_t x = ph[i], s = inc ? inc[i] : inc0, b = s < 2u ? 0u : s;
            uint32_t edge;
            int32_t pulse;
            if (moves) {
                m = (depth * (32768 + (int32_t)lfo[i])) >> 16;
                if (m < 0) m = 0;
                if (m > 105) m = 105;
                off = (uint32_t)m * step + lo;
                pw = 0x7FFFFFFFu - off;
            }
            pulse = (x < pw ? -32767 : 32767) - blep[i];
            edge = x - pw;
            if (__builtin_expect(edge < b || edge > 0xFFFFFFFFu - b, 0)) pulse += fm106_poly_blep_f(edge, b, 1.0f / (float)b);
            out[i] += (pulse - ((int32_t)off >> 16)) >> 1;
        }
    }
    if (d->sub_on && d->sub_level > 0) {
        const int32_t taper = FM106_SUB_LEVEL_J106[d->sub_level > 127u ? 127u : d->sub_level];
        for (i = 0; i < FM106_BLOCK; i++) {
            int32_t a = blep[i], q;
            if (a < 0) a = -a;
            if (a > 32768) a = 32768;
            q = ((sub[i] ? -32767 : 32767) * (32768 - a)) >> 15;
            out[i] += (((q * taper) >> 15) * 3) >> 2;
        }
    }
    if (d->noise_level > 0) {
        const int32_t lvl = FM106_NOISE_LEVEL_J106[d->noise_level > 127u ? 127u : d->noise_level];
        uint32_t s = d->noise_seed;
        int32_t lp = d->noise_lpf;
        FM106_UNROLL
        for (i = 0; i < FM106_BLOCK; i++) {
            s ^= s << 13;
            s ^= s >> 17;
            s ^= s << 5;
            lp += (9300 * (((int32_t)(s >> 16) - 32768) - lp)) >> 15;
            out[i] += (((lp * lvl) >> 15) * 11375) >> 12;
        }
        d->noise_seed = s;
        d->noise_lpf = lp;
    }
}

/* fm106_dc_block, a block */
static inline __attribute__((always_inline)) float fm106_tiny(float s) { return s > -1e-9f && s < 1e-9f ? 0.0f : s; }

/* fm106_vcf_process for the four samples of one cutoff. RES: 0 = no resonance; 1 = the BA662; CLAMP: a stage could pass 8 */
#define FM106_VCF_1(X, Y, RES, CLAMP) do { \
        float u_ = (X) * (4653.0f / 32768.0f), d_, y_; \
        if (RES) { \
            float o_ = ((X) * (2130.0f / 32768.0f) - g_ * (z0 * g3 + z1 * g2 + z2 * g1 + z3)) * f->fb_scale; \
            u_ = (u_ + f->k * (fm106_ota_sat_f(o_) * f->inv_fb_scale)) * f->inv_den; \
        } \
        d_ = g1 * (u_ - z0); y_ = z0 + d_; z0 = y_ + d_; \
        d_ = g1 * (y_ - z1); y_ = z1 + d_; z1 = y_ + d_; \
        d_ = g1 * (y_ - z2); y_ = z2 + d_; z2 = y_ + d_; \
        d_ = g1 * (y_ - z3); y_ = z3 + d_; z3 = y_ + d_; \
        if (CLAMP) { \
            if (z0 > 8.0f) z0 = 8.0f; else if (z0 < -8.0f) z0 = -8.0f; \
            if (z1 > 8.0f) z1 = 8.0f; else if (z1 < -8.0f) z1 = -8.0f; \
            if (z2 > 8.0f) z2 = 8.0f; else if (z2 < -8.0f) z2 = -8.0f; \
            if (z3 > 8.0f) z3 = 8.0f; else if (z3 < -8.0f) z3 = -8.0f; \
        } \
        (Y) = (int32_t)(y_ * (8.58984375f * 32768.0f)); \
    } while (0)
#define FM106_VCF_4(RES, CLAMP) do { \
        float z0 = f->z[0], z1 = f->z[1], z2 = f->z[2], z3 = f->z[3]; \
        const float g1 = f->g1, g2 = f->g1_2, g3 = f->g1_3, g_ = 1.0f - g1; \
        (void)g2; (void)g3; (void)g_; \
        FM106_VCF_1(x[0], y[0], RES, CLAMP); \
        FM106_VCF_1(x[1], y[1], RES, CLAMP); \
        FM106_VCF_1(x[2], y[2], RES, CLAMP); \
        FM106_VCF_1(x[3], y[3], RES, CLAMP); \
        f->z[0] = z0; f->z[1] = z1; f->z[2] = z2; f->z[3] = z3; \
    } while (0)
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_vcf4_flat(fm106_vcf_t *f, const float *x, int32_t *y) { FM106_VCF_4(0, 0); }
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_vcf4_res(fm106_vcf_t *f, const float *x, int32_t *y) { FM106_VCF_4(1, 0); }
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_vcf4_wide(fm106_vcf_t *f, const float *x, int32_t *y) { FM106_VCF_4(1, 1); }

/* its coefficients, when the cutoff's 12 bits or the resonance move */
static __attribute__((noinline)) FM106_RAM_FUNC void fm106_vcf_coef(fm106_vcf_t *f, uint32_t code, uint8_t res)
{
    float g1 = (float)fm106_g1_at(code) * (1.0f / 32767.0f);
    float k = (float)FM106_RES_K[res] * (1.0f / 4096.0f), G;
    f->cached_code = (uint16_t)code;
    f->cached_res = res;
    f->cache_valid = 1u;
    if (code > 3500u) k *= (float)(4095u - code) * (1.0f / 595.0f);
    g1 *= (float)FM106_PEAK_PULL[res] * (1.0f / 4096.0f);
    if (g1 > 1.0f) g1 = 1.0f;
    f->g1 = g1;
    f->g1_2 = g1 * g1;
    f->g1_3 = f->g1_2 * g1;
    G = f->g1_2 * f->g1_2;
    f->k = k;
    f->inv_den = k == 0.0f ? 1.0f : 1.0f / (1.0f + k * G);
    f->fb_scale = (float)FM106_FB_SCALE[res] * (1.0f / 4096.0f);
    f->inv_fb_scale = (float)FM106_INV_FB_SCALE[res] * (1.0f / 4096.0f);
}

static FM106_RAM_FUNC void fm106_render_voice(const fm106_panel_t *e, fm106_voice_t *v, const int16_t *g_lfo_buf, float *sum)
{
    int32_t wave[FM106_BLOCK];
    float x[FM106_BLOCK], amp[FM106_BLOCK];
    int16_t env[FM106_BLOCK];
    uint32_t i;
    if (v->adsr.stage == FM106_ENV_IDLE && !v->gate && v->vca_slew <= 10) {
        v->vca_slew = 0;
        for (i = 0; i < FM106_BLOCK; i++) sum[i] = 0;
        return;   /* Voice silent */
    }

    /* VCF base parameters for this voice (0x3F80 / 127 == 128, 254 / 127 == 2) */
    uint16_t vcfCutoff  = e->vcf_cutoff14;      /* bobOS: the slider << 7, or between two of its steps */
    const uint8_t res   = e->vcf_resonance > 127u ? 127u : e->vcf_resonance;

    /* Sequencer per-step dynamics & accent (100% invariant 1.0x for keys/arp/MIDI) */
    float vca_norm = 1.0f / 32768.0f;
    if (v->seq_vel != 0u) {
        if (v->seq_accent) {
            uint32_t boosted = (uint32_t)vcfCutoff + 1400u;
            vcfCutoff = (uint16_t)(boosted > 0x3FFFu ? 0x3FFFu : boosted);
            vca_norm = 1.22f * (1.0f / 32768.0f);
        } else if (v->seq_vel < 96u) {
            float g = 0.25f + 0.75f * ((float)v->seq_vel * (1.0f / 96.0f));
            vca_norm = g * (1.0f / 32768.0f);
        } else if (v->seq_vel > 100u) {
            float t = (float)(v->seq_vel - 100u) * (1.0f / 27.0f);
            uint32_t boosted = (uint32_t)vcfCutoff + (uint32_t)(t * 900.0f);
            vcfCutoff = (uint16_t)(boosted > 0x3FFFu ? 0x3FFFu : boosted);
            vca_norm = (1.0f + 0.16f * t) * (1.0f / 32768.0f);
        }
    }
    vca_norm *= e->trim_vca;             /* KR-106's voice differences (kr106_osc.h); 1.0 = none */

    /* ADSR envelope, and the VCA level using hardware 2SA1015/BA662 exponential curve with RC slew filter
     * Models C58 (0.1µF) || R106 (10K) || R105 (22K) -> tau = 687 us (1.51 ms rise/fall) */
    fm106_env_block(v, e->vca_mode, vca_norm, env, amp);

    /* The DCO: when its LFO depth is 0 and it does not glide, the step is the same all through the block */
    {
        const int32_t depth = e->dco_lfo_depth;
        const uint32_t base = v->base_inc;
        uint32_t inc[FM106_BLOCK], *pi = 0;
        if (v->gliding || depth > 0) {
            float glide = (float)(v->curr_inc ? v->curr_inc : base);
            const float target = (float)base;
            pi = inc;
            for (i = 0; i < FM106_BLOCK; i++) {
                uint32_t s = base;
                if (v->gliding) {
                    glide += (target - glide) * 0.00055f;
                    s = (uint32_t)glide;
                }
                if (depth > 0) {
                    /* Continuous per-sample DCO LFO modulation (~±1 semitone at full depth) */
                    int32_t pitch_mod = ((int32_t)g_lfo_buf[i] * depth) >> 15;
                    s = (uint32_t)((int32_t)s + ((pitch_mod * (int32_t)(s >> 8)) >> 3));
                }
                inc[i] = s;
            }
            if (v->gliding) {
                float diff = target - glide;
                if (diff < 0.0f) diff = -diff;
                if (diff <= target * 0.0005f + 1.0f) {
                    v->curr_inc = base;
                    v->gliding = 0;
                } else {
                    v->curr_inc = (uint32_t)glide;
                }
            }
        }
#if FM106_KR_OSC
        if (e->osc_kr) {
            for (i = 0; i < FM106_BLOCK; i++)
                wave[i] = kr106_dco_process(&v->kr, &v->dco, pi ? inc[i] : base, e->dco_pwm_depth, e->dco_pwm_mode, g_lfo_buf[i],
                                            e->trim_pw_lo, e->pw_step);
        } else
#endif
        fm106_dco_block(&v->dco, base, pi, e, g_lfo_buf, wave);
    }

    /* Post-DCO DC blocker (1.59 Hz, models 10µF coupling cap between DCO and VCF); and the filter's input peak follower
     * (22 ms decay, KR106VCF.h mEnvDecay = 0.998969f), which its noise at RES 120 and up goes by */
    {
        float s = v->dc_post_osc, pk = v->vcf.env_follow;
        const int follows = res >= 120u;         /* (fm106_vcf_process does it then) */
        for (i = 0; i < FM106_BLOCK; i++) {
            float a, w = (float)wave[i];
            s = s + (w - s) * (3800.0f / 16777216.0f);
            w = (float)(wave[i] - (int32_t)s) * (1.0f / 32768.0f);
            x[i] = w;
            if (follows) continue;
            a = w < 0.0f ? -w : w;
            pk *= 0.998969f;
            if (a > pk) pk = a;
        }
        v->dc_post_osc = fm106_tiny(s);
        v->vcf.env_follow = pk;
    }

    /* VCF Cutoff calculated via genuine D7811G DAC calculation, updated at 11.025 kHz (every 4th sample; the original
     * voice CPU updated its cutoff DAC at ~236 Hz), and the 4-pole TPT ladder filter (single-precision FPU) */
    {
        fm106_vcf_t *f = &v->vcf;
        const uint8_t lfoToVcf = (uint8_t)(e->vcf_lfo_mod << 1), envMod = (uint8_t)(e->vcf_env_mod << 1);
        const uint8_t keyTrack = (uint8_t)(e->vcf_kbd_track << 1), envPol = (e->vcf_env_polarity == 0) ? 1u : 0u;
        const uint16_t pitch88 = (uint16_t)((uint32_t)v->note << 8);
        const float trim_width = e->trim_width, trim_freq = e->trim_freq;
        for (i = 0; i < FM106_BLOCK; i += 4u) {
            uint16_t lfoSig = 0, dac;
            uint8_t lfoPol = 0;
            uint32_t code;
            if (lfoToVcf > 0) {
                int32_t l = g_lfo_buf[i];
                uint16_t lfoVal = (uint16_t)(((l < 0 ? -l : l) * 0x1FFFu) >> 15);
                lfoSig = (uint16_t)(((uint32_t)lfoToVcf * lfoVal) >> 9);
                lfoPol = (l < 0) ? 1u : 0u;
            }
            dac = fm106_calc_vcf_freq(vcfCutoff, lfoSig, 0, envMod, keyTrack, lfoPol, 0, envPol, (uint16_t)env[i], pitch88);
            if (trim_width != 1.0f) dac = kr106_trim_dac(dac, trim_freq, trim_width);

            /* VCF Cutoff CV analog RC slew filter: tau = 522 us. Per-sample Q15 coefficient
             * 1393 compounded over the 4-sample step: 1 - (1 - 1393/32768)^4 = 0.15951 -> 5227 */
            if (v->vcf_slew == 0) v->vcf_slew = (int32_t)dac;
            else v->vcf_slew += (int32_t)(((int32_t)dac - v->vcf_slew) * 5227) >> 15;
            dac = (uint16_t)v->vcf_slew;

            if (res >= 120u) {                   /* near self-oscillation: as published, with its noise */
                uint32_t k;
                for (k = i; k < i + 4u; k++) wave[k] = fm106_vcf_process(f, (int32_t)(x[k] * 32768.0f), dac, res);
                continue;
            }
            code = (uint32_t)dac >> 2;           /* 12-bit DAC code (0..4095) */
            if (code > 4095u) code = 4095u;
            if (!f->cache_valid || code != f->cached_code || res != f->cached_res) fm106_vcf_coef(f, code, res);
            /* A stage goes past both its input and itself only with g1 over a half, and the first one's input is under 5
             * (0.142 of what the oscillators can give, and the BA662's 2.3): with less no stage comes near the 8 */
            if (f->g1 > 0.5f) fm106_vcf4_wide(f, x + i, wave + i);
            else if (f->k == 0.0f) fm106_vcf4_flat(f, x + i, wave + i);
            else fm106_vcf4_res(f, x + i, wave + i);
        }
        if (res < 120u) f->noise_seed = f->noise_seed * FM106_SEED32_A + FM106_SEED32_C;
    }

    /* Post-VCF DC blocker (1.59 Hz, models 1µF/100K coupling cap between VCF and VCA), and the VCA */
    {
        float s = v->dc_post_vcf;
        FM106_UNROLL
        for (i = 0; i < FM106_BLOCK; i++) {
            const float wf = (float)wave[i];
            s = s + (wf - s) * (3800.0f / 16777216.0f);
            sum[i] = (wf - s) * amp[i];
        }
        v->dc_post_vcf = fm106_tiny(s);
    }
}
