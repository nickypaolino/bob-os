/* SPDX-License-Identifier: GPL-3.0-only
 * Clipper MACRO engine (github.com/isod89/clipper-fm1 7bc15a9, GPL-3.0-only)
 * Copyright (C) 2026 3dSam (Clipper), Leo Kuroshita (@kurogedelic), Hugelton Instruments.
 * Verbatim DSP extracted from firmware/src/{dsp.c,eng_acid.c,eng_hybrid.c,eng_strings.c,eng_macro.c}.
 * Expects host wrapper to provide: CTL (32), CTL_LOG2 (5), VOICE_FS (24000), SINE[1025], TANH_Q15[257],
 * SVF_G[128], DECAY_K[128], and optional MAC_HOT / MAC_RAM qualifiers. */
#pragma once
#include <stdint.h>

#ifndef MAC_HOT
#define MAC_HOT
#endif
#ifndef MAC_RAM
#define MAC_RAM
#endif
#if defined(__clang__)
#define MAC_NOUNROLL _Pragma("clang loop unroll(disable)")
#else
#define MAC_NOUNROLL
#endif

static inline int32_t mac_mulq15(int32_t a, int32_t b) { return (a * b) >> 15; }
static inline int32_t mac_clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

static inline int32_t mac_sine_i(uint32_t ph)
{
    uint32_t i = ph >> 22;
    int32_t a = SINE[i], b = SINE[(i + 1u) & 1023u];
    return a + (((b - a) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}

MAC_HOT static int32_t mac_blep(uint32_t ph, uint32_t inc)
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

static inline int32_t mac_hy_saw(uint32_t ph, uint32_t inc)
{
    int32_t s = (int32_t)(ph >> 16) - 32768;
    if (ph + inc < (inc << 1))
        s -= mac_blep(ph, inc);
    return s;
}

static inline int32_t mac_str_reg(uint32_t ph, uint32_t inc, int32_t x)
{
    int32_t a = mac_hy_saw(ph, inc);
    return x ? a + mac_mulq15(((a - mac_hy_saw(ph + 0x80000000u, inc)) >> 1) - a, x) : a;
}

static inline int32_t mac_softclip(int32_t x)
{
    int32_t a = x < 0 ? -x : x, i = a >> 8, y;
    if (i >= 256)
        y = TANH_Q15[256];
    else
        y = TANH_Q15[i] + (((TANH_Q15[i + 1] - TANH_Q15[i]) * (a & 255)) >> 8);
    return x < 0 ? -y : y;
}

static inline int32_t mac_soft_knee(int32_t y, int32_t k)
{
    int32_t a = y < 0 ? -y : y;
    if (a <= k)
        return y;
    a = k + (mac_softclip((a - k) * 2) >> 1);
    return y < 0 ? -a : a;
}

static inline uint32_t mac_noise32(int32_t *st)
{
    uint32_t s = (uint32_t)*st;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    *st = (int32_t)s;
    return s;
}

typedef struct { int32_t a1, a2, a3; } mac_tsvf_t;
MAC_HOT static void mac_tsvf_coef(mac_tsvf_t *c, int32_t cut, int32_t reso)
{
    int32_t i, g, den, k = 8192 - reso * 7600 / 127;
    cut = mac_clamp(cut, 0, 127 << 8);
    i = cut >> 8;
    g = SVF_G[i];
    if (i < 127)
        g += ((SVF_G[i + 1] - g) * (cut & 255)) >> 8;
    den = 4096 + ((g * (g + k)) >> 12);
    c->a1 = (int32_t)((4096u << 13) / (uint32_t)den);
    c->a2 = (c->a1 * g) >> 12;
    c->a3 = (c->a2 * g) >> 12;
}

static inline int32_t mac_tsvf_lp(const mac_tsvf_t *c, int32_t in, int32_t *ic1, int32_t *ic2)
{
    int32_t v3 = in - *ic2;
    int32_t v1 = (c->a1 * *ic1 + c->a2 * v3) >> 13;
    int32_t v2 = *ic2 + ((c->a2 * *ic1 + c->a3 * v3) >> 13);
    *ic1 = mac_clamp(2 * v1 - *ic1, -150000, 150000);
    *ic2 = mac_clamp(2 * v2 - *ic2, -150000, 150000);
    return v2;
}

typedef struct { int32_t a1, a2, a3, k; } mac_hsvf_t;
static inline void mac_hsvf_coef(mac_hsvf_t *c, int32_t cut, int32_t k)
{
    int32_t i, g, den;
    cut = mac_clamp(cut, 0, 127 << 8);
    i = cut >> 8;
    g = SVF_G[i];
    if (i < 127)
        g += ((SVF_G[i + 1] - g) * (cut & 255)) >> 8;
    den = 4096 + ((g * (g + k)) >> 12);
    c->a1 = (int32_t)((4096u << 13) / (uint32_t)den);
    c->a2 = (c->a1 * g) >> 12;
    c->a3 = (c->a2 * g) >> 12;
    c->k = k;
}

static inline int32_t mac_hy_damp(int32_t res) { return 8192 - mac_clamp(res, 0, 127) * 7600 / 127; }

static inline int32_t mac_hsvf_sat(int32_t x)
{
    int32_t a = x < 0 ? -x : x;
    if (a <= 96000)
        return x;
    a = 96000 + ((mac_softclip(((a - 96000) * 155) >> 8) * 54000) >> 15);
    return x < 0 ? -a : a;
}

MAC_HOT static void mac_hsvf_bp(const mac_hsvf_t *c, int32_t *x, uint32_t n, int32_t *st)
{
    int32_t ic1 = st[0], ic2 = st[1], a1 = c->a1, a2 = c->a2, a3 = c->a3;
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t in = x[i], v3 = in - ic2;
        int32_t v1 = (a1 * ic1 + a2 * v3) >> 13;
        int32_t v2 = ic2 + ((a2 * ic1 + a3 * v3) >> 13);
        ic1 = mac_hsvf_sat(2 * v1 - ic1);
        ic2 = mac_hsvf_sat(2 * v2 - ic2);
        x[i] = v1;
    }
    st[0] = ic1;
    st[1] = ic2;
}

static inline int32_t mac_acid_block_k(uint32_t idx)
{
    uint32_t k = DECAY_K[idx & 127u], i;
    for (i = 0; i < CTL_LOG2; i++)
        k = (k * k) >> 16;
    return (int32_t)k;
}

static MAC_RAM int8_t MAC_CHORD[11][4] = {
    {0, 12, -12, 24}, {0, 7, 12, 19}, {0, 5, 7, 12}, {0, 3, 7, 12}, {0, 3, 7, 10},
    {0, 3, 10, 14}, {0, 3, 10, 17}, {0, 4, 9, 14}, {0, 4, 11, 14}, {0, 4, 7, 11},
    {0, 4, 7, 12},
};
static MAC_RAM uint32_t MAC_SEMI[49] = {
    32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386, 61858, 65536, 69433, 73562, 77936,
    82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715, 131072, 138866, 147123, 155872, 165140, 174960,
    185364, 196386, 208064, 220436, 233544, 247431, 262144, 277732, 294247, 311744, 330281, 349920, 370728, 392772,
    416128, 440872, 467088, 494862, 524288,
};
enum { MAC_VA, MAC_VE, MAC_VI, MAC_VO, MAC_VU, MAC_VW, MAC_VY, MAC_VM };
static MAC_RAM uint16_t MAC_VOWEL[8][3] = {
    {16527, 18602, 22775}, {14869, 21313, 22859}, {11377, 22446, 23862}, {15246, 17253, 22711},
    {11922, 17435, 22332}, {11922, 15926, 22239}, {10978, 22239, 23845}, {10978, 18156, 22689},
};
static MAC_RAM uint8_t MAC_WORD[8][6] = {
    {2, MAC_VA, MAC_VI}, {2, MAC_VA, MAC_VU}, {2, MAC_VO, MAC_VI}, {2, MAC_VU, MAC_VA},
    {3, MAC_VW, MAC_VA, MAC_VU}, {3, MAC_VY, MAC_VE, MAC_VA},
    {5, MAC_VA, MAC_VE, MAC_VI, MAC_VO, MAC_VU}, {4, MAC_VM, MAC_VA, MAC_VM, MAC_VA},
};

typedef struct {
    uint32_t ph[3];
    int32_t s[8];
} mac_voice_t;

static inline uint32_t *mac_ph(mac_voice_t *v, uint32_t k) { return k < 3u ? &v->ph[k] : (uint32_t *)&v->s[k - 1u]; }
static inline uint32_t mac_inc(uint32_t inc, int32_t semi)
{
    return (uint32_t)(((uint64_t)inc * MAC_SEMI[mac_clamp(semi, -12, 36) + 12]) >> 16);
}

static inline void mac_note_on(mac_voice_t *v, int32_t model, int fresh)
{
    uint32_t k;
    if ((model & 3) == 3) {
        v->s[6] = 0;
        if (fresh)
            for (k = 0; k < 6u; k++)
                v->s[k] = 0;
    } else if (fresh) {
        for (k = 0; k < 3u; k++)
            v->ph[k] = k * 0x2E8BA2E9u;
        for (k = 2; k < 7u; k++)
            v->s[k] = (int32_t)(k * 0x1D89D89Du);
        v->s[0] = v->s[1] = 0;
    }
    v->s[7] = 32767;
}

MAC_HOT static void mac_chord(mac_voice_t *v, int32_t *acc, uint32_t n, uint32_t inc, int32_t harm, int32_t timb, int32_t morph)
{
    const int8_t *c = MAC_CHORD[harm * 11 / 128];
    int32_t inv = timb * 5 / 128, x = morph * 258;
    uint32_t j, i;
    for (j = 0; j < 4u; j++) {
        uint32_t *pp = mac_ph(v, j), ph = *pp, in = mac_inc(inc, c[j] + ((int32_t)j < inv ? 12 : 0));
        if (in > 0x70000000u)
            continue;
        for (i = 0; i < n; i++, ph += in)
            acc[i] += mac_mulq15(mac_str_reg(ph, in, x), 10923);
        *pp = ph;
    }
}

MAC_HOT static void mac_swarm(mac_voice_t *v, int32_t *acc, uint32_t n, uint32_t inc, uint32_t t, int32_t harm, int32_t timb, int32_t morph)
{
    uint32_t j, i;
    int32_t x = morph * 258;
    for (j = 0; j < 8u; j++) {
        int32_t base = (2 * (int32_t)j - 7) * harm * 100 / (7 * 127);
        int32_t dr = (mac_sine_i(t * (300000u + j * 97001u) + j * 0x2468ACE1u) * timb) >> 16;
        int32_t fq = (base + (dr * harm) / 127) * 38;
        uint32_t *pp = mac_ph(v, j), ph = *pp, in = inc + (uint32_t)(((int64_t)(int32_t)inc * fq) >> 16);
        for (i = 0; i < n; i++, ph += in) {
            int32_t a = mac_hy_saw(ph, in);
            acc[i] += mac_mulq15(x ? a + mac_mulq15(mac_sine_i(ph) - a, x) : a, 7000);
        }
        *pp = ph;
    }
}

MAC_HOT static void mac_additive(mac_voice_t *v, int32_t *acc, uint32_t n, uint32_t inc, int32_t harm, int32_t timb, int32_t morph)
{
    int32_t a[16], c = 256 + harm * 15 * 256 / 127, w = 154 + timb * 6 * 256 / 127, sum = 0, g;
    uint32_t h, i, ph0 = v->ph[0];
    MAC_NOUNROLL
    for (h = 1; h <= 16u; h++) {
        int32_t d = (((int32_t)h << 8) - c) * 256 / w;
        a[h - 1] = (int32_t)(2147418112u / (uint32_t)(65536 + d * d));
        if (h > 1u)
            a[h - 1] = mac_mulq15(a[h - 1], (h & 1u) ? mac_clamp(2 * (127 - morph) * 129, 0, 32767)
                                                     : mac_clamp(2 * morph * 129, 0, 32767));
        if (inc && h > 0x73333333u / inc)
            a[h - 1] = 0;
        sum += a[h - 1];
    }
    g = sum > 0 ? (int32_t)(29491u * 32768u / (uint32_t)sum) : 0;
    MAC_NOUNROLL
    for (h = 1; h <= 16u; h++) {
        int32_t ah = mac_mulq15(a[h - 1], g);
        uint32_t ph = ph0 * h, in = inc * h;
        if (ah < 100)
            continue;
        for (i = 0; i < n; i++, ph += in)
            acc[i] += mac_mulq15(mac_sine_i(ph), ah);
    }
    v->ph[0] = ph0 + inc * n;
}

MAC_HOT static void mac_speech(mac_voice_t *v, int32_t *acc, uint32_t n, uint32_t inc, int32_t harm, int32_t timb, int32_t morph)
{
    int32_t src[CTL], b[CTL];
    const uint8_t *w = MAC_WORD[harm * 8 / 128];
    uint32_t nv = w[0], i, k, seg;
    int32_t pos, fr, f[3];
    mac_hsvf_t c;
    for (k = 0; k < 6u; k++)
        v->s[k] = mac_clamp(v->s[k], -150000, 150000);
    if (morph < 64)
        pos = morph * 65535 / 63;
    else {
        pos = mac_clamp(v->s[6], 0, 65535) + (morph - 63) * 12;
        if (pos > 65535)
            pos = 65535;
        v->s[6] = pos;
    }
    seg = (uint32_t)pos * (nv - 1u) >> 16;
    fr = (int32_t)(((uint32_t)pos * (nv - 1u)) & 0xFFFFu);
    for (k = 0; k < 3u; k++) {
        int32_t a = MAC_VOWEL[w[1 + seg]][k], z = MAC_VOWEL[w[1 + (seg + 1u < nv ? seg + 1u : seg)]][k];
        f[k] = a + (int32_t)(((int64_t)(z - a) * fr) >> 16) + (timb - 64) * 28;
    }
    {
        uint32_t ph = v->ph[0];
        int32_t lp = (int32_t)v->ph[2], nz = (int32_t)v->ph[1] | 1;
        for (i = 0; i < n; i++, ph += inc) {
            lp += (mac_hy_saw(ph, inc) - lp) >> 1;
            src[i] = (lp >> 2) + (((int32_t)(mac_noise32(&nz) >> 20) - 2048) >> 1);
        }
        v->ph[0] = ph;
        v->ph[2] = (uint32_t)lp;
        v->ph[1] = (uint32_t)nz;
    }
    MAC_NOUNROLL
    for (k = 0; k < 3u; k++) {
        static MAC_RAM int32_t G[3] = {4 * 592, 4 * 355, 4 * 207};
        MAC_NOUNROLL
        for (i = 0; i < n; i++)
            b[i] = src[i];
        mac_hsvf_coef(&c, f[k], mac_hy_damp(127));
        mac_hsvf_bp(&c, b, n, &v->s[2 * k]);
        MAC_NOUNROLL
        for (i = 0; i < n; i++)
            acc[i] += (b[i] * G[k]) >> 12;
    }
}

/* Render one CTL-sample block into Q15-ish int32 out[] (before VOICE_FS / amp scaling, matching Clipper's macro_render) */
MAC_HOT static void mac_render_block(mac_voice_t *v, const int16_t p[8], uint32_t mac_t, uint32_t inc,
                                     int32_t cutoff_mod, int32_t amp0, int32_t amp1, int32_t *out, uint32_t n)
{
    int32_t acc[CTL];
    uint32_t model = (uint32_t)p[0] & 3u, i;
    int32_t env = v->s[7], lpg = p[7] * 258, shut, gain, cut;
    if (n > CTL)
        return;
    env = (int32_t)(((int64_t)env * mac_acid_block_k(30u + (uint32_t)p[6] * 3u / 4u)) >> 16);
    v->s[7] = env;
    shut = mac_mulq15(lpg, 32767 - env);
    gain = 32767 - shut;
    MAC_NOUNROLL
    for (i = 0; i < n; i++)
        acc[i] = 0;
    switch (model) {
    case 0: mac_chord(v, acc, n, inc, p[1], p[2], p[3]); break;
    case 1: mac_swarm(v, acc, n, inc, mac_t, p[1], p[2], p[3]); break;
    case 2: mac_additive(v, acc, n, inc, p[1], p[2], p[3]); break;
    default: mac_speech(v, acc, n, inc, p[1], p[2], p[3]); break;
    }
    if (model != 3u) {
        int32_t ic1 = v->s[0], ic2 = v->s[1];
        mac_tsvf_t flt;
        cut = (p[4] << 8) + cutoff_mod - ((shut * 10767) >> 15);
        mac_tsvf_coef(&flt, cut, p[5]);
        for (i = 0; i < n; i++)
            acc[i] = mac_tsvf_lp(&flt, acc[i] >> 1, &ic1, &ic2) << 1;
        v->s[0] = ic1;
        v->s[1] = ic2;
    }
    MAC_NOUNROLL
    for (i = 0; i < n; i++) {
        int32_t x = (amp1 - amp0) * (int32_t)i;
        int32_t amp = amp0 + ((x + ((x >> 31) & (CTL - 1))) >> CTL_LOG2);
        int32_t y = acc[i] >> 1;
        if (y > 16000 || y < -16000)
            y = mac_soft_knee(y, 16000);
        out[i] = mac_mulq15(mac_mulq15(mac_mulq15(y << 1, gain), amp), VOICE_FS) << 2;
    }
}
