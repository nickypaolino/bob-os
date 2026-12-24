/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 *
 * Elixir's tape echo (dmajka/elixir, GPL-3.0; commit in THIRD_PARTY_NOTICES.md), firmware/src/fxbus.c: TAPE and TAPE PP
 * (ping-pong), a loop at half rate. Theirs, but for this: the block is 32 samples, not 64; GLITCH, PITCH, BAND, FREEZE
 * and the global LFOs are left out; the memory is the caller's; the echoes come out alone, at full level; the line may
 * be shorter (ELX_TAPE_LEN). The same numbers: tests/fx/run.sh. */
#pragma once
#include "reverb.h"
#ifndef ELX_TAPE_LEN
#define ELX_TAPE_LEN 0x8000u                         /* half-rate samples, a power of two: 1.48 s, ping-pong 0.74 s */
#endif
#define TP_MIN (220u << 16)                          /* 10 ms at half rate */

typedef struct {
    int16_t line[ELX_TAPE_LEN];
    uint32_t w;                                      /* the write head (half-rate samples) */
    int32_t cur;                                     /* the delay now, Q16 half-rate samples (0: none yet) */
    int32_t prev[2];                                 /* the last half-rate echo (the upsampling) */
    int32_t hp[2], lp[2];                            /* the low cut's and the tone's states, Q8 */
    int32_t wow, wowt;                               /* WOW: the drift and its target, Q16 samples */
    uint32_t wown, flph, rng;
} elx_tape_t;
typedef struct {
    int32_t time;                                    /* Q16 half-rate samples: TP_MIN .. tape_max(pp) << 16 */
    int32_t fb, tone, wow;                           /* 0 .. 65536 (fb: to 115%; tone: 65536 open) */
    int32_t sat;                                     /* 0 .. 127 */
    int pp;                                          /* 1: ping-pong */
} elx_tape_set_t;

ELX_INL uint32_t tape_max(int pp) { return (pp ? ELX_TAPE_LEN >> 1 : ELX_TAPE_LEN) - 2u * BLOCK; }
ELX_INL int32_t tape_sat16(int32_t v) { return clamp32(v, -32768, 32767); }
/* 1.4: x / 27 as C's divide rounds (toward 0), exact for |x| < 2^24 (tape_sat's 4 u^3 stays under 442,368) */
ELX_INL int32_t div27(int32_t x) { return (int32_t)(((int64_t)x * 636291452) >> 34) - (x >> 31); }
/* the cubic soft clip (y = u - 4/27 u^3, flat at u = 1.5), its ceiling 32768 / g: x x g in, x 1/g out (gi: 2^32 / g) */
ELX_INL int32_t tape_sat(int32_t x, int32_t g, uint32_t gi)
{
    int32_t u = (int32_t)(((int64_t)x * g) >> 16), u3;
    u = u > 49152 ? 49152 : u < -49152 ? -49152 : u;
    u3 = (int32_t)(((int64_t)u * u) >> 15);
    u3 = (int32_t)(((int64_t)u3 * u) >> 15);
    u -= div27(u3 * 4);
    return (int32_t)(((int64_t)u * (int32_t)gi) >> 16);
}
/* one side round the loop: low cut, tone, feedback, onto the tape */
ELX_INL int16_t tape_loop(int32_t in, int32_t x, int32_t *hp, int32_t *lp, int32_t tone, int32_t fb, int32_t g, uint32_t gi)
{
    *hp += (int32_t)(((int64_t)1843 * ((x << 8) - *hp)) >> 16);   /* (~100 Hz: 1 - 0.9719) */
    x -= *hp >> 8;
    *lp += (int32_t)(((int64_t)tone * ((x << 8) - *lp)) >> 16);
    x = *lp >> 8;
    return (int16_t)tape_sat16(tape_sat(in + (int32_t)(((int64_t)x * fb) >> 16), g, gi));
}
/* pp 0: one line, the input summed; pp 1: each side's echo feeds the other */
ELX_INL void tape_run(const int pp, elx_tape_t *tp, const elx_tape_set_t *q, const int32_t *il, const int32_t *ir,
                      int32_t *ol, int32_t *or_)
{
    const uint32_t half = ELX_TAPE_LEN >> 1, mask = (pp ? half : ELX_TAPE_LEN) - 1u, lb = pp ? half : 0u;
    const int32_t g = 65536 + q->sat * 3 * 516;      /* (SATURATE: 1 .. 4) */
    const uint32_t gi = (uint32_t)(0xFFFFFFFFu / (uint32_t)g) + 1u;
    const int32_t fb = (int32_t)(((int64_t)q->fb * 75366) >> 16), tone = q->tone, tgt = q->time;   /* (to 115%) */
    const int32_t wowd = (int32_t)(((int64_t)q->wow * (40 << 16)) >> 16), fld = (int32_t)(((int64_t)q->wow * (3 << 16)) >> 16);
    int16_t *line = tp->line;
    int32_t cur = tp->cur ? tp->cur : tgt, wow = tp->wow, prev0 = tp->prev[0], prev1 = tp->prev[1];
    int32_t hp0 = tp->hp[0], lp0 = tp->lp[0];
    uint32_t i, w = tp->w & mask, flph = tp->flph;
    for (i = 0; i < BLOCK; i += 2u) {
        int32_t d, e0s, e1s;
        cur += (tgt - cur) >> 11;                    /* (the glide: ~90 ms) */
        if (++tp->wown >= 4096u) {                   /* WOW: a new drift every ~0.19 s */
            tp->wown = 0;
            tp->rng = tp->rng * 1664525u + 1013904223u;
            tp->wowt = (int32_t)(((int64_t)((int32_t)((tp->rng >> 8) & 0xFFFFu) - 32768) * wowd) >> 15);
        }
        wow += (tp->wowt - wow) >> 11;
        flph += 1168730u;                            /* (~6 Hz at 22.05 kHz) */
        d = cur + wow + (int32_t)(((int64_t)sine_at(flph) * fld) >> 15);
        d = clamp32(d, (int32_t)(2u << 16), (int32_t)(mask << 16));
        {   /* the line d (Q16) behind the head */
            uint32_t p = (w << 16) - (uint32_t)d, ri = (p >> 16) & mask, f = p & 0xFFFFu, rj = (ri + 1u) & mask;
            int32_t x0 = line[lb + ri], x1 = line[lb + rj];
            e0s = x0 + (int32_t)(((int64_t)(x1 - x0) * (int32_t)f) >> 16);
            if (pp) {
                x0 = line[ri];
                x1 = line[rj];
                e1s = x0 + (int32_t)(((int64_t)(x1 - x0) * (int32_t)f) >> 16);
            } else {
                e1s = e0s;
            }
        }
        {
            int32_t in0 = (il[i] + il[i + 1u]) >> 1, in1 = (ir[i] + ir[i + 1u]) >> 1;
            if (!pp)
                in0 = tape_sat16(in0 + in1);
            line[lb + w] = tape_loop(in0, e1s, &hp0, &lp0, tone, fb, g, gi);
            if (pp)
                line[w] = tape_loop(in1, e0s, &tp->hp[1], &tp->lp[1], tone, fb, g, gi);
        }
        w = (w + 1u) & mask;
        /* back up to the full rate: halfway, then the new */
        ol[i] = (prev0 + e0s) >> 1;
        ol[i + 1u] = e0s;
        or_[i] = (prev1 + e1s) >> 1;
        or_[i + 1u] = e1s;
        prev0 = e0s;
        prev1 = e1s;
    }
    tp->cur = cur;
    tp->wow = wow;
    tp->prev[0] = prev0;
    tp->prev[1] = prev1;
    tp->hp[0] = hp0;
    tp->lp[0] = lp0;
    tp->w = w;
    tp->flph = flph;
}
static __attribute__((noinline)) ELX_RAM void tape_mono(elx_tape_t *tp, const elx_tape_set_t *q, const int32_t *il,
                                                        const int32_t *ir, int32_t *ol, int32_t *or_)
{
    tape_run(0, tp, q, il, ir, ol, or_);
}
static __attribute__((noinline)) ELX_RAM void tape_pp(elx_tape_t *tp, const elx_tape_set_t *q, const int32_t *il,
                                                      const int32_t *ir, int32_t *ol, int32_t *or_)
{
    tape_run(1, tp, q, il, ir, ol, or_);
}
