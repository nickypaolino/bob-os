/* SPDX-License-Identifier: GPL-3.0-only
 * Mini-Tone SY CHIP engine (github.com/eldontyrellcorp/Mini-Tone 6803c6c, GPL-3.0-only)
 * Copyright (C) 2026 Stephane Schmitz, Leo Kuroshita (@kurogedelic), Hugelton Instruments.
 * Verbatim DSP extracted from firmware/src/{dsp.c,eng_chip.c}.
 * Expects host wrapper to provide: CTL (32), CTL_LOG2 (5), VOICE_FS (24000), SINE[1025], TANH_Q15[257],
 * ENV_EXP[128], RSVF_G[129], RES_K[128], chp_pitch_inc(p16), chp_beat_samples(), chp_hz_period(hz),
 * and optional CHP_HOT / CHP_RAM qualifiers. */
#pragma once
#include <stdint.h>

#ifndef CHP_HOT
#define CHP_HOT
#endif
#ifndef CHP_RAM
#define CHP_RAM
#endif
#if defined(__clang__)
#define CHP_NOUNROLL _Pragma("clang loop unroll(disable)")
#else
#define CHP_NOUNROLL
#endif

#define CHIP_W_STATIC 7u
#define CHIP_W_ANIM 7u
#define CHIP_W_ANIM5 11u
#define CHIP_W_PWMP 12u
#define CHIP_W_PWMM 13u
#define CHIP_W_TABLE 14u
#define CHIP_W_PULSE 21u
#define CHIP_SPD_DIV 7u
#define CHIP_SPD_HZ_END 23u
#define CHIP_LFSR_INIT 0x7FFFF8u

static CHP_RAM uint16_t CHIP_HZ[16] = {10, 15, 20, 25, 30, 35, 40, 50, 60, 70, 80, 100, 120, 150, 200, 300};
static CHP_RAM uint16_t CHIP_SS_HZ[5] = {15, 30, 60, 120, 240};
static CHP_RAM uint8_t CHIP_DEN[7] = {2, 4, 8, 16, 32, 64, 128};

typedef struct { uint8_t n, w[6]; } chip_tbl_t;
static CHP_RAM chip_tbl_t CHIP_TBL[7] = {
    {2, {6, 2}},
    {3, {6, 6, 2}},
    {3, {2, 6, 2}},
    {4, {2, 6, 6, 2}},
    {3, {6, 4, 2}},
    {4, {6, 5, 4, 5}},
    {5, {6, 2, 6, 2, 5}},
};

typedef struct { uint8_t car, mod; uint16_t ratio[4]; } chip_ring_t;
static CHP_RAM chip_ring_t CHIP_RING[4] = {
    {0, 0, {512, 768, 1024, 768}},
    {2, 0, {768, 1280, 1792, 1280}},
    {4, 0, {512, 512, 768, 768}},
    {5, 2, {768, 1024, 1280, 1536}},
};

typedef struct {
    uint32_t ph[3];
    int32_t s[8];
} chp_voice_t;

static inline int32_t chp_mulq15(int32_t a, int32_t b) { return (a * b) >> 15; }
static inline int32_t chp_mulq16(int32_t a, uint32_t k)
{
    return (int32_t)(((a >> 16) * (int32_t)k) + (int32_t)(((uint32_t)(a & 0xFFFF) * k) >> 16));
}
static inline int32_t chp_clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

static inline int32_t chp_sine_i(uint32_t ph)
{
    uint32_t i = ph >> 22;
    int32_t a = SINE[i], b = SINE[(i + 1u) & 1023u];
    return a + (((b - a) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}

static inline int32_t chp_blep(uint32_t ph, uint32_t inc)
{
    uint32_t d = inc >> 15;
    int32_t x;
    if (!d)
        return 0;
    if (ph < inc) {
        x = (int32_t)(ph / d);
        return x + x - ((x * x) >> 15) - 32768;
    }
    if (ph > 0xFFFFFFFFu - inc) {
        x = -(int32_t)((0xFFFFFFFFu - ph) / d);
        return ((x * x) >> 15) + x + x + 32768;
    }
    return 0;
}

static inline int32_t chp_osc_saw(uint32_t ph, uint32_t inc)
{
    return ((int32_t)(ph >> 16) - 32768) - chp_blep(ph, inc);
}

static inline int32_t chp_osc_pulse(uint32_t ph, uint32_t inc, uint32_t pw)
{
    return (chp_osc_saw(ph, inc) - chp_osc_saw(ph + pw, inc)) >> 1;
}

static inline int32_t chp_osc_tri(uint32_t ph)
{
    int32_t s = (int32_t)(ph >> 15);
    return s < 65536 ? s - 32768 : 98303 - s;
}

static inline int32_t chp_softclip(int32_t x)
{
    int32_t a = x < 0 ? -x : x, i = a >> 8, y;
    if (i >= 256)
        y = TANH_Q15[256];
    else
        y = TANH_Q15[i] + (((TANH_Q15[i + 1] - TANH_Q15[i]) * (a & 255)) >> 8);
    return x < 0 ? -y : y;
}

static inline int32_t chp_soft_knee(int32_t y, int32_t k)
{
    int32_t a = y < 0 ? -y : y;
    if (a <= k)
        return y;
    a = k + (chp_softclip((a - k) * 2) >> 1);
    return y < 0 ? -a : a;
}

typedef struct { int32_t a1, a2, a3, k, ig; } chp_rsvf_t;
CHP_HOT static void chp_rsvf_coef(chp_rsvf_t *c, int32_t cut, int32_t res)
{
    int32_t i, g, k = RES_K[chp_clamp(res, 0, 127)];
    uint32_t den;
    cut = chp_clamp(cut, 0, 127 << 8);
    i = cut >> 8;
    g = (int32_t)RSVF_G[i] + (int32_t)(((int64_t)((int32_t)RSVF_G[i + 1] - (int32_t)RSVF_G[i]) * (cut & 255)) >> 8);
    den = (1u << 24) + (uint32_t)(((int64_t)g * (g + (k << 12))) >> 24);
    c->a1 = (int32_t)(0xFFFFFFFFu / (den >> 8)) << 8;
    c->a2 = (int32_t)(((int64_t)c->a1 * g) >> 24);
    c->a3 = (int32_t)(((int64_t)c->a2 * g) >> 24);
    c->k = k;
    c->ig = res <= 100 ? 4096 : 4096 - (chp_clamp(res, 0, 127) - 100) * 91;
}
static inline int32_t chp_rsvf_key(int32_t cut, int32_t m, int32_t key, int32_t pitch16)
{
    return (cut << 8) + m + (((pitch16 - 960) * key * 2411) >> 14);
}
static inline int32_t chp_rsvf_seed(int32_t res) { return res >= 119 ? 2000 << 8 : 0; }
static inline int32_t chp_rsvf_sat(int32_t x, int32_t k)
{
    int32_t a = x >> 8;
    if (a < 0 ? -a <= k : a <= k)
        return x;
    return chp_soft_knee(a, k) << 8;
}
static inline int32_t chp_rsvf_run(const chp_rsvf_t *c, int32_t in, int32_t *ic1, int32_t *ic2, uint32_t type)
{
    int32_t x = (in * c->ig) >> 4, v3 = x - *ic2, v1, v2;
    v1 = (int32_t)(((int64_t)c->a1 * *ic1 + (int64_t)c->a2 * v3) >> 24);
    v2 = *ic2 + (int32_t)(((int64_t)c->a2 * *ic1 + (int64_t)c->a3 * v3) >> 24);
    *ic1 = chp_rsvf_sat(2 * v1 - *ic1, 120000);
    *ic2 = chp_rsvf_sat(2 * v2 - *ic2, 6500);
    if (type == 0)
        return (v2 + 128) >> 8;
    if (type == 1)
        return (v1 + 128) >> 8;
    return (x - (int32_t)(((int64_t)v1 * c->k) >> 12) - v2 + 128) >> 8;
}

static inline uint32_t chip_lfsr(uint32_t r) { return ((r << 1) | (((r >> 22) ^ (r >> 17)) & 1u)) & 0x7FFFFFu; }
static inline int32_t chip_noise(uint32_t r)
{
    uint32_t b = (((r >> 20) & 1u) << 7) | (((r >> 18) & 1u) << 6) | (((r >> 14) & 1u) << 5) | (((r >> 11) & 1u) << 4) |
                 (((r >> 9) & 1u) << 3) | (((r >> 5) & 1u) << 2) | (((r >> 2) & 1u) << 1) | (r & 1u);
    return (int32_t)(b << 8) - 32768;
}
static inline int32_t chip_asym(uint32_t ph)
{
    uint32_t a = 0x60000000u, t = ph < a ? ph + ph / 3u : 0x80000000u + (ph - a) / 5u * 4u;
    return chp_sine_i(t);
}
CHP_HOT static int32_t chip_osc(uint32_t w, uint32_t ph, uint32_t inc, uint32_t pw, uint32_t lf)
{
    switch (w) {
    case 0: return chp_sine_i(ph);
    case 1: return chip_asym(ph);
    case 2: return chp_osc_tri(ph);
    case 3: return (chp_sine_i(ph) - chp_osc_saw(ph, inc)) >> 1;
    case 4: return chp_osc_saw(ph, inc);
    case 5: return chp_osc_pulse(ph, inc, 0x80000000u);
    case 6: return chip_noise(lf);
    default: return chp_osc_pulse(ph, inc, pw);
    }
}

CHP_HOT static void chip_wave_at(uint32_t wv, uint32_t st, uint32_t *w, uint32_t *pw, uint32_t *ring)
{
    uint32_t pct;
    *ring = 0;
    *pw = 0x80000000u;
    if (wv < CHIP_W_STATIC) {
        *w = wv;
    } else if (wv < CHIP_W_ANIM5) {
        *ring = 1u + (wv - CHIP_W_ANIM);
        *w = CHIP_RING[wv - CHIP_W_ANIM].car;
    } else if (wv == CHIP_W_ANIM5) {
        static CHP_RAM uint8_t A5[4] = {0, 2, 4, 5};
        *w = A5[st & 3u];
    } else if (wv == CHIP_W_PWMP || wv == CHIP_W_PWMM) {
        pct = wv == CHIP_W_PWMP ? 50u + 4u * (st % 13u) : 10u + 4u * (st % 11u);
        *w = 7;
        *pw = pct * (0xFFFFFFFFu / 100u);
    } else if (wv < CHIP_W_PULSE) {
        const chip_tbl_t *T = &CHIP_TBL[wv - CHIP_W_TABLE];
        *w = T->w[st < T->n ? st : T->n - 1u];
    } else {
        pct = wv - 20u;
        *w = 7;
        *pw = (pct > 99u ? 99u : pct) * (0xFFFFFFFFu / 100u);
    }
}

static inline uint32_t chip_period(uint32_t spd, uint32_t beat_smp, uint32_t *single)
{
    uint32_t hz;
    *single = 0;
    if (spd < CHIP_SPD_DIV)
        return beat_smp * 1024u / CHIP_DEN[spd];
    if (spd < CHIP_SPD_HZ_END) {
        hz = CHIP_HZ[spd - CHIP_SPD_DIV];
    } else {
        hz = CHIP_SS_HZ[(spd - CHIP_SPD_HZ_END) % 5u];
        *single = 1;
    }
    return chp_hz_period(hz);
}

static inline void chp_note_on(chp_voice_t *v, int32_t fres)
{
    v->ph[0] = v->ph[1] = 0;
    v->s[0] = 0;
    v->s[1] = 0;
    v->s[2] = (int32_t)CHIP_LFSR_INIT;
    v->s[4] = 1 << 24;
    v->s[5] = 0;
    v->s[6] = chp_rsvf_seed(fres);
}

static inline int32_t chp_amp(chp_voice_t *v, int32_t dec_p, int32_t adsr)
{
    v->s[4] -= chp_mulq16(v->s[4], ENV_EXP[dec_p & 127]);
    return chp_mulq15(adsr, v->s[4] >> 9);
}

/* Render one CTL-sample block into out[] (matching Mini-Tone's chip_render) */
CHP_HOT static void chp_render_block(chp_voice_t *v, const int16_t p[8], int32_t fcut, int32_t fres, int32_t fkey,
                                     uint32_t fty, uint32_t beat_smp, int32_t pitch16, int32_t cutoff_mod,
                                     int32_t amp0, int32_t amp1, int32_t *out, uint32_t n)
{
    int32_t tune = p[0], off[4], drive = p[7];
    uint32_t wv = (uint32_t)p[1], single, period = chip_period((uint32_t)p[2], beat_smp, &single), len = 1, i;
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], inc, acc = (uint32_t)v->s[0], st = (uint32_t)v->s[1], lf = (uint32_t)v->s[2];
    uint32_t w, pw, ring, step_note;
    int32_t fi1 = v->s[5], fi2 = v->s[6];
    uint32_t fon = fcut < 127 || fres > 0 || fty;
    chp_rsvf_t rf;
    if (!lf)
        lf = CHIP_LFSR_INIT;
    if (period < 256u)
        period = 256u;
    off[0] = 0;
    off[1] = p[4];
    off[2] = p[5];
    off[3] = p[6];
    while (len < 4u && off[len])
        len++;
    step_note = single ? (st < len ? st : len - 1u) : st % len;
    chip_wave_at(wv, st, &w, &pw, &ring);
    inc = chp_pitch_inc((uint32_t)chp_clamp(pitch16 + (tune + off[step_note]) * 16, 0, 2047));
    if (fon)
        chp_rsvf_coef(&rf, chp_rsvf_key(fcut, cutoff_mod, fkey, pitch16), fres);
    CHP_NOUNROLL
    for (i = 0; i < n; i++) {
        int32_t s, x, amp;
        uint32_t old = ph0;
        if (ring) {
            const chip_ring_t *R = &CHIP_RING[ring - 1u];
            s = chp_mulq15(chip_osc(w, ph0, inc, pw, lf), chip_osc(R->mod, ph1, inc, pw, lf));
            ph1 += (inc >> 8) * R->ratio[st & 3u];
        } else {
            s = chip_osc(w, ph0, inc, pw, lf);
        }
        ph0 += inc;
        if (w == 6u) {
            uint32_t c = ((ph0 >> 28) - (old >> 28)) & 15u;
            while (c--)
                lf = chip_lfsr(lf);
        }
        if (drive)
            s = chp_softclip(((s >> 2) * (int32_t)(256 + drive * 50)) >> 6);
        if (fon)
            s = chp_soft_knee(chp_rsvf_run(&rf, s >> 1, &fi1, &fi2, fty), 16000) << 1;
        x = (amp1 - amp0) * (int32_t)i;
        amp = amp0 + ((x + ((x >> 31) & (CTL - 1))) >> CTL_LOG2);
        out[i] = chp_mulq15(chp_mulq15(s, amp), VOICE_FS);
        acc += 256u;
        if (acc >= period) {
            acc -= period;
            if (st < 0xFFFFu)
                st++;
            else
                st = 0x8000u + (st & 3u);
            step_note = single ? (st < len ? st : len - 1u) : st % len;
            chip_wave_at(wv, st, &w, &pw, &ring);
            inc = chp_pitch_inc((uint32_t)chp_clamp(pitch16 + (tune + off[step_note]) * 16, 0, 2047));
        }
    }
    v->ph[0] = ph0;
    v->ph[1] = ph1;
    v->s[0] = (int32_t)acc;
    v->s[1] = (int32_t)st;
    v->s[2] = (int32_t)lf;
    v->s[5] = fi1;
    v->s[6] = fi2;
}
