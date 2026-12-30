/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments (Felucca, whose fx.c this is out of)
 * Copyright (C) 2026 Stephane Schmitz (Mini-Tone, whose ELEK it is)
 *
 * ELEK, the reverb of Mini-Tone (eldontyrellcorp/Mini-Tone 6803c6c, version 1.0.5, GPL-3.0-only), firmware/src/fx.c and two
 * tables of its tools/gen_tables.py. Theirs, comments and all, but for this: the memory is the caller's (ek_mem), so another
 * reverb can have it; the pre-delay's ring is as long as our PRE needs; names carry EK_ / ek_; and VOL's product is taken in
 * 64 bits. In 32 (their mulq15) it turns over once the eight lines add up to 0.85 of full scale, a crackle on loud sounds;
 * below that the two are the same number. tests/elek/run.sh compares this with the untouched file, sample for sample. */
#pragma once
#include <stdint.h>
#ifndef EK_SMALL                                 /* (bobOS: a function built for size) */
#define EK_SMALL
#endif
#ifndef EK_RAM
#define EK_RAM
#endif
#define EK_INL static inline __attribute__((always_inline))
#define EK_BLOCK 32u
enum { RV_PRE, RV_DEC, RV_FRQ, RV_GAIN, RV_HPF, RV_LPF, RV_VOL, RV_N };      /* 0 .. 127 (PRE ms) */
static int16_t rvx_p[RV_N] = {15, 105, 90, 64, 20, 127, 100};
EK_INL int32_t ek_mul(int32_t a, int32_t b) { return (a * b) >> 15; }
EK_INL int32_t ek_vol(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 15); }
EK_INL int32_t ek_clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
/* 1 ms .. 10 s in tenths of a ms, and 30 Hz .. 16 kHz, both by equal steps */
static const uint32_t EK_TIME_MS_X10[128] = {
    10, 11, 12, 12, 13, 14, 15, 17, 18, 19,
    21, 22, 24, 26, 28, 30, 32, 34, 37, 40,
    43, 46, 49, 53, 57, 61, 66, 71, 76, 82,
    88, 95, 102, 109, 118, 127, 136, 146, 157, 169,
    182, 196, 210, 226, 243, 261, 281, 302, 325, 349,
    376, 404, 434, 467, 502, 540, 580, 624, 671, 722,
    776, 834, 897, 964, 1037, 1115, 1199, 1289, 1386, 1490,
    1602, 1723, 1852, 1992, 2141, 2303, 2476, 2662, 2862, 3077,
    3309, 3558, 3825, 4113, 4423, 4755, 5113, 5497, 5911, 6355,
    6834, 7348, 7900, 8494, 9133, 9820, 10559, 11353, 12207, 13125,
    14113, 15174, 16315, 17543, 18862, 20281, 21806, 23447, 25210, 27106,
    29145, 31337, 33695, 36229, 38954, 41884, 45034, 48422, 52064, 55980,
    60190, 64718, 69586, 74820, 80447, 86498, 93004, 100000,
};
static const uint16_t EK_CUTOFF_HZ[128] = {
    30, 32, 33, 35, 37, 38, 40, 42, 45, 47, 49, 52,
    54, 57, 60, 63, 66, 70, 73, 77, 81, 85, 89, 94,
    98, 103, 108, 114, 120, 126, 132, 139, 146, 153, 161, 169,
    178, 187, 196, 206, 217, 228, 239, 251, 264, 278, 292, 306,
    322, 338, 355, 373, 392, 412, 433, 455, 478, 502, 528, 555,
    583, 612, 643, 676, 710, 746, 784, 824, 865, 909, 955, 1004,
    1055, 1108, 1164, 1223, 1285, 1351, 1419, 1491, 1566, 1646, 1729, 1817,
    1909, 2006, 2107, 2214, 2326, 2444, 2568, 2698, 2835, 2979, 3130, 3289,
    3455, 3630, 3814, 4008, 4211, 4424, 4648, 4884, 5132, 5392, 5665, 5952,
    6254, 6571, 6904, 7254, 7621, 8008, 8414, 8840, 9288, 9759, 10253, 10773,
    11319, 11893, 12496, 13129, 13794, 14494, 15228, 16000,
};

/* ELEK (G_RTYPE 3): a reverb in the manner of the Elektron send reverbs (Digitone, Syntakt: PRE, DEC, FRQ, GAIN, HPF,
 * LPF, VOL), as their manuals describe it; Felucca's own implementation. A feedback delay network of eight lines
 * (mutually prime lengths, 27 .. 69 ms) mixed by a Hadamard matrix, at half the rate (22.05 kHz) like HALL, in front
 * of it the send's high-pass (HPF) and low-pass (LPF), the pre-delay (PRE, up to 190 ms, in ROOM's comb buffer) and
 * two allpass diffusers. DEC is the reverb time (RT60: every line's gain is set from its length, the decay is the
 * same at every frequency); 127 is infinite. In every line's loop the high band above FRQ is scaled by GAIN (a high
 * shelf in the feedback: 127 leaves it, 0 takes it out of the tail at each pass), the way to a bright or a dark room.
 * VOL is the return. The stereo is HALL's (left and right sums of the lines, the difference in rev_side).
 * The values (rvx_p; MENU > FX > ELEK REV pages) are the sound's of the device, kept with the settings, not the project. */
#define EK_NL 8u
#define EK_NC (EK_BLOCK / 2u)
#ifndef EK_PRE_N
#define EK_PRE_N 704u                    /* (theirs 4937, 190 ms: ours stays at PRE 15) */
#endif
#define EK_OUT 3                         /* the outputs' gain, to the level of HALL's tail at VOL 100 */
static const uint16_t EK_LEN[EK_NL] = {601, 727, 859, 997, 1129, 1259, 1399, 1523};   /* half-rate samples */
static const uint16_t EK_AP[2] = {113, 241};
static const int8_t EK_SGN[EK_NL] = {1, 1, -1, 1, -1, -1, 1, -1};
_Static_assert(601 + 727 + 859 + 997 + 1129 + 1259 + 1399 + 1523 == 8494, "ELEK's lines");
typedef struct { int16_t pre[EK_PRE_N], ap[113 + 241], line[8494]; } ek_mem_t;
static ek_mem_t *ek_mem;                 /* the caller's: another reverb may have it */
static int32_t ek_side[EK_BLOCK];        /* their rev_side: left is out + side, right out - side */
static struct {                          /* ELEK's state (in the pool) */
    uint16_t i[EK_NL], d[2], pi;         /* the lines', diffusers' and pre-delay's write indices */
    int32_t hp, lp, sh[EK_NL], x, m, s;  /* the input high-pass and low-pass, the lines' shelves, the send's last sample, the last mid and side */
    int32_t hpe, lpe, she[EK_NL];        /* the one-poles' steps' remainders (Q15): no offset is left in a loop */
    int16_t g[EK_NL];                    /* the lines' gains / sqrt(8), Q15 */
    int16_t dec;                         /* DEC + 1 the gains are for, 0 none yet */
} ek;

/* 2^-y of y Q16 (y >= 0), Q15 */
EK_INL int32_t ek_pow2m(uint32_t y)
{
    int32_t f = (int32_t)(y & 0xFFFFu) >> 1, f2 = (f * f) >> 15, f3 = (f2 * f) >> 15, f4 = (f3 * f) >> 15, p;
    uint32_t ip = y >> 16;
    p = 32768 - ((22713 * f) >> 15) + ((7872 * f2) >> 15) - ((1819 * f3) >> 15) + ((315 * f4) >> 15);
    return ip >= 16u ? 0 : p >> ip;
}
/* the gain of a line of len samples (half rate) for a reverb time of rt ms: 60 dB down in rt, Q15 */
EK_INL int32_t ek_gain(uint32_t len, uint32_t rt)
{
    uint32_t x = len * 2566u / (rt >> 3);                  /* 6.9078 len / (22.05 rt), Q16: 20532 len / rt (ms) = 2566 len / (rt / 8) */
    if (x > 524288u)
        return 0;
    return ek_pow2m(((x >> 2) * 23637u) >> 12);           /* e^-x = 2^-(x log2 e) */
}
static EK_SMALL __attribute__((noinline)) EK_RAM void ek_gains(int32_t dec)
{
    uint32_t k, rt = dec >= 127 ? 0u : EK_TIME_MS_X10[dec < 0 ? 0 : dec] / 10u;
    if (rt && rt < 100u)
        rt = 100u;
    for (k = 0; k < EK_NL; k++) {
        int32_t g = rt ? ek_gain(EK_LEN[k], rt) : 32768;
        ek.g[k] = (int16_t)((g * 11585 + 16384) >> 15);   /* x 1 / sqrt(8): the Hadamard matrix's norm */
    }
    ek.dec = (int16_t)(dec + 1);
}
EK_INL int32_t ek_coef(uint32_t hz)                /* a one-pole's coefficient at half rate, Q15 */
{
    uint32_t c = hz * 9337u / 1000u;
    return (int32_t)(c > 30000u ? 30000u : c);
}
EK_INL int32_t ek_r(int32_t a, int32_t b) { return (a * b + 16384) >> 15; }   /* rounded: no drift in the loops */
/* the loops' gains: rounded as ek_r while the signal is large, towards zero below EK_DEAD (about -96 dB of full scale: no bias, and never
 * more than the exact product). In a loop whose gain is below 1 the small values then only fall, so the tail ends in silence where rounding alone
 * left a limit cycle (a few LSB circulating for ever, heard as noise after the reverb had finished); above it the reverb time stays exact */
#define EK_DEAD 4
EK_INL int32_t ek_z(int32_t a, int32_t b)
{
    int32_t p = a * b;
    return (a < EK_DEAD && a > -EK_DEAD) ? p / 32768 : (p + 16384) >> 15;
}
/* a one-pole step towards x with the remainder kept (c at most 30000: the product fits): the state ends exactly on a
 * constant input, so a quiet loop holds no offset that the reverb would then keep */
EK_INL int32_t ek_lp(int32_t *st, int32_t *rem, int32_t x, int32_t c)
{
    int32_t v = (x - *st) * c + *rem;
    *st += v >> 15;
    *rem = v & 32767;
    return *st;
}

static __attribute__((noinline)) EK_RAM void rev_elek(const int32_t *rev_in, int32_t *out, uint32_t n)
{
    int16_t *pre = ek_mem->pre;
    uint32_t i, k, prs = (uint32_t)rvx_p[RV_PRE] * 22u;
    int32_t hpc = ek_coef(EK_CUTOFF_HZ[rvx_p[RV_HPF] & 127]), lpc = ek_coef(EK_CUTOFF_HZ[rvx_p[RV_LPF] & 127]);
    int32_t shc = ek_coef(EK_CUTOFF_HZ[rvx_p[RV_FRQ] & 127]), shg = rvx_p[RV_GAIN] * 258, vol = rvx_p[RV_VOL] * 258;
    int32_t xp = ek.x, mp = ek.m, sp = ek.s, inf = rvx_p[RV_DEC] >= 127;
    (void)n;
    if (prs > EK_PRE_N - 2u)
        prs = EK_PRE_N - 2u;
    if (ek.dec != rvx_p[RV_DEC] + 1)
        ek_gains(rvx_p[RV_DEC]);
    for (i = 0; i < EK_NC; i++) {
        int32_t x = (xp + 2 * rev_in[2u * i] + rev_in[2u * i + 1u]) >> 2, y[EK_NL], f[EK_NL], l, r, mm, ss;
        int32_t a0, a1, a2, a3, a4, a5, a6, a7, b0, b1, b2, b3, b4, b5, b6, b7;
        uint32_t rd, q;
        int16_t *ln = ek_mem->line, *ap = ek_mem->ap;
        xp = rev_in[2u * i + 1u];
        x = ek_mul(ek_clamp(x, -262143, 262143), 2580);      /* (as HALL's send) */
        x -= ek_lp(&ek.hp, &ek.hpe, x, hpc);              /* HPF */
        x = ek_lp(&ek.lp, &ek.lpe, x, lpc);               /* LPF */
        pre[ek.pi] = (int16_t)ek_clamp(x, -32768, 32767);    /* PRE */
        rd = ek.pi >= prs ? ek.pi - prs : ek.pi + (uint32_t)EK_PRE_N - prs;
        x = pre[rd];
        ek.pi = (uint16_t)(ek.pi + 1u == EK_PRE_N ? 0u : ek.pi + 1u);
        for (k = 0; k < 2u; k++) {                        /* the diffusers: allpass, g 0.6 */
            int32_t dd = ap[ek.d[k]], v = x - ek_z(dd, 19661);
            ap[ek.d[k]] = (int16_t)ek_clamp(v, -32768, 32767);
            x = dd + ek_z(v, 19661);
            ek.d[k] = (uint16_t)(ek.d[k] + 1u == EK_AP[k] ? 0u : ek.d[k] + 1u);
            ap += EK_AP[k];
        }
        for (k = 0; k < EK_NL; k++) {                     /* the lines' ends, the shelf in each loop (GAIN above FRQ) */
            int32_t raw = ln[ek.i[k]], lo = ek_lp(&ek.sh[k], &ek.she[k], raw, shc), v;
            v = lo + ek_z(raw - lo, shg);                   /* the low band, and the high one scaled by GAIN */
            y[k] = v;
            f[k] = inf ? ek_r(v, ek.g[k]) : ek_z(v, ek.g[k]);   /* (INF: rounded, it holds) */
            q = k;
            ln += EK_LEN[q];
        }
        a0 = f[0] + f[1], a1 = f[0] - f[1], a2 = f[2] + f[3], a3 = f[2] - f[3];     /* the Hadamard matrix */
        a4 = f[4] + f[5], a5 = f[4] - f[5], a6 = f[6] + f[7], a7 = f[6] - f[7];
        b0 = a0 + a2, b1 = a1 + a3, b2 = a0 - a2, b3 = a1 - a3;
        b4 = a4 + a6, b5 = a5 + a7, b6 = a4 - a6, b7 = a5 - a7;
        f[0] = b0 + b4, f[1] = b1 + b5, f[2] = b2 + b6, f[3] = b3 + b7;
        f[4] = b0 - b4, f[5] = b1 - b5, f[6] = b2 - b6, f[7] = b3 - b7;
        ln = ek_mem->line;
        for (k = 0; k < EK_NL; k++) {                     /* back into the lines, the send with it */
            ln[ek.i[k]] = (int16_t)ek_clamp(f[k] + EK_SGN[k] * x, -32768, 32767);
            ek.i[k] = (uint16_t)(ek.i[k] + 1u == EK_LEN[k] ? 0u : ek.i[k] + 1u);
            ln += EK_LEN[k];
        }
        l = y[0] + y[3] + y[4] - y[7];                    /* the outputs: HALL's sums */
        r = y[1] + y[2] + y[5] + y[6];
        mm = ek_vol((l + r) * EK_OUT, vol);
        ss = ek_vol((l - r) * EK_OUT, vol);
        out[2u * i] += (mp + mm) >> 1;                    /* back to 44.1 kHz, between samples */
        out[2u * i + 1u] += mm;
        ek_side[2u * i] = (sp + ss) >> 1;
        ek_side[2u * i + 1u] = ss;
        mp = mm;
        sp = ss;
    }
    ek.x = xp, ek.m = mp, ek.s = sp;
}

/* its states to silence (their rev_clear). The memory is the caller's to clear */
static EK_RAM void ek_clear(void)
{
    uint32_t i;
    for (i = 0; i < EK_NL; i++) {
        ek.sh[i] = ek.she[i] = 0;
        ek.i[i] = 0;
    }
    ek.hp = ek.lp = ek.hpe = ek.lpe = ek.x = ek.m = ek.s = 0;
    ek.pi = ek.d[0] = ek.d[1] = 0;
}
