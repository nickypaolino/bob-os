/* SPDX-License-Identifier: GPL-3.0-only
 * Bigorna DSP (github.com/nzimas/bigorna dae0ab5, GPL-3.0-only): dsp.h, sound.h, osc.c, voice.c, fmt.c, wav.c,
 * wreck_block (mangle.c), lim_block & ceiling (tracks.c). Cut out verbatim by script for SWARM GRIND, SUB SWARM,
 * SYNC GRIND, and FM BASS; vchain_t.cb is an external pointer so per-track state fits DR_STATE_BYTES. */
#ifndef BG_ALL_FILTERS
#define BG_ALL_FILTERS 0
#endif
#ifndef BG_ALL_WAVES
#define BG_ALL_WAVES 0
#endif
#ifndef BG_FM_ALL_ALGOS
#define BG_FM_ALL_ALGOS 0
#endif
#ifndef BG_USE_BW
#define BG_USE_BW 0
#endif

/* ---- dsp.h ---- */
#define Q15 32768
#define Q16 65536

/* a layer's generative path: what HOME's draws lean towards, on every engine (the open path: no leaning) */
enum { PATH_OPEN, PATH_AMBIENT, PATH_EXP, PATH_N };
/* the generators' generation: a sound is drawn again from (seed, path, gen) bit for bit, so a sound saved as its
 * seed (sessions, presets) keeps its generation, and every generation stays as it was (tests/golden: 0 is the
 * generators up to 0.20). New sounds are drawn on GEN_NOW. */
#define GEN_NOW 3u
#define GEN_N 4u                 /* 0: up to 0.20; 1: 0.21 (more families, kinds, species); 2: FM's ratios as meant; 3: 0.29 (plucks, mallets, warps, glitches, rubber; eight ANIMA kinds more, and breadth) */
/* EDIT's four macros on a sound: -MAC_MAX .. MAC_MAX each, 0 = the sound as it was drawn */
#define MAC_MAX 64
#define NMAC 4u

AINL int32_t clampi(int32_t x, int32_t lo, int32_t hi) { return x < lo ? lo : x > hi ? hi : x; }
AINL int32_t mulq15(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 15); }
AINL int32_t mulq16(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 16); }
AINL int32_t mulq12(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 12); }
AINL int32_t absi(int32_t x) { return x < 0 ? -x : x; }
AINL int32_t maxi(int32_t a, int32_t b) { return a > b ? a : b; }

/* 2^(x / 65536), Q16 in and out; x from -16 to +15 octaves */
AINL uint32_t exp2_q16(int32_t x)
{
    int32_t i = x >> 16;
    uint32_t f = (uint32_t)x & 0xFFFFu;
#if defined(BG_COMPACT_TABLES) && BG_COMPACT_TABLES
    uint32_t k = f >> 10, a = EXP2_FRAC_Q[k];
    uint32_t m = a + (((EXP2_FRAC_Q[k + 1u] - a) * (f & 0x3FFu)) >> 10);
#else
    uint32_t k = f >> 8, a = EXP2_FRAC[k];
    uint32_t m = a + (((EXP2_FRAC[k + 1u] - a) * (f & 0xFFu)) >> 8);   /* 2^frac, Q16 (65536 .. 131072) */
#endif
    if (i >= 15)
        return 0x7FFFFFFFu;
    if (i >= 0)
        return m << i;
    if (i < -24)
        return 0;
    return m >> -i;
}

/* log2(x), x > 0 an integer; Q16 result */

/* tanh of a Q15 value (any range), Q15 */
AINL int32_t tanh_q15(int32_t x)
{
    int32_t a = x < 0 ? -x : x, i, f, y;
    if (a >= 4 * Q15)
        y = TANH_Q15[512];
    else {
        i = a >> 8;                          /* 4.0 = 512 steps: one step = 1/128 = 256 in Q15 */
        f = a & 255;
        y = TANH_Q15[i] + (((TANH_Q15[i + 1] - TANH_Q15[i]) * f) >> 8);
    }
    return x < 0 ? -y : y;
}

/* sine of a phase (2^32 = one cycle), Q15, linear between SINE's 1024 points */
AINL int32_t sin_ph(uint32_t ph)
{
    const int16_t *s = &SINE[ph >> 22];
    return s[0] + (((s[1] - s[0]) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}

/* integer square root of a 32-bit value */
AINL uint32_t isqrt32(uint32_t x)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > x)
        b >>= 2;
    while (b) {
        if (x >= r + b) {
            x -= r + b;
            r = (r >> 1) + b;
        } else
            r >>= 1;
        b >>= 2;
    }
    return r;
}

/* (hi:lo) / d, 64 by 32 bits, by shift and subtract on 32-bit halves (no runtime call, no 64-bit shift by
 * a variable); saturates at 0xFFFFFFFF. Rare paths only (a note-on). */
static uint32_t udiv64_32(uint32_t hi, uint32_t lo, uint32_t d)
{
    uint32_t r, q = 0, carry;
    int i;
    if (!d || hi >= d)
        return 0xFFFFFFFFu;
    r = hi;
    for (i = 31; i >= 0; i--) {
        carry = r >> 31;
        r = (r << 1) | ((lo >> i) & 1u);
        q <<= 1;
        if (carry || r >= d) {
            r -= d;
            q |= 1u;
        }
    }
    return q;
}

/* the phase increment of a frequency in Hz Q8 (2^32 / FS per hertz = 97391.5) */
AINL uint32_t hz8_inc(int32_t hz8)
{
    if (hz8 <= 0)
        return 0;
    return (uint32_t)(((uint64_t)(uint32_t)hz8 * 24933460u) >> 16);   /* x (2^32 / FS) / 256, as Q16 */
}
/* .. and back: Hz Q8 of a phase increment */
AINL int32_t inc_hz8(uint32_t inc) { return (int32_t)(((uint64_t)inc * 11289600u) >> 32); }   /* x FS * 256 / 2^32 */

/* the state-variable filter's g = tan(pi f / FS), Q24, for f in Hz (integer) */
AINL int32_t svf_g(int32_t hz)
{
    uint32_t x, i, f8;
    hz = clampi(hz, 16, TANG_FMAX);
#if defined(BG_COMPACT_TABLES) && BG_COMPACT_TABLES
    x = (uint32_t)hz * 128u;
    i = x / TANG_FMAX;
    if (i >= 128u)
        return (int32_t)TAN_G_Q[128];
    f8 = (x - i * TANG_FMAX) * 256u / TANG_FMAX;
    return (int32_t)(TAN_G_Q[i] + (((TAN_G_Q[i + 1u] - TAN_G_Q[i]) * f8) >> 8));
#else
    x = (uint32_t)hz * 512u;                 /* the table is linear in f: 512 steps up to TANG_FMAX */
    i = x / TANG_FMAX;
    if (i >= 512u)
        return (int32_t)TAN_G[512];
    f8 = (x - i * TANG_FMAX) * 256u / TANG_FMAX;
    return (int32_t)(TAN_G[i] + (((TAN_G[i + 1u] - TAN_G[i]) * f8) >> 8));
#endif
}

AINL int32_t mul24(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 24); }
/* rounded, for the filters' integrators: a floor's bias, summed by an integrator at a low cutoff, is DC */
AINL int32_t mulr16(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b + (1 << 15)) >> 16); }
AINL int32_t mulr24(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b + (1 << 23)) >> 24); }

/* A zero-delay state-variable filter (Simper / Cytomic), as AnimaCore.h Svf: coefficients once a block
 * (one 32-bit divide), then per sample. a1 Q16, a2 a3 k Q24. */
typedef struct { int32_t ic1, ic2; } svf_t;
typedef struct { int32_t a1, a2, a3, k; } svf_c;
AINL void svf_coef(svf_c *c, int32_t hz, int32_t q12)   /* q in Q12, 0.5 .. 25 */
{
    int32_t g = svf_g(hz), den;
    q12 = clampi(q12, 2048, 25 * 4096);
    c->k = (int32_t)((0xFFFFFFFFu / (uint32_t)q12) << 4);   /* 1 / q, Q24 */
    den = Q16 + (int32_t)(((int64_t)g * (g + c->k)) >> 32);   /* 1 + g (g + k), Q16 */
    c->a1 = (int32_t)(0xFFFFFFFFu / (uint32_t)den);           /* 1 / den, Q16 */
    c->a2 = (int32_t)(((int64_t)g * c->a1) >> 16);           /* g a1, Q24 */
    c->a3 = mul24(g, c->a2);                                 /* g a2, Q24 */
}
/* one step: type 1 low-pass, 2 band-pass, 3 high-pass */
AINL int32_t svf_run(svf_t *s, const svf_c *c, int32_t x, int type)
{
    int32_t v3 = x - s->ic2;
    int32_t v1 = mulr16(c->a1, s->ic1) + mulr24(c->a2, v3);
    int32_t v2 = s->ic2 + mulr24(c->a2, s->ic1) + mulr24(c->a3, v3);
    s->ic1 = 2 * v1 - s->ic1;
    s->ic2 = 2 * v2 - s->ic2;
    if (type == 1)
        return v2;
    if (type == 2)
        return v1;
    return x - mulr24(c->k, v1) - v2;
}

/* a small fast random generator (xorshift32): per sample noise, the generators' draws */
typedef struct { uint32_t s; } rnd_t;
AINL uint32_t rnd_next(rnd_t *r)
{
    uint32_t x = r->s ? r->s : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    r->s = x;
    return x;
}
AINL void rnd_seed(rnd_t *r, uint32_t seed)
{
    uint32_t i;
    r->s = seed * 2654435761u + 0x6A09E667u;
    if (!r->s)
        r->s = 1;
    for (i = 0; i < 4u; i++)
        rnd_next(r);
}
AINL int32_t rnd_q15(rnd_t *r) { return (int32_t)(rnd_next(r) >> 17); }               /* 0 .. 32767 */
AINL int32_t rnd_bi(rnd_t *r) { return (int32_t)(rnd_next(r) >> 16) - 32768; }        /* -32768 .. 32767 */
AINL int32_t rnd_below(rnd_t *r, int32_t n) { return n <= 1 ? 0 : (int32_t)(((uint64_t)rnd_next(r) * (uint32_t)n) >> 32); }
AINL int rnd_chance(rnd_t *r, int32_t p_pct) { return rnd_below(r, 1000) < p_pct * 10; }   /* p in percent */
/* one of n, each as likely as its weight */
AINL uint32_t rnd_weighted(rnd_t *r, const uint8_t *w, uint32_t n)
{
    uint32_t i, t = 0, x;
    for (i = 0; i < n; i++)
        t += w[i];
    x = (uint32_t)rnd_below(r, (int32_t)t);
    for (i = 0; i + 1u < n && x >= w[i]; i++)
        x -= w[i];
    return i;
}
AINL int rnd_chance_q15(rnd_t *r, int32_t p) { return rnd_q15(r) < p; }
/* uniform in [a, b] (any integer unit) */
AINL int32_t rnd_in(rnd_t *r, int32_t a, int32_t b)
{
    return a + (int32_t)(((int64_t)(b - a) * rnd_q15(r)) >> 15);
}

/* ------------------------------------------------------------------ added for the Digitone II engines --- */
/* the phase increment of a pitch in semitones, Q16 (MIDI note numbers: 69 = A, 440 Hz) */
#define INC_A4 42852281u                  /* 440 / FS x 2^32 */
AINL uint32_t note_inc(int32_t p16)
{
    int32_t x = (int32_t)(((int64_t)(p16 - (69 << 16)) * 87381) >> 20);   /* / 12: octaves, Q16 */
    uint64_t r;
    if (x > (5 << 16))
        x = 5 << 16;
    r = ((uint64_t)INC_A4 * exp2_q16(x)) >> 16;
    return r > 0x7FFFFFFFu ? 0x7FFFFFFFu : (uint32_t)r;
}
/* a frequency in Hz as log2 Hz Q16 .. and back (Hz, integer) */
AINL int32_t hz_of_oct(int32_t oct) { return (int32_t)(exp2_q16(clampi(oct, 0, 15 << 16) - (16 << 16)) ); }
AINL int32_t onepole(int32_t *s, int32_t x, int32_t a) { *s += mulq15(x - *s, a); return *s; }
/* a one-pole low-pass coefficient (Q15) for a cutoff in Hz: 1 - e^(-2 pi f / FS), from the SVF's tan */
AINL int32_t lp1_coef(int32_t hz)
{
    int32_t g = svf_g(hz);                               /* tan(pi f / FS), Q24 */
    uint32_t g12 = (uint32_t)g >> 12, d12 = (uint32_t)((1 << 24) + g) >> 12;
    int32_t a = (int32_t)(2u * g12 * 32768u / d12);    /* 2g / (1 + g) (32-bit: no runtime division) */
    return a > Q15 ? Q15 : a;
}
/* semitones as Q16, out of line: a clamp folded into a shift would put a constant such as -60 << 16 in the
 * code, which tools/build.py's check takes for an address in the chip's ROM */
static __attribute__((noinline)) int32_t semi16(int32_t s) { return s * 65536; }
/* a one-pole low-pass with 8 more bits of state than the signal (s: x << 8): a Q15 state alone gets stuck short of
 * its input when the coefficient is small (the step rounds to 0) -- a DC that never dies */
AINL int32_t lp8(int32_t *s, int32_t x, int32_t a)
{
    *s += (int32_t)(((int64_t)((x << 8) - *s) * a) >> 15);
    return *s >> 8;
}

/* ---- sound.h ---- */
/* SPDX-License-Identifier: GPL-3.0-only
 * The sound of a track, in the units of the Digitone II's own parameters (0 .. 127 mostly, bipolar ones centred
 * on 64), so that what the screen shows and what the patch generator draws read as on the original:
 *   the SYN machine and its 32 parameters (SYN pages 1 .. 4, knobs A .. H), the FLTR machine and its page, the
 *   base-width filter, the AMP page and the FX page.
 * The main loop owns sound_t; it cooks a sound into what the voices read (ck_t, voice.c) and publishes it. */

enum { ENG_FMT, ENG_FMD, ENG_WAV, ENG_SWM, NENG };     /* 4-OP, DRUM, WAVY, HIVE */
enum { FLT_MM, FLT_LP4, FLT_LEG, FLT_CBM, FLT_CBP, FLT_EQ, NFLT };   /* MULTI-MODE, LOWPASS 4, LEGACY LP/HP, COMB-, COMB+, EQUALIZER */

/* FLTR pages 1 and 2 */
enum { F_ATK, F_DEC, F_SUS, F_REL, F_FREQ, F_RESO, F_TYPE, F_ENV, F_DEL, F_KEYT, F_BASE, F_WDTH, F_BWRT, F_RSET, NF };
/* AMP page */
enum { A_ATK, A_HOLD, A_DEC, A_SUS, A_REL, A_RSET, A_MODE, A_PAN, A_VOL, NA };
/* FX page (the routing values: 0 PRE, 1 POST) */
enum { X_BR, X_OD, X_SRR, X_ODT, X_ODRT, X_DEL, X_REV, X_CHR, NX };   /* (X_ODT: OD TYPE from build 61; SRR's route
                                                                    * until build 16, GRAIN in build 17, then unused) */
/* MANGLE page: DESTROY (digital destruction: its amount and its kind) and SLICE (a gate in time with the tempo: its
 * pattern, OFF or 1 .. 16; its rate; how deep it cuts; its edges; the pattern turned by steps). Then (build 89, after
 * Quasar's) the WRECK page's: FOLD, RING, RING FRQ -- in MANGLE's spare place and the two bytes of padding before
 * seed, so that the sound's size and layout, and the sessions', stay as they were (theirs 0: off) */
enum { M_DST, M_DMODE, M_SLICE, M_SRATE, M_SDEPTH, M_SEDGE, M_SSHIFT, M_FOLD, M_RING, M_RFRQ, NM };
#define NMNG 7u                  /* (MANGLE's own: M_DST .. M_SSHIFT) */

/* SYN parameters, by machine (page-major: page 1 knob A = 0 .. page 4 knob H = 31) */
enum {   /* 4-OP */
    FT_ALGO, FT_RATC, FT_RATA, FT_RATB, FT_HARM, FT_DTUN, FT_FDBK, FT_MIX,
    FT_AATK, FT_ADEC, FT_AEND, FT_ALEV, FT_BATK, FT_BDEC, FT_BEND, FT_BLEV,
    FT_ADEL, FT_ATRG, FT_ARST, FT_PHRT, FT_BDEL, FT_BTRG, FT_BRST, FT_P3H,
    FT_OFSC, FT_OFSA, FT_OFSB1, FT_OFSB2, FT_P4E, FT_KTA, FT_KTB1, FT_KTB2
};
enum {   /* DRUM */
    FD_TUNE, FD_STIM, FD_SDEP, FD_ALGO, FD_OPC, FD_OPAB, FD_FDBK, FD_FOLD,
    FD_RATA, FD_DECA, FD_ENDA, FD_MODA, FD_RATB, FD_DECB, FD_ENDB, FD_MODB,
    FD_HOLD, FD_DEC, FD_PHC, FD_LEV, FD_ABN, FD_P3F, FD_NRST, FD_NRM,
    FD_NHLD, FD_NDEC, FD_TRAN, FD_TLEV, FD_NBAS, FD_NWID, FD_GRAN, FD_NLEV
};
enum {   /* WAVY */
    WT_TUN1, WT_WAV1, WT_PD1, WT_LEV1, WT_TUN2, WT_WAV2, WT_PD2, WT_LEV2,
    WT_OFS1, WT_TBL1, WT_MOD, WT_RSET, WT_OFS2, WT_TBL2, WT_P2G, WT_DRIF,
    WT_NATK, WT_NHLD, WT_NDEC, WT_NLEV, WT_NBAS, WT_NWID, WT_NTYP, WT_CHAR
};
enum {   /* HIVE */
    SW_TUNE, SW_SWRM, SW_DET, SW_MIX, SW_MOCT, SW_MAIN, SW_ANIM, SW_NMOD
};

/* an LFO, as the Digitone II's (tracks.c runs them; its MOD pages here: LFO 1 .. 3 after the effects') */
#define NLFO 3
enum { LW_TRI, LW_SINE, LW_SQR, LW_SAW, LW_EXP, LW_RAMP, LW_RND, NLW };
enum { LM_FREE, LM_TRIG, LM_HOLD, LM_ONE, LM_HALF, NLM };
#define NLMULT 24                /* MULT: x1 .. x2048 with the tempo (0 .. 11), the same at 120 BPM (12 .. 23) */
typedef struct {
    uint8_t spd;                 /* SPEED, 0 .. 127, 64 the centre (-64 .. +63; below: the cycle backwards) */
    uint8_t mult;                /* MULT, 0 .. 23 */
    uint8_t fade;                /* FADE, 0 .. 127, 64 none (below: in, above: out) */
    uint8_t dest;                /* DEST: 0 none, 1 + a sound's parameter (page x 8 + knob), or LFO_D* */
    uint8_t wave;                /* WAVE, LW_* */
    uint8_t sph;                 /* START PHASE (RND: SLEW), 0 .. 127 */
    uint8_t mode;                /* MODE, LM_* */
    uint8_t dep;                 /* DEPTH, 0 .. 127, 64 the centre (-64 .. +63) */
} lfo_t;
#define LFO_D_LFO 73u            /* (DEST 73 .. 76: LFO 1's SPEED, its DEPTH, LFO 2's SPEED, its DEPTH -- for the later LFOs) */
#define LFO_ND 77u

typedef struct {
    uint8_t mach;                /* ENG_* */
    uint8_t fmach;               /* FLT_* */
    int16_t syn[32];             /* (4-OP's RATIO B is 0 .. 360: B1 x 19 + B2) */
    uint8_t flt[NF];
    uint8_t amp[NA];
    uint8_t fx[NX];
    uint8_t family;              /* the recipe it was drawn from (gen.c), for SHIFT + HOME */
    uint8_t mg[NM];              /* MANGLE (from build 18; sessions saved before load with it all 0: off) */
    uint32_t seed;
    lfo_t lfo[NLFO];             /* the three LFOs (from build 50; sessions saved before load with them off) */
} sound_t;
typedef char snd_layout[sizeof(sound_t) == 136u && __builtin_offsetof(sound_t, seed) == 108u ? 1 : -1];   /* (WRECK:
                                                  * in the padding, the layout as saved) */

/* one parameter's place on a page, its range, and its centre (bipolar parameters show value - centre) */
typedef struct { const char *name; int16_t lo, hi, mid; } pdef_t;

/* ---- osc.c ---- */
/* ---- Bigorna osc.c (trimmed to WV_PRIM and SC_FMH0+1 in RAM; SINE shared via bass_voice.c) ---- */
AINL uint32_t wt_level(uint32_t inc)
{
    uint32_t k = 0;
    while (k + 1u < WT_LV && inc >= (1u << (24u + k)))
        k++;
    return k;
}
AINL const int16_t *wt_tab(uint32_t w, uint32_t lv) { return BG_WT_PRIM + (w & 3u) * WT_WAVE + WT_OFF[lv]; }
AINL const int16_t *sc_tab(uint32_t w) { (void)w; return BG_SC_FMH1; }
AINL int32_t wt_rd(const int16_t *t, uint32_t sh, uint32_t ph)
{
    uint32_t i = ph >> sh;
    int32_t f = (int32_t)((ph << (32u - sh)) >> 17);
    return t[i] + (((t[i + 1u] - t[i]) * f) >> 15);
}
AINL int32_t sinr(uint32_t ph)
{
    const int16_t *s = &SINE[ph >> 22];
    return s[0] + (((s[1] - s[0]) * (int32_t)((ph >> 7) & 0x7FFFu)) >> 15);
}
typedef struct {
    const int16_t *a, *b;
    uint32_t sh;
    int32_t x;
} morph_t;
FAST static void morph_set(morph_t *m, uint32_t first, uint32_t n, int32_t x, uint32_t inc)
{
    uint32_t lv = wt_level(inc), seg;
    int32_t q = clampi(x, 0, Q15) * (int32_t)(n - 1u);
    seg = (uint32_t)q >> 15;
    if (seg >= n - 1u) {
        seg = n - 1u;
        q = (int32_t)(seg << 15);
    }
    m->a = wt_tab(first + seg, lv);
    m->b = wt_tab(first + (seg + 1u < n ? seg + 1u : seg), lv);
    m->x = q - (int32_t)(seg << 15);
    m->sh = WT_SH[lv];
}
AINL int32_t morph_rd(const morph_t *m, uint32_t ph)
{
    int32_t a = wt_rd(m->a, m->sh, ph);
    if (!m->x)
        return a;
    return a + (((wt_rd(m->b, m->sh, ph) - a) * m->x) >> 15);
}

/* ---- voice.c ---- */
/* SPDX-License-Identifier: GPL-3.0-only
 * What every voice does after its machine, in the Digitone II's order:
 *
 *   machine -> [SRR: PRE] -> [OVERDRIVE: PRE] -> [base-width: PRE] -> FLTR machine -> [base-width: POST]
 *           -> [SRR: POST] -> [OVERDRIVE: POST] -> BIT REDUCTION -> AMP envelope x VOL
 *
 * The FLTR machines: MULTI-MODE (a 12 dB state-variable filter morphing low-pass -> band-pass -> high-pass),
 * LOWPASS 4 (a 24 dB ladder, its feedback through a soft clip), LEGACY LP/HP (12 dB, low- or high-pass), COMB-
 * and COMB+ (a delay tuned to FREQ, negative or positive feedback through a low-pass), EQUALIZER (a bell). Each
 * has its own envelope (delay, A D S R) moving its frequency by ENV, and follows the note by KEY.T.
 * The base-width filter: a high-pass at BASE and a low-pass WDTH above it (BASE 0 and WDTH 127: no effect).
 * The AMP envelope: AHD (HOLD fixed, or NOTE: until the key is let go) or ADSR.
 *
 * The main loop cooks a track's FLTR, AMP and FX pages into vck_t (times as per-block steps, frequencies as
 * log2 Hz); the audio ISR runs the chain a block at a time: the envelopes and the filter's coefficients once a
 * block, the rest per sample. */

/* ---------------------------------------------------------- the curves --- */
/* The Digitone II's curves (docs/dt2-curves.md), as tools/gen_tables.py fits them: T_* are times in us for each value
 * 0 .. 127 (0xFFFFFFFF: none, INF), a block is 32 samples, 726 us */
#define T_INF 0xFFFFFFFFu
static int32_t us_blocks(uint32_t us) { return us == T_INF ? 0x7FFFFFFF : maxi(1, (int32_t)((us + 363u) / 726u)); }
/* FREQ 0 .. 127: log2 Hz Q16, 5 Hz .. 22 kHz exponentially (5 x 4400^(v / 127)) */
static int32_t freq_oct(int32_t v) { return 152170 + clampi(v, 0, 127) * 6246; }
#define FREQ_SPAN 793215         /* the 12.1 octaves of FREQ, Q16: the ENV depth's reach at full */
/* the base-width filter's frequencies: 5 x 8000^(v / 127) Hz, log2 Q16 */
static int32_t bw_oct(int32_t v) { return 152170 + clampi(v, 0, 127) * 6691; }
/* the decay towards a level over T blocks: the factor a block that falls 60 dB in T, Q16 */
static int32_t fall60(int32_t blocks) { return (int32_t)exp2_q16(-(653137 / maxi(1, blocks))); }   /* 2^(-9.966 / T) */
static int32_t fall60_us(uint32_t us) { return us == T_INF ? Q16 : fall60(us_blocks(us)); }

/* the base-width filter (and the machines' noise bands): a one-pole high-pass at BASE, a one-pole low-pass at BASE +
 * WDTH (BASE 0: no high-pass; BASE + WDTH at 127 or more: no low-pass) */
typedef struct { int32_t hp, lp; } bwc_t;
BG_COLD static void bw_cook(bwc_t *c, int32_t base, int32_t width)
{
    int32_t top = clampi(base, 0, 127) + clampi(width, 0, 127);
    c->hp = base > 0 ? lp1_coef(hz_of_oct(bw_oct(base))) : 0;
    c->lp = top < 127 ? lp1_coef(hz_of_oct(bw_oct(top))) : 0;
}
AINL int32_t bw_run(int32_t *sh, int32_t *sl, const bwc_t *c, int32_t x)
{
    if (c->hp)
        x -= lp8(sh, x, c->hp);
    if (c->lp)
        x = lp8(sl, x, c->lp);
    return x;
}

/* ------------------------------------------------------- the envelope --- */
enum { EV_OFFST, EV_DEL, EV_ATT, EV_HOLD, EV_DEC, EV_SUS, EV_REL, EV_DONE };
typedef struct {
    uint16_t del, hold;          /* blocks (hold 0xFFFF: until the note is let go) */
    int32_t att;                 /* the attack's step a block, Q24 */
    int32_t dec, rel;            /* the decay's and release's factor a block, Q16 (dec 0x10000: none) */
    int32_t sus;                 /* the sustain level, Q24 */
    uint8_t adsr;                /* ADSR (else AHD: hold, then decay to nothing) */
} envck_t;
typedef struct { uint8_t st; uint16_t n; int32_t lv; } env_t;

/* the envelope from its times (us; hold T_INF: until the note is let go), the sustain 0 .. 127 */
BG_COLD static void env_cook(envck_t *e, uint32_t del, uint32_t a, uint32_t h, uint32_t d, int32_t s, uint32_t r, int adsr)
{
    e->del = (uint16_t)(del ? clampi(us_blocks(del), 0, 0xFFFE) : 0);
    e->att = (1 << 24) / clampi(us_blocks(a), 1, 1 << 23);
    e->hold = (uint16_t)(adsr ? 0 : h == T_INF ? 0xFFFF : h > 363u ? clampi(us_blocks(h), 0, 0xFFFE) : 0);
    e->dec = fall60_us(d);
    e->sus = clampi(s, 0, 127) * ((1 << 24) / 127);
    e->rel = fall60_us(r);
    e->adsr = (uint8_t)(adsr != 0);
}
BG_COLD static void env_gate(env_t *e, const envck_t *c, int reset)   /* a note on */
{
    if (reset || e->st == EV_OFFST || e->st == EV_DONE)
        e->lv = 0;
    e->st = c->del ? EV_DEL : EV_ATT;
    e->n = c->del;
}
BG_COLD static void env_release(env_t *e, const envck_t *c)           /* a note let go */
{
    if (e->st == EV_DONE || e->st == EV_OFFST)
        return;
    if (c->adsr)
        e->st = EV_REL;
    else if ((c->hold == 0xFFFF && e->st == EV_HOLD) || e->st == EV_SUS)
        e->st = EV_DEC;                                       /* (AHD, HOLD NOTE: the decay from here; an attack
                                                               * still rising decays from its top. EV_SUS: an ADSR
                                                               * sound's, an AHD one drawn under it -- build 93) */
}
/* a block on; returns the level, Q24 */
FAST static int32_t env_step(env_t *e, const envck_t *c, int gate)
{
    /* (build 95) an ADSR envelope with its note let go releases, whatever stage it is in: a note let go under an AHD
     * sound goes on through its attack or decay, and an ADSR sound drawn under it then (one with DECAY 127, no decay,
     * most of all) held it at that level for good, its decay never reaching the sustain where the gate is looked
     * at -- a drone with nothing held, through every sound drawn after until one with a finite decay */
    if (!gate && c->adsr && e->st >= EV_ATT && e->st <= EV_SUS)
        e->st = EV_REL;
    switch (e->st) {
    case EV_DEL:
        if (e->n)
            e->n--;
        if (!e->n)
            e->st = EV_ATT;
        break;
    case EV_ATT:
        e->lv += c->att;
        if (e->lv >= 1 << 24) {
            e->lv = 1 << 24;
            if (c->adsr)
                e->st = EV_DEC;
            else if (c->hold == 0xFFFF && !gate)
                e->st = EV_DEC;
            else {
                e->st = EV_HOLD;
                e->n = c->hold;
            }
        }
        break;
    case EV_HOLD:
        if (c->hold != 0xFFFF) {
            if (e->n)
                e->n--;
            if (!e->n)
                e->st = EV_DEC;
        } else if (!gate)
            e->st = EV_DEC;
        break;
    case EV_DEC:
        if (c->adsr) {
            e->lv = c->sus + (int32_t)(((int64_t)(e->lv - c->sus) * c->dec) >> 16);
            if (c->dec < Q16 && absi(e->lv - c->sus) < 256)
                e->st = EV_SUS;
        } else {
            e->lv = (int32_t)(((int64_t)e->lv * c->dec) >> 16);
            if (e->lv < (1 << 24) / 1000) {
                e->lv = 0;
                e->st = EV_DONE;
            }
        }
        break;
    case EV_SUS:                                              /* (build 93) the sound changed under a held note:
                                                               * AHD has no sustain, so the decay from here; and a
                                                               * sustain with the note let go, its release -- before,
                                                               * a note let go under an AHD sound stayed in SUS, silent,
                                                               * and the next ADSR sound drawn brought it back for good) */
        if (!c->adsr)
            e->st = EV_DEC;
        else if (!gate)
            e->st = EV_REL;
        else
            e->lv = c->sus;
        break;
    case EV_REL:
        e->lv = (int32_t)(((int64_t)e->lv * c->rel) >> 16);
        if (e->lv < (1 << 24) / 1000) {
            e->lv = 0;
            e->st = EV_DONE;
        }
        break;
    default:
        break;
    }
    return e->lv;
}

/* ------------------------------------------------------ the cooked page --- */
AINL int32_t od_asym(int32_t u)  /* OVERDRIVE's second stage: tanh, clipping at 5/8 below */
{
    return u >= 0 ? tanh_q15(u) : (tanh_q15((u * 8) / 5) * 5) / 8;
}
#define COMB_N 1024u             /* a voice's comb line: down to ~43 Hz */
typedef struct {
    uint8_t fmach, bw_on, bw_pre, od_post, frst, arst, leg_hp, od_kind;
    int32_t f_oct;               /* the cutoff (or the bell's frequency), log2 Hz Q16 */
    int32_t f_v;                 /* FREQ as set (the combs': a note number) */
    int32_t f_q;                 /* the resonance, Q12 */
    int32_t mm;                  /* MULTI-MODE: low-pass 0 .. band-pass Q15 .. high-pass 2 Q15 */
    int32_t f_env;               /* the envelope's depth, -1 .. 1 of FREQ's span, Q16 */
    int32_t f_key;               /* the key tracking: octaves of cutoff an octave of note (from note 48), Q16 */
    int32_t lp4_k;               /* LOWPASS 4's feedback, Q12 (0 .. 4) */
    int32_t cb_fb, cb_lpv;       /* the combs: the feedback (signed, Q15), the low-pass in it (LPF, x / 127 Q15) */
    int32_t eq_g, eq_k, eq_q;    /* the bell: A^2 - 1 (Q12), 1 / Q (Q12), Q (Q12) */
    bwc_t bw;                    /* the base-width filter */
    envck_t fe, ae;              /* the FLTR and AMP envelopes */
    int32_t br_bits;             /* BIT REDUCTION: the bits x 256, 0 off */
    int32_t od_g;                /* OVERDRIVE: the amount, 0 .. 100 (x 256), 0 off; then its stages' (vc_od; RAT and
                                  * FOLD use them their own way: od_cook) */
    int32_t od_g1, od_b, od_fb, od_g2, od_beta, od_tone, od_w, od_mk;
    uint32_t srr_inc;            /* SRR: the hold's phase step a sample, 0 off */
    int32_t vol;                 /* VOL, Q15 */
} vck_t;

/* OVERDRIVE, after TONITOR's distortion (its layers.c): two gain stages in series as in a valve preamp, the first
 * symmetric (odd harmonics), the second clipping sooner on one side (even harmonics) -- at the sample rate (TONITOR's
 * runs at twice it; on a voice, short of time, the cost halved); the highs lifted 6 dB before them and lowered after
 * (the mids and highs distort, the bass less: less mud); a DC blocker, and a low-pass coming down from 16 kHz to
 * 6.5 kHz as the amount goes up. The amount (0 .. 100) sets the drive into the first stage (x 0.5 .. x 32), the
 * second's gain (x 1 .. x 2.5) and bias, and the first's bias as a share (0.15 .. 0.35) of the input's own peak, so
 * the clipped wave stays lopsided however hard it is driven; below 6 it fades in. TONITOR brings the level back by
 * following it (~0.2 s): on a voice that would pump a drum's hit, so here the level comes back by a curve of the
 * amount, measured (host od) */
static const uint16_t OD_MK[11] = {4096, 5362, 3674, 2831, 2425, 2237, 2155, 2122, 2117, 2127, 2147};   /* Q12, a 10 */
/* OD TYPE (build 61), after the LXR firmware's master distortion (Erica Synths, GPL-3.0-only; its FX/Distortion.c),
 * in fixed point and on one knob:
 *   RAT   a RAT-style clipper: a 60 Hz high-pass, then an op-amp's gain (OVERDRIVE: x 1 .. x 2305), its bandwidth
 *         falling as the gain rises (a 1.1 MHz gain-bandwidth: 16 kHz down to ~480 Hz), its slew rate and rails
 *         (+-4.2 V), then a 1N914 diode pair, LXR's curve (OD_DIODE); OVERDRIVE's low-pass after
 *   FOLD  a wavefolder: the input up to x 8 and a bias up to 0.3 (OVERDRIVE), smoothed by OVERDRIVE's low-pass, folded
 *         back at full scale as often as it passes it; the bias makes the folds lopsided (even harmonics); a DC
 *         blocker after
 * The level brought back by a curve of the amount, measured (host od), as VALVE's */
static BG_RAM int16_t OD_DIODE[257] = {   /* the 1N914 pair's output over -1 .. 1 V in, Q15 (LXR's table_1n914) */
    -21217, -21205, -21192, -21180, -21168, -21156, -21144, -21132, -21120, -21108, -21096, -21084, -21070, -21054, -21038, -21022,
     -21006, -20990, -20973, -20957, -20941, -20925, -20909, -20893, -20873, -20853, -20833, -20813, -20793, -20773, -20753, -20733,
     -20713, -20693, -20673, -20650, -20626, -20602, -20578, -20554, -20530, -20506, -20482, -20458, -20434, -20410, -20386, -20358,
     -20330, -20302, -20274, -20246, -20218, -20190, -20162, -20134, -20106, -20078, -20047, -20015, -19983, -19951, -19919, -19887,
     -19855, -19823, -19791, -19759, -19727, -19695, -19659, -19623, -19587, -19551, -19515, -19479, -19443, -19407, -19371, -19335,
     -19299, -19259, -19217, -19175, -19128, -19074, -19021, -18966, -18900, -18835, -18770, -18695, -18618, -18541, -18457, -18369,
     -18281, -18189, -18088, -17988, -17888, -17776, -17665, -17553, -17425, -17274, -17103, -16909, -16694, -16457, -16199, -15901,
     -15536, -15105, -14593, -13968, -13215, -12335, -11347, -10283, -9176, -8045, -6903, -5756, -4606, -3455, -2304, -1152,
     0, 1152, 2304, 3455, 4606, 5756, 6903, 8045, 9176, 10283, 11347, 12335, 13215, 13968, 14590, 15105,
     15534, 15889, 16197, 16471, 16713, 16916, 17086, 17241, 17391, 17532, 17668, 17794, 17917, 18027, 18137, 18232,
     18327, 18408, 18489, 18556, 18621, 18679, 18733, 18787, 18841, 18896, 18950, 19004, 19057, 19106, 19154, 19202,
     19250, 19299, 19347, 19395, 19440, 19482, 19524, 19566, 19609, 19651, 19693, 19735, 19771, 19807, 19843, 19880,
     19916, 19952, 19988, 20021, 20051, 20082, 20112, 20142, 20172, 20202, 20232, 20257, 20281, 20305, 20329, 20353,
     20378, 20402, 20423, 20441, 20459, 20478, 20496, 20514, 20532, 20550, 20568, 20585, 20603, 20620, 20638, 20655,
     20673, 20690, 20708, 20725, 20743, 20760, 20778, 20795, 20813, 20830, 20848, 20865, 20883, 20900, 20918, 20936,
     20953, 20971, 20988, 21006, 21023, 21041, 21058, 21076, 21093, 21111, 21128, 21145, 21159, 21174, 21188, 21202,
     21202};
static const uint16_t OD_MK_RAT[11] = {4096, 1965, 1841, 1804, 1805, 1823, 1843, 1798, 1745, 1702, 1674};   /* Q12, a 10 */
static const uint16_t OD_MK_FOLD[11] = {4096, 2536, 2195, 2220, 2188, 2018, 1836, 1752, 1747, 1782, 1793};
static int32_t od_mk_of(const uint16_t *t, int32_t a)
{
    return t[a / 10] + (a < 100 ? (t[a / 10 + 1] - t[a / 10]) * (a % 10) / 10 : 0);
}
BG_COLD static void od_cook(vck_t *c, int32_t a, int32_t kind)
{
    int32_t amt = a * 256;
    if (a < 2)
        a = 0;                                    /* (1: not heard, and not worth its cost) */
    amt = a * 256;
    c->od_g = amt;
    if (!a)
        return;
    c->od_g1 = (int32_t)((2048u * (uint64_t)exp2_q16(amt * 6 / 100 * 256)) >> 16);   /* x 0.5 .. x 32, Q12 */
    c->od_b = 3277 + amt * 6554 / 25600;          /* the second stage's bias, 0.1 .. 0.3 */
    c->od_fb = od_asym(c->od_b);
    c->od_g2 = 4096 + amt * 6144 / 25600;         /* x 1 .. x 2.5, Q12 */
    c->od_beta = 4915 + amt * 6554 / 25600;       /* the first stage's bias: 0.15 .. 0.35 of the input's peak */
    c->od_tone = 29430 - amt * (29430 - 19800) / 25600;   /* 16 kHz .. 6.5 kHz */
    c->od_w = a >= 6 ? Q15 : amt * Q15 / (6 * 256);
    c->od_mk = od_mk_of(OD_MK, a);
    c->od_kind = (uint8_t)kind;
    if (kind == 1) {                              /* RAT: the gain Q8, the op-amp's pole */
        c->od_g1 = (int32_t)((256u * (uint64_t)exp2_q16(a * 7320)) >> 16);   /* 2^(11.17 a / 100) */
        c->od_b = lp1_coef(clampi((int32_t)(1100000u * 256u / (uint32_t)c->od_g1), 20, 16000));
        c->od_mk = od_mk_of(OD_MK_RAT, a);
    } else if (kind == 2) {                       /* FOLD: the gain Q12, the bias Q15 */
        c->od_g1 = 4096 + a * 7 * 4096 / 100;
        c->od_b = a * 9830 / 100;
        c->od_mk = od_mk_of(OD_MK_FOLD, a);
    }
}
BG_COLD static void vck_cook(vck_t *c, const sound_t *s)
{
    const uint8_t *f = s->flt, *a = s->amp, *x = s->fx;
    int32_t v, r = clampi(f[F_RESO], 0, 127);
    memset(c, 0, sizeof *c);
    c->fmach = s->fmach;
    c->f_v = clampi(f[F_FREQ], 0, 127);
    c->f_oct = freq_oct(f[F_FREQ]);
    /* the resonance: MULTI-MODE Q = (1 + 40 x^2) / 2 (0.5 .. 20.5); LEGACY (1 + 43.7 x^2) / 2; LOWPASS 4's feedback
     * 3.5 x^2 */
    c->f_q = s->fmach == FLT_LEG ? 2048 + r * r * 5549 / 1000 : 2048 + r * r * 5079 / 1000;
    c->mm = clampi(f[F_TYPE], 0, 127) * 2 * Q15 / 127;
    c->leg_hp = (uint8_t)(f[F_TYPE] != 0);
    c->f_env = (clampi(f[F_ENV], 0, 127) - 64) * 1024;      /* -1 .. 1 (Q16) */
    c->f_key = clampi(f[F_KEYT], 0, 127) * 65536 / 127;
    c->lp4_k = r * r * 889 / 1000;
    c->cb_fb = (s->fmach == FLT_CBM ? -1 : 1) * (r * 32440 / 127);   /* up to 0.99 */
    c->cb_lpv = clampi(f[F_TYPE], 0, 127) * Q15 / 127;      /* (LPF on knob G) */
    {   /* the bell: GAIN +-18 dB on knob F, Q 0.3 .. 12 on knob G */
        int32_t db16 = (r - 64) * (18 << 16) / 64, q;
        c->eq_g = (int32_t)(exp2_q16(db16 / 10000 * 1661 + (db16 % 10000) * 1661 / 10000) >> 4) - 4096;   /* A^2 - 1 =
                                                                                     * 10^(dB / 20) - 1 */
        q = (int32_t)((1229u * exp2_q16(clampi(f[F_TYPE], 0, 127) * 5 * 65536 / 127 + 2 * 65536 / 10)) >> 16);
        c->eq_q = maxi(q, 64);
        c->eq_k = (int32_t)(4096u * 4096u / (uint32_t)c->eq_q);
    }
#if BG_USE_BW
    bw_cook(&c->bw, f[F_BASE], f[F_WDTH]);
    c->bw_on = (uint8_t)(c->bw.hp || c->bw.lp);
    c->bw_pre = (uint8_t)(f[F_BWRT] == 0);
#endif
    /* the FLTR envelope: DEL, and the AMP envelope's attack (the time per sample: see docs/dt2-curves.md 1.2) */
#if BG_ALL_TABLES
    env_cook(&c->fe, T_FDEL[f[F_DEL] & 127], T_AATK[f[F_ATK] & 127], 0, T_FDEC[f[F_DEC] & 127], f[F_SUS],
             T_FDEC[f[F_REL] & 127], 1);
#else
    env_cook(&c->fe, bg_t_fdel(f[F_DEL] & 127), bg_t_aatk(f[F_ATK] & 127), 0, T_FDEC[f[F_DEC] & 127], f[F_SUS],
             T_FDEC[f[F_REL] & 127], 1);
#endif
    c->frst = (uint8_t)(f[F_RSET] != 0);
    /* the AMP envelope: AHD has no sustain, its release the decay's */
#if BG_ALL_TABLES
    env_cook(&c->ae, 0, T_AATK[a[A_ATK] & 127], a[A_HOLD] >= 127 ? T_INF : T_AHOLD[a[A_HOLD] & 127],
             T_ADEC[a[A_DEC] & 127], a[A_MODE] ? a[A_SUS] : 0, T_ADEC[(a[A_MODE] ? a[A_REL] : a[A_DEC]) & 127], a[A_MODE] != 0);
#else
    env_cook(&c->ae, 0, bg_t_aatk(a[A_ATK] & 127), a[A_HOLD] >= 127 ? T_INF : bg_t_ahold(a[A_HOLD] & 127),
             T_ADEC[a[A_DEC] & 127], a[A_MODE] ? a[A_SUS] : 0, T_ADEC[(a[A_MODE] ? a[A_REL] : a[A_DEC]) & 127], a[A_MODE] != 0);
#endif
    c->arst = (uint8_t)(a[A_RSET] != 0);
    c->vol = clampi(a[A_VOL], 0, 127) * Q15 / 127;
    v = clampi(x[X_BR], 0, 127);
    c->br_bits = v ? T_BITS[v] : 0;
    od_cook(c, clampi(x[X_OD], 0, 100), clampi(x[X_ODT], 0, 2));
    v = clampi(x[X_SRR], 0, 127);                     /* each sample held 1 + 100 (v / 127)^2 samples */
    c->srr_inc = v ? (0xFFFFFFFFu / (uint32_t)(256 + v * v * 25600 / 16129)) << 8 : 0;
    c->od_post = (uint8_t)(x[X_ODRT] != 0);
}

/* ------------------------------------------------------- a voice's chain --- */
typedef struct {
    env_t fe, ae;
    svf_t s1, s2;                /* the FLTR machine (MULTI-MODE, LEGACY, the bell: s1; LOWPASS 4: s1 s2 as its four) */
    int32_t bh, bl;              /* the base-width filter */
    int32_t cb_lp;               /* the comb's low-pass */
    uint32_t cb_w;
    uint32_t srr_ph;
    int32_t srr_hold;
    uint8_t gate;
    int32_t od_pre, od_post, od_dc, od_lp, od_env, od_ep, od_ymp, od_yp, od_dryp;   /* OVERDRIVE's (vc_od) */
    int16_t *cb;
} vchain_t;

BG_COLD static void vc_on(vchain_t *v, const vck_t *c, int fresh)
{
    if (fresh) {
        memset(&v->s1, 0, sizeof v->s1);
        memset(&v->s2, 0, sizeof v->s2);
        v->bh = v->bl = 0;
        if ((c->fmach == FLT_CBM || c->fmach == FLT_CBP) && v->cb)
            memset(v->cb, 0, COMB_N * sizeof(int16_t));
        v->cb_lp = 0;
        v->od_pre = v->od_post = v->od_dc = v->od_lp = v->od_env = v->od_ep = v->od_ymp = v->od_yp = v->od_dryp = 0;
        v->ae.st = v->fe.st = EV_OFFST;
    }
    env_gate(&v->ae, &c->ae, c->arst || fresh);
    env_gate(&v->fe, &c->fe, c->frst || fresh);
    v->gate = 1;
}
BG_COLD static void vc_off(vchain_t *v, const vck_t *c)
{
    v->gate = 0;
    env_release(&v->ae, &c->ae);
    env_release(&v->fe, &c->fe);
}

AINL int32_t sat16(int32_t x) { return clampi(x, -32767, 32767); }
/* (in the flash, not FAST: only a voice with SRR up runs it, and the RAM for the hot path is full; build 99) */
FAST static void vc_srr(vchain_t *v, const vck_t *c, int32_t *x)
{
    uint32_t i, inc = c->srr_inc;
    for (i = 0; i < CTL;) {
        REP4({
            uint32_t was = v->srr_ph;
            v->srr_ph += inc;
            if (v->srr_ph < was)
                v->srr_hold = x[i];
            x[i] = v->srr_hold;
        })
    }
}
#define OD_EMPH 3110             /* 1 - e^(-2 pi 700 / FS), Q15 */
AINL int32_t od_stage(const vck_t *c, int32_t e)   /* the two stages (e biased) */
{
    int32_t u = tanh_q15((int32_t)(((int64_t)e * c->od_g1) >> 12));
    return od_asym(mulq12(u, c->od_g2) + c->od_b) - c->od_fb;
}
FAST static void vc_od_valve(vchain_t *v, const vck_t *c, int32_t *x)
{
    uint32_t i;
    int32_t pre = v->od_pre, env = v->od_env, post = v->od_post, dc = v->od_dc, lp = v->od_lp;   /* (in registers:
                                                                                           * x may alias v) */
    const int32_t beta = c->od_beta, tone = c->od_tone, mk = c->od_mk, w = c->od_w;
    for (i = 0; i < CTL;) {
        REP4({
            int32_t dry = x[i], e, o;
            pre += mulq15(dry - pre, OD_EMPH);
            e = 2 * dry - pre;                       /* the highs +6 dB */
            env = absi(e) > env ? absi(e) : env - (env >> 12);
            e += mulq15(env, beta);                  /* (a bias in step with the level: lopsided however hard) */
            o = od_stage(c, e);
            post += mulq15(o - post, OD_EMPH);
            o = (o + post) >> 1;                     /* the highs -6 dB again */
            dc += (((o << 8) - dc) * 37) >> 15;      /* (~8 Hz) */
            o -= dc >> 8;
            lp += mulq15(o - lp, tone);
            o = mulq12(lp, mk);
            x[i] = dry + mulq15(o - dry, w);
        })
    }
    v->od_pre = pre;
    v->od_env = env;
    v->od_post = post;
    v->od_dc = dc;
    v->od_lp = lp;
}
#define OD_HP60 279              /* 1 - e^(-2 pi 60 / FS), Q15 */
#define OD_SLEW 222822           /* the op-amp's slew, 0.3 V/us: 6.8 V a sample (Q15 volts) */
#define OD_RAIL 137626           /* its rails, +-4.2 V */
FAST static void vc_od_rat(vchain_t *v, const vck_t *c, int32_t *x)
{
    uint32_t i;
    int32_t pre = v->od_pre, post = v->od_post, dc = v->od_dc, lp = v->od_lp;
    const int32_t g = c->od_g1, pole = c->od_b, tone = c->od_tone, mk = c->od_mk, w = c->od_w;
    for (i = 0; i < CTL;) {
        REP4({
            int32_t dry = x[i], e, d, u, k, o;
            dc += (int32_t)(((int64_t)((dry << 8) - dc) * OD_HP60) >> 15);
            e = lp8(&pre, dry - (dc >> 8), pole);
            e = (int32_t)(((int64_t)e * g) >> 8);
            d = clampi(e - post, -OD_SLEW, OD_SLEW);
            post = clampi(post + d, -OD_RAIL, OD_RAIL);
            u = clampi(post, -32768, 32767) + 32768;  /* (the diodes' table over -1 .. 1 V) */
            k = u >> 8;
            o = OD_DIODE[k] + (((OD_DIODE[k + 1] - OD_DIODE[k]) * (u & 255)) >> 8);
            lp += mulq15(o - lp, tone);
            o = mulq12(lp, mk);
            x[i] = dry + mulq15(o - dry, w);
        })
    }
    v->od_pre = pre;
    v->od_post = post;
    v->od_dc = dc;
    v->od_lp = lp;
}
FAST static void vc_od_fold(vchain_t *v, const vck_t *c, int32_t *x)
{
    uint32_t i;
    int32_t dc = v->od_dc, lp = v->od_lp;
    const int32_t g = c->od_g1, bias = c->od_b, tone = c->od_tone, mk = c->od_mk, w = c->od_w;
    for (i = 0; i < CTL;) {
        REP4({
            int32_t dry = x[i], o;
            lp += mulq15(mulq12(dry, g) + bias - lp, tone);
            o = absi(((lp - 32768) & 131071) - 65536) - 32768;   /* (folded back at +-1, a triangle of period 4) */
            dc += (((o << 8) - dc) * 37) >> 15;
            o -= dc >> 8;
            o = mulq12(o, mk);
            x[i] = dry + mulq15(o - dry, w);
        })
    }
    v->od_dc = dc;
    v->od_lp = lp;
}
FAST static void vc_od(vchain_t *v, const vck_t *c, int32_t *x)
{
    if (c->od_kind == 1)
        vc_od_rat(v, c, x);
    else if (c->od_kind == 2)
        vc_od_fold(v, c, x);
    else
        vc_od_valve(v, c, x);
}
#if BG_USE_BW
FAST static void vc_bw(vchain_t *v, const vck_t *c, int32_t *x)
{
    uint32_t i;
    for (i = 0; i < CTL;) {
        REP4({
            x[i] = bw_run(&v->bh, &v->bl, &c->bw, x[i]);
        })
    }
}
/* the FLTR machine, its frequency moved by its envelope (Q24 level) and the note */
#endif
__attribute__((noinline)) FAST static void vc_filter(vchain_t *v, const vck_t *c, int32_t *x, int32_t note16, int32_t elv)
{
    int32_t ef = (int32_t)(((int64_t)c->f_env * elv) >> 24);   /* the envelope's move, of FREQ's span, Q16 */
    int32_t oct = c->f_oct + (int32_t)(((int64_t)ef * FREQ_SPAN) >> 16)
                  + (int32_t)(((int64_t)c->f_key * (note16 / 12 - (4 << 16))) >> 16);   /* (octaves from note 48) */
    uint32_t i;
    oct = clampi(oct, 4 << 16, 936005);                     /* 16 Hz .. 20 kHz */
    switch (c->fmach) {
#if BG_ALL_FILTERS
    case FLT_MM: {
        svf_c k;
        int32_t m = c->mm, ic1 = v->s1.ic1, ic2 = v->s1.ic2;   /* (in registers: x may alias v) */
        svf_coef(&k, hz_of_oct(oct), c->f_q);
        for (i = 0; i < CTL;) { /* (svf_run's step, its three outputs) */
            REP4({
                int32_t v3 = x[i] - ic2;
                int32_t v1 = mulr16(k.a1, ic1) + mulr24(k.a2, v3);
                int32_t v2 = ic2 + mulr24(k.a2, ic1) + mulr24(k.a3, v3);
                int32_t hp = x[i] - mulr24(k.k, v1) - v2;
                ic1 = 2 * v1 - ic1;
                ic2 = 2 * v2 - ic2;
                x[i] = m < Q15 ? v2 + mulq15(v1 - v2, m) : v1 + mulq15(hp - v1, m - Q15);
            })
        }
        v->s1.ic1 = ic1;
        v->s1.ic2 = ic2;
        break;
    }
    case FLT_LEG: {
        svf_c k;
        svf_coef(&k, hz_of_oct(oct), c->f_q);
        for (i = 0; i < CTL;) {
            REP4({
                x[i] = svf_run(&v->s1, &k, x[i], c->leg_hp ? 3 : 1);
            })
        }
        break;
    }
    case FLT_EQ: {
        svf_c k;
        int32_t g = c->eq_g;
        svf_coef(&k, hz_of_oct(oct), c->eq_q);
        for (i = 0; i < CTL;) { /* x + (A^2 - 1) k bp */
            REP4({
                int32_t bp = svf_run(&v->s1, &k, x[i], 2);
                x[i] += mulq12(mulq12(bp, c->eq_k), g);
            })
        }
        break;
    }
#endif
    case FLT_LP4: {   /* a ladder: four TPT one-poles, the feedback from the last output a sample before (the zero-
                       * delay solve cost twice as much, on a voice that is short of time), the input soft-clipped;
                       * the feedback kept below where the sample's delay would let it run away */
        int32_t g = svf_g(hz_of_oct(oct)), G, k = c->lp4_k, comp = 4096 + k / 2, y4 = v->s2.ic2 >> 1;
        int32_t s0 = v->s1.ic1, s1 = v->s1.ic2, s2 = v->s2.ic1, s3 = v->s2.ic2;
        uint32_t den = (uint32_t)((1 << 24) + g) >> 8;
        G = Q16 - (int32_t)(0xFFFFFFFFu / den);              /* g / (1 + g) = 1 - 1 / (1 + g), Q16 */
        k = mulq16(k, Q16 - (G >> 1));                       /* (less of it as the cutoff nears the top) */
        for (i = 0; i < CTL;) {
            REP4({
                int32_t u = tanh_q15(mulq12(x[i], comp) - mulq12(y4, k)), vv;
                vv = mulq16(u - s0, G);                          /* v = (u - s) G, y = v + s, s = y + v */
                u = vv + s0;
                s0 = u + vv;
                vv = mulq16(u - s1, G);
                u = vv + s1;
                s1 = u + vv;
                vv = mulq16(u - s2, G);
                u = vv + s2;
                s2 = u + vv;
                vv = mulq16(u - s3, G);
                u = vv + s3;
                s3 = u + vv;
                y4 = u;
                x[i] = u;
            })
        }
        v->s1.ic1 = s0;
        v->s1.ic2 = s1;
        v->s2.ic1 = s2;
        v->s2.ic2 = s3;
        break;
    }
    default: {   /* COMB- / COMB+: a line tuned to FREQ as a note (220 x 2^((n - 69) / 12) Hz: n 127 is 6.3 kHz; the
                  * envelope moves it 127 semitones at full, KEY.T follows the note), the feedback through a low-pass
                  * at 22 kHz x ((LPF / 127)^2 + 0.2 f^2) */
        int32_t n16 = (c->f_v << 16) + ef * 127 + (int32_t)(((int64_t)c->f_key * (note16 - (48 << 16))) >> 16), fr, lp;
        int32_t coct = 133123 + n16 / 12;                        /* log2 220 + (n - 69) / 12, Q16 */
        uint32_t d8, w = v->cb_w;
        if (!v->cb) break;
        int32_t fb = c->cb_fb;
        coct = clampi(coct, 4 << 16, 909000);                 /* (~43 Hz the line's floor .. 15 kHz) */
        fr = clampi(n16 / 127, 0, Q16);                       /* f, 0 .. 1 (Q16) */
        lp = clampi(mulq15(c->cb_lpv, c->cb_lpv) + (int32_t)(((((int64_t)fr * fr) >> 17) * 13107) >> 16), 0, Q15);   /* (+ 0.2 f^2) */
        lp = lp1_coef(mulq15(22000, lp) + 20);
        d8 = (uint32_t)FS * 256u / (uint32_t)maxi(hz_of_oct(coct), 16);   /* the period, Q8 */
        d8 = d8 < 512u ? 512u : d8 > (COMB_N - 2u) << 8 ? (COMB_N - 2u) << 8 : d8;
        for (i = 0; i < CTL;) {
            REP4({
                uint32_t p = ((w << 8) - d8) & ((COMB_N << 8) - 1u), i0 = p >> 8, f8 = p & 255u;
                int32_t a = v->cb[i0], b = v->cb[(i0 + 1u) & (COMB_N - 1u)], d = a + (((b - a) * (int32_t)f8) >> 8), y;
                y = x[i] + mulq15(lp8(&v->cb_lp, d, lp), fb);
                v->cb[w] = (int16_t)sat16(y);
                w = (w + 1u) & (COMB_N - 1u);
                x[i] = y >> 1;
            })
        }
        v->cb_w = w;
        break;
    }
    }
}
/* BIT REDUCTION: bits from 16 down to ~1.9; a fractional depth crossfades the two whole ones about it */
AINL int32_t quant(int32_t x, uint32_t st, uint32_t inv)
{
    return (int32_t)(((int64_t)x * inv + 0x80000000LL) >> 32) * (int32_t)st;
}
FAST static void vc_br(const vck_t *c, int32_t *x)
{
    uint32_t i, b = (uint32_t)c->br_bits, bi = b >> 8, st0, st1, inv0, inv1;
    int32_t fr = (int32_t)(b & 255u) << 7;                    /* Q15 */
    if (bi >= 16u)
        return;
    st0 = 1u << (16u - bi);                                   /* the step at bi bits (Q15 full scale is 2^16 wide) */
    st1 = bi < 15u ? st0 >> 1 : 1u;
    inv0 = 0xFFFFFFFFu / st0;
    inv1 = 0xFFFFFFFFu / st1;
    for (i = 0; i < CTL;) {
        REP4({
            int32_t a = quant(x[i], st0, inv0);
            x[i] = a + mulq15(quant(x[i], st1, inv1) - a, fr);
        })
    }
}

/* the chain over a block of the machine's output (note16: the note played, semitones Q16; vel 1 .. 127); returns
 * 0 once the AMP envelope has ended */
FAST static int vc_block(vchain_t *v, const vck_t *c, int32_t *x, int32_t note16, int32_t vel)
{
    int32_t a0 = v->ae.lv, a1, fl;
    uint32_t i;
    fl = env_step(&v->fe, &c->fe, v->gate);
    a1 = env_step(&v->ae, &c->ae, v->gate);
    if (c->srr_inc)                              /* (SRR: always before the filter) */
        FAR(vc_srr)(v, c, x);
    if (c->od_g && !c->od_post)
        vc_od(v, c, x);
#if BG_USE_BW
    if (c->bw_on && c->bw_pre)
        vc_bw(v, c, x);
#endif
    vc_filter(v, c, x, note16, fl);
#if BG_USE_BW
    if (c->bw_on && !c->bw_pre)
        vc_bw(v, c, x);
#endif
    if (c->od_g && c->od_post)
        vc_od(v, c, x);
    if (c->br_bits)
        vc_br(c, x);
    {   /* the AMP envelope (a line across the block), VOL and the note's level */
        int32_t g = mulq15(c->vol, vel * 258), e = a0 >> 9, de = ((a1 >> 9) - e) / (int32_t)CTL;
        for (i = 0; i < CTL;) {
            REP4({
                e += de;
                x[i] = mulq15(mulq15(x[i], e), g);
            })
        }
    }
    return v->ae.st != EV_DONE;
}

/* ---- fmt.c ---- */
/* SPDX-License-Identifier: GPL-3.0-only
 * 4-OP: four operators -- C, A, B1, B2 -- after the Digitone II's (manual, A.2.1 and Appendix B).
 *
 *   ALGO       how the operators are connected (FT_ALG below): who modulates whom, which operator feeds back,
 *              which carriers make outputs X and Y, each output through its operator envelope or direct
 *   RATIO C/A/B  the operators' frequency ratios (B: B1 and B2 together, as the hands of a watch)
 *   HARM       the operators' waveforms: below 0, C's; above, A's and B1's -- sines with upper partials,
 *              crossfaded between the steps (HARM_* tables)
 *   DTUN       A and B2 pulled off their ratios (slightly up to the middle, then strongly)
 *   FDBK       the feedback operator's self-modulation
 *   MIX        X and Y crossfaded
 *   A / B envelopes: delay, attack, decay to an end level; triggered (ADE) or gated (ASDE: held at full while the
 *              note is, then the decay); LEV the modulation amount (B's macro-mapped to B1 and B2)
 *   RATIO OFFSET C, A, B1, B2; KEY TRACK A, B1, B2 (less modulation up the keyboard)
 * Phase modulation, as the classic FM synths: an operator's output moves its target's phase, two cycles at
 * full. */

#define OP_C 0
#define OP_A 1
#define OP_B1 2
#define OP_B2 3
/* an algorithm: the operators in the order they are computed, each one's modulators (bits of OP_*), the
 * feedback operator, and the outputs: X and Y the operators summed into each, those of them through their
 * envelope */
typedef struct { uint8_t order[4], mod[4], fb, x, xe, y, ye; } fmalg_t;
#define B(o) (1u << (o))
/* the Digitone II's eight, as its screen draws them (OS 1.12): X and Y from direct (unenveloped) carriers except
 * in 7 and 8, where A, B1 and B2 reach their outputs through their envelopes */
static const fmalg_t FT_ALG[8] = {
    /* 1: A -> C, B2 -> B1 -> C; A feeds back; X C, Y B1 */
    {{OP_B2, OP_A, OP_B1, OP_C}, {B(OP_A) | B(OP_B1), 0, B(OP_B2), 0}, OP_A, B(OP_C), 0, B(OP_B1), 0},
    /* 2: A -> C, B2 -> B1; B2 feeds back; X C, Y B1 */
    {{OP_B2, OP_A, OP_B1, OP_C}, {B(OP_A), 0, B(OP_B2), 0}, OP_B2, B(OP_C), 0, B(OP_B1), 0},
    /* 3: A -> C, B1, B2; A feeds back; X C + B2, Y B1 */
    {{OP_A, OP_B2, OP_B1, OP_C}, {B(OP_A), 0, B(OP_A), B(OP_A)}, OP_A, B(OP_C) | B(OP_B2), 0, B(OP_B1), 0},
    /* 4: B2 -> B1 -> A -> C; B2 feeds back; X C, Y B1 */
    {{OP_B2, OP_B1, OP_A, OP_C}, {B(OP_A), B(OP_B1), B(OP_B2), 0}, OP_B2, B(OP_C), 0, B(OP_B1), 0},
    /* 5: B2 -> B1, B1 and B2 -> A -> C; B1 feeds back; X C, Y A */
    {{OP_B2, OP_B1, OP_A, OP_C}, {B(OP_A), B(OP_B1) | B(OP_B2), B(OP_B2), 0}, OP_B1, B(OP_C), 0, B(OP_A), 0},
    /* 6: A and B2 -> C and B1; A feeds back; X C, Y B1 */
    {{OP_A, OP_B2, OP_B1, OP_C}, {B(OP_A) | B(OP_B2), 0, B(OP_A) | B(OP_B2), 0}, OP_A, B(OP_C), 0, B(OP_B1), 0},
    /* 7: A -> C, B2 -> B1; A feeds back; X C + A (enveloped), Y B1 + B2 (enveloped) */
    {{OP_A, OP_B2, OP_B1, OP_C}, {B(OP_A), 0, B(OP_B2), 0}, OP_A, B(OP_C) | B(OP_A), B(OP_A), B(OP_B1) | B(OP_B2),
     B(OP_B1) | B(OP_B2)},
    /* 8: A -> C; B1 (feeding back) and B2 alone; X C + B2 (enveloped), Y B1 (enveloped) -- the outputs as its DSP
     * sums them (its screen draws B2 to Y) */
    {{OP_A, OP_B2, OP_B1, OP_C}, {B(OP_A), 0, 0, 0}, OP_B1, B(OP_C) | B(OP_B2), B(OP_B2), B(OP_B1), B(OP_B1)},
};
#undef B

/* the ratio lists (x 4: quarters), the Digitone II's: C (and each of B1, B2): 19; A: 36 */
static const uint8_t FT_RC4[19] = {1, 2, 3, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60, 64};
static const uint8_t FT_RA4[36] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20,
                                   22, 24, 26, 28, 30, 32, 34, 36, 38, 40, 44, 48, 52, 56, 60, 64};

/* the operator envelope, a block at a time: delay, attack to full, (gated: held while the note is), decay to END */
enum { OE_DEL, OE_ATT, OE_SUS, OE_DEC, OE_END };
typedef struct { uint8_t st; uint16_t n; int32_t lv; } openv_t;
typedef struct {
    uint16_t del;
    int32_t att, dec;            /* the attack's step (Q24), the decay's factor towards END (Q16) */
    int32_t end;                 /* Q24 */
    uint8_t trig, rst;
} opeck_t;

typedef struct {
    const fmalg_t *alg;
    uint32_t r16[4];             /* each operator's ratio, Q16, offsets and detune in */
    int32_t lev[4];              /* each operator's LEV, 0 .. 127 x 256 (B1, B2: their shares of B's, the split law) */
    int32_t kt[4];               /* key tracking: KT / 127, Q15 */
    int32_t fb;                  /* FDBK: the phase offset at full, Q15 of a cycle (2 / pi at 127) */
    int32_t mixx, mixy;          /* the outputs' shares, Q15 */
    int8_t harm_c, harm_ab;      /* HARM: the harmonic wave for C, and for A and B1 (0: the sine) */
    opeck_t ea, eb;
    uint8_t phrt;                /* PHASE RESET: 0 off, 1 all, 2 C, 3 A + B, 4 A + B2 */
} ftck_t;

typedef struct {
    uint32_t ph[4];
    int32_t fb1, fb2;            /* the feedback operator's last two outputs */
    int32_t dep[4];              /* each operator's modulation depth as the last block ended (phase units a Q15 unit) */
    openv_t ea, eb;
    uint8_t gate;
} ftv_t;

/* the operator envelope's times: the Digitone II's (T_OPATK, T_OPDEC: attack 20 s and decay 60 s at 127); ADEL and
 * BDEL a bar at 120 BPM at full */
BG_COLD static void ope_cook(opeck_t *e, int32_t del, int32_t a, int32_t d, int32_t end, int32_t trg, int32_t rst)
{
    e->del = (uint16_t)(del > 0 ? clampi(us_blocks((uint32_t)clampi(del, 0, 127) * 15748u), 0, 0xFFFE) : 0);
#if BG_ALL_TABLES
    e->att = a > 0 ? (1 << 24) / clampi(us_blocks(T_OPATK[a & 127]), 1, 1 << 23) : 1 << 24;
    e->dec = d > 0 ? fall60_us(T_OPDEC[d & 127]) : 0;        /* (0: straight to END) */
#else
    e->att = a > 0 ? (1 << 24) / clampi(us_blocks(bg_t_opatk(a & 127)), 1, 1 << 23) : 1 << 24;
    e->dec = d > 0 ? fall60_us(bg_t_opdec(d & 127)) : 0;     /* (0: straight to END) */
#endif
    e->end = clampi(end, 0, 127) * ((1 << 24) / 127);
    e->trig = (uint8_t)(trg != 0);
    e->rst = (uint8_t)(rst != 0);
}
BG_COLD static void ft_cook(ftck_t *c, const sound_t *s)
{
    const int16_t *p = s->syn;
    int32_t rb = clampi(p[FT_RATB], 0, 360), dt = clampi(p[FT_DTUN], 0, 127), k;
    int32_t ofs[4] = {p[FT_OFSC], p[FT_OFSA], p[FT_OFSB1], p[FT_OFSB2]};
    uint32_t r4[4];
    c->alg = &FT_ALG[clampi(p[FT_ALGO], 0, 7)];
    r4[OP_C] = FT_RC4[clampi(p[FT_RATC], 0, 18)];
    r4[OP_A] = FT_RA4[clampi(p[FT_RATA], 0, 35)];
    r4[OP_B1] = FT_RC4[rb / 19];
    r4[OP_B2] = FT_RC4[rb % 19];
    for (k = 0; k < 4; k++) {   /* the ratio plus its offset: (value - 64) / 64 */
        int32_t r = (int32_t)(r4[k] << 14) + (clampi(ofs[k], 0, 127) - 64) * 1024;
        c->r16[k] = (uint32_t)maxi(r, 256);
    }
#if BG_ALL_TABLES
    c->r16[OP_A] += T_DTA[dt];                             /* DTUN: added to A's ratio and B2's (up to 0.5, 0.75) */
    c->r16[OP_B2] += T_DTB[dt];
#else
    c->r16[OP_A] += bg_t_dta(dt);
    c->r16[OP_B2] += bg_t_dtb(dt);
#endif
    c->lev[OP_C] = 0;
    c->lev[OP_A] = clampi(p[FT_ALEV], 0, 127) << 8;
    {   /* B's LEV split between B2 and B1 (the Digitone II's law): B2 rises to full by 3/8 of the turn, falls back to
         * an eighth by 3/4 while B1 rises to full, then rises to full again */
        int32_t x = clampi(p[FT_BLEV], 0, 127) * 256 / 127, w1, w2;   /* x / 256 */
        w1 = x <= 96 ? 0 : x <= 192 ? (8 * x - 768) / 3 : 256;
        w2 = x <= 96 ? 8 * x / 3 : x <= 192 ? 480 - 7 * x / 3 : (7 * x - 1280) / 2;
        c->lev[OP_B1] = clampi(w1, 0, 256) * 127;
        c->lev[OP_B2] = clampi(w2, 0, 256) * 127;
    }
    c->kt[OP_C] = 0;
    c->kt[OP_A] = clampi(p[FT_KTA], 0, 127) * Q15 / 127;
    c->kt[OP_B1] = clampi(p[FT_KTB1], 0, 127) * Q15 / 127;
    c->kt[OP_B2] = clampi(p[FT_KTB2], 0, 127) * Q15 / 127;
    c->fb = clampi(p[FT_FDBK], 0, 127) * 20860 / 127;      /* 2 / pi of a cycle at full */
    k = clampi(p[FT_MIX], 0, 127);                          /* 0 X .. 127 Y, linear */
    c->mixy = k * Q15 / 127;
    c->mixx = Q15 - c->mixy;
    k = clampi(p[FT_HARM], 37, 89) - 63;                   /* -26 .. 26 */
    c->harm_c = (int8_t)(k < 0 ? -k : 0);
    c->harm_ab = (int8_t)(k > 0 ? k : 0);
    ope_cook(&c->ea, p[FT_ADEL], p[FT_AATK], p[FT_ADEC], p[FT_AEND], p[FT_ATRG], p[FT_ARST]);
    ope_cook(&c->eb, p[FT_BDEL], p[FT_BATK], p[FT_BDEC], p[FT_BEND], p[FT_BTRG], p[FT_BRST]);
    c->phrt = (uint8_t)clampi(p[FT_PHRT], 0, 4);
}

static void ope_gate(openv_t *e, const opeck_t *c, int fresh)
{
    if (fresh || c->rst)
        e->lv = 0;
    e->st = c->del ? OE_DEL : OE_ATT;
    e->n = c->del;
}
AINL int32_t ope_step(openv_t *e, const opeck_t *c, int gate)
{
    switch (e->st) {
    case OE_DEL:
        if (e->n)
            e->n--;
        if (!e->n)
            e->st = OE_ATT;
        break;
    case OE_ATT:
        e->lv += c->att;
        if (e->lv >= 1 << 24) {
            e->lv = 1 << 24;
            e->st = c->trig || !gate ? OE_DEC : OE_SUS;
        }
        break;
    case OE_SUS:
        if (!gate)
            e->st = OE_DEC;
        break;
    case OE_DEC:
        e->lv = c->end + (int32_t)(((int64_t)(e->lv - c->end) * c->dec) >> 16);
        break;
    default:
        break;
    }
    return e->lv;
}

BG_COLD static void ft_on(ftv_t *v, const ftck_t *c, int fresh)
{
    uint32_t m = 0;
    if (fresh) {
        memset(v, 0, sizeof *v);
        m = 0xF;
    } else
        m = c->phrt == 1 ? 0xF : c->phrt == 2 ? 1u << OP_C : c->phrt == 3 ? 0xEu : c->phrt == 4 ? (1u << OP_A) | (1u << OP_B2) : 0;
    {
        uint32_t k;
        for (k = 0; k < 4u; k++)
            if ((m >> k) & 1u)
                v->ph[k] = 0;
    }
    ope_gate(&v->ea, &c->ea, fresh);
    ope_gate(&v->eb, &c->eb, fresh);
    v->gate = 1;
}
BG_COLD static void ft_off(ftv_t *v) { v->gate = 0; }

/* a wave of the single cycles (osc.c sc_ram): HARM's k (0: the sine, from its own table) */
AINL const int16_t *ft_wtab(int32_t k) { return k ? sc_tab(SC_FMH0 + (uint32_t)k) : 0; }
AINL int32_t ft_wave(const int16_t *t, uint32_t ph) { return t ? wt_rd(t, 24u, ph) : sinr(ph); }
/* the modulation depth of LEV x (0 .. 127 x 256) at envelope e (Q24): the Digitone II's curve looked up at LEV x the
 * envelope, 2.205 cycles at full -- as phase units a Q15 unit of the modulator (2^32 x 2.205 / 32768 at the top) */
AINL int32_t ft_depth(int32_t lev, int32_t e)
{
    int32_t x = (int32_t)(((int64_t)lev * (e >> 8)) >> 16), i = x >> 8, f = x & 255, a;   /* x: 0 .. 127 x 256 */
    if (i >= 127)
        return (T_LEV[127] * 9034) >> 10;
    a = T_LEV[i];
    return ((a + (((T_LEV[i + 1] - a) * f) >> 8)) * 9034) >> 10;  /* (x 2.205 x 2^32 / 2^30: 8.82) */
}

/* a block of the voice at its base phase increment inc (the note's), Q15 out */
__attribute__((noinline)) BG_COLD static void ft_render(ftv_t *v, const ftck_t *c, uint32_t inc, int32_t note16, int32_t *out)
{
    const fmalg_t *g = c->alg;
    uint32_t inc_o[4], k, i, nx, ny;
    int32_t ea0 = v->ea.lv, eb0 = v->eb.lv, ea1, eb1, dea, deb, ra, rb, d1[4], dd[4], dep[4];
    const int16_t *hw[4];
    int32_t hz = hz_of_oct(198656 + note16 / 12), w = Q15;  /* the note in Hz (log2 440 + (n - 69) / 12) */
    ea1 = ope_step(&v->ea, &c->ea, v->gate);
    eb1 = ope_step(&v->eb, &c->eb, v->gate);
    for (k = 0; k < 4u; k++) {
        uint64_t q = ((uint64_t)inc * c->r16[k]) >> 16;
        int32_t l = c->lev[k], e = k == OP_A ? ea1 : k == OP_C ? 1 << 24 : eb1;
        inc_o[k] = q > 0x7FFFFFFFu ? 0x7FFFFFFFu : (uint32_t)q;
        if (c->kt[k]) {                                      /* key tracking: from C1 to C7, less modulation */
            w = Q15 - mulq15(c->kt[k], clampi((hz - 33) * 16, 0, Q15));   /* (x / 2060 Hz, Q15: x 15.9) */
            l = mulq15(l, clampi(w, 0, Q15));
        }
        d1[k] = ft_depth(l, e);
        dep[k] = v->dep[k];
        dd[k] = (d1[k] - dep[k]) / (int32_t)CTL;
    }
    hw[OP_C] = ft_wtab(c->harm_c);
    hw[OP_A] = hw[OP_B1] = ft_wtab(c->harm_ab);
    hw[OP_B2] = 0;
    ra = ea0 >> 9;                                           /* the envelopes across the block, Q15 */
    rb = eb0 >> 9;
    dea = ((ea1 >> 9) - ra) / (int32_t)CTL;
    deb = ((eb1 >> 9) - rb) / (int32_t)CTL;
    nx = ny = 0;
    for (k = 0; k < 4u; k++) {
        nx += (g->x >> k) & 1u;
        ny += (g->y >> k) & 1u;
    }
    /* (the sample loop, one for each algorithm: its wiring constant, its tests gone; the phases in registers.
     * A modulator's output x its depth, low 32 bits: the 64-bit product's, as before) */
#define FT_MOD(A, op, sm) \
    if ((FT_ALG[A].mod[op] >> (sm)) & 1u)                                                                    \
        ph += (uint32_t)o[sm] * (uint32_t)dep[sm];
#define FT_OPJ(A, J)                                                                                          \
    {                                                                                                         \
        const uint32_t op = FT_ALG[A].order[J];                                                               \
        uint32_t ph = p[op];                                                                                  \
        FT_MOD(A, op, 0) FT_MOD(A, op, 1) FT_MOD(A, op, 2) FT_MOD(A, op, 3)                                   \
        if (op == FT_ALG[A].fb && c->fb)            /* feedback: x the operator's own level */               \
            ph += (uint32_t)mulq15(mulq15((fb1 + fb2) >> 1, c->fb), e[op]) << 17;                      \
        o[op] = ft_wave(hw[op], ph);                                                                          \
        if (op == FT_ALG[A].fb) {                                                                             \
            fb2 = fb1;                                                                                  \
            fb1 = o[op];                                                                                   \
        }                                                                                                     \
        p[op] += inc_o[op];                                                                                   \
    }
#define FT_OUT(A, j)                                                                                          \
    if ((FT_ALG[A].x >> (j)) & 1u)                                                                            \
        x += (FT_ALG[A].xe >> (j)) & 1u ? mulq15(o[j], e[j]) : o[j];                                          \
    if ((FT_ALG[A].y >> (j)) & 1u)                                                                            \
        y += (FT_ALG[A].ye >> (j)) & 1u ? mulq15(o[j], e[j]) : o[j];
#define FT_LOOP(A)                                                                                            \
    for (i = 0; i < CTL; i++) {                                                                               \
        int32_t o[4] = {0, 0, 0, 0}, e[4], x = 0, y = 0;                                                      \
        ra += dea;                                                                                            \
        rb += deb;                                                                                            \
        e[OP_C] = Q15;                                                                                        \
        e[OP_A] = ra;                                                                                         \
        e[OP_B1] = e[OP_B2] = rb;                                                                             \
        dep[0] += dd[0];                                                                                      \
        dep[1] += dd[1];                                                                                      \
        dep[2] += dd[2];                                                                                      \
        dep[3] += dd[3];                                                                                      \
        FT_OPJ(A, 0) FT_OPJ(A, 1) FT_OPJ(A, 2) FT_OPJ(A, 3)                                                   \
        FT_OUT(A, 0) FT_OUT(A, 1) FT_OUT(A, 2) FT_OUT(A, 3)                                                   \
        if (nx == 1u)                       /* (each output is two buffers summed: one alone, twice) */     \
            x *= 2;                                                                                           \
        if (ny == 1u)                                                                                         \
            y *= 2;                                                                                           \
        out[i] = (mulq15(x, c->mixx) + mulq15(y, c->mixy)) >> 1;                                              \
    }
    {
        uint32_t p[4];
        int32_t fb1 = v->fb1, fb2 = v->fb2;      /* (the feedback, as the phases, in registers: out may alias v) */
        p[0] = v->ph[0];
        p[1] = v->ph[1];
        p[2] = v->ph[2];
        p[3] = v->ph[3];
        switch ((uint32_t)(g - FT_ALG)) {
        case 0: FT_LOOP(0) break;
        case 1: FT_LOOP(1) break;
        case 2: FT_LOOP(2) break;
        case 3: FT_LOOP(3) break;
        case 4: FT_LOOP(4) break;
        case 5: FT_LOOP(5) break;
        case 6: FT_LOOP(6) break;
        default: FT_LOOP(7) break;
        }
        v->ph[0] = p[0];
        v->ph[1] = p[1];
        v->ph[2] = p[2];
        v->ph[3] = p[3];
        v->fb1 = fb1;
        v->fb2 = fb2;
    }
#undef FT_LOOP
#undef FT_OUT
#undef FT_OPJ
#undef FT_MOD
    for (k = 0; k < 4u; k++)
        v->dep[k] = d1[k];
}

/* ---- wav.c ---- */
/* SPDX-License-Identifier: GPL-3.0-only
 * WAVY: two oscillators and a noise, after the Digitone II's (manual, A.2.3).
 *
 *   TUN1/2     each oscillator's pitch (semitones from the note); OFS1/2 a further offset in hertz (the beating
 *              the same at every pitch); DRIF a slow random drift of both
 *   TBL1/2     PRIM (sine, triangle, saw, square) or HARM (waves sweeping through combinations of harmonics);
 *              WAV1/2 a position along the table, crossfading its waves
 *   PD1/2      phase distortion: the first and second halves of the cycle read at different speeds (on a square,
 *              its pulse width), 50 straight
 *   LEV1/2     their levels
 *   MOD        OFF, RING MOD (oscillator 2 multiplies oscillator 1), RING MOD FIXED (oscillator 2 at a fixed
 *              pitch, not following the note), HARD SYNC (oscillator 1 restarted by each of oscillator 2's cycles)
 *   RSET       the phases at a note: free, reset, or at random
 *   noise      its own envelope (ATK, HOLD -- 127: NOTE --, DEC), NLEV, a base-width band (BASE, WDTH), TYPE
 *              GRAIN (CHAR: its density), TUNED (sample and hold following the note; CHAR its pitch), S&H
 *              (sample and hold at a fixed rate, CHAR) */

typedef struct {
    int32_t tun16[2];            /* semitones Q16 */
    uint32_t ofs_inc[2];         /* the offset in hertz, as a phase step (signed, in two's complement) */
    uint8_t tbl[2];
    int32_t wav[2];              /* Q15 along the table */
    int32_t pd[2];               /* the breakpoint, Q16 of a cycle (0x8000: straight) */
    uint16_t pdk[2];             /* (build 95) how much faster PD reads its quicker half, Q8 (256: straight), to x 8 */
    int32_t lev[2];              /* Q15 */
    uint8_t mod, rset;
    int32_t drif;                /* the drift's depth, semitones Q16 */
    envck_t ne;                  /* the noise's envelope: the AMP envelope's, as AHD (HOLD 127: NOTE) */
    int32_t nlev;
    uint8_t ntype;
    int32_t nchar;               /* 0 .. 127 */
    int32_t gran;                /* GRAIN: an impulse a sample at these odds (Q16) */
    bwc_t nb;
} wtck_t;

typedef struct {
    uint32_t ph[2];
    env_t ne;                    /* the noise's envelope */
    rnd_t rn;
    int32_t s1, s2;
    uint32_t sh_ph;
    int32_t sh_v;
    int32_t dr, dr_t;            /* the drift, now and where it goes (semitones Q16) */
    uint8_t gate;
} wtv_t;

BG_COLD static void wt_cook(wtck_t *c, const sound_t *s)
{
    const int16_t *p = s->syn;
    uint32_t k;
    for (k = 0; k < 2u; k++) {
        int32_t tun = p[k ? WT_TUN2 : WT_TUN1], ofs = p[k ? WT_OFS2 : WT_OFS1], pd = p[k ? WT_PD2 : WT_PD1];
        c->tun16[k] = semi16(clampi(tun, 4, 124) - 64);
        c->ofs_inc[k] = (uint32_t)((clampi(ofs, 0, 100) - 50) * 19478);   /* +-10 Hz: 0.2 Hz a step (97391 / 5) */
        c->tbl[k] = (uint8_t)(p[k ? WT_TBL2 : WT_TBL1] != 0);
        c->wav[k] = clampi(p[k ? WT_WAV2 : WT_WAV1], 0, 120) * Q15 / 127;   /* (as the original: v / 127 along it) */
        c->pd[k] = 2048 + clampi(pd, 0, 100) * (65536 - 4096) / 100;   /* 3 % .. 97 % of the cycle */
        {
            int32_t sh = c->pd[k] < 32768 ? c->pd[k] : 65536 - c->pd[k];   /* (its shorter half) */
            c->pdk[k] = (uint16_t)clampi((int32_t)((32768u << 8) / (uint32_t)sh), 256, 2048);
        }
        c->lev[k] = clampi(p[k ? WT_LEV2 : WT_LEV1], 0, 127) * clampi(p[k ? WT_LEV2 : WT_LEV1], 0, 127) * Q15 / 16129;   /* p^2 */
    }
    c->mod = (uint8_t)clampi(p[WT_MOD], 0, 3);
    c->rset = (uint8_t)clampi(p[WT_RSET], 0, 2);
    c->drif = clampi(p[WT_DRIF], 0, 127) * (65536 / 2) / 127;   /* up to half a semitone */
#if BG_ALL_TABLES
    env_cook(&c->ne, 0, T_AATK[p[WT_NATK] & 127], p[WT_NHLD] >= 127 ? T_INF : T_AHOLD[p[WT_NHLD] & 127],
             T_ADEC[p[WT_NDEC] & 127], 0, T_ADEC[p[WT_NDEC] & 127], 0);
#else
    env_cook(&c->ne, 0, bg_t_aatk(p[WT_NATK] & 127), p[WT_NHLD] >= 127 ? T_INF : bg_t_ahold(p[WT_NHLD] & 127),
             T_ADEC[p[WT_NDEC] & 127], 0, T_ADEC[p[WT_NDEC] & 127], 0);
#endif
    c->nlev = clampi(p[WT_NLEV], 0, 127) * Q15 / 127;
    c->ntype = (uint8_t)clampi(p[WT_NTYP], 0, 2);
    c->nchar = clampi(p[WT_CHAR], 0, 127);
    {   /* GRAIN's odds 0.0001 + (0.992 - p)^2: white at 0, sparse at the top (as DRUM's GRAN) */
        int32_t d = 32512 - c->nchar * Q15 / 127;
        c->gran = maxi(7, (int32_t)(((int64_t)d * d) >> 14) + 7);
    }
#if BG_USE_BW
    bw_cook(&c->nb, p[WT_NBAS], p[WT_NWID]);
#endif
}
BG_COLD static void wt_on(wtv_t *v, const wtck_t *c, int fresh, uint32_t seed)
{
    if (fresh) {
        memset(v, 0, sizeof *v);
        rnd_seed(&v->rn, seed);
    }
    if (c->rset == 1)
        v->ph[0] = v->ph[1] = 0;
    else if (c->rset == 2) {
        v->ph[0] = rnd_next(&v->rn);
        v->ph[1] = rnd_next(&v->rn);
    }
    env_gate(&v->ne, &c->ne, 1);
    v->gate = 1;
}
BG_COLD static void wt_off(wtv_t *v, const wtck_t *c)
{
    v->gate = 0;
    env_release(&v->ne, &c->ne);
}

/* phase distortion: the phase bent so that the first half of the wave takes bp of the cycle (Q16); m1, m2:
 * 2^31 / bp and 2^31 / (1 - bp), once a block */
typedef struct { uint32_t bp, m1, m2; } pd_t;
FAST static void pd_set(pd_t *d, int32_t bp)
{
    d->bp = (uint32_t)bp;
    d->m1 = 0x80000000u / (uint32_t)bp;
    d->m2 = 0x80000000u / (uint32_t)(65536 - bp);
}
AINL uint32_t wt_pd(uint32_t ph, const pd_t *d)
{
    uint32_t x = ph >> 16;                               /* Q16 of the cycle */
    if (d->bp == 0x8000u)
        return ph;
    if (x < d->bp)
        return x * d->m1;
    return 0x80000000u + (x - d->bp) * d->m2;
}

__attribute__((noinline)) BG_COLD static void wt_render(wtv_t *v, const wtck_t *c, int32_t note16, int32_t *out)
{
    uint32_t inc[2], i, k, sync16;
    morph_t m[2];
    pd_t pd[2];
    int32_t ne0, dne, n;
    if ((rnd_next(&v->rn) & 1023u) < 4u)                 /* the drift: a new place every ~0.2 s, glided to */
        v->dr_t = (int32_t)(((int64_t)rnd_bi(&v->rn) * c->drif) >> 15);
    v->dr += (v->dr_t - v->dr) >> 7;
    for (k = 0; k < 2u; k++) {
        int32_t p16 = (k == 1u && c->mod == 2) ? (60 << 16) + c->tun16[1] : note16 + c->tun16[k] + v->dr;
        inc[k] = note_inc(p16) + c->ofs_inc[k];
        if ((int32_t)inc[k] < 0)
            inc[k] = 0;
        {   /* (the level from the pitch without the drift: one that moves would flip at a boundary, clicking) */
            uint32_t lv_inc = note_inc(k == 1u && c->mod == 2 ? p16 : p16 - v->dr);
            /* (build 95: PD reads its quicker half up to 16 times as fast -- the waves' level chosen at that speed,
             * up to 3 octaves up, so a strong PD buzzes, not aliases) */
            {
                uint64_t li = ((uint64_t)lv_inc * c->pdk[k]) >> 8;
                lv_inc = li > 0x7FFFFFFFu ? 0x7FFFFFFFu : (uint32_t)li;
            }
#if BG_ALL_WAVES
            if (c->tbl[k])
                morph_set(&m[k], WV_HARM0, WV_HARM_N, c->wav[k], lv_inc);
            else
#endif
                morph_set(&m[k], WV_PRIM0, WV_PRIM_N, c->wav[k], lv_inc);
        }
        pd_set(&pd[k], c->pd[k]);
    }
    sync16 = inc[1] >> 16 ? inc[0] / (inc[1] >> 16) : 0;  /* (hard sync: oscillator 1's phase per 2's, Q16) */
    ne0 = v->ne.lv;                                      /* the noise's envelope, a block on */
    env_step(&v->ne, &c->ne, v->gate);
    n = ne0 >> 9;
    dne = ((v->ne.lv >> 9) - n) / (int32_t)CTL;
    {
        uint32_t sh_inc = c->ntype == 1 ? note_inc(note16 + ((36 + (c->nchar - 64) / 2) << 16))   /* (TUNED: three
                                                                                         * octaves over the note) */
                                        : note_inc((c->nchar + 24) << 16);   /* (S&H: a fixed rate, from CHAR) */
        int32_t gr = c->gran;
        for (i = 0; i < CTL; i++) {
            uint32_t was = v->ph[1];
            int32_t o1, o2, y, nz;
            v->ph[1] += inc[1];
            o2 = morph_rd(&m[1], wt_pd(v->ph[1], &pd[1]));
            if (c->mod == 3 && v->ph[1] < was)           /* hard sync: oscillator 1 from the start */
                v->ph[0] = (uint32_t)(((uint64_t)v->ph[1] * sync16) >> 16);
            else
                v->ph[0] += inc[0];
            o1 = morph_rd(&m[0], wt_pd(v->ph[0], &pd[0]));
            if (c->mod == 1 || c->mod == 2)
                o1 = mulq15(o1, o2);
            y = mulq15(o1, c->lev[0]) + mulq15(o2, c->lev[1]);
            if (c->nlev) {
                n += dne;
                if (c->ntype == 0) {
                    if ((int32_t)(rnd_next(&v->rn) >> 16) < gr)
                        nz = rnd_bi(&v->rn);
                    else
                        nz = 0;
                } else {
                    uint32_t w = v->sh_ph;
                    v->sh_ph += sh_inc;
                    if (v->sh_ph < w)
                        v->sh_v = rnd_bi(&v->rn);
                    nz = v->sh_v;
                }
                nz = bw_run(&v->s1, &v->s2, &c->nb, nz);
                y += mulq15(mulq15(nz, n), c->nlev);
            }
            out[i] = y;
        }
    }
}

/* ------------------------------------------------------------ HIVE --- */
/* HIVE: a main oscillator and a swarm of six around it (manual, A.2.4).
 *   TUNE   semitones from the note
 *   SWRM, MAIN  the swarm's and the main oscillator's waveforms (a position along PRIM)
 *   DET    how far the six are spread about the main pitch: the Digitone II's spread, asymmetric, about 19 cents for
 *          the outermost at 64 and two semitones at 127 (T_SWDET)
 *   MIX    the swarm against the main oscillator (the main 0.25 down to 0.13, each of the six up to 0.105)
 *   M.OCT  the main oscillator one or two octaves down (the swarm stays)
 *   ANIM   the swarm's movement: its oscillators detuned in pairs by hidden LFOs at different rates
 *   N.MOD  noise modulating the swarm's pitches */
static const uint16_t SW_LFO[3] = {13, 21, 34};                         /* the pairs' LFOs, x 0.1 Hz */

typedef struct {
    int32_t tune16;
    int32_t swrm, main;          /* Q15 along PRIM */
#if defined(BG_COMPACT_TABLES) && BG_COMPACT_TABLES
    int32_t det[6];              /* the six offsets, semitones Q16 */
#else
    const int32_t *det;          /* the six offsets, semitones Q16 */
#endif
    int32_t det_hi;              /* the highest of them (the waves' level is chosen at it) */
    int32_t gm, gs;              /* the main's gain, each swarm voice's (Q15, x 4) */
    int32_t moct;                /* the main's octave, 0 .. -2 */
    int32_t anim16;              /* the LFOs' depth, semitones Q16 */
    int32_t nmod16;              /* the noise's depth, semitones Q16 */
} swck_t;
typedef struct {
    uint32_t ph[7];
    uint32_t lph[3];
    rnd_t rn;
    int32_t nlp[6];
} swv_t;

BG_COLD static void sw_cook(swck_t *c, const sound_t *s)
{
    const int16_t *p = s->syn;
    int32_t det = clampi(p[SW_DET], 0, 127), m = clampi(p[SW_MIX], 0, 127), a = clampi(p[SW_ANIM], 0, 127),
            n = clampi(p[SW_NMOD], 0, 127);
    c->tune16 = semi16(clampi(p[SW_TUNE], 4, 124) - 64);
    c->swrm = clampi(p[SW_SWRM], 0, 120) * Q15 / 127;      /* (as the original: v / 127 along it) */
    c->main = clampi(p[SW_MAIN], 0, 120) * Q15 / 127;
#if defined(BG_COMPACT_TABLES) && BG_COMPACT_TABLES
    {
        int32_t k0 = det >> 2, rem = det & 3, den = k0 >= 31 ? 3 : 4, j;
        if (k0 > 31) { k0 = 31; rem = 3; }
        for (j = 0; j < 6; j++) {
            int32_t a = T_SWDET_Q[k0 * 6 + j], b = T_SWDET_Q[(k0 + 1) * 6 + j];
            c->det[j] = a + ((b - a) * rem) / den;
        }
    }
#else
    c->det = &T_SWDET[det * 6];
#endif
    c->det_hi = c->det[5];
    c->gm = 32846 - m * 16240 / 127;                       /* 4 x (0.2506 - 0.1239 m) */
    c->gs = m * 13775 / 127;                               /* 4 x 0.1051 m */
    c->moct = clampi(p[SW_MOCT], 0, 2) - 2;
    c->anim16 = a * a * 32768 / 16129;                     /* p^2: up to half a semitone */
    c->nmod16 = n * n * 65536 / 16129;                     /* p^2: up to a semitone */
}
BG_COLD static void sw_on(swv_t *v, int fresh, uint32_t seed)
{
    uint32_t k;
    if (!fresh)
        return;
    memset(v, 0, sizeof *v);
    rnd_seed(&v->rn, seed);
    for (k = 0; k < 7u; k++)
        v->ph[k] = rnd_next(&v->rn);                      /* (free running: a swarm never starts in step) */
}
__attribute__((noinline)) FAST static void sw_render(swv_t *v, const swck_t *c, int32_t note16, int32_t *out)
{
    uint32_t inc[7], i, k;
    morph_t ms, mm;
    int32_t p0 = note16 + c->tune16, gm, gs;
    for (k = 0; k < 3u; k++)
        v->lph[k] += (uint32_t)SW_LFO[k] * 9739u * CTL;   /* 2^32 / FS / 10 a sample, x CTL */
    for (k = 0; k < 6u; k++) {
        int32_t d = c->det[k], l = sinr(v->lph[k >> 1] + (k & 1u) * 0x80000000u);
        int32_t nz;
        d += mulq15(l, c->anim16);
        v->nlp[k] += (rnd_bi(&v->rn) - v->nlp[k]) >> 3;    /* (a slow noise, a block at a time) */
        nz = mulq15(v->nlp[k] * 4, c->nmod16);
        inc[k] = note_inc(p0 + d + nz);
    }
    inc[6] = note_inc(p0 + (c->moct << 16) * 12);
    /* (the waves' band-limited level from the pitch before detune, animation and noise: a level chosen from the
     * moving pitch flips back and forth at a boundary, a click each time) */
    morph_set(&ms, WV_PRIM0, WV_PRIM_N, c->swrm, note_inc(p0 + c->det_hi));
    morph_set(&mm, WV_PRIM0, WV_PRIM_N, c->main, inc[6]);
    gs = c->gs;
    gm = c->gm;
    {   /* (each of the six through the block, its phase in a register; the two waves summed apart, crossfaded once a
         * sample on the sums: the same as crossfading each, but one multiply, not six) */
        int32_t sa[CTL], sb[CTL];
        const int16_t *ta = ms.a, *tb = ms.b;
        uint32_t sh = ms.sh, ish = 32u - ms.sh;
        for (i = 0; i < CTL;) {
            REP4({
                sa[i] = sb[i] = 0;
            })
        }
        for (k = 0; k < 6u; k++) {
            uint32_t ph = v->ph[k], dp = inc[k];
            if (ms.x)
                for (i = 0; i < CTL;) {
                    REP4({
                        uint32_t j;
                        int32_t f;
                        ph += dp;
                        j = ph >> sh;
                        f = (int32_t)((ph << ish) >> 17);
                        sa[i] += ta[j] + (((ta[j + 1u] - ta[j]) * f) >> 15);
                        sb[i] += tb[j] + (((tb[j + 1u] - tb[j]) * f) >> 15);
                    })
                }
            else
                for (i = 0; i < CTL;) {
                    REP4({
                        uint32_t j;
                        int32_t f;
                        ph += dp;
                        j = ph >> sh;
                        f = (int32_t)((ph << ish) >> 17);
                        sa[i] += ta[j] + (((ta[j + 1u] - ta[j]) * f) >> 15);
                    })
                }
            v->ph[k] = ph;
        }
        if (ms.x)
            for (i = 0; i < CTL;) {
                REP4({
                    sa[i] += (int32_t)(((int64_t)(sb[i] - sa[i]) * ms.x) >> 15);
                })
            }
        for (i = 0; i < CTL;) {
            REP4({
                v->ph[6] += inc[6];
                out[i] = mulq15(sa[i], gs) + mulq15(morph_rd(&mm, v->ph[6]), gm);
            })
        }
    }
}

/* ---- mangle.c (wreck_block) ---- */
#if BV_EXACT
FAST static void bg_wreck_block(uint32_t *rph, int32_t *x, const uint8_t *m)
{
    int32_t gf = 4096 + (int32_t)(m[M_FOLD] & 127u) * (4 * 4096) / 127, rg = (int32_t)(m[M_RING] & 127u) * 258;
    /* (RING FRQ: 20 Hz x 2^(8 octaves, less a little) -- 20 Hz a step of 2^32 / FS each sample) */
    uint32_t i, ph = *rph, inc = (uint32_t)(((uint64_t)1947820u * exp2_q16((int32_t)(m[M_RFRQ] & 127u) * 4111)) >> 16);
    int fold = m[M_FOLD] != 0;
    for (i = 0; i < CTL; i++) {
        int32_t v = x[i];
        if (fold) {                              /* (a triangle of period 4 x 32768: past full scale, it turns back) */
            uint32_t u = (uint32_t)(mulq12(v, gf) + 32768) & ((4u << 15) - 1u);
            v = (int32_t)(u < (2u << 15) ? u : (4u << 15) - u) - 32768;
        }
        v += mulq15(mulq15(v, sin_ph(ph)) - v, rg);
        ph += inc;
        x[i] = v;
    }
    *rph = ph;
}
#endif

/* ---- tracks.c (lim_block, ceiling) ---- */
#define TRACK_GAIN 6144
#define LIM 19661
#if BV_EXACT
FAST static void lim_block(int32_t *env, int32_t *g, int32_t *x)
{
    int32_t pk = 0, want, g0 = *g, dg;
    uint32_t i;
    for (i = 0; i < CTL;) {
        REP4({
            pk = maxi(pk, absi(x[i]));
        })
    }
    if (pk > *env)
        *env = pk;
    else
        *env -= *env >> 8;
    want = *env > LIM ? (int32_t)((uint32_t)LIM * 32768u / (uint32_t)*env) : Q15;
    if (want > g0 && g0 < Q15)
        want = g0 + ((want - g0) >> 3);
    dg = (want - g0) / (int32_t)CTL;
    for (i = 0; i < CTL;) {
        REP4({
            g0 += dg;
            x[i] = mulq15(x[i], g0);
        })
    }
    *g = want;
}
static inline int32_t ceiling(int32_t x)
{
    int32_t a = absi(x);
    if (a <= Q15 / 2)
        return x;
    a = Q15 / 2 + (tanh_q15((a - Q15 / 2) * 2) >> 1);
    return x < 0 ? -a : a;
}
#endif
