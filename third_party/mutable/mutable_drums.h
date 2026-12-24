/* Mutable Instruments' drums in C: Plaits' bass drum, snare, hi-hat and modal engines, Peaks' FM drum and Braids' CYMB.
 *
 * Copyright 2012-2016 Emilie Gillet (emilie.o.gillet@gmail.com), MIT licence: LICENSE.txt beside this file.
 * github.com/pichenettes/eurorack (f4cfa7697095a28d292bff758beb51deb49b5a86) and /stmlib (d18def816c51d1da0c108236928b2bbd25c17481):
 *   plaits/dsp/drums/{analog_bass_drum,synthetic_bass_drum,analog_snare_drum,synthetic_snare_drum,hi_hat}.h,
 *   plaits/dsp/fx/overdrive.h, plaits/dsp/oscillator/oscillator.h, plaits/dsp/physical_modelling/{modal_voice,resonator},
 *   plaits/dsp/engine/{bass_drum,snare_drum,hi_hat,modal}_engine.cc, peaks/drums/fm_drum, braids/{digital_oscillator,svf,
 *   envelope,braids.cc}, stmlib/dsp/{filter,dsp,units,polyblep,cosine_oscillator}.h, stmlib/utils/random.h
 *
 * bobOS's changes: C++ to C, statement by statement, every float operation in the original's order, so that the output is
 * the same number for number (tests/drums/mut_ref.c holds it to the original). Left out: the sustained modes (no TRIGGER
 * patched). Added: each drum has its own random generator, the original's one shared by all; coefficients the original works
 * out again every block are kept while nothing they depend on has moved (_set). Rates as the modules': MI_SR, Braids 96 kHz. */
#pragma once
#include <stdint.h>
#include "mutable_tables.h"

#ifndef MI_SR
#define MI_SR 48000.0f                           /* plaits/dsp/dsp.h kSampleRate */
#define MI_SR_CORR 47872.34f                     /* kCorrectedSampleRate: what the module's clock comes to */
#endif
#define MI_IN static inline __attribute__((always_inline))
#ifndef MI_RAM                                   /* bobOS runs what sounds from fast RAM (core/dr_mut.c) */
#define MI_RAM
#define MI_FAR(f) (f)
#endif
#define MI_ABS(x) __builtin_fabsf(x)
#define MI_MIN(a, b) ((b) < (a) ? (b) : (a))      /* std::min, std::max: the first where equal */
#define MI_MAX(a, b) ((a) < (b) ? (b) : (a))
#define MI_CONSTRAIN(v, lo, hi) do { if ((v) < (lo)) (v) = (lo); else if ((v) > (hi)) (v) = (hi); } while (0)
#define MI_ONE_POLE(o, in, c) ((o) += (c) * ((in) - (o)))

/* ---- stmlib */
MI_IN uint32_t mi_word(uint32_t *r) { return *r = *r * 1664525u + 1013904223u; }
MI_IN float mi_randf(uint32_t *r) { return (float)mi_word(r) / 4294967296.0f; }
static float mi_semi(float semitones)            /* SemitonesToRatio */
{
    float pitch = semitones + 128.0f;
    int32_t i = (int32_t)pitch;
    float f = pitch - (float)i;
    return st_lut_ratio_high[i] * st_lut_ratio_low[(int32_t)(f * 256.0f)];
}
MI_IN float mi_interp(const float *t, float index, float size)
{
    int32_t i;
    float a, b;
    index *= size;
    i = (int32_t)index;
    a = t[i];
    b = t[i + 1];
    return a + (b - a) * (index - (float)i);
}
MI_IN float mi_sine(float phase)                 /* plaits Sine: InterpolateWrap */
{
    phase -= (float)(int32_t)phase;
    return mi_interp(pl_lut_sine, phase, 512.0f);
}
MI_IN float mi_softclip(float x)
{
    if (x < -3.0f) return -1.0f;
    if (x > 3.0f) return 1.0f;
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}
static float mi_sqrt(float x)                    /* sqrtf, correctly rounded as the FPU's; 0 <= x <= 1 */
{
    union { float f; uint32_t u; } v;
    uint64_t m, r = 0, b;
    int e;
    v.f = x;
    if (v.u == 0) return 0.0f;
    e = (int)(v.u >> 23) - 127;
    m = (uint64_t)((v.u & 0x7fffffu) | 0x800000u) << (e & 1 ? 26 : 25);   /* x = m 2^(e' - 48), e' even */
    if (e & 1) e--;
    for (b = 1ull << 50; b; b >>= 2) {
        if (m >= r + b) { m -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
    }                                            /* r: 25 bits, floor of the root with one extra */
    r = (r + 1) >> 1;                            /* (never a tie: a root is not 25 bits exactly with the last one set) */
    v.u = (uint32_t)((uint32_t)(e / 2 + 126) << 23) + (uint32_t)r;
    return v.f;
}
#define MI_PI_D 3.14159265358979323846
#define MI_PI_F ((float)MI_PI_D)
MI_IN float mi_tan_dirty(float f)
{
    const float a = (float)((double)3.736e-01f * MI_PI_D * MI_PI_D * MI_PI_D);
    return f * (MI_PI_F + a * f * f);
}
MI_IN float mi_tan_fast(float f)
{
    const float a = (float)((double)3.260e-01f * MI_PI_D * MI_PI_D * MI_PI_D);
    const float b = (float)((double)1.823e-01f * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D);
    float f2 = f * f;
    return f * (MI_PI_F + f2 * (a + b * f2));
}
MI_IN float mi_tan_accurate(float f)
{
    const float a = (float)((double)3.333314036e-01f * MI_PI_D * MI_PI_D * MI_PI_D);
    const float b = (float)((double)1.333923995e-01f * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D);
    const float c = (float)((double)5.33740603e-02f * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D);
    const float d = (float)((double)2.900525e-03f * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D *
                            MI_PI_D * MI_PI_D);
    const float e = (float)((double)9.5168091e-03f * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D *
                            MI_PI_D * MI_PI_D * MI_PI_D * MI_PI_D);
    float f2 = f * f;
    return f * (MI_PI_F + f2 * (a + f2 * (b + f2 * (c + f2 * (d + f2 * e)))));
}
typedef struct { float g, gi, s; } mi_pole;       /* OnePole */
MI_IN void mi_pole_g(mi_pole *p, float g) { p->g = g; p->gi = 1.0f / (1.0f + g); }
MI_IN float mi_pole_lp(mi_pole *p, float in)
{
    float lp = (p->g * in + p->s) * p->gi;
    p->s = p->g * (in - lp) + lp;
    return lp;
}
typedef struct { float g, r, h, s1, s2; } mi_svf; /* Svf */
MI_IN void mi_svf_gq(mi_svf *f, float g, float q)
{
    f->g = g;
    f->r = 1.0f / q;
    f->h = 1.0f / (1.0f + f->r * g + g * g);
}
MI_IN float mi_svf_tick(mi_svf *f, float in, float *lpo, float *bpo)   /* returns hp */
{
    float hp = (in - f->r * f->s1 - f->g * f->s1 - f->s2) * f->h, bp, lp;
    bp = f->g * hp + f->s1;
    f->s1 = f->g * hp + bp;
    lp = f->g * bp + f->s2;
    f->s2 = f->g * bp + lp;
    *lpo = lp;
    *bpo = bp;
    return hp;
}
MI_IN float mi_svf_lp(mi_svf *f, float in) { float l, b; mi_svf_tick(f, in, &l, &b); return l; }
MI_IN float mi_svf_bp(mi_svf *f, float in) { float l, b; mi_svf_tick(f, in, &l, &b); return b; }
MI_IN float mi_svf_hp(mi_svf *f, float in) { float l, b; return mi_svf_tick(f, in, &l, &b); }

/* plaits/dsp/engine/engine.h */
static float mi_note_f(float note)
{
    note -= 9.0f;
    MI_CONSTRAIN(note, -128.0f, 127.0f);
    return (440.0f / 8.0f) / MI_SR_CORR * 0.25f * mi_semi(note);
}

/* ==== Plaits: the analog bass drum (OUT), with the engine's overdrive ==== */
MI_IN float mi_diode(float x)
{
    if (x >= 0.0f) return x;
    x *= 2.0f;
    return 0.7f * x / (1.0f + MI_ABS(x));
}
typedef struct {
    float f0, q, tone_f, scale, leak, afm, sfm, accent, pre, post;   /* set */
    int32_t prem, frem;
    float pulse, height, plp, flp, retrig, lp_out, tone_lp, od_pre, od_post;
    mi_svf res;
} mi_abd;
static void mi_abd_init(mi_abd *d)
{
    __builtin_memset(d, 0, sizeof *d);
    mi_svf_gq(&d->res, mi_tan_dirty(0.01f), 100.0f);
}
static void mi_abd_set(mi_abd *d, float f0, float harm, float tone, float decay, float accent)
{
    float drive = MI_MAX(harm * 2.0f - 1.0f, 0.0f) * MI_MAX(1.0f - 16.0f * f0, 0.0f), t;
    d->f0 = f0;
    d->accent = accent;
    d->afm = MI_MIN(harm * 4.0f, 1.0f);
    t = MI_MIN(harm * 4.0f - 1.0f, 1.0f);
    d->sfm = MI_MAX(t, 0.0f);
    d->scale = 0.001f / f0;
    d->q = 1500.0f * mi_semi(decay * 80.0f);
    t = 4.0f * f0 * mi_semi(tone * 108.0f);
    d->tone_f = MI_MIN(t, 1.0f);
    d->leak = 0.08f * (tone + 0.25f);
    {   /* Overdrive */
        float dr = 0.5f + 0.5f * drive, dr2 = dr * dr, a = dr * 0.5f, b = dr2 * dr2 * dr * 24.0f, sq;
        d->pre = a + (b - a) * dr2;
        sq = dr * (2.0f - dr);
        d->post = 1.0f / mi_softclip(0.33f + sq * (d->pre - 0.33f));
    }
}
static MI_RAM void mi_abd_run(mi_abd *d, int trig, float *out, int size)
{
    const int kTrig = (int)(1.0e-3f * MI_SR), kFm = (int)(6.0e-3f * MI_SR);
    const float kPulse = 0.2e-3f * MI_SR, kFilt = 0.1e-3f * MI_SR, kRetrig = 0.05f * MI_SR;
    const float f0 = d->f0, q = d->q;
    float pre = d->od_pre, post = d->od_post, dpre, dpost;
    int i;
    if (trig) {
        d->prem = kTrig;
        d->frem = kFm;
        d->height = 3.0f + 7.0f * d->accent;
        d->lp_out = 0.0f;
    }
    dpre = (d->pre - pre) / (float)size;
    dpost = (d->post - post) / (float)size;
    for (i = 0; i < size; i++) {
        float pulse, fmp = 0.0f, punch, afm, sfm, f, ro, x;
        if (d->prem) {
            --d->prem;
            pulse = d->prem ? d->height : d->height - 1.0f;
            d->pulse = pulse;
        } else {
            d->pulse *= 1.0f - 1.0f / kPulse;
            pulse = d->pulse;
        }
        MI_ONE_POLE(d->plp, pulse, 1.0f / kFilt);
        pulse = mi_diode((pulse - d->plp) + pulse * 0.044f);
        if (d->frem) {
            --d->frem;
            fmp = 1.0f;
            d->retrig = d->frem ? 0.0f : -0.8f;
        } else {
            d->retrig *= 1.0f - 1.0f / kRetrig;
        }
        MI_ONE_POLE(d->flp, fmp, 1.0f / kFilt);
        punch = 0.7f + mi_diode(10.0f * d->lp_out - 1.0f);
        afm = d->flp * 1.7f * d->afm;
        sfm = punch * 0.08f * d->sfm;
        f = f0 * (1.0f + afm + sfm);
        MI_CONSTRAIN(f, 0.0f, 0.4f);
        mi_svf_gq(&d->res, mi_tan_dirty(f), 1.0f + q * f);
        mi_svf_tick(&d->res, (pulse - d->retrig * 0.2f) * d->scale, &d->lp_out, &ro);
        MI_ONE_POLE(d->tone_lp, pulse * d->leak + ro, d->tone_f);
        pre += dpre;
        x = mi_softclip(pre * d->tone_lp);
        post += dpost;
        out[i] = x * post;
    }
    d->od_pre = pre;
    d->od_post = post;
}

/* ==== Plaits: the synthetic bass drum (AUX) ==== */
typedef struct {
    float f0, dirt, fm_amt, fm_dec, body_dec, tone_f, level, accent; /* set */
    float f0s, phase, pnoise, fm, fm_lp, body, body_lp, trans, trans_lp, tone_lp, c_lp, c_hp, n_lp, n_hp;
    mi_svf click;
    int32_t bpw, fpw;
} mi_sbd;
static void mi_sbd_init(mi_sbd *d)
{
    __builtin_memset(d, 0, sizeof *d);
    mi_svf_gq(&d->click, mi_tan_fast(5000.0f / MI_SR), 2.0f);
}
static void mi_sbd_set(mi_sbd *d, float f0, float harm, float tone, float decay, float accent)
{
    float dirt = 0.4f - 0.25f * decay * decay, fmd, t;
    t = harm * 2.0f - 1.0f;
    fmd = MI_MAX(t, 0.0f);
    d->fm_amt = MI_MIN(harm * 2.0f, 1.0f);
    decay *= decay;
    fmd *= fmd;
    t = 1.0f - 8.0f * f0;
    dirt *= MI_MAX(t, 0.0f);
    d->f0 = f0;
    d->dirt = dirt;
    d->accent = accent;
    d->fm_dec = 1.0f - 1.0f / (0.008f * (1.0f + fmd * 4.0f) * MI_SR);
    d->body_dec = 1.0f - 1.0f / (0.02f * MI_SR) * mi_semi(-decay * 60.0f);
    t = 4.0f * f0 * mi_semi(tone * 108.0f);
    d->tone_f = MI_MIN(t, 1.0f);
    d->level = tone;
}
MI_IN float mi_sbd_sine(float phase, float pn, float dirt)
{
    float tri, sine, clean;
    phase += pn * dirt;
    phase = phase - (float)(int32_t)phase;
    tri = (phase < 0.5f ? phase : 1.0f - phase) * 4.0f - 1.0f;
    sine = 2.0f * tri / (1.0f + MI_ABS(tri));
    clean = mi_sine(phase + 0.75f);
    return sine + (1.0f - dirt) * (clean - sine);
}
MI_IN float mi_sbd_vca(float s, float gain)
{
    s = (s - 0.6f) * gain;
    return 3.0f * s / (2.0f + MI_ABS(s)) + gain * 0.3f;
}
static MI_RAM void mi_sbd_run(mi_sbd *d, uint32_t *rng, int trig, float *out, int size)
{
    const float tdec = 1.0f - 1.0f / (0.005f * MI_SR);
    float fs = d->f0s, dfs = (d->f0 - fs) / (float)size;
    int i;
    if (trig) {
        d->fm = 1.0f;
        d->body = d->trans = 0.3f + 0.7f * d->accent;
        d->bpw = (int)(MI_SR * 0.001f);
        d->fpw = (int)(MI_SR * 0.0013f);
    }
    for (i = 0; i < size; i++) {
        float mix = 0.0f, body, tr, x, err;
        MI_ONE_POLE(d->pnoise, mi_randf(rng) - 0.5f, 0.002f);
        if (d->fpw) {
            --d->fpw;
            d->phase = 0.25f;
        } else {
            float fm, inc;
            d->fm *= d->fm_dec;
            fm = 1.0f + d->fm_amt * 3.5f * d->fm_lp;
            fs += dfs;
            inc = fs * fm;
            d->phase += MI_MIN(inc, 0.5f);
            if (d->phase >= 1.0f) d->phase -= 1.0f;
        }
        if (d->bpw) {
            --d->bpw;
        } else {
            d->body *= d->body_dec;
            d->trans *= tdec;
        }
        MI_ONE_POLE(d->body_lp, d->body, 0.1f);
        MI_ONE_POLE(d->trans_lp, d->trans, 0.1f);
        MI_ONE_POLE(d->fm_lp, d->fm, 0.1f);
        body = mi_sbd_sine(d->phase, d->pnoise, d->dirt);
        x = d->bpw ? 0.0f : 1.0f;                /* the click: SLOPE, ONE_POLE, low-pass */
        err = x - d->c_lp;
        d->c_lp += (err > 0.0f ? 0.5f : 0.1f) * err;
        MI_ONE_POLE(d->c_hp, d->c_lp, 0.04f);
        tr = mi_svf_lp(&d->click, d->c_lp - d->c_hp);
        MI_ONE_POLE(d->n_lp, mi_randf(rng), 0.05f);   /* the attack noise */
        MI_ONE_POLE(d->n_hp, d->n_lp, 0.005f);
        tr = tr + (d->n_lp - d->n_hp);
        mix -= mi_sbd_vca(body, d->body_lp);
        mix -= tr * d->trans_lp * d->level;
        MI_ONE_POLE(d->tone_lp, mix, d->tone_f);
        out[i] = d->tone_lp;
    }
    d->f0s = fs;
}

/* ==== Plaits: the analog snare (OUT) ==== */
typedef struct {
    float gain[5], env_dec, leak, snappy, accent; /* set */
    int32_t prem;
    float pulse, height, plp, nenv;
    mi_svf res[5], nf;
} mi_asd;
static void mi_asd_init(mi_asd *d) { __builtin_memset(d, 0, sizeof *d); }
static void mi_asd_set(mi_asd *d, float f0, float snappy, float tone, float decay, float accent)
{
    static const float kMode[5] = {1.00f, 2.00f, 3.18f, 4.16f, 5.62f};
    const float xt = decay * (1.0f + decay * (decay - 1.0f));
    const float q = 2000.0f * mi_semi(xt * 84.0f);
    float fn;
    int i;
    d->accent = accent;
    d->env_dec = 1.0f - 0.0017f * mi_semi(-decay * (50.0f + snappy * 10.0f));
    d->leak = snappy * (2.0f - snappy) * 0.1f;
    snappy = snappy * 1.1f - 0.05f;
    MI_CONSTRAIN(snappy, 0.0f, 1.0f);
    d->snappy = snappy;
    for (i = 0; i < 5; i++) {
        float f = f0 * kMode[i];
        f = MI_MIN(f, 0.499f);
        mi_svf_gq(&d->res[i], mi_tan_fast(f), 1.0f + f * (i == 0 ? q : q * 0.25f));
    }
    if (tone < 0.666667f) {
        tone *= 1.5f;
        d->gain[0] = 1.5f + (1.0f - tone) * (1.0f - tone) * 4.5f;
        d->gain[1] = 2.0f * tone + 0.15f;
        d->gain[2] = d->gain[3] = d->gain[4] = 0.0f;
    } else {
        tone = (tone - 0.666667f) * 3.0f;
        d->gain[0] = 1.5f - tone * 0.5f;
        d->gain[1] = 2.15f - tone * 0.7f;
        for (i = 2; i < 5; i++) {
            d->gain[i] = tone;
            tone *= tone;
        }
    }
    fn = f0 * 16.0f;
    MI_CONSTRAIN(fn, 0.0f, 0.499f);
    mi_svf_gq(&d->nf, mi_tan_fast(fn), 1.0f + fn * 1.5f);
}
static MI_RAM void mi_asd_run(mi_asd *d, uint32_t *rng, int trig, float *out, int size)
{
    const float kPulse = 0.1e-3f * MI_SR;
    int i, k;
    if (trig) {
        d->prem = (int)(1.0e-3f * MI_SR);
        d->height = 3.0f + 7.0f * d->accent;
        d->nenv = 2.0f;
    }
    for (i = 0; i < size; i++) {
        float pulse, shell = 0.0f, noise, ex;
        if (d->prem) {
            --d->prem;
            pulse = d->prem ? d->height : d->height - 1.0f;
            d->pulse = pulse;
        } else {
            d->pulse *= 1.0f - 1.0f / kPulse;
            pulse = d->pulse;
        }
        MI_ONE_POLE(d->plp, pulse, 0.75f);
        ex = (pulse - d->plp) + 0.006f * pulse;
        shell += d->gain[0] * (mi_svf_bp(&d->res[0], ex) + ex * d->leak);
        ex = 0.026f * pulse;
        for (k = 1; k < 5; k++) shell += d->gain[k] * (mi_svf_bp(&d->res[k], ex) + ex * d->leak);
        shell = mi_softclip(shell);
        noise = 2.0f * mi_randf(rng) - 1.0f;
        if (noise < 0.0f) noise = 0.0f;
        d->nenv *= d->env_dec;
        noise *= d->nenv * d->snappy * 2.0f;
        noise = mi_svf_bp(&d->nf, noise);
        out[i] = noise + shell * (1.0f - d->snappy);
    }
}

/* ==== Plaits: the synthetic snare (AUX) ==== */
typedef struct {
    float f0, fm_amt, ddec, sdec, dlev, slev, rna, accent, decay;    /* set */
    float ph[2], damp, samp, fm;
    int32_t hold;
    mi_pole dlp, shp;
    mi_svf slp;
} mi_ssd;
static void mi_ssd_init(mi_ssd *d) { __builtin_memset(d, 0, sizeof *d); }
static void mi_ssd_set(mi_ssd *d, float f0, float snappy, float fm_amount, float decay, float accent)
{
    const float xt = decay * (1.0f + decay * (decay - 1.0f));
    float a, t;
    fm_amount *= fm_amount;
    d->ddec = 1.0f - 1.0f / (0.015f * MI_SR) * mi_semi(-xt * 72.0f - fm_amount * 12.0f + snappy * 7.0f);
    d->sdec = 1.0f - 1.0f / (0.01f * MI_SR) * mi_semi(-decay * 60.0f - snappy * 7.0f);
    snappy = snappy * 1.1f - 0.05f;
    MI_CONSTRAIN(snappy, 0.0f, 1.0f);
    d->dlev = mi_sqrt(1.0f - snappy);
    d->slev = mi_sqrt(snappy);
    t = 10.0f * f0;
    mi_pole_g(&d->shp, mi_tan_fast(MI_MIN(t, 0.5f)));
    t = 35.0f * f0;
    mi_svf_gq(&d->slp, mi_tan_fast(MI_MIN(t, 0.5f)), 0.5f + 2.0f * snappy);
    mi_pole_g(&d->dlp, mi_tan_fast(3.0f * f0));
    a = (0.125f - f0) * 8.0f;
    MI_CONSTRAIN(a, 0.0f, 1.0f);
    a *= a;
    a *= fm_amount;
    d->rna = a;
    d->f0 = f0;
    d->fm_amt = fm_amount;
    d->decay = decay;
    d->accent = accent;
}
MI_IN float mi_ssd_sine(float phase)
{
    float tri = (phase < 0.5f ? phase : 1.0f - phase) * 4.0f - 1.3f;
    return 2.0f * tri / (1.0f + MI_ABS(tri));
}
static MI_RAM void mi_ssd_run(mi_ssd *d, uint32_t *rng, int trig, float *out, int size)
{
    const float fdec = 1.0f - 1.0f / (0.007f * MI_SR);
    if (trig) {
        d->samp = d->damp = 0.3f + 0.7f * d->accent;
        d->fm = 1.0f;
        d->ph[0] = d->ph[1] = 0.0f;
        d->hold = (int)((0.04f + d->decay * 0.03f) * MI_SR);
    }
    while (size--) {
        float rn = 0.0f, f, drum, snare;
        d->damp *= (d->damp > 0.03f || !(size & 1)) ? d->ddec : 1.0f;
        if (d->hold) --d->hold;
        else d->samp *= d->sdec;
        d->fm *= fdec;
        rn += d->ph[0] > 0.5f ? -1.0f : 1.0f;
        rn += d->ph[1] > 0.5f ? -1.0f : 1.0f;
        rn *= d->rna * 0.025f;
        f = d->f0 * (1.0f + d->fm_amt * (4.0f * d->fm));
        d->ph[0] += f;
        d->ph[1] += f * 1.47f;
        if (d->rna > 0.1f) {
            if (d->ph[0] >= 1.0f + rn) d->ph[0] = 1.0f - d->ph[0];
            if (d->ph[1] >= 1.0f + rn) d->ph[1] = 1.0f - d->ph[1];
        } else {
            if (d->ph[0] >= 1.0f) d->ph[0] -= 1.0f;
            if (d->ph[1] >= 1.0f) d->ph[1] -= 1.0f;
        }
        drum = -0.1f;
        drum += mi_ssd_sine(d->ph[0]) * 0.60f;
        drum += mi_ssd_sine(d->ph[1]) * 0.25f;
        drum *= d->damp * d->dlev;
        drum = mi_pole_lp(&d->dlp, drum);
        snare = mi_svf_lp(&d->slp, mi_randf(rng));
        snare = snare - mi_pole_lp(&d->shp, snare);
        snare = (snare + 0.1f) * (d->samp + d->fm) * d->slev;
        *out++ = snare + drum;
    }
}

/* ==== Plaits: the hi-hats (OUT: square noise, swing VCA; AUX: ring modulation, linear VCA) ==== */
typedef struct { float phase, next, f; int32_t high; } mi_osc;
typedef struct {
    float edec, cdec, noisy, nf, f[6], accent, decay;                /* set */
    uint32_t inc[6];
    float env, nclk, nsmp;
    mi_svf col, hpf;
    union { uint32_t ph[6]; mi_osc osc[6]; } m;
} mi_hh;
static void mi_hh_init(mi_hh *d, int ring)
{
    int i;
    __builtin_memset(d, 0, sizeof *d);
    if (ring)
        for (i = 0; i < 6; i++) {
            d->m.osc[i].phase = 0.5f;
            d->m.osc[i].f = 0.001f;
            d->m.osc[i].high = 1;
        }
}
static void mi_hh_set(mi_hh *d, int ring, float f0, float noisiness, float tone, float decay, float accent)
{
    static const float kRatio[6] = {1.0f, 1.304f, 1.466f, 1.787f, 1.932f, 2.536f};
    float cutoff = 150.0f / MI_SR * mi_semi(tone * 72.0f), g;
    int i;
    d->accent = accent;
    d->decay = decay;
    d->edec = 1.0f - 0.003f * mi_semi(-decay * 84.0f);
    d->cdec = 1.0f - 0.0025f * mi_semi(-decay * 36.0f);
    if (!ring) {
        for (i = 0; i < 6; i++) {
            float f = 2.0f * f0 * kRatio[i];
            if (f >= 0.499f) f = 0.499f;
            d->inc[i] = (uint32_t)(f * 4294967296.0f);
        }
    } else {
        const float ff = 2.0f * f0, ratio = ff / (0.01f + ff);
        d->f[0] = 200.0f / MI_SR * ratio;
        d->f[1] = 7530.0f / MI_SR * ratio;
        d->f[2] = 510.0f / MI_SR * ratio;
        d->f[3] = 8075.0f / MI_SR * ratio;
        d->f[4] = 730.0f / MI_SR * ratio;
        d->f[5] = 10500.0f / MI_SR * ratio;
        for (i = 0; i < 6; i++) MI_CONSTRAIN(d->f[i], 0.000001f, 0.25f);
    }
    MI_CONSTRAIN(cutoff, 0.0f, 16000.0f / MI_SR);
    g = mi_tan_accurate(cutoff);
    mi_svf_gq(&d->col, g, ring ? 1.0f : 3.0f + 3.0f * tone);
    mi_svf_gq(&d->hpf, g, 0.5f);
    noisiness *= noisiness;
    d->noisy = noisiness;
    d->nf = f0 * (16.0f + 16.0f * (1.0f - noisiness));
    MI_CONSTRAIN(d->nf, 0.0f, 0.5f);
}
MI_IN float mi_blep_this(float t) { return 0.5f * t * t; }
MI_IN float mi_blep_next(float t) { t = 1.0f - t; return -0.5f * t * t; }
/* Oscillator::Render, SHAPE_SQUARE and SHAPE_SAW at pw 0.5 */
MI_IN void mi_osc_run(mi_osc *o, int saw, float freq, float *out, int size)
{
    float f = o->f, df = (freq - f) / (float)size, next = o->next, ph = o->phase;
    int i, high = o->high;
    for (i = 0; i < size; i++) {
        float cur = next;
        next = 0.0f;
        f += df;
        ph += f;
        if (saw) {
            if (ph >= 1.0f) {
                float t;
                ph -= 1.0f;
                t = ph / f;
                cur -= mi_blep_this(t);
                next -= mi_blep_next(t);
            }
            next += ph;
        } else {
            if (high ^ (ph >= 0.5f)) {
                float t = (ph - 0.5f) / f;
                cur += mi_blep_this(t);
                next += mi_blep_next(t);
                high = ph >= 0.5f;
            }
            if (ph >= 1.0f) {
                float t;
                ph -= 1.0f;
                t = ph / f;
                cur -= mi_blep_this(t);
                next -= mi_blep_next(t);
                high = 0;
            }
            next += ph < 0.5f ? 0.0f : 1.0f;
        }
        out[i] = 2.0f * cur - 1.0f;
    }
    o->f = f;
    o->next = next;
    o->phase = ph;
    o->high = high;
}
#define MI_HH_MAX 32
static MI_RAM void mi_hh_run(mi_hh *d, int ring, uint32_t *rng, int trig, float *out, int size)
{
    int i, k;
    if (trig) d->env = (1.5f + 0.5f * (1.0f - d->decay)) * (0.3f + 0.7f * d->accent);
    if (!ring) {
        for (i = 0; i < size; i++) {
            uint32_t nz = 0;
            for (k = 0; k < 6; k++) {
                d->m.ph[k] += d->inc[k];
                nz += d->m.ph[k] >> 31;
            }
            out[i] = 0.33f * (float)nz - 1.0f;
        }
    } else {
        float t1[MI_HH_MAX], t2[MI_HH_MAX];
        for (i = 0; i < size; i++) out[i] = 0.0f;
        for (k = 0; k < 3; k++) {
            mi_osc_run(&d->m.osc[2 * k], 0, d->f[2 * k], t1, size);
            mi_osc_run(&d->m.osc[2 * k + 1], 1, d->f[2 * k + 1], t2, size);
            for (i = 0; i < size; i++) out[i] += t1[i] * t2[i];
        }
    }
    for (i = 0; i < size; i++) {
        float s = mi_svf_bp(&d->col, out[i]);
        d->nclk += d->nf;
        if (d->nclk >= 1.0f) {
            d->nclk -= 1.0f;
            d->nsmp = mi_randf(rng) - 0.5f;
        }
        s += d->noisy * (d->nsmp - s);
        d->env *= d->env > 0.5f || !ring ? d->edec : d->cdec;
        if (!ring) {                             /* SwingVCA */
            s *= s > 0.0f ? 4.0f : 0.1f;
            s = s / (1.0f + MI_ABS(s));
            s = (s + 0.1f) * d->env;
        } else {
            s = s * d->env;
        }
        out[i] = mi_svf_hp(&d->hpf, s);
    }
}

/* ==== Plaits: the modal voice (OUT), struck ==== */
#define MI_MODES 24
typedef struct {
    float f0, timbre, morph, harm, accent;       /* the panel */
    float harm_lp, set_h;                        /* (set_h: the harmonics the coefficients are for) */
    float bright, damp, cutoff;
    float xg, xr, xh, xs1, xs2;                  /* excitation_filter_ */
    float g[MI_MODES], rg[MI_MODES], h[MI_MODES], a[MI_MODES], s1[MI_MODES], s2[MI_MODES];
} mi_modal;
static void mi_modal_init(mi_modal *d) { __builtin_memset(d, 0, sizeof *d); d->set_h = -1.0f; }
static void mi_modal_set(mi_modal *d, float f0, float harm, float timbre, float morph, float accent)
{
    float t;
    d->f0 = f0;
    d->harm = harm;
    d->accent = accent;
    d->bright = timbre;
    d->bright += 0.25f * accent * (1.0f - d->bright);
    d->damp = morph;
    d->damp += 0.25f * accent * (1.0f - d->damp);
    t = 2.0f * f0 * mi_semi((d->bright * (2.0f - d->bright) - 0.5f) * 60.0f);
    d->cutoff = MI_MIN(t, 0.499f);
    d->xg = mi_tan_fast(d->cutoff);
    d->xr = 1.0f / 1.5f;
    d->xh = 1.0f / (1.0f + d->xr * d->xg + d->xg * d->xg);
    d->set_h = -1.0f;
}
static __attribute__((noinline)) MI_RAM void mi_modal_coef(mi_modal *d, float structure)   /* Resonator::Process, its first half */
{
    float f0 = d->f0, brightness = d->bright, damping = d->damp;
    float stiffness = mi_interp(pl_lut_stiffness, structure, 64.0f), comp = stiffness, sf = 1.0f, harmonic, q_sqrt, q, q_loss;
    float y0 = 0.5f, y1, iir;
    int i;
    for (i = 0; i < 2; i++) {                    /* NthHarmonicCompensation(3) */
        sf += comp;
        comp *= comp < 0.0f ? 0.93f : 0.98f;
    }
    f0 *= 1.0f / sf;
    harmonic = f0;
    sf = 1.0f;
    q_sqrt = MI_FAR(mi_semi)(damping * 79.7f);
    q = 500.0f * q_sqrt * q_sqrt;
    brightness *= 1.0f - structure * 0.3f;
    brightness *= 1.0f - damping * 0.3f;
    q_loss = brightness * (2.0f - brightness) * 0.85f + 0.15f;
    {   /* CosineOscillator, approximate, at the pick-up's place 0.015 */
        float fr = 0.015f - 0.25f;
        fr = -fr;
        iir = 16.0f * fr * (1.0f - 2.0f * fr);
        y1 = iir * 0.25f;
    }
    for (i = 0; i < MI_MODES; i++) {
        float f = harmonic * sf, att, r, amp = y0;
        y0 = iir * y0 - y1;
        y1 = amp;
        amp = (amp + 0.5f) * 0.25f;
        if (f >= 0.499f) f = 0.499f;
        att = 1.0f - f * 2.0f;
        d->a[i] = amp * att;
        d->g[i] = mi_tan_fast(f);
        r = 1.0f / (1.0f + f * q);
        d->h[i] = 1.0f / (1.0f + r * d->g[i] + d->g[i] * d->g[i]);
        d->rg[i] = r + d->g[i];
        sf += stiffness;
        stiffness *= stiffness < 0.0f ? 0.93f : 0.98f;
        harmonic += f0;
        q *= q_loss;
    }
    d->set_h = structure;
}
static MI_RAM void mi_modal_run(mi_modal *d, int trig, float *out, int size)
{
    int i, k, b;
    MI_ONE_POLE(d->harm_lp, d->harm, 0.01f);
    if (d->harm_lp != d->set_h) mi_modal_coef(d, d->harm_lp);
    for (i = 0; i < size; i++) {
        float in = 0.0f, hp, bp, lp, y = 0.0f;
        if (trig && i == 0) {
            const float att = 1.0f - d->damp * 0.5f, amp = (0.12f + 0.08f * d->accent) * att;
            in = amp * MI_FAR(mi_semi)(d->cutoff * d->cutoff * 24.0f) / d->cutoff;
        }
        hp = (in - (d->xr + d->xg) * d->xs1 - d->xs2) * d->xh;
        bp = d->xg * hp + d->xs1;
        d->xs1 = d->xg * hp + bp;
        lp = d->xg * bp + d->xs2;
        d->xs2 = d->xg * bp + lp;
        in = 0.0f + 1.0f * lp;
        for (k = 0; k < MI_MODES; k += 4) {      /* the original's batches of four, each summed, then added */
            float s = 0.0f;
            for (b = k; b < k + 4; b++) {
                hp = (in - d->rg[b] * d->s1[b] - d->s2[b]) * d->h[b];
                bp = d->g[b] * hp + d->s1[b];
                d->s1[b] = d->g[b] * hp + bp;
                lp = d->g[b] * bp + d->s2[b];
                d->s2[b] = d->g[b] * bp + lp;
                s += d->a[b] * bp;
            }
            y += s;
        }
        out[i] = y;
    }
}

/* ==== Peaks: the FM drum (integer, as it is) ==== */
typedef struct {
    uint16_t aux_strength, freq, fm, am_dec, fm_dec, noise, over;    /* set */
    int16_t prev;
    uint32_t phase, fm_ph, am_ph, aux_ph, inc;
} mi_fmd;
static void mi_fmd_init(mi_fmd *d)
{
    __builtin_memset(d, 0, sizeof *d);
    d->fm_ph = 0xffffffffu;
    d->am_ph = 0xffffffffu;
    d->aux_ph = 0xffffffffu;                     /* (the original leaves this one as the memory was) */
}
static void mi_fmd_set(mi_fmd *d, uint16_t frequency, uint16_t fm, uint16_t decay, uint16_t noise)   /* Configure, FULL */
{
    uint32_t n = noise;
    if (frequency <= 16384) d->aux_strength = 1024;
    else if (frequency <= 32768) d->aux_strength = (uint16_t)(2048 - (frequency >> 4));
    else d->aux_strength = 0;
    d->freq = (uint16_t)((24 << 7) + ((72 << 7) * frequency >> 16));
    d->fm = (uint16_t)((uint16_t)((fm >> 2) * 3) >> 2);
    d->am_dec = (uint16_t)(16384 + (decay >> 1));
    d->fm_dec = (uint16_t)(8192 + (decay >> 2));
    d->noise = (uint16_t)(noise >= 32768 ? ((n - 32768) * (n - 32768) >> 15) : 0);
    d->noise = (uint16_t)((d->noise >> 2) * 5);
    d->over = (uint16_t)(noise <= 32767 ? ((32767 - n) * (32767 - n) >> 14) : 0);
}
MI_IN uint16_t mi_u824(const uint16_t *t, uint32_t phase)
{
    uint32_t a = t[phase >> 24], b = t[(phase >> 24) + 1];
    return (uint16_t)(a + ((b - a) * ((phase >> 8) & 0xffff) >> 16));
}
MI_IN int16_t mi_s1022(const int16_t *t, uint32_t phase)
{
    int32_t a = t[phase >> 22], b = t[(phase >> 22) + 1];
    return (int16_t)(a + ((b - a) * (int32_t)((phase >> 6) & 0xffff) >> 16));
}
MI_IN int16_t mi_mix16(int16_t a, int16_t b, uint16_t bal) { return (int16_t)((a * (65535 - bal) + b * bal) >> 16); }
MI_IN uint32_t mi_pitch_inc(const uint32_t *lut, int32_t start, int32_t pitch)     /* ComputePhaseIncrement */
{
    int32_t ref = pitch - start;
    uint32_t shifts = 0, a, b;
    while (ref < 0) {
        ref += 128 * 12;
        ++shifts;
    }
    a = lut[ref >> 4];
    b = lut[(ref >> 4) + 1];
    return (a + (uint32_t)((int32_t)(b - a) * (ref & 0xf) >> 4)) >> shifts;
}
MI_IN uint32_t mi_fmd_env(uint16_t decay)
{
    uint32_t a = pk_lut_env_increments[decay >> 8], b = pk_lut_env_increments[(decay >> 8) + 1];
    return a - ((a - b) * (uint32_t)(decay & 0xff) >> 8);
}
static MI_RAM void mi_fmd_run(mi_fmd *d, uint32_t *rng, int trig, int16_t *out, int size)
{
    const uint32_t am_inc = mi_fmd_env(d->am_dec), fm_inc = mi_fmd_env(d->fm_dec);
    while (size--) {
        int16_t mix;
        uint32_t env;
        if (trig) {
            d->fm_ph = d->am_ph = d->aux_ph = 0;
            d->phase = (uint32_t)(0x3fff * d->fm >> 16);
            trig = 0;
        }
        d->fm_ph += fm_inc;
        if (d->fm_ph < fm_inc) d->fm_ph = 0xffffffffu;
        d->aux_ph += 4473924u;
        if (d->aux_ph < 4473924u) d->aux_ph = 0xffffffffu;
        if ((size & 3) == 0) {
            uint32_t aux = 65535u - mi_u824(pk_lut_env_expo, d->aux_ph), fme = 65535u - mi_u824(pk_lut_env_expo, d->fm_ph);
            int16_t p = (int16_t)(d->freq + (fme * d->fm >> 16) + (aux * d->aux_strength >> 15) + (uint32_t)(d->prev >> 6));
            d->inc = mi_pitch_inc(pk_lut_oscillator_increments, 116 * 128, p >= 128 * 128 ? 128 * 128 - 1 : p);
        }
        d->phase += d->inc;
        mix = mi_s1022(pk_wav_sine, d->phase);
        if (d->noise) mix = mi_mix16(mix, (int16_t)(mi_word(rng) >> 16), d->noise);
        d->am_ph += am_inc;
        if (d->am_ph < am_inc) d->am_ph = 0xffffffffu;
        env = 65535u - mi_u824(pk_lut_env_expo, d->am_ph);
        mix = (int16_t)((uint32_t)mix * env >> 16);
        if (d->over) {
            uint32_t phi = ((uint32_t)(int32_t)mix << 16) + 0x80000000u;
            mix = mi_mix16(mix, mi_s1022(pk_wav_overdrive, phi), d->over);
        }
        d->prev = mix;
        *out++ = mix;
    }
}

/* ==== Braids: CYMB, through the module's own envelope and VCA (AD->VCA on), 96 kHz in blocks of 24 ==== */
typedef struct { int32_t f, damp, lp, bp; } mi_bsvf;
typedef struct {
    uint32_t inc[7];                             /* set */
    int32_t xfade;
    uint32_t env_inc[2];
    uint32_t ph[6], rng, phase, env_ph;
    uint16_t env_a, env_b, env_v, gain;
    int32_t seg;
    mi_bsvf sv[2];
} mi_cym;
#define MI_CLIP(x) do { if ((x) < -32767) (x) = -32767; if ((x) > 32767) (x) = 32767; } while (0)
static void mi_cym_init(mi_cym *d) { __builtin_memset(d, 0, sizeof *d); d->seg = 2; }
/* pitch in 1/128 semitones; timbre and color 0..32767; attack and decay 0..127 (the menu's 0..15, x 8) */
static void mi_cym_set(mi_cym *d, int pitch, int timbre, int color, int attack, int decay)
{
    static const uint16_t kR[5] = {24273, 12561, 18417, 22452, 31858};
    int32_t note;
    uint32_t root, c;
    int i;
    if (pitch > 140 * 128) pitch = 140 * 128;
    else if (pitch < 0) pitch = 0;
    note = (40 << 7) + (pitch >> 1);
    d->inc[0] = mi_pitch_inc(br_lut_oscillator_increments, 128 * 128, note >= 128 * 128 ? 128 * 128 - 1 : note);
    root = d->inc[0] >> 10;
    for (i = 0; i < 5; i++) d->inc[i + 1] = root * kR[i] >> 4;
    d->inc[6] = d->inc[0] * 24;
    d->xfade = color;
    c = mi_u824(br_lut_svf_cutoff, (uint32_t)(timbre >> 1) << 17);
    d->sv[0].f = d->sv[1].f = (int32_t)c;
    d->sv[0].damp = mi_u824(br_lut_svf_damp, 12000u << 17);
    d->sv[1].damp = mi_u824(br_lut_svf_damp, 2000u << 17);
    d->env_inc[0] = br_lut_env_portamento_increments[attack];
    d->env_inc[1] = br_lut_env_portamento_increments[decay];
}
MI_IN uint16_t mi_mixu16(uint16_t a, uint16_t b, uint32_t bal) { return (uint16_t)((a * (65535u - bal) + b * bal) >> 16); }
MI_IN void mi_cym_env(mi_cym *d, int seg)       /* Envelope::Trigger */
{
    if (seg == 2) d->env_v = 0;
    d->env_a = d->env_v;
    d->env_b = seg == 0 ? 65535 : 0;
    d->seg = seg;
    d->env_ph = 0;
}
MI_IN int32_t mi_bsvf_tick(mi_bsvf *s, int32_t in, int hp_out)
{
    int32_t notch = in - (s->bp * s->damp >> 15), hp;
    s->lp += s->f * s->bp >> 15;
    MI_CLIP(s->lp);
    hp = notch - s->lp;
    s->bp += s->f * hp >> 15;
    MI_CLIP(s->bp);
    return hp_out ? hp : s->bp;
}
static MI_RAM void mi_cym_run(mi_cym *d, int trig, int16_t *out)    /* 24 samples: braids.cc's RenderBlock */
{
    int32_t gain;
    int i, k;
    if (d->seg < 2) {
        d->env_ph += d->env_inc[d->seg];
        if (d->env_ph < d->env_inc[d->seg]) {
            d->env_v = mi_mixu16(d->env_a, d->env_b, 65535);
            mi_cym_env(d, d->seg + 1);
        }
        if (d->seg < 2) d->env_v = mi_mixu16(d->env_a, d->env_b, mi_u824(br_lut_env_expo, d->env_ph));
    }
    gain = d->env_v;
    if (trig) mi_cym_env(d, 0);
    for (i = 0; i < 24; i++) {
        int32_t hat = 0, noise;
        int16_t s;
        d->phase += d->inc[6];
        if (d->phase < d->inc[6]) d->rng = d->rng * 1664525u + 1013904223u;
        for (k = 0; k < 6; k++) {
            d->ph[k] += d->inc[k];
            hat += (int32_t)(d->ph[k] >> 31);
        }
        hat -= 3;
        hat *= 5461;
        hat = mi_bsvf_tick(&d->sv[0], hat, 0);
        MI_CLIP(hat);
        noise = (int32_t)(d->rng >> 16) - 32768;
        noise = mi_bsvf_tick(&d->sv[1], noise >> 1, 1);
        MI_CLIP(noise);
        s = (int16_t)(hat + ((noise - hat) * d->xfade >> 15));
        out[i] = (int16_t)(s * d->gain >> 16);
        d->gain = (uint16_t)(d->gain + ((gain - d->gain) >> 4));
    }
}
