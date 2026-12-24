/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 fc79
 *
 * The master's filter out of Drumtonic (fc79/drumtonic, GPL-3.0; commit in THIRD_PARTY_NOTICES.md), firmware/src/fx.c,
 * as it is there, but for this: its state and settings are the caller's, so there can be more than one; it glides every
 * 32 frames, not 64, at the same speed; one side is allowed. The same numbers: tests/fx/run.sh. */
#pragma once
#include <stdint.h>
#ifndef FX_FILTER_RAM
#define FX_FILTER_RAM
#endif
#define FX_SR 44100.0f
#define FX_F_TOP 14.287712f                     /* log2(20000): the low-pass's open end */
#define FX_F_BOT 4.321928f                      /* log2(20): the high-pass's */
typedef struct { int32_t f_mode; float f_oct, f_k; } fx_filter_set_t;   /* 0 off, 1 LP, 2 HP; log2 of Hz; RESO's k */
typedef struct {
    float s1[2], s2[2], s3[2], s4[2];           /* the filter's state, its two stages, L and R */
    int32_t fm;                                 /* what runs now */
    float foct, fk;
} fx_filter_t;
static inline __attribute__((always_inline)) float fx_absf(float x) { return x < 0.0f ? -x : x; }
static inline __attribute__((always_inline)) float fx_exp2(float x)                   /* 2^x, x in about -60..60 */
{
    union { float f; int32_t i; } u;
    float fl = (float)(int32_t)x, f;
    if (x < fl) fl -= 1.0f;
    f = x - fl;
    u.f = 1.0f + f * (0.6951786f + f * (0.2261792f + f * 0.0780463f));
    u.i += (int32_t)fl * 8388608;              /* the exponent: fl << 23 (a shift of a negative is undefined) */
    return u.f;
}

/* The master's filter: two state-variable filters (TPT) in a row, both sides: 24 dB an octave; the first a fixed Q 0.54,
 * the second RESO's (at 0 a Butterworth). The user, 2026-11-26: its knob's steps were heard and OFF clicked. Now its
 * cutoff and RESO glide to the knob's, ~15 ms, set every FX_FCH frames (the loop inside the same as before: a branch or
 * more work in a hot loop costs the FM-1 CPU); leaving LP or HP it first opens up (LP to 20 kHz, HP to 20 Hz), then
 * fades to the dry sound over FX_FCH frames; coming in from OFF it starts open, from silence, faded in, and closes to
 * the knob. */
#define FX_FCH 32u                              /* (theirs: 64) */
#define FX_F_A 0.0471f                          /* the glide a chunk: 1 - e^(-0.725 ms / 15 ms) (theirs: 0.092) */
/* One frame through both filters: in X, out to Y (a macro, so the loop compiles as it did before it was shared). */
#define FX_F_STEP(X, Y) do { \
        float hpo = ((X) - (g + k1) * s1 - s2) * a1, bp = g * hpo + s1, lpo = g * bp + s2, y_; \
        s1 = g * hpo + bp; \
        s2 = g * bp + lpo; \
        y_ = lp ? lpo : hpo; \
        hpo = (y_ - (g + k) * s3 - s4) * a2; bp = g * hpo + s3; lpo = g * bp + s4; \
        s3 = g * hpo + bp; \
        s4 = g * bp + lpo; \
        (Y) = lp ? lpo : hpo; \
    } while (0)
static __attribute__((noinline)) FX_FILTER_RAM void fx_filter(fx_filter_t *fx, const fx_filter_set_t *fx_p, float *l, float *r, uint32_t n)
{
    const float k1 = 1.8478f;
    const uint32_t nc = r ? 2u : 1u;            /* (ours: r 0 for one side) */
    uint32_t b, i, c;
    if (!fx->fm && !fx_p->f_mode) return;
    for (b = 0; b < n; b += FX_FCH) {
        const uint32_t m = n - b < FX_FCH ? n - b : FX_FCH;
        int32_t fade = 0;                       /* 1: in from the dry, -1: out to it */
        float w, g, k, a1, a2;
        int lp;
        if (fx->fm && fx_p->f_mode != fx->fm) {   /* leaving: open up, then out */
            const float open = fx->fm == 1 ? FX_F_TOP : FX_F_BOT;
            fx->foct += (open - fx->foct) * FX_F_A;
            if (fx_absf(open - fx->foct) < 0.05f) fade = -1;
        } else if (!fx->fm) {                    /* coming in */
            fx->fm = fx_p->f_mode;
            fx->foct = fx->fm == 1 ? FX_F_TOP : FX_F_BOT;
            fx->fk = fx_p->f_k;
            for (c = 0; c < 2u; c++) fx->s1[c] = fx->s2[c] = fx->s3[c] = fx->s4[c] = 0.0f;
            fade = 1;
        } else {
            fx->foct += (fx_p->f_oct - fx->foct) * FX_F_A;
            fx->fk += (fx_p->f_k - fx->fk) * FX_F_A;
        }
        w = 3.14159265f * fx_exp2(fx->foct) / FX_SR;
        g = w < 1.4f ? w * (1.0f + w * w * (1.0f / 3.0f)) : 1.4f * 1.65f;   /* ~tan(w) */
        k = fx->fk;
        a1 = 1.0f / (1.0f + g * (g + k1));
        a2 = 1.0f / (1.0f + g * (g + k));
        lp = fx->fm == 1;
        for (c = 0; c < nc; c++) {
            float *x = (c ? r : l) + b, s1 = fx->s1[c], s2 = fx->s2[c], s3 = fx->s3[c], s4 = fx->s4[c];
            if (!fade) {
                for (i = 0; i < m; i++) FX_F_STEP(x[i], x[i]);
            } else {                            /* (a straight line over the chunk: the filtered from 0 to 1, or back;
                                                 * its own loop, so the plain one stays as it was and no buffer) */
                const float d = 1.0f / (float)m;
                for (i = 0; i < m; i++) {
                    const float dry = x[i], t = (float)(fade > 0 ? i + 1u : m - 1u - i) * d;
                    float wet;
                    FX_F_STEP(dry, wet);
                    x[i] = dry + (wet - dry) * t;
                }
            }
            fx->s1[c] = fx_absf(s1) < 1e-20f ? 0.0f : s1;
            fx->s2[c] = fx_absf(s2) < 1e-20f ? 0.0f : s2;
            fx->s3[c] = fx_absf(s3) < 1e-20f ? 0.0f : s3;
            fx->s4[c] = fx_absf(s4) < 1e-20f ? 0.0f : s4;
        }
        if (fade < 0) {                         /* (out: off from the next chunk; a new mode comes in then) */
            fx->fm = 0;
            if (!fx_p->f_mode) break;
        }
    }
}
