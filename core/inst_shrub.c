/* h1 - BUSH: 9-Algorithm Mipmapped Wavetable & Procedural Synth (Slot 16).
 * Six Fourier-bandlimited wavetable banks (21.0 KiB ROM, 3 octave mipmaps) + four zero-ROM
 * procedural engines (SHRUBBY graphic scan, ADDITIVE Chebyshev, CELL CA, RAVE PolyBLEP),
 * shared-frame unison, per-sample sub-block interpolation, per-voice ZDF filters (SVF,
 * MG Ladder 24dB, Acid Diode, 3-band Formant I-III), 140 Hz mono-sub stereo post w/ 0%-mix
 * bypass & hoisted OTT-Lite, and V4 Mirrored Wavetable Canyon visual.
 *
 *   K1 MORPH   wavetable frame scan / harmonic tilt / CA generation
 *   K2 WARP    phase distortion (BEND, SYNC WIN, ASYM/PWM, FM, MIRROR, QUANT) + 70-100% fold
 *   K3 CUTOFF  keytracked ZDF filter / vowel formant / COMB pitch & polarity
 *   K4 SUB     0-50% -1/-2 oct sub + body, 50-100% HYPER/DIM, noise & OTT-Lite (0% bypass)
 */
#include "internal.h"
#include "seq.h"
#include "dsp.h"
#include "gfx.h"
#include "inst_shrub_wt.inc"

enum {
    SH_MORPH = 0,
    SH_SYNC,
    SH_REESE,
    SH_GROWL,
    SH_OXIDE,
    SH_CELL,
    SH_SPEC,
    SH_COMB,
    SH_RAVE
};

static APART f32 sh_tsin(f32 t) { return tsin(t); }
static APART f32 sh_exp2fx(f32 x) { return exp2fx(x); }
static APART void sh_svf_set(Svf *f, f32 fc, f32 q, f32 isr) { svf_set(f, fc, q, isr); }
static APART f32 sh_svf_tick(const Svf *f, f32 s[2], f32 x, f32 *bp)
{
    f32 lp, b;
    SVF_TICK(*f, s, x, lp, b);
    if (bp) *bp = b;
    return lp;
}

static inline f32 nyq_guard(f32 d)
{
    return sat((0.40f - d) * 8.0f);
}

static inline f32 fast_tanh(f32 x)
{
    f32 x2;
    if (!(x >= -3.0f)) return -1.0f;             /* NaN-safe lower clamp */
    if (x > 3.0f) return 1.0f;
    x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

static inline f32 tape_drive(f32 x, f32 drv, f32 bias)
{
    return fast_tanh(x * drv + bias) - fast_tanh(bias);
}

static inline f32 svf_q_tuck(f32 fc, f32 q)
{
    if (fc < 120.0f && q > 0.72f)
        return lerpf(0.72f, q, sat((fc - 55.0f) * (1.0f / 65.0f)));
    return q;
}

static APART void oxide_svf_update(Svf *f1, Svf *f2, f32 ck, f32 wk, f32 pitch, f32 vel_n, f32 isr)
{
    f32 t_lp = sat(ck * 2.0f);
    f32 t_hp = sat((ck - 0.50f) * 2.0f);
    f32 kt = (1.0f - t_lp) * ((pitch - 60.0f) * (1.0f / 30.0f) + (vel_n - 0.5f) * 0.65f);
    f32 fc_lp = ck < 0.50f ? clampf(75.0f * sh_exp2fx(t_lp * 7.78136f + kt), 55.0f, 16500.0f) : 16500.0f;
    f32 q_lp = svf_q_tuck(fc_lp, lerpf(0.78f + 0.45f * wk, 0.72f, t_lp * t_lp));
    f32 fc_hp = clampf(35.0f * sh_exp2fx(t_hp * 7.42146f), 35.0f, 6000.0f);
    sh_svf_set(f1, fc_lp, q_lp, isr);
    sh_svf_set(f2, fc_hp, 0.72f + 0.30f * t_hp, isr);
}

/* ---- Wavetable frame builders (512 B shared stack frame for unison) --------------------- */

static inline f32 wt_read_128(const int16_t wf[128], f32 p)
{
    f32 pos = fractf(p) * 128.0f;
    int i0 = (int)pos & 127;
    int i1 = (i0 + 1) & 127;
    f32 f = pos - (f32)(int)pos;
    return ((f32)wf[i0] + ((f32)wf[i1] - (f32)wf[i0]) * f) * (1.0f / 32768.0f);
}

static inline f32 shrub_sample_tier(int bank, int frame, int tier, int i128)
{
    if (tier == 0)
        return (f32)SHRUB_WT_128[bank][frame][i128 & 127];
    if (tier == 1) {
        int j = (i128 >> 1) & 63;
        int j1 = (j + 1) & 63;
        f32 s0 = (f32)SHRUB_WT_64[bank][frame][j];
        if (!(i128 & 1))
            return s0;
        return 0.5f * (s0 + (f32)SHRUB_WT_64[bank][frame][j1]);
    }
    {
        int j = (i128 >> 2) & 31;
        int j1 = (j + 1) & 31;
        f32 f = (f32)(i128 & 3) * 0.25f;
        f32 s0 = (f32)SHRUB_WT_32[bank][frame][j];
        return s0 + ((f32)SHRUB_WT_32[bank][frame][j1] - s0) * f;
    }
}

static f32 shrub_eval_rom_pt(int bank, int f0, f32 ff, f32 dt_eff, int i128)
{
    int tA = 0, tB = 0;
    f32 tm = 0.0f;
    f32 a0, a1, vA;

    if (dt_eff <= 0.0060f) {
        tA = 0;
    } else if (dt_eff < 0.0085f) {
        tA = 0; tB = 1;
        tm = (dt_eff - 0.0060f) * (1.0f / 0.0025f);
    } else if (dt_eff <= 0.0200f) {
        tA = 1;
    } else if (dt_eff < 0.0270f) {
        tA = 1; tB = 2;
        tm = (dt_eff - 0.0200f) * (1.0f / 0.0070f);
    } else {
        tA = 2;
    }

    a0 = shrub_sample_tier(bank, f0, tA, i128);
    a1 = shrub_sample_tier(bank, f0 + 1, tA, i128);
    vA = a0 + (a1 - a0) * ff;

    if (tm > 0.0f) {
        f32 b0 = shrub_sample_tier(bank, f0, tB, i128);
        f32 b1 = shrub_sample_tier(bank, f0 + 1, tB, i128);
        f32 vB = b0 + (b1 - b0) * ff;
        vA += (vB - vA) * tm;
    }
    return vA;
}

/* SHRUBBY procedural graphic scan: Sine -> Tri -> Shark-Fin -> Trapezoid -> Folded Pulse */
static APART f32 shrubby_math(f32 p, f32 morph)
{
    f32 m = sat(morph) * 4.0f;
    int seg = iclamp((int)m, 0, 3);
    f32 u = m - (f32)seg;
    f32 s0 = sh_tsin(p);
    f32 tri = 1.0f - 4.0f * absf(fractf(p + 0.25f) - 0.5f);
    f32 shark = p < 0.80f ? (-1.0f + 2.0f * (p * 1.25f) * (p * 1.25f)) : (1.0f - 2.0f * (p - 0.80f) * 5.0f);
    f32 trap = clampf(tri * 2.2f, -1.0f, 1.0f);
    f32 fold = sh_tsin(s0 * 0.48f + 0.22f * sh_tsin(p * 3.0f));
    switch (seg) {
    case 0: return lerpf(s0, tri, u);
    case 1: return lerpf(tri, shark, u);
    case 2: return lerpf(shark, trap, u);
    default: return lerpf(trap, fold, u);
    }
}

/* CA RULE 30 / 60 / 90 / 150 evolution (8 generations x 16 cells in uint16_t) */
static APART void ca_gen_table(uint16_t gens[8], int rule)
{
    uint16_t r = 0x0942u;
    int g, b;
    for (g = 0; g < 8; g++) {
        uint16_t nxt = 0u;
        gens[g] = r;
        for (b = 0; b < 16; b++) {
            uint32_t l = (r >> ((b + 1) & 15)) & 1u;
            uint32_t c = (r >> b) & 1u;
            uint32_t rt = (r >> ((b + 15) & 15)) & 1u;
            uint32_t pat = (l << 2) | (c << 1) | rt;
            if (((uint32_t)rule >> pat) & 1u)
                nxt |= (uint16_t)(1u << b);
        }
        r = nxt ? nxt : 0x0181u;
    }
}

static APART uint16_t ca_pick_row(f32 morph, f32 warp, f32 *blend_out, uint16_t *next_row)
{
    static const uint8_t RULES[4] = {30, 90, 60, 150};
    uint16_t gens[8];
    int ri = iclamp((int)(sat(warp) * 3.999f), 0, 3);
    f32 gpos = sat(morph) * 7.0f;
    int g0 = iclamp((int)gpos, 0, 6);
    ca_gen_table(gens, RULES[ri]);
    *blend_out = gpos - (f32)g0;
    *next_row = gens[g0 + 1];
    return gens[g0];
}

static APART f32 ca_blep_row(uint16_t bits, f32 p, f32 dt)
{
    int ones = 0, b;
    f32 pos = fractf(p) * 16.0f;
    int c = (int)pos & 15;
    f32 f = pos - (f32)(int)pos;
    f32 dt16 = clampf(dt * 16.0f, 0.0001f, 0.45f);
    f32 dc, vc, vp, vn, y;
    for (b = 0; b < 16; b++)
        ones += (int)((bits >> b) & 1u);
    dc = (f32)(2 * ones - 16) * (1.0f / 16.0f);
    vc = (((bits >> c) & 1u) ? 1.0f : -1.0f) - dc;
    vp = (((bits >> ((c + 15) & 15)) & 1u) ? 1.0f : -1.0f) - dc;
    vn = (((bits >> ((c + 1) & 15)) & 1u) ? 1.0f : -1.0f) - dc;
    y = vc;
    if (f < dt16)
        y += 0.5f * (vc - vp) * blep(f, dt16);
    else if (f > 1.0f - dt16)
        y += 0.5f * (vn - vc) * blep(f, dt16);
    return y * 0.85f;
}

static APART void shrub_build_frame(int algo, f32 morph, f32 warp, f32 dt, int16_t wf[128])
{
    static const int8_t ALGO_BANK[NALGO] = {0, 1, 2, 3, 4, -1, -1, 5, -1};
    int bank = ALGO_BANK[algo], i, k;

    if (algo == SH_SPEC) {
        /* 16-harmonic Chebyshev recurrence with Nyquist fade */
        f32 duty = 0.50f - 0.35f * sat(warp);
        f32 odd_mask = 1.0f - 0.82f * sat(warp * 1.25f);
        f32 tilt = lerpf(1.45f, 0.42f, sat(morph));
        f32 form_k = lerpf(2.0f, 11.5f, sat(morph));
        f32 amp[16], max_v = 0.0f;
        f32 buf[128];

        for (k = 1; k <= 16; k++) {
            f32 fk = (f32)k;
            f32 nyq = k == 1 ? 1.0f : sat((0.42f - fk * dt) * 12.0f);
            f32 env = sh_exp2fx(-log2fx(fk) * tilt);
            f32 d = (fk - form_k) * 0.35f;
            f32 form = 1.0f + 1.35f * sat(morph * 1.3f) * sh_exp2fx(-d * d * 1.44f);
            f32 pwm_m = absf(sh_tsin(0.5f * fk * duty));
            f32 oe = (k & 1) ? 1.0f : odd_mask;
            amp[k - 1] = env * form * lerpf(1.0f, pwm_m * 1.4f, sat(warp)) * oe * nyq;
        }
        for (i = 0; i < 128; i++) {
            f32 u = (f32)i * (1.0f / 128.0f);
            f32 c = sh_tsin(u + 0.25f);
            f32 s = sh_tsin(u);
            f32 s0 = 0.0f, s1 = s;
            f32 sum = amp[0] * s1;
            for (k = 2; k <= 16; k++) {
                f32 s2 = 2.0f * c * s1 - s0;
                sum += amp[k - 1] * s2;
                s0 = s1;
                s1 = s2;
            }
            buf[i] = sum;
            if (absf(sum) > max_v)
                max_v = absf(sum);
        }
        {
            f32 sc = max_v > 0.05f ? minf(18000.0f, 29000.0f / max_v) : 16000.0f;
            for (i = 0; i < 128; i++)
                wf[i] = (int16_t)iclamp((int)clampf(buf[i] * sc, -32000.0f, 32000.0f), -32000, 32000);
        }
        return;
    }

    if (algo == SH_CELL) {
        /* Fourier-bandlimited fallback frame of the 16-cell CA pair for high pitches */
        f32 blend = 0.0f;
        uint16_t r0, r1 = 0;
        f32 s_re[12], s_im[12], buf[128], max_v = 0.0f;
        int max_k = 0, b;
        r0 = ca_pick_row(morph, warp, &blend, &r1);
        for (k = 1; k <= 12; k++) {
            f32 nyq = k == 1 ? 1.0f : sat((0.42f - (f32)k * dt) * 12.0f);
            f32 re = 0.0f, im = 0.0f;
            if (nyq <= 0.0f) break;
            for (b = 0; b < 16; b++) {
                f32 v = lerpf(((r0 >> b) & 1u) ? 1.0f : -1.0f, ((r1 >> b) & 1u) ? 1.0f : -1.0f, blend);
                f32 ph = (f32)(b * k) * (1.0f / 16.0f);
                re += v * sh_tsin(ph + 0.25f);
                im += v * sh_tsin(ph);
            }
            s_re[k - 1] = re * (nyq / ((f32)k * 8.0f));
            s_im[k - 1] = im * (nyq / ((f32)k * 8.0f));
            max_k = k;
        }
        for (i = 0; i < 128; i++) {
            f32 u = (f32)i * (1.0f / 128.0f);
            f32 c = sh_tsin(u + 0.25f), s = sh_tsin(u);
            f32 c0 = 1.0f, c1 = c, s0 = 0.0f, s1 = s;
            f32 sum = max_k >= 1 ? (s_re[0] * c1 + s_im[0] * s1) : 0.0f;
            for (k = 2; k <= max_k; k++) {
                f32 c2 = 2.0f * c * c1 - c0;
                f32 s2 = 2.0f * c * s1 - s0;
                sum += s_re[k - 1] * c2 + s_im[k - 1] * s2;
                c0 = c1; c1 = c2;
                s0 = s1; s1 = s2;
            }
            buf[i] = sum;
            if (absf(sum) > max_v)
                max_v = absf(sum);
        }
        {
            f32 sc = max_v > 0.05f ? minf(22000.0f, 29000.0f / max_v) : 16000.0f;
            for (i = 0; i < 128; i++)
                wf[i] = (int16_t)iclamp((int)clampf(buf[i] * sc, -32000.0f, 32000.0f), -32000, 32000);
        }
        return;
    }

    if (bank < 0)
        bank = 0;

    {
        f32 dt_eff = dt;
        f32 fpos = sat(morph) * 7.0f;
        int f0 = iclamp((int)fpos, 0, 6);
        f32 ff = fpos - (f32)f0;
        f32 sh_blend = 0.0f;

        if (algo == SH_SYNC)
            dt_eff = dt * (1.0f + warp * 3.0f);
        if (algo == SH_MORPH)
            sh_blend = 0.42f * nyq_guard(dt * 1.8f);

        for (i = 0; i < 128; i++) {
            f32 val = shrub_eval_rom_pt(bank, f0, ff, dt_eff, i);
            if (sh_blend > 0.001f) {
                f32 sh = shrubby_math((f32)i * (1.0f / 128.0f), morph) * 20000.0f;
                val = lerpf(val, sh, sh_blend);
            }
            /* Above ~3.5 kHz, fade gently toward pure fundamental sine to stay alias-free to C7+ */
            if (dt_eff > 0.080f) {
                f32 hi_f = sat((dt_eff - 0.080f) * (1.0f / 0.14f));
                f32 s1 = sh_tsin((f32)i * (1.0f / 128.0f)) * 18000.0f;
                val = lerpf(val, s1, hi_f);
            }
            wf[i] = (int16_t)iclamp((int)clampf(val, -32000.0f, 32000.0f), -32000, 32000);
        }
    }
}

/* ---- 18 Mathematical Serum Phase Warps (Alias-Guarded, +0 B SRAM) ----------------------- */

enum {
    BW_OFF = 0, BW_SYNC, BW_SYNC_WIN, BW_SYNC_HALF,
    BW_BEND_P, BW_BEND_M, BW_BEND_PM, BW_PWM,
    BW_ASYM_P, BW_ASYM_M, BW_ASYM_PM, BW_FLIP,
    BW_MIRROR, BW_QUANT, BW_FM_OSC, BW_FM_SUB,
    BW_FM_NOISE, BW_AM_RM, BW_NWARP
};

static APART f32 bush_pow_fast(f32 x, f32 e)
{
    x = sat(x);
    if (x <= 1.0e-6f) return 0.0f;
    return sh_exp2fx(log2fx(x) * e);
}

static APART f32 bush_warp_eval(int wmode, f32 p, f32 w, f32 dt,
                                f32 mod_osc, f32 mod_sub, f32 mod_nz, f32 vel_fm, f32 *win_out)
{
    *win_out = 1.0f;
    p = fractf(p);
    if (wmode <= BW_OFF || w <= 0.0005f)
        return p;

    switch (wmode) {
    case BW_SYNC: {
        f32 r = 1.0f + w * 4.5f;
        *win_out = 1.0f - 0.16f * w * sat((p - 0.90f) * 10.0f);
        return fractf(p * r);
    }
    case BW_SYNC_WIN: {
        f32 r = 1.0f + w * 4.5f;
        *win_out = 0.5f - 0.5f * sh_tsin(p + 0.25f);
        return fractf(p * r);
    }
    case BW_SYNC_HALF: {
        f32 r = 1.0f + w * 4.5f;
        *win_out = sh_tsin(p * 0.5f);
        return fractf(p * r);
    }
    case BW_BEND_P: {
        f32 s = p * 2.0f - 1.0f;
        f32 e = 1.0f + 1.55f * w;
        f32 v = bush_pow_fast(absf(s), e);
        return 0.5f + 0.5f * (s < 0.0f ? -v : v);
    }
    case BW_BEND_M: {
        f32 s = p * 2.0f - 1.0f;
        f32 e = 1.0f - 0.65f * w;
        f32 v = bush_pow_fast(absf(s), e);
        return 0.5f + 0.5f * (s < 0.0f ? -v : v);
    }
    case BW_BEND_PM: {
        f32 b = w * 0.28f * sh_tsin(p) - w * 0.11f * sh_tsin(p * 2.0f);
        return fractf(p + b);
    }
    case BW_PWM: {
        f32 pw_d = 1.0f - 0.78f * w;
        return p < pw_d ? (p / pw_d) : 1.0f;
    }
    case BW_ASYM_P: {
        f32 d = 0.5f - 0.40f * w;
        f32 pw = p < d ? (0.5f * p / d) : (0.5f + 0.5f * (p - d) / (1.0f - d));
        return fractf(pw + 0.06f * w * sh_tsin(pw * 2.0f));
    }
    case BW_ASYM_M: {
        f32 d = 0.5f + 0.40f * w;
        return p < d ? (0.5f * p / d) : (0.5f + 0.5f * (p - d) / (1.0f - d));
    }
    case BW_ASYM_PM: {
        f32 d = clampf(0.5f + (0.5f - w) * 0.78f, 0.10f, 0.90f);
        return p < d ? (0.5f * p / d) : (0.5f + 0.5f * (p - d) / (1.0f - d));
    }
    case BW_FLIP: {
        f32 sp = 1.0f - 0.85f * w;
        *win_out = p < sp ? 1.0f : -1.0f;
        return p;
    }
    case BW_MIRROR: {
        f32 pm = 1.0f - absf(2.0f * fractf(p * (1.0f + 1.5f * w)) - 1.0f);
        return lerpf(p, pm, sat(w * 1.35f));
    }
    case BW_QUANT: {
        f32 qamt = w * nyq_guard(dt * 1.5f);
        f32 steps = maxf(2.0f, 32.0f - 28.0f * qamt);
        f32 pq = (f32)ifloor(clampf(p * steps, 0.0f, 32.0f)) / steps;
        return lerpf(p, pq, sat(qamt * 1.15f));
    }
    case BW_FM_OSC:
        return fractf(p + nyq_guard(dt) * (w * 0.55f) * vel_fm * mod_osc);
    case BW_FM_SUB: {
        f32 pw = fractf(p + nyq_guard(dt) * (w * 0.42f) * vel_fm * mod_sub);
        if (w > 0.45f) {
            f32 fl = sat((w - 0.45f) * (1.0f / 0.55f));
            pw = lerpf(pw, 1.0f - absf(2.0f * pw - 1.0f), 0.50f * fl);
        }
        return pw;
    }
    case BW_FM_NOISE:
        return fractf(p + nyq_guard(dt * 1.4f) * (w * 0.28f) * mod_nz);
    case BW_AM_RM:
        *win_out = lerpf(1.0f, mod_osc, w);
        return p;
    default:
        return p;
    }
}

/* ---- Full BushPatch State, Hydration, Serialization & Parametric LFO/AHDSR -------------- */

static BushPatch BP;
static f32 ch1_x = 0.1f, ch1_y = 0.0f, ch1_z = 0.0f;
static f32 ch2_x = 0.2f, ch2_y = 0.1f, ch2_z = 0.0f;

static const uint8_t ALGO_DEF_WARP[NALGO] = {
    BW_BEND_PM, BW_SYNC_WIN, BW_ASYM_P, BW_FM_SUB, BW_FM_OSC,
    BW_MIRROR,  BW_PWM,      BW_ASYM_M, BW_SYNC_WIN
};
static const uint8_t ALGO_DEF_FLT[NALGO] = {1, 5, 7, 13, 10, 2, 0, 11, 5};
static const uint8_t ALGO_DEF_VOICES[NALGO] = {2, 2, 3, 1, 1, 1, 2, 1, 4};
static const uint8_t ALGO_DEF_DET[NALGO]    = {14, 10, 28, 0, 0, 0, 14, 0, 36};
static const uint8_t ALGO_DEF_RES[NALGO]    = {28, 35, 45, 50, 24, 48, 22, 55, 24};
static const uint8_t ALGO_DEF_DRV[NALGO]    = {8,  10, 20, 24, 22, 8,  0,  10, 12};

static const f32 BUSH_SYNC_BEATS[19] = {
    32.0f, 16.0f, 8.0f, 4.0f, 3.0f, 2.0f, 1.5f, 1.0f, 0.75f,
    2.0f / 3.0f, 0.5f, 0.375f, 1.0f / 3.0f, 0.25f, 3.0f / 16.0f,
    1.0f / 6.0f, 0.125f, 0.0625f, 1.0f / 24.0f
};

static struct {
    f32 lfo_ph[2];
    f32 lfo_val[2];
    f32 lfo_rnd[2];
    uint32_t lfo_rng;
    f32 sh_env2, sh_env2_lin, sh_env2_t;
    uint8_t sh_env2_stg, sh_was_held;
    f32 ch[4];
    f32 ui_env_x[2];
    f32 ui_mod[BM_NDST];
} SB;

SMALL BushPatch *bush_patch(void) { return &BP; }
SMALL int bush_osc_b_active(void) { return BP.osc[1].level > 0; }

SMALL void bush_chaos_state(f32 out[4])
{
    out[0] = clampf(ch1_x * 0.045f, -1.0f, 1.0f);
    out[1] = clampf((ch1_z - 25.0f) * 0.045f, -1.0f, 1.0f);
    out[2] = clampf(ch2_x * 0.085f, -1.0f, 1.0f);
    out[3] = clampf(ch2_y * 0.085f, -1.0f, 1.0f);
}

SMALL void bush_ui_telemetry(f32 env_x[2], f32 lfo_ph[2], f32 mod_off[BM_NDST])
{
    int i;
    if (env_x) { env_x[0] = SB.ui_env_x[0]; env_x[1] = SB.ui_env_x[1]; }
    if (lfo_ph) { lfo_ph[0] = SB.lfo_ph[0]; lfo_ph[1] = SB.lfo_ph[1]; }
    if (mod_off)
        for (i = 0; i < BM_NDST; i++)
            mod_off[i] = SB.ui_mod[i];
}

static SMALL void bush_hydrate_for_algo(int algo)
{
    int a = iclamp(algo, 0, NALGO - 1), i;
    const uint8_t *kd = h1_knob_default(15, a);
    uint8_t *raw = (uint8_t *)&BP;
    for (i = 0; i < (int)sizeof(BP); i++)
        raw[i] = 0;

    BP.magic = BUSH_MAGIC;
    BP.ver   = BUSH_VER;

    BP.osc[0].bank      = (uint8_t)a;
    BP.osc[0].pos       = kd[0];
    BP.osc[0].warp_mode = ALGO_DEF_WARP[a];
    BP.osc[0].warp_amt  = kd[1];
    BP.osc[0].level     = 80;
    BP.osc[0].voices    = ALGO_DEF_VOICES[a];
    BP.osc[0].detune    = ALGO_DEF_DET[a];
    BP.osc[0].blend     = 65;
    BP.osc[0].width     = 75;
    BP.osc[0].range     = 2;
    BP.osc[0].rand_ph   = (a == SH_RAVE || a == SH_REESE) ? 65 : 15;

    BP.osc[1].bank      = 0;
    BP.osc[1].pos       = 25;
    BP.osc[1].warp_mode = BW_BEND_PM;
    BP.osc[1].warp_amt  = 0;
    BP.osc[1].level     = 0;
    BP.osc[1].voices    = 1;
    BP.osc[1].detune    = 18;
    BP.osc[1].blend     = 65;
    BP.osc[1].width     = 60;
    BP.osc[1].fine      = 5;
    BP.osc[1].range     = 2;
    BP.osc[1].rand_ph   = 20;

    BP.sub_shape   = (a == SH_REESE) ? 3 : 0;
    BP.sub_oct     = -1;
    BP.sub_bus     = (a == SH_GROWL || a == SH_OXIDE || a == SH_CELL || a == SH_COMB) ? 2 : 0;
    BP.sub_lvl     = kd[3];
    BP.noise_col   = (a == SH_CELL) ? 4 : 0;
    BP.noise_pitch = 50;
    BP.noise_lvl   = 0;

    BP.flt_type     = ALGO_DEF_FLT[a];
    BP.flt_cut      = kd[2];
    BP.flt_res      = ALGO_DEF_RES[a];
    BP.flt_drv      = ALGO_DEF_DRV[a];
    BP.flt_mix      = 100;
    BP.flt_morph    = 50;
    BP.flt_keytrk   = 1;
    BP.flt_env2     = 0;
    BP.flt_stereo   = 20;
    BP.flt_route    = 0x07u;
    BP.flt_mix_mode = 0;

    BP.env[0].atk = 2;  BP.env[0].dec = 48; BP.env[0].sus = 72; BP.env[0].rel = 28;
    BP.env[0].hold = 0; BP.env[0].a_crv = 0; BP.env[0].d_crv = -50; BP.env[0].r_crv = -50;

    BP.env[1].atk = 2;  BP.env[1].dec = 42; BP.env[1].sus = 0;  BP.env[1].rel = 22;
    BP.env[1].hold = 0; BP.env[1].a_crv = 0; BP.env[1].d_crv = -55; BP.env[1].r_crv = -50;

    for (i = 0; i < 2; i++) {
        BP.lfo[i].rate     = i == 0 ? 40 : 52;
        BP.lfo[i].skew     = i == 0 ? 50 : 0;
        BP.lfo[i].bpm_sync = (uint8_t)i;
        BP.lfo[i].mode     = 1;
        BP.lfo[i].phase    = 0;
        BP.lfo[i].bipolar  = (uint8_t)(1 - i);
        BP.lfo[i].start    = 0;
        BP.lfo[i].peak     = 100;
        BP.lfo[i].end_lv   = 0;
        BP.lfo[i].random   = 0;
        BP.lfo[i].pt_x     = 0;
        BP.lfo[i].pt_y     = 50;
        BP.lfo[i].smooth   = i == 0 ? 35 : 0;
        BP.lfo[i].depth    = 100;
    }
    BP.chaos_rate[0] = 35; BP.chaos_bpm[0] = 0;
    BP.chaos_rate[1] = 30; BP.chaos_bpm[1] = 0;

    BP.mat[0].src = BM_SRC_LFO1; BP.mat[0].dst = BM_DST_A_POS;   BP.mat[0].amt = 0; BP.mat[0].flags_aux = 1;
    BP.mat[1].src = BM_SRC_ENV2; BP.mat[1].dst = BM_DST_CUTOFF;  BP.mat[1].amt = 0; BP.mat[1].flags_aux = 0;
    BP.mat[2].src = BM_SRC_CH1X; BP.mat[2].dst = BM_DST_A_WARP;  BP.mat[2].amt = 0; BP.mat[2].flags_aux = 1;
    BP.mat[3].src = BM_SRC_LFO2; BP.mat[3].dst = BM_DST_B_LVL;   BP.mat[3].amt = 0; BP.mat[3].flags_aux = 0;
}

SMALL void bush_on_algo_change(int algo)
{
    int a = iclamp(algo, 0, NALGO - 1);
    bush_hydrate_for_algo(a);
    BP.osc[0].pos      = KNOBS(15, a)[0];
    BP.osc[0].warp_amt = KNOBS(15, a)[1];
    BP.flt_cut         = KNOBS(15, a)[2];
    BP.sub_lvl         = KNOBS(15, a)[3];
}

SMALL void bush_load_init(void)
{
    bush_hydrate_for_algo(0);
    st.ip[15].algo        = 0;
    BP.osc[0].bank        = 0;
    BP.osc[0].pos         = 0;
    BP.osc[0].warp_mode   = BW_OFF;
    BP.osc[0].warp_amt    = 0;
    BP.osc[0].level       = 80;
    BP.osc[0].voices      = 1;
    BP.osc[0].detune      = 0;
    BP.osc[0].blend       = 50;
    BP.osc[0].width       = 0;
    BP.osc[0].rand_ph     = 0;
    BP.osc[1].bank        = 0;
    BP.osc[1].pos         = 0;
    BP.osc[1].warp_mode   = BW_OFF;
    BP.osc[1].warp_amt    = 0;
    BP.osc[1].level       = 0;
    BP.osc[1].voices      = 1;
    BP.osc[1].detune      = 0;
    BP.osc[1].blend       = 50;
    BP.osc[1].width       = 0;
    BP.osc[1].rand_ph     = 0;
    BP.sub_lvl            = 0;
    BP.sub_bus            = 2;
    BP.noise_lvl          = 0;
    BP.flt_type           = 5;
    BP.flt_cut            = 100;
    BP.flt_res            = 0;
    BP.flt_drv            = 0;
    BP.flt_mix            = 100;
    BP.flt_env2           = 0;
    st.ip[15].env[0] = BP.env[0].atk = 4;
    st.ip[15].env[1] = BP.env[0].dec = 50;
    st.ip[15].env[2] = BP.env[0].sus = 100;
    st.ip[15].env[3] = BP.env[0].rel = 22;
    {
        int s;
        for (s = 0; s < BUSH_MAT_N; s++) {
            BP.mat[s].src = BM_SRC_NONE;
            BP.mat[s].dst = BM_DST_NONE;
            BP.mat[s].amt = 0;
            BP.mat[s].curve = 0;
            BP.mat[s].flags_aux = 0;
            BP.mat[s].aux_curve = 0;
        }
    }
    KNOBS_NOW(15)[0] = 0;
    KNOBS_NOW(15)[1] = 0;
    KNOBS_NOW(15)[2] = 100;
    KNOBS_NOW(15)[3] = 0;
    eng_bush_release_held();
}

static SMALL void bush_sanitize(void)
{
    int i;
    BP.magic = BUSH_MAGIC;
    BP.ver   = BUSH_VER;
    for (i = 0; i < 2; i++) {
        BushOsc *o = &BP.osc[i];
        o->bank      = (uint8_t)iclamp(o->bank, 0, NALGO - 1);
        o->pos       = (uint8_t)iclamp(o->pos, 0, 100);
        o->warp_mode = (uint8_t)iclamp(o->warp_mode, 0, BW_NWARP - 1);
        o->warp_amt  = (uint8_t)iclamp(o->warp_amt, 0, 100);
        o->level     = (uint8_t)iclamp(o->level, 0, 100);
        o->voices    = (uint8_t)iclamp(o->voices, 1, 8);
        o->detune    = (uint8_t)iclamp(o->detune, 0, 100);
        o->blend     = (uint8_t)iclamp(o->blend, 0, 100);
        o->width     = (int8_t)iclamp(o->width, -100, 100);
        o->oct       = (int8_t)iclamp(o->oct, -4, 4);
        o->semi      = (int8_t)iclamp(o->semi, -12, 12);
        o->fine      = (int8_t)iclamp(o->fine, -100, 100);
        o->range     = (uint8_t)iclamp(o->range, 0, 48);
        o->pan       = (int8_t)iclamp(o->pan, -50, 50);
        o->phase     = (uint8_t)iclamp(o->phase, 0, 101);
        o->rand_ph   = (uint8_t)iclamp(o->rand_ph, 0, 100);
    }
    BP.sub_shape    = (uint8_t)iclamp(BP.sub_shape, 0, 5);
    BP.sub_oct      = (int8_t)iclamp(BP.sub_oct, -4, 4);
    BP.sub_bus      = (uint8_t)iclamp(BP.sub_bus, 0, 2);
    BP.sub_lvl      = (uint8_t)iclamp(BP.sub_lvl, 0, 100);
    BP.noise_col    = (uint8_t)iclamp(BP.noise_col, 0, 6);
    BP.noise_pitch  = (uint8_t)iclamp(BP.noise_pitch, 0, 100);
    BP.noise_lvl    = (uint8_t)iclamp(BP.noise_lvl, 0, 100);
    BP.flt_type     = (uint8_t)iclamp(BP.flt_type, 0, 13);
    BP.flt_cut      = (uint8_t)iclamp(BP.flt_cut, 0, 100);
    BP.flt_res      = (uint8_t)iclamp(BP.flt_res, 0, 100);
    BP.flt_drv      = (uint8_t)iclamp(BP.flt_drv, 0, 100);
    BP.flt_mix      = (uint8_t)iclamp(BP.flt_mix, 0, 100);
    BP.flt_morph    = (uint8_t)iclamp(BP.flt_morph, 0, 100);
    BP.flt_keytrk   = (uint8_t)(BP.flt_keytrk ? 1 : 0);
    BP.flt_env2     = (int8_t)iclamp(BP.flt_env2, -100, 100);
    BP.flt_stereo   = (uint8_t)iclamp(BP.flt_stereo, 0, 100);
    BP.flt_route   &= 0x07u;
    BP.flt_mix_mode = (uint8_t)(BP.flt_mix_mode ? 1 : 0);
    for (i = 0; i < 2; i++) {
        BushEnv *e = &BP.env[i];
        BushLfo *l = &BP.lfo[i];
        e->atk   = (uint8_t)iclamp(e->atk, 0, 100);
        e->dec   = (uint8_t)iclamp(e->dec, 0, 100);
        e->sus   = (uint8_t)iclamp(e->sus, 0, 100);
        e->rel   = (uint8_t)iclamp(e->rel, 0, 100);
        e->hold  = (uint8_t)iclamp(e->hold, 0, 100);
        e->a_crv = (int8_t)iclamp(e->a_crv, -100, 100);
        e->d_crv = (int8_t)iclamp(e->d_crv, -100, 100);
        e->r_crv = (int8_t)iclamp(e->r_crv, -100, 100);
        l->rate     = (uint8_t)iclamp(l->rate, 0, 100);
        l->skew     = (uint8_t)iclamp(l->skew, 0, 100);
        l->bpm_sync = (uint8_t)(l->bpm_sync ? 1 : 0);
        l->mode     = (uint8_t)iclamp(l->mode, 0, 2);
        l->phase    = (uint8_t)iclamp(l->phase, 0, 100);
        l->bipolar  = (uint8_t)(l->bipolar ? 1 : 0);
        l->start    = (uint8_t)iclamp(l->start, 0, 100);
        l->peak     = (uint8_t)iclamp(l->peak, 0, 100);
        l->end_lv   = (uint8_t)iclamp(l->end_lv, 0, 100);
        l->random   = (uint8_t)iclamp(l->random, 0, 2);
        l->pt_x     = (uint8_t)iclamp(l->pt_x, 0, 100);
        l->pt_y     = (uint8_t)iclamp(l->pt_y, 0, 100);
        l->smooth   = (uint8_t)iclamp(l->smooth, 0, 100);
        l->depth    = (uint8_t)iclamp(l->depth, 0, 100);
        BP.chaos_rate[i] = (uint8_t)iclamp(BP.chaos_rate[i], 0, 100);
        BP.chaos_bpm[i]  = (uint8_t)(BP.chaos_bpm[i] ? 1 : 0);
    }
    for (i = 0; i < BUSH_MAT_N; i++) {
        BushModSlot *m = &BP.mat[i];
        uint8_t aux = (uint8_t)((m->flags_aux >> 2) & 0x3Fu);
        if (aux >= BM_NSRC) aux = 0;
        m->src       = (uint8_t)iclamp(m->src, 0, BM_NSRC - 1);
        m->dst       = (uint8_t)iclamp(m->dst, 0, BM_NDST - 1);
        m->amt       = (int8_t)iclamp(m->amt, -100, 100);
        m->curve     = (int8_t)iclamp(m->curve, -100, 100);
        m->flags_aux = (uint8_t)((m->flags_aux & 3u) | (aux << 2));
        m->aux_curve = (int8_t)iclamp(m->aux_curve, -100, 100);
    }
}

SMALL void bush_state_pack(uint8_t *dst)
{
    const uint8_t *s = (const uint8_t *)&BP;
    uint32_t i;
    if (BP.magic != BUSH_MAGIC || BP.ver != BUSH_VER)
        bush_hydrate_for_algo(st.ip[15].algo);
    for (i = 0; i < (uint32_t)sizeof(BushPatch); i++)
        dst[i] = s[i];
}

SMALL void bush_state_unpack(const uint8_t *src)
{
    uint32_t i;
    if (!src || src[0] != BUSH_MAGIC || src[1] != BUSH_VER) {
        bush_hydrate_for_algo(st.ip[15].algo);
        return;
    }
    for (i = 0; i < (uint32_t)sizeof(BushPatch); i++)
        ((uint8_t *)&BP)[i] = src[i];
    bush_sanitize();
}

SMALL f32 bush_lfo_shape_eval(const BushLfo *lf, f32 ph01)
{
    f32 wx[5], wy[5];
    int npts = 0, k;
    f32 u = fractf(ph01 + (f32)lf->phase * 0.01f);
    f32 sk = (f32)lf->skew * 0.01f;
    f32 st_v = (f32)lf->start * 0.01f, pk_v = (f32)lf->peak * 0.01f, en_v = (f32)lf->end_lv * 0.01f;
    int has_pt = (lf->pt_x > 0);
    f32 ptx = (f32)lf->pt_x * 0.01f, pty = (f32)lf->pt_y * 0.01f;
    f32 sm = (f32)lf->smooth * 0.01f;
    f32 v;

    wx[npts] = 0.0f; wy[npts++] = (sk <= 0.005f) ? pk_v : st_v;
    if (has_pt && ptx > 0.005f && ptx < sk - 0.005f) { wx[npts] = ptx; wy[npts++] = pty; }
    if (sk > 0.005f && sk < 0.995f) { wx[npts] = sk; wy[npts++] = pk_v; }
    if (has_pt && ptx >= sk && ptx < 0.995f) { wx[npts] = ptx; wy[npts++] = pty; }
    wx[npts] = 1.0f; wy[npts++] = (sk >= 0.995f) ? pk_v : en_v;

    v = wy[npts - 1];
    for (k = 0; k < npts - 1; k++) {
        if (u >= wx[k] && u <= wx[k + 1]) {
            f32 span = wx[k + 1] - wx[k];
            f32 t = span > 1.0e-4f ? (u - wx[k]) / span : 0.0f;
            if (sm > 0.01f)
                t = lerpf(t, t * t * (3.0f - 2.0f * t), sm);
            v = lerpf(wy[k], wy[k + 1], t);
            break;
        }
    }
    v = sat(v);
    if (lf->bipolar)
        v = v * 2.0f - 1.0f;
    return v * ((f32)lf->depth * 0.01f);
}

static APART f32 bush_lfo_hz(uint8_t rate, uint8_t bpm_sync, f32 bpm)
{
    if (bpm_sync) {
        int idx = iclamp((rate * 18 + 50) / 100, 0, 18);
        return maxf(bpm, 40.0f) / (60.0f * BUSH_SYNC_BEATS[idx]);
    }
    return 0.02f * sh_exp2fx((f32)rate * 0.1164f);
}

static APART f32 bush_env_sec(uint8_t v)
{
    if (v == 0) return 0.0005f;
    return 0.001f * sh_exp2fx((f32)v * 0.1496f);
}

static APART f32 bush_curve_shape(f32 u, int8_t crv_pct)
{
    f32 c = (f32)crv_pct * 0.01f;
    u = sat(u);
    if (absf(c) < 0.02f) return u;
    return bush_pow_fast(u, sh_exp2fx(-c * 1.65f));
}

static APART f32 bush_env_step(const BushEnv *e, int gate, f32 age, f32 dt_blk,
                               uint8_t *stg_p, f32 *lin_p)
{
    uint8_t stg = *stg_p;
    f32 lin = *lin_p;
    f32 sus = e->sus == 0 ? 0.0f : sh_exp2fx(((f32)e->sus - 100.0f) * 0.06f);
    f32 out;

    if (!gate && stg != 0 && stg != 4) {
        f32 amp = 0.0f;
        if (stg == 1)
            amp = bush_curve_shape(lin, e->a_crv);
        else if (stg == 5)
            amp = 1.0f;
        else if (stg == 2)
            amp = lerpf(sus, 1.0f, bush_curve_shape(lin, (int8_t)(-e->d_crv)));
        else if (stg == 3)
            amp = sus;
        /* Invert release curve so bush_curve_shape(lin, -r_crv) starts at exact amp (0 dB jump) */
        lin = (amp > 1.0e-5f && e->r_crv != 0) ? bush_curve_shape(amp, e->r_crv) : amp;
        stg = 4;
    }

    if (stg == 1) {
        f32 ta = bush_env_sec(e->atk);
        lin += dt_blk / ta;
        if (lin >= 1.0f) {
            lin = 1.0f;
            stg = e->hold > 0 ? 5 : 2;
        }
        out = bush_curve_shape(lin, e->a_crv);
    } else if (stg == 5) {
        f32 th = bush_env_sec(e->atk) + (e->hold > 0 ? bush_env_sec(e->hold) : 0.0f);
        lin = 1.0f;
        out = 1.0f;
        if (age >= th)
            stg = 2;
    } else if (stg == 2) {
        f32 td = bush_env_sec(e->dec);
        lin -= dt_blk / td;
        if (lin <= 0.0f) {
            lin = 0.0f;
            stg = 3;
        }
        out = lerpf(sus, 1.0f, bush_curve_shape(lin, (int8_t)(-e->d_crv)));
    } else if (stg == 3) {
        lin = 0.0f;
        out = sus;
        if (sus <= 0.0002f)
            out = 0.0f;
    } else if (stg == 4) {
        f32 tr = bush_env_sec(e->rel);
        lin -= dt_blk / tr;
        if (lin <= 0.0f) {
            lin = 0.0f;
            stg = 0;
            out = 0.0f;
        } else {
            out = bush_curve_shape(lin, (int8_t)(-e->r_crv));
        }
    } else {
        lin = 0.0f;
        out = 0.0f;
    }

    *stg_p = stg;
    *lin_p = lin;
    return sat(out);
}

static inline f32 bush_sub_wave(int shape, f32 p, f32 dt)
{
    p = fractf(p);
    switch (shape) {
    case 0: return sh_tsin(p);
    case 1: return 1.0f - 4.0f * absf(fractf(p + 0.25f) - 0.5f);
    case 2: return pulse_bl(p, dt, 0.50f);
    case 3: return saw_bl(p, dt);
    case 4: return fast_tanh(sh_tsin(p) * 2.60f) * 1.04f;
    default: return pulse_bl(p, dt, 0.25f);
    }
}

static inline f32 bush_noise_sample(int col, f32 pitch01, f32 *st_p, uint16_t *cnt_p, uint32_t *rng_p)
{
    f32 nz = rng_s(rng_p);
    f32 st_v = *st_p;
    switch (col) {
    case 0: return nz;
    case 1:
        st_v += (nz - st_v) * 0.28f;
        *st_p = st_v;
        return st_v * 1.45f;
    case 2:
        st_v = clampf(st_v * 0.96f + nz * 0.14f, -1.0f, 1.0f);
        *st_p = st_v;
        return st_v * 1.35f;
    case 3:
        st_v += (nz - st_v) * 0.45f;
        *st_p = st_v;
        return (nz - st_v) * 1.15f;
    case 4: {
        uint16_t dec = (uint16_t)(2 + (int)((1.0f - pitch01) * 28.0f));
        if (++(*cnt_p) >= dec) {
            *cnt_p = 0u;
            st_v = (f32)ifloor(nz * 6.0f + 0.5f) * (1.0f / 6.0f);
            *st_p = st_v;
        }
        return st_v;
    }
    case 5:
        st_v += (nz - st_v) * (0.12f + 0.35f * pitch01);
        *st_p = st_v;
        return fast_tanh((nz - st_v) * 2.2f);
    default: {
        uint16_t dec = (uint16_t)(1 + (int)((1.0f - pitch01) * 18.0f));
        if (++(*cnt_p) >= dec) {
            *cnt_p = 0u;
            st_v = ((*rng_p >> 15) & 1u) ? 0.85f : -0.85f;
            *st_p = st_v;
        }
        return st_v;
    }
    }
}

static void shrub_block(const Blk *b)
{
    int i, held_bush = 0;
    f32 max_e1_x = 0.0f, max_e2_x = 0.0f;

    if (BP.magic != BUSH_MAGIC)
        bush_hydrate_for_algo(b->algo);

    for (i = 0; i < NVOICE; i++) {
        if (voices[i].stage && PART_INST(voices[i].part) == 15) {
            if (voices[i].gate)
                held_bush++;
            if (voices[i].stage == 1) max_e1_x = maxf(max_e1_x, 0.16f);
            else if (voices[i].stage == 2 || voices[i].stage == 3) max_e1_x = maxf(max_e1_x, 0.48f);
            else if (voices[i].stage == 4) max_e1_x = maxf(max_e1_x, 0.86f);
        }
    }

    if (b->step > 0.0f) {
        f32 hz1 = bush_lfo_hz(BP.chaos_rate[0], BP.chaos_bpm[0], b->bpm);
        f32 hz2 = bush_lfo_hz(BP.chaos_rate[1], BP.chaos_bpm[1], b->bpm);
        f32 dt1 = clampf(hz1 * b->step * 1.4f, 0.0005f, 0.025f);
        f32 dt2 = clampf(hz2 * b->step * 2.4f, 0.0008f, 0.040f);
        f32 dx1 = 10.0f * (ch1_y - ch1_x);
        f32 dy1 = ch1_x * (28.0f - ch1_z) - ch1_y;
        f32 dz1 = ch1_x * ch1_y - (8.0f / 3.0f) * ch1_z;
        f32 dx2 = -ch2_y - ch2_z;
        f32 dy2 = ch2_x + 0.2f * ch2_y;
        f32 dz2 = 0.2f + ch2_z * (ch2_x - 5.7f);
        ch1_x = clampf(ch1_x + dx1 * dt1, -24.0f, 24.0f);
        ch1_y = clampf(ch1_y + dy1 * dt1, -30.0f, 30.0f);
        ch1_z = clampf(ch1_z + dz1 * dt1, 0.0f, 52.0f);
        ch2_x = clampf(ch2_x + dx2 * dt2, -14.0f, 14.0f);
        ch2_y = clampf(ch2_y + dy2 * dt2, -14.0f, 14.0f);
        ch2_z = clampf(ch2_z + dz2 * dt2, -2.0f, 24.0f);

        SB.ch[0] = clampf(ch1_x * 0.045f, -1.0f, 1.0f);
        SB.ch[1] = clampf((ch1_z - 25.0f) * 0.045f, -1.0f, 1.0f);
        SB.ch[2] = clampf(ch2_x * 0.085f, -1.0f, 1.0f);
        SB.ch[3] = clampf(ch2_y * 0.085f, -1.0f, 1.0f);

        /* V2.21 Shared Paraphonic ENV 2: ONLY enters Release when held_bush drops to 0! */
        if (held_bush > 0 && !SB.sh_was_held) {
            SB.sh_env2_stg = 1;
            SB.sh_env2_lin = 0.0f;
            SB.sh_env2_t   = 0.0f;
        }
        SB.sh_was_held = (uint8_t)(held_bush > 0);
        if (SB.sh_env2_stg)
            SB.sh_env2_t += b->step;
        SB.sh_env2 = bush_env_step(&BP.env[1], held_bush > 0, SB.sh_env2_t, b->step, &SB.sh_env2_stg, &SB.sh_env2_lin);

        if (!SB.lfo_rng) SB.lfo_rng = 0x9E3779B9u;
        for (i = 0; i < 2; i++) {
            f32 hz = bush_lfo_hz(BP.lfo[i].rate, BP.lfo[i].bpm_sync, b->bpm);
            f32 nx = SB.lfo_ph[i] + hz * b->step;
            if (nx >= 1.0f) {
                SB.lfo_rnd[i] = rng_s(&SB.lfo_rng);
                nx = fractf(nx);
            }
            SB.lfo_ph[i] = nx;
            if (BP.lfo[i].random == 1)
                SB.lfo_val[i] = (BP.lfo[i].bipolar ? SB.lfo_rnd[i] : (0.5f + 0.5f * SB.lfo_rnd[i])) * ((f32)BP.lfo[i].depth * 0.01f);
            else if (BP.lfo[i].random == 2) {
                f32 tgt = (BP.lfo[i].bipolar ? SB.lfo_rnd[i] : (0.5f + 0.5f * SB.lfo_rnd[i])) * ((f32)BP.lfo[i].depth * 0.01f);
                SB.lfo_val[i] = lerpf(SB.lfo_val[i], tgt, sat(hz * b->step * 4.0f));
            } else
                SB.lfo_val[i] = bush_lfo_shape_eval(&BP.lfo[i], SB.lfo_ph[i]);
        }

        if (SB.sh_env2_stg == 1) max_e2_x = 0.14f;
        else if (SB.sh_env2_stg == 5) max_e2_x = 0.24f;
        else if (SB.sh_env2_stg == 2) max_e2_x = 0.40f;
        else if (SB.sh_env2_stg == 3) max_e2_x = 0.65f;
        else if (SB.sh_env2_stg == 4) max_e2_x = 0.88f;
        SB.ui_env_x[0] = max_e1_x;
        SB.ui_env_x[1] = max_e2_x;

        for (i = 0; i < BM_NDST; i++)
            SB.ui_mod[i] = 0.0f;
        if (BP.flt_env2 != 0)
            SB.ui_mod[BM_DST_CUTOFF] += SB.sh_env2 * ((f32)BP.flt_env2 * 0.01f);
        for (i = 0; i < BUSH_MAT_N; i++) {
            const BushModSlot *m = &BP.mat[i];
            f32 sv = 0.0f, amt = (f32)m->amt * 0.01f;
            if (m->src == BM_SRC_NONE || m->dst == BM_DST_NONE || m->dst >= BM_NDST || absf(amt) < 0.005f)
                continue;
            switch (m->src) {
            case BM_SRC_LFO1:  sv = SB.lfo_val[0]; break;
            case BM_SRC_LFO2:  sv = SB.lfo_val[1]; break;
            case BM_SRC_ENV1:  sv = held_bush > 0 ? 0.75f : 0.0f; break;
            case BM_SRC_ENV2:  sv = SB.sh_env2; break;
            case BM_SRC_CH1X:  sv = SB.ch[0]; break;
            case BM_SRC_CH1Y:  sv = SB.ch[1]; break;
            case BM_SRC_CH2X:  sv = SB.ch[2]; break;
            case BM_SRC_CH2Y:  sv = SB.ch[3]; break;
            case BM_SRC_WHEEL: sv = eng_wheel; break;
            default: sv = 0.5f; break;
            }
            SB.ui_mod[m->dst] = clampf(SB.ui_mod[m->dst] + sv * amt, -1.0f, 1.0f);
        }
    }
}

static void shrub_note(Voice *v, const Blk *b)
{
    int i;
    v->u[0] = 0x5482B101u ^ (v->serial * 2654435761u) ^ ((uint32_t)v->note * 40503u) ^ ((uint32_t)v->idx * 7919u);
    if (!v->u[0]) v->u[0] = 0x5482B101u;

    if (v->env < 0.001f || BP.osc[0].phase <= 100) {
        static const f32 GPHI[8] = {0.00f, 0.27f, 0.59f, 0.83f, 0.14f, 0.41f, 0.71f, 0.93f};
        f32 base_a = BP.osc[0].phase <= 100 ? (f32)BP.osc[0].phase * 0.01f : fractf(v->ph[0]);
        f32 rnd_a  = (f32)BP.osc[0].rand_ph * 0.01f;
        f32 base_b = BP.osc[1].phase <= 100 ? (f32)BP.osc[1].phase * 0.01f : fractf(v->ph[5]);
        f32 rnd_b  = (f32)BP.osc[1].rand_ph * 0.01f;
        for (i = 0; i < 4; i++)
            v->ph[i] = fractf(base_a + (GPHI[i] + v->r1 * 0.23f) * rnd_a);
        v->ph[4] = fractf(v->r2 * 0.37f * rnd_a);
        v->ph[5] = fractf(base_b + v->r2 * 0.31f * rnd_b);
        for (i = 0; i < 4; i++) {
            f32 qp = bush_osc_b_active()
                   ? fractf(base_b + (GPHI[i] + v->r2 * 0.29f) * rnd_b)
                   : fractf(base_a + (GPHI[4 + i] + v->r1 * 0.19f) * rnd_a);
            v->q[i] = (uint32_t)(qp * 65536.0f) << 16;
        }
    }
    if (v->env < 0.001f) {
        for (i = 0; i < 8; i++)
            v->s[i] = 0.0f;
        v->s[13] = 0.0f;
    }
    v->s[8]  = sat(b->k[0]);
    v->s[9]  = sat(b->k[1]);
    v->s[10] = sat(b->k[2]);
    v->s[11] = 0.0f;
    v->s[12] = 0.0f;

    {
        uint16_t p1 = (uint16_t)((uint32_t)BP.lfo[0].phase * 65535u / 100u);
        uint16_t p2 = (uint16_t)((uint32_t)BP.lfo[1].phase * 65535u / 100u);
        v->u[1] = (uint32_t)p1 | ((uint32_t)p2 << 16);
    }
    v->u[2] = 1u | (1u << 3);
}

static APART f32 zdf_ladder_tick_ex(f32 s[4], f32 sig, f32 G, f32 k_res, int acid, int tap2)
{
    f32 Gc = 1.0f - G;
    f32 G2 = G * G, G3 = G2 * G, G4 = G2 * G2;
    f32 S = Gc * (G3 * s[0] + G2 * s[1] + G * s[2] + s[3]);
    f32 comp = sig * (1.0f + 0.85f * k_res);
    f32 fb = acid ? softclip(S * 1.18f + 0.10f * S * S) : S;
    f32 u = (comp - k_res * fb) / (1.0f + k_res * G4);
    f32 y0, y1, y2, y3;
    u = softclip(u * 0.65f) * (1.0f / 0.65f);
    y0 = G * u + Gc * s[0];  s[0] = 2.0f * y0 - s[0];
    y1 = G * y0 + Gc * s[1]; s[1] = 2.0f * y1 - s[1];
    y2 = G * y1 + Gc * s[2]; s[2] = 2.0f * y2 - s[2];
    y3 = G * y2 + Gc * s[3]; s[3] = 2.0f * y3 - s[3];
    return tap2 ? y1 : y3;
}

static APART f32 bush_eval_mod_src(int src, f32 lfo1, f32 lfo2, f32 env1, f32 env2,
                                   f32 note01, f32 vel01, f32 rnd_v)
{
    switch (src) {
    case BM_SRC_LFO1:  return lfo1;
    case BM_SRC_LFO2:  return lfo2;
    case BM_SRC_ENV1:  return env1;
    case BM_SRC_ENV2:  return env2;
    case BM_SRC_CH1X:  return SB.ch[0];
    case BM_SRC_CH1Y:  return SB.ch[1];
    case BM_SRC_CH2X:  return SB.ch[2];
    case BM_SRC_CH2Y:  return SB.ch[3];
    case BM_SRC_NOTE:  return note01 * 2.0f - 1.0f;
    case BM_SRC_VEL:   return vel01;
    case BM_SRC_RAND:  return rnd_v;
    case BM_SRC_WHEEL: return eng_wheel;
    default:           return 0.0f;
    }
}

static SMALL void shrub_render(Voice *v, const Blk *b, f32 *out, int n)
{
    static const f32 FORM_F[5][3] = {
        { 730.0f, 1090.0f, 2440.0f}, /* A */
        { 530.0f, 1840.0f, 2480.0f}, /* E */
        { 270.0f, 2290.0f, 3010.0f}, /* I */
        { 570.0f,  840.0f, 2410.0f}, /* O */
        { 300.0f,  870.0f, 2240.0f}, /* U */
    };
    static const f32 UNI_OFF[8] = {-1.0f, 1.0f, -0.45f, 0.45f, -0.74f, 0.74f, -0.20f, 0.20f};

    int algo_a = BP.osc[0].bank < NALGO ? (int)BP.osc[0].bank : ((uint32_t)b->algo < NALGO ? b->algo : 0);
    int algo_b = BP.osc[1].bank < NALGO ? (int)BP.osc[1].bank : 0;
    f32 dt_blk = (f32)n * b->isr;
    f32 inv_n  = 1.0f / (f32)n;
    f32 vel_fm = VEL_FM(v);
    f32 vel_n  = (f32)v->vel * (1.0f / 127.0f);
    f32 note_n = sat(((f32)v->note - 24.0f) * (1.0f / 72.0f));
    uint32_t rng = v->u[0] ? v->u[0] : (0x5482B101u + (uint32_t)v->idx * 7919u);
    uint16_t lfo_p16[2];
    uint8_t env1_stg = (uint8_t)(v->u[2] & 7u);
    uint8_t env2_stg = (uint8_t)((v->u[2] >> 3) & 7u);
    uint8_t lfo_done = (uint8_t)((v->u[2] >> 6) & 3u);
    uint16_t ncnt    = (uint16_t)(v->u[2] >> 16);
    f32 env1_lin = v->s[11], env2_lin = v->s[12];
    f32 env1_val, env2_val, lfo_v[2];
    f32 mod_dst[BM_NDST];
    f32 noise_st = v->s[6], dc_st = v->s[7];
    f32 sh_val = v->s[13];
    f32 sh_val2 = (f32)(int8_t)((v->u[2] >> 8) & 0xFFu) * (1.0f / 127.0f);
    f32 atk_e = v->age < 0.35f ? sh_exp2fx(-v->age * 63.6f) : 0.0f;
    int i, k;

    lfo_p16[0] = (uint16_t)(v->u[1] & 0xFFFFu);
    lfo_p16[1] = (uint16_t)(v->u[1] >> 16);

    {
        uint32_t env_lk = eng_voice_lock_mask(v->idx) & ((1u << SQP_ATK) | (1u << SQP_DEC) | (1u << SQP_SUS) | (1u << SQP_REL));
        if (!env_lk && (BP.env[0].hold > 0 || BP.env[0].a_crv != 0 || BP.env[0].d_crv != -50 || BP.env[0].r_crv != -50)) {
            /* Keep v->env_prev untouched: voice_block_job() already saved previous block's true v->env */
            env1_val = bush_env_step(&BP.env[0], v->gate, v->age, dt_blk, &env1_stg, &env1_lin);
            v->env = env1_val;
            if (!v->gate && env1_stg == 0)
                v->env = 0.0f;
            else if (v->gate && env1_val < 0.0005f && env1_stg != 0)
                v->env = 0.0005f;
        } else {
            env1_val = v->env;
        }
    }
    env2_val = bush_env_step(&BP.env[1], v->gate, v->age, dt_blk, &env2_stg, &env2_lin);

    for (k = 0; k < 2; k++) {
        const BushLfo *lf = &BP.lfo[k];
        if (lf->mode == 0) {
            lfo_v[k] = SB.lfo_val[k];
        } else {
            f32 hz = bush_lfo_hz(lf->rate, lf->bpm_sync, b->bpm);
            uint32_t d16 = (uint32_t)iclamp((int)(hz * dt_blk * 65536.0f), 0, 65535);
            uint32_t nxt = (uint32_t)lfo_p16[k] + d16;
            f32 ph;
            if (lf->mode == 2 && ((lfo_done >> k) & 1u)) {
                nxt = 65535u;
            } else if (nxt >= 65536u) {
                if (lf->mode == 2) {
                    nxt = 65535u;
                    lfo_done |= (uint8_t)(1u << k);
                } else {
                    nxt &= 0xFFFFu;
                    if (lf->random) {
                        f32 rv = rng_s(&rng);
                        if (k == 0) sh_val = rv;
                        else        sh_val2 = rv;
                    }
                }
            }
            lfo_p16[k] = (uint16_t)nxt;
            ph = (f32)lfo_p16[k] * (1.0f / 65536.0f);
            if (lf->random == 1) {
                f32 sv_r = k == 0 ? sh_val : sh_val2;
                lfo_v[k] = (lf->bipolar ? sv_r : (0.5f + 0.5f * sv_r)) * ((f32)lf->depth * 0.01f);
            } else if (lf->random == 2) {
                f32 cur = k == 0 ? sh_val : sh_val2;
                f32 tgt = rng_s(&rng);
                f32 sm = lerpf(cur, tgt, sat(hz * dt_blk * 2.5f));
                if (k == 0) sh_val = sm;
                else        sh_val2 = sm;
                lfo_v[k] = (lf->bipolar ? sm : (0.5f + 0.5f * sm)) * ((f32)lf->depth * 0.01f);
            } else
                lfo_v[k] = bush_lfo_shape_eval(lf, ph);
        }
    }

    for (k = 0; k < BM_NDST; k++)
        mod_dst[k] = 0.0f;
    for (k = 0; k < BUSH_MAT_N; k++) {
        const BushModSlot *m = &BP.mat[k];
        f32 amt, sv, mag, sgn;
        uint8_t aux_src;
        if (m->src == BM_SRC_NONE || m->dst == BM_DST_NONE || m->dst >= BM_NDST || m->amt == 0)
            continue;
        amt = (f32)m->amt * 0.01f;
        sv = bush_eval_mod_src(m->src, lfo_v[0], lfo_v[1], env1_val,
                               (m->dst >= BM_DST_CUTOFF && SB.sh_was_held) ? maxf(env2_val, SB.sh_env2) : env2_val,
                               note_n, vel_n, v->r1 * 2.0f - 1.0f);
        if ((m->flags_aux & 1u) && (m->src == BM_SRC_ENV1 || m->src == BM_SRC_ENV2 || m->src == BM_SRC_VEL || m->src == BM_SRC_WHEEL))
            sv = sv * 2.0f - 1.0f;
        if (m->curve != 0) {
            sgn = sv < 0.0f ? -1.0f : 1.0f;
            mag = bush_curve_shape(absf(sv), m->curve);
            sv  = sgn * mag;
        }
        aux_src = (uint8_t)((m->flags_aux >> 2) & 0x3Fu);
        if (aux_src > BM_SRC_NONE && aux_src < BM_NSRC) {
            f32 av = sat(0.5f + 0.5f * bush_eval_mod_src(aux_src, lfo_v[0], lfo_v[1], env1_val, env2_val, note_n, vel_n, v->r2 * 2.0f - 1.0f));
            if (m->aux_curve != 0)
                av = bush_curve_shape(av, m->aux_curve);
            if (m->flags_aux & 2u)
                av = 1.0f - av;
            sv *= av;
        }
        mod_dst[m->dst] += sv * amt;
    }

    {
        f32 m0 = v->s[8], w0 = v->s[9], c0 = v->s[10];
        f32 m1 = sat(b->k[0] + mod_dst[BM_DST_A_POS]);
        f32 w1 = sat(b->k[1] + mod_dst[BM_DST_A_WARP]);
        f32 env2_cut = ((f32)BP.flt_env2 * 0.01f) * (SB.sh_was_held ? maxf(env2_val, SB.sh_env2) : env2_val);
        f32 c1 = sat(b->k[2] + env2_cut + mod_dst[BM_DST_CUTOFF]);
        f32 sub_lv = sat(b->k[3] + mod_dst[BM_DST_SUB_LVL]);
        f32 nz_lv  = sat((f32)BP.noise_lvl * 0.01f + mod_dst[BM_DST_NOISE_LVL]);
        f32 a_lvl  = sat((f32)BP.osc[0].level * (1.0f / 80.0f) + mod_dst[BM_DST_A_LVL]);
        f32 b_lvl  = sat((f32)BP.osc[1].level * 0.01f + mod_dst[BM_DST_B_LVL]);
        int osc_b_on = (b_lvl > 0.001f);
        f32 b_pos  = sat((f32)BP.osc[1].pos * 0.01f + mod_dst[BM_DST_B_POS]);
        f32 b_warp = sat((f32)BP.osc[1].warp_amt * 0.01f + mod_dst[BM_DST_B_WARP]);
        f32 dm = (m1 - m0) * inv_n, dw = (w1 - w0) * inv_n, dc_k = (c1 - c0) * inv_n;

        f32 bend_a = b->bend * ((f32)BP.osc[0].range * 0.5f);
        f32 pitch_a = v->pitch + bend_a + (f32)BP.osc[0].oct * 12.0f + (f32)BP.osc[0].semi
                    + (f32)BP.osc[0].fine * 0.01f + mod_dst[BM_DST_A_PITCH] * 12.0f;
        f32 pitch_b = v->pitch + b->bend * ((f32)BP.osc[1].range * 0.5f)
                    + (f32)BP.osc[1].oct * 12.0f + (f32)BP.osc[1].semi
                    + (f32)BP.osc[1].fine * 0.01f + mod_dst[BM_DST_B_PITCH] * 12.0f;
        f32 dt_a = clampf(mtof(pitch_a) * b->isr, 0.0001f, 0.45f);
        f32 dt_b = osc_b_on ? clampf(mtof(pitch_b) * b->isr, 0.0001f, 0.45f) : dt_a;

        int n_uni_a = iclamp((int)BP.osc[0].voices, 1, osc_b_on ? 4 : 8);
        int n_uni_b = osc_b_on ? iclamp((int)BP.osc[1].voices, 1, 4) : 0;
        f32 det_a = (f32)BP.osc[0].detune * 0.0042f;
        f32 det_b = (f32)BP.osc[1].detune * 0.0042f;
        f32 uni_norm_a = 1.0f / sqrtfx((f32)n_uni_a);
        f32 uni_norm_b = osc_b_on ? (1.0f / sqrtfx((f32)n_uni_b)) : 0.0f;
        f32 blend_a = (f32)BP.osc[0].blend * 0.01f;
        f32 pa[4], da[4], p_sub, d_sub, pb0, db0;
        uint32_t qa[4], dqa[4];
        int16_t wf_a0[128], wf_a1[128], wf_b0[128];
        int sweep_a = absf(m1 - m0) > 0.0005f || absf(w1 - w0) > 0.0005f;
        int wmode_a = (int)BP.osc[0].warp_mode;
        int wmode_b = (int)BP.osc[1].warp_mode;
        int flt_type = (int)BP.flt_type;
        f32 flt_res = sat((f32)BP.flt_res * 0.01f + mod_dst[BM_DST_RES]);
        f32 flt_drv = sat((f32)BP.flt_drv * 0.01f + mod_dst[BM_DST_DRIVE]);
        f32 flt_mix = sat((f32)BP.flt_mix * 0.01f + mod_dst[BM_DST_FLT_MIX]);
        f32 flt_mrp = (f32)BP.flt_morph * 0.01f;
        uint8_t route = BP.flt_route;
        int sub_to_flt = (BP.sub_bus == 0);
        f32 kt = BP.flt_keytrk ? ((pitch_a - 60.0f) * (1.0f / 30.0f)) : 0.0f;
        f32 fc0 = clampf(45.0f * sh_exp2fx(c0 * 8.50f + kt + (vel_n - 0.5f) * 0.45f), 25.0f, 18500.0f);
        f32 fc1 = clampf(45.0f * sh_exp2fx(c1 * 8.50f + kt + (vel_n - 0.5f) * 0.45f), 25.0f, 18500.0f);
        f32 dfc = (fc1 - fc0) * inv_n;
        int filt_sweep = absf(c1 - c0) > 0.0015f;
        f32 lad_G0 = 0.0f, lad_dG = 0.0f;
        Svf f1, f2, f3;
        f32 cell_m0 = m0, cell_m1 = m1;
        uint16_t ca_r0 = 0, ca_r1 = 0;
        f32 ca_blend = 0.0f, ca_blep_w = 0.0f;

        if (algo_a == SH_CELL && w1 > 0.65f) {
            f32 sh_wt = sat((w1 - 0.65f) * (1.0f / 0.35f));
            cell_m0 = sat(m0 + sh_val * sh_wt * 0.48f);
            cell_m1 = sat(m1 + sh_val * sh_wt * 0.48f);
        }

        /* Check #1: smooth wf_a0 -> wf_a1 crossfade across block whenever pos or warp moves */
        if (algo_a != SH_RAVE && (algo_a != SH_CELL || dt_a * 16.0f > 0.30f)) {
            f32 fm0 = algo_a == SH_CELL ? cell_m0 : m0;
            f32 fm1 = algo_a == SH_CELL ? cell_m1 : m1;
            if (sweep_a) {
                shrub_build_frame(algo_a, fm0, w0, dt_a, wf_a0);
                shrub_build_frame(algo_a, fm1, w1, dt_a, wf_a1);
            } else {
                shrub_build_frame(algo_a, fm1, w1, dt_a, wf_a0);
            }
        }
        if (osc_b_on && algo_b != SH_RAVE)
            shrub_build_frame(algo_b, b_pos, b_warp, dt_b, wf_b0);

        if (algo_a == SH_CELL) {
            ca_r0 = ca_pick_row(cell_m1, w1, &ca_blend, &ca_r1);
            ca_blep_w = 1.0f - sat((dt_a * 16.0f - 0.30f) * (1.0f / 0.15f));
        }

        for (k = 0; k < (n_uni_a > 4 ? 4 : n_uni_a); k++) {
            f32 off = n_uni_a == 1 ? 0.0f : UNI_OFF[k] * det_a;
            da[k] = clampf(mtof(pitch_a + off) * b->isr, 0.0001f, 0.45f);
            pa[k] = v->ph[k];
        }
        for (k = 0; k < 4; k++) {
            qa[k] = v->q[k];
            dqa[k] = 0u;
        }
        if (!osc_b_on && n_uni_a > 4) {
            for (k = 4; k < n_uni_a; k++) {
                f32 dk = clampf(mtof(pitch_a + UNI_OFF[k] * det_a) * b->isr, 0.0001f, 0.45f);
                dqa[k - 4] = (uint32_t)(dk * 65536.0f) << 16;
            }
        } else if (osc_b_on) {
            for (k = 0; k < n_uni_b; k++) {
                f32 off = n_uni_b == 1 ? 0.0f : UNI_OFF[k] * det_b;
                f32 dk = clampf(mtof(pitch_b + off) * b->isr, 0.0001f, 0.45f);
                dqa[k] = (uint32_t)(dk * 65536.0f) << 16;
            }
        }
        p_sub = v->ph[4];
        d_sub = clampf(dt_a * sh_exp2fx((f32)BP.sub_oct), 0.00005f, 0.45f);
        pb0   = v->ph[5];
        db0   = osc_b_on ? dt_b : clampf(dt_a * (algo_a == SH_OXIDE ? (1.0f + m1 * 4.0f) : 1.0f), 0.0001f, 0.45f);

        if (flt_type >= 4 && flt_type <= 7) {
            f32 x0 = clampf(fc0 * b->isr, 0.0002f, 0.38f);
            f32 x1 = clampf(fc1 * b->isr, 0.0002f, 0.38f);
            f32 g0 = tanfx(H1_PI * x0), g1 = tanfx(H1_PI * x1);
            lad_G0 = g0 / (1.0f + g0);
            lad_dG = (g1 / (1.0f + g1) - lad_G0) * inv_n;
        } else if (flt_type == 1) {
            f32 q = svf_q_tuck(fc0, 0.707f + 2.4f * flt_res);
            sh_svf_set(&f1, fc0, q, b->isr);
            sh_svf_set(&f2, fc0, maxf(0.707f, q * 0.88f), b->isr);
        } else if (flt_type == 10) {
            oxide_svf_update(&f1, &f2, c0, flt_res, pitch_a, vel_n, b->isr);
        } else if (flt_type == 11) {
            f32 damp = clampf(1600.0f + 13500.0f * (1.0f - 0.45f * flt_res), 600.0f, 16000.0f);
            sh_svf_set(&f1, damp, 0.65f, b->isr);
        } else if (flt_type == 12 || flt_type == 13) {
            f32 vp = sat(0.5f * c0 + 0.5f * flt_mrp) * 4.0f;
            int vi = iclamp((int)vp, 0, 3);
            f32 vf = vp - (f32)vi;
            f32 sc = (flt_type == 12 ? 0.62f : 0.78f) + 0.52f * c0;
            f32 qf = 3.2f + 4.0f * flt_res;
            sh_svf_set(&f1, lerpf(FORM_F[vi][0], FORM_F[vi + 1][0], vf) * sc, qf, b->isr);
            sh_svf_set(&f2, lerpf(FORM_F[vi][1], FORM_F[vi + 1][1], vf) * sc, qf * 1.2f, b->isr);
            sh_svf_set(&f3, lerpf(FORM_F[vi][2], FORM_F[vi + 1][2], vf) * sc, qf * 1.4f, b->isr);
        } else {
            f32 q = svf_q_tuck(fc0, 0.707f + 3.2f * flt_res);
            sh_svf_set(&f1, fc0, q, b->isr);
        }

        for (i = 0; i < n; i++) {
            f32 u_blk = (f32)i * inv_n;
            f32 mk = m0 + dm * (f32)i;
            f32 wk = w0 + dw * (f32)i;
            f32 ck = c0 + dc_k * (f32)i;
            f32 fc = fc0 + dfc * (f32)i;
            f32 osc_a_sig = 0.0f, osc_b_sig = 0.0f, sub_sig = 0.0f, nz_sig = 0.0f;
            f32 flt_in = 0.0f, dry_bypass = 0.0f, sig, pitch_mul = 1.0f;
            f32 sub_raw = bush_sub_wave((int)BP.sub_shape, p_sub, d_sub);
            f32 mod_osc_sig;

            if (algo_a == SH_GROWL && wk > 0.25f && atk_e > 0.01f) {
                f32 ae3 = atk_e * atk_e * atk_e;
                pitch_mul = sh_exp2fx(ae3 * (5.0f + 7.0f * vel_n) * (1.0f / 12.0f));
            } else if (algo_a == SH_SYNC && wk > 0.50f && atk_e > 0.01f) {
                f32 ae2 = atk_e * atk_e;
                pitch_mul = sh_exp2fx(ae2 * (3.0f + 3.0f * vel_n) * (1.0f / 12.0f));
            }

            if (nz_lv > 0.001f || wmode_a == BW_FM_NOISE || wmode_b == BW_FM_NOISE) {
                f32 nraw = bush_noise_sample((int)BP.noise_col, (f32)BP.noise_pitch * 0.01f, &noise_st, &ncnt, &rng);
                nz_sig = nraw * nz_lv * 0.45f;
            } else if ((algo_a == SH_OXIDE || algo_a == SH_COMB) && atk_e > 0.01f) {
                f32 nraw = rng_s(&rng);
                noise_st += (nraw - noise_st) * 0.42f;
                nz_sig = noise_st * (atk_e * atk_e) * 0.22f;
            }

            if (osc_b_on) {
                f32 blend_b = (f32)BP.osc[1].blend * 0.01f;
                for (k = 0; k < n_uni_b; k++) {
                    f32 pb = (f32)(qa[k] >> 8) * (1.0f / 16777216.0f);
                    f32 win_b, pwb = bush_warp_eval(wmode_b, pb, b_warp, dt_b, sh_tsin(pa[0]), sub_raw, noise_st, vel_fm, &win_b);
                    f32 s_b = (algo_b == SH_RAVE) ? saw_bl(pwb, dt_b) : wt_read_128(wf_b0, pwb);
                    osc_b_sig += s_b * win_b * (k == 0 ? 1.0f : blend_b);
                }
                osc_b_sig *= uni_norm_b * b_lvl;
                mod_osc_sig = osc_b_sig;
            } else {
                mod_osc_sig = sh_tsin(pb0) * (algo_a == SH_OXIDE ? (0.35f + 0.85f * atk_e) : 1.0f);
            }

            if (algo_a == SH_RAVE) {
                f32 duty = lerpf(0.50f, 0.22f, sat((mk - 0.45f) * 1.8f));
                f32 p_mix = sat((mk - 0.35f) * 1.6f);
                int n4 = n_uni_a > 4 ? 4 : n_uni_a;
                for (k = 0; k < n4; k++) {
                    f32 sw = saw_bl(pa[k], da[k]);
                    f32 pw = pulse_bl(pa[k], da[k], duty);
                    osc_a_sig += lerpf(sw, pw, p_mix) * (k == 0 ? 1.0f : blend_a);
                }
                osc_a_sig *= uni_norm_a * 0.85f;
            } else if (algo_a == SH_CELL && ca_blep_w > 0.001f) {
                f32 win_a, pwa = bush_warp_eval(wmode_a, pa[0], wk, da[0], mod_osc_sig, sub_raw, noise_st, vel_fm, &win_a);
                f32 c_bl = lerpf(ca_blep_row(ca_r0, pwa, da[0]), ca_blep_row(ca_r1, pwa, da[0]), ca_blend);
                if (ca_blep_w < 0.999f) {
                    f32 wt = wt_read_128(wf_a0, pwa);
                    if (sweep_a) wt = lerpf(wt, wt_read_128(wf_a1, pwa), u_blk);
                    c_bl = lerpf(wt, c_bl, ca_blep_w);
                }
                osc_a_sig = c_bl * win_a;
            } else {
                int n_lo = n_uni_a > 4 ? 4 : n_uni_a;
                for (k = 0; k < n_lo; k++) {
                    f32 win_a, pwa = bush_warp_eval(wmode_a, pa[k], wk, da[k], mod_osc_sig, sub_raw, noise_st, vel_fm, &win_a);
                    f32 s_a = wt_read_128(wf_a0, pwa);
                    if (sweep_a)
                        s_a = lerpf(s_a, wt_read_128(wf_a1, pwa), u_blk);
                    osc_a_sig += s_a * win_a * (k == 0 ? 1.0f : blend_a);
                }
                if (!osc_b_on && n_uni_a > 4) {
                    for (k = 4; k < n_uni_a; k++) {
                        f32 pq = (f32)(qa[k - 4] >> 8) * (1.0f / 16777216.0f);
                        f32 win_a, pwa = bush_warp_eval(wmode_a, pq, wk, dt_a, mod_osc_sig, sub_raw, noise_st, vel_fm, &win_a);
                        f32 s_a = wt_read_128(wf_a0, pwa);
                        if (sweep_a)
                            s_a = lerpf(s_a, wt_read_128(wf_a1, pwa), u_blk);
                        osc_a_sig += s_a * win_a * blend_a;
                    }
                }
                osc_a_sig *= uni_norm_a;
                if (algo_a == SH_SPEC && atk_e > 0.005f) {
                    f32 spk = (atk_e * atk_e) * vel_n * 0.14f;
                    osc_a_sig += spk * (sh_tsin(pa[0] * 5.0f) * nyq_guard(da[0] * 5.0f)
                                      + 0.7f * sh_tsin(pa[0] * 7.0f) * nyq_guard(da[0] * 7.0f));
                }
            }
            osc_a_sig *= a_lvl;

            if (sub_lv > 0.001f) {
                f32 sub_ok = BP.sub_oct <= -2 ? sat((dt_a - 0.0018f) * 500.0f) : 1.0f;
                sub_sig = sub_raw * sub_lv * 0.52f * (0.25f + 0.75f * sub_ok);
            }

            if (route & 1u) flt_in += osc_a_sig; else dry_bypass += osc_a_sig;
            if (route & 2u) flt_in += osc_b_sig; else dry_bypass += osc_b_sig;
            if (route & 4u) flt_in += nz_sig;    else dry_bypass += nz_sig;
            if (sub_to_flt) flt_in += sub_sig;   else if (BP.sub_bus == 1) dry_bypass += sub_sig;

            if (flt_drv > 0.01f)
                flt_in = tape_drive(flt_in, 1.0f + 2.2f * flt_drv, 0.14f * flt_drv) * (1.0f / (1.0f + 0.30f * flt_drv));

            {
                f32 flt_out = flt_in;
                if (flt_type >= 4 && flt_type <= 7) {
                    f32 G = lad_G0 + lad_dG * (f32)i;
                    f32 kres = 0.20f + 3.10f * flt_res;
                    int is_acid = (flt_type == 6 || flt_type == 7);
                    f32 lin_in = (flt_type == 6) ? tape_drive(flt_in, 1.4f + 1.5f * flt_mrp, 0.12f) : flt_in;
                    flt_out = zdf_ladder_tick_ex(v->s, lin_in, G, kres, is_acid, flt_type == 4);
                } else if (flt_type == 1) {
                    f32 lo1;
                    if (filt_sweep && (i & 3) == 0) {
                        f32 q = svf_q_tuck(fc, 0.707f + 2.4f * flt_res);
                        sh_svf_set(&f1, fc, q, b->isr);
                        sh_svf_set(&f2, fc, maxf(0.707f, q * 0.88f), b->isr);
                    }
                    lo1 = sh_svf_tick(&f1, &v->s[0], flt_in, 0);
                    lo1 = softclip(lo1 * 1.10f) * (1.0f / 1.10f);
                    flt_out = sh_svf_tick(&f2, &v->s[2], lo1, 0);
                } else if (flt_type == 10) {
                    f32 lp, hp_bp, hp_lp, hp, t_hp;
                    if (filt_sweep && (i & 3) == 0)
                        oxide_svf_update(&f1, &f2, ck, flt_res, pitch_a, vel_n, b->isr);
                    lp = sh_svf_tick(&f1, &v->s[0], flt_in, 0);
                    hp_lp = sh_svf_tick(&f2, &v->s[2], lp, &hp_bp);
                    hp = lp - hp_lp - f2.k * hp_bp;
                    t_hp = sat((ck - 0.50f) * 2.0f);
                    flt_out = lerpf(lp, hp, smooth01(t_hp * 5.0f));
                    if (t_hp > 0.002f)
                        flt_out = tape_drive(flt_out, 1.0f + 2.4f * t_hp, 0.16f * t_hp) * (1.0f / (1.0f + 0.35f * t_hp));
                } else if (flt_type == 12 || flt_type == 13) {
                    f32 lp1, bp1, bp2, bp3;
                    if (filt_sweep && (i & 3) == 0) {
                        f32 vp = sat(0.5f * ck + 0.5f * flt_mrp) * 4.0f;
                        int vi = iclamp((int)vp, 0, 3);
                        f32 vf = vp - (f32)vi;
                        f32 sc = (flt_type == 12 ? 0.62f : 0.78f) + 0.52f * ck;
                        f32 qf = 3.2f + 4.0f * flt_res;
                        sh_svf_set(&f1, lerpf(FORM_F[vi][0], FORM_F[vi + 1][0], vf) * sc, qf, b->isr);
                        sh_svf_set(&f2, lerpf(FORM_F[vi][1], FORM_F[vi + 1][1], vf) * sc, qf * 1.2f, b->isr);
                        sh_svf_set(&f3, lerpf(FORM_F[vi][2], FORM_F[vi + 1][2], vf) * sc, qf * 1.4f, b->isr);
                    }
                    lp1 = sh_svf_tick(&f1, &v->s[0], flt_in, &bp1);
                    (void)sh_svf_tick(&f2, &v->s[2], flt_in, &bp2);
                    (void)sh_svf_tick(&f3, &v->s[4], flt_in, &bp3);
                    flt_out = softclip((bp1 * 1.05f + bp2 * 0.85f + bp3 * 0.45f + lp1 * 0.15f) * (1.0f + 0.45f * flt_drv));
                } else if (flt_type == 11) {
                    flt_out = sh_svf_tick(&f1, &v->s[0], flt_in, 0);
                } else {
                    f32 lp, bp, hp;
                    if (filt_sweep && (i & 3) == 0)
                        sh_svf_set(&f1, fc, svf_q_tuck(fc, 0.707f + 3.2f * flt_res), b->isr);
                    lp = sh_svf_tick(&f1, &v->s[0], flt_in, &bp);
                    hp = flt_in - lp - f1.k * bp;
                    if (flt_type == 0) flt_out = lp;
                    else if (flt_type == 2) flt_out = bp + lp * 0.18f;
                    else if (flt_type == 3) flt_out = hp;
                    else if (flt_type == 8) flt_out = flt_in - f1.k * bp;
                    else flt_out = flt_in + (0.5f + 1.8f * flt_res) * bp;
                }

                sig = BP.flt_mix_mode ? (flt_out * flt_mix) : lerpf(flt_in, flt_out, flt_mix);
                sig += dry_bypass;
            }

            dc_st += (sig - dc_st) * 0.0012f;
            {
                f32 y_out = softclip((sig - dc_st) * 1.35f);
                if (BP.sub_bus == 2)
                    y_out = clampf(y_out + sub_sig, -1.0f, 1.0f);
                out[i] = y_out;
            }

            {
                int n_lo = n_uni_a > 4 ? 4 : n_uni_a;
                for (k = 0; k < n_lo; k++) {
                    pa[k] += minf(da[k] * pitch_mul, 0.45f);
                    if (pa[k] >= 1.0f) pa[k] -= 1.0f;
                }
                for (k = 0; k < 4; k++)
                    qa[k] += dqa[k];
            }
            p_sub += minf(d_sub * pitch_mul, 0.45f);
            if (p_sub >= 1.0f) p_sub -= 1.0f;
            pb0 += db0;
            if (pb0 >= 1.0f) pb0 -= 1.0f;
            atk_e *= 0.9990f;
        }

        for (k = 0; k < (n_uni_a > 4 ? 4 : n_uni_a); k++)
            v->ph[k] = pa[k];
        v->ph[4] = p_sub;
        v->ph[5] = pb0;
        for (k = 0; k < 4; k++)
            v->q[k] = qa[k];

        for (k = 0; k < 6; k++)
            if (absf(v->s[k]) < 1.0e-12f) v->s[k] = 0.0f;
        if (absf(noise_st) < 1.0e-12f) noise_st = 0.0f;
        if (absf(dc_st) < 1.0e-12f) dc_st = 0.0f;
        if (absf(sh_val) < 1.0e-12f) sh_val = 0.0f;
        if (absf(env1_lin) < 1.0e-12f) env1_lin = 0.0f;
        if (absf(env2_lin) < 1.0e-12f) env2_lin = 0.0f;

        v->s[6]  = noise_st;
        v->s[7]  = dc_st;
        v->s[8]  = m1;
        v->s[9]  = w1;
        v->s[10] = c1;
        v->s[11] = env1_lin;
        v->s[12] = env2_lin;
        v->s[13] = sh_val;
        v->u[0]  = rng;
        v->u[1]  = (uint32_t)lfo_p16[0] | ((uint32_t)lfo_p16[1] << 16);
        v->u[2]  = (uint32_t)(env1_stg & 7u) | ((uint32_t)(env2_stg & 7u) << 3)
                 | ((uint32_t)(lfo_done & 3u) << 6)
                 | (((uint32_t)(uint8_t)(int8_t)iclamp((int)(sh_val2 * 127.0f), -127, 127)) << 8)
                 | ((uint32_t)ncnt << 16);
    }
}

/* ---- Shared Stereo Post-Processing (8,192 B H1_POOL, 140 Hz mono-sub, OTT-Lite) --------- */
#define SHRUB_DLY_N 2048u
#define SHRUB_DLY_MASK (SHRUB_DLY_N - 1u)
static int16_t wt_dly[2][SHRUB_DLY_N] H1_POOL;
static uint32_t post_w, post_idle;
static int post_algo = -1;
static f32 post_sr, post_lfo_ph = 0.15f, post_dl_p = 220.0f, post_dr_p = 220.0f;
static f32 post_xo_l[2], post_xo_r[2], post_lp_l, post_lp_r;
static f32 post_ott_lo_s[2][2], post_ott_hi_s[2][2], post_ott_env[3], post_ott_gain[3] = {1.0f, 1.0f, 1.0f};
static Svf post_xo_sub, post_ott_lo, post_ott_hi;

static SMALL void shrub_post_clear(void)
{
    uint32_t i;
    for (i = 0; i < SHRUB_DLY_N; i++) {
        wt_dly[0][i] = 0;
        wt_dly[1][i] = 0;
    }
    post_xo_l[0] = post_xo_l[1] = post_xo_r[0] = post_xo_r[1] = 0.0f;
    post_lp_l = post_lp_r = 0.0f;
    for (i = 0; i < 2u; i++) {
        post_ott_lo_s[i][0] = post_ott_lo_s[i][1] = 0.0f;
        post_ott_hi_s[i][0] = post_ott_hi_s[i][1] = 0.0f;
    }
    post_ott_env[0] = post_ott_env[1] = post_ott_env[2] = 0.0f;
    post_ott_gain[0] = post_ott_gain[1] = post_ott_gain[2] = 1.0f;
}

static APART f32 shrub_dly_read(const int16_t *buf, uint32_t w, f32 dly)
{
    if (!(dly >= 0.0f && dly < (f32)SHRUB_DLY_N))
        return 0.0f;
    f32 pos = (f32)SHRUB_DLY_N + (f32)(w & SHRUB_DLY_MASK) - dly;
    int32_t i = ifloor(pos);
    f32 f = pos - (f32)i;
    uint32_t i0 = (uint32_t)i & SHRUB_DLY_MASK;
    uint32_t i1 = (i0 + 1u) & SHRUB_DLY_MASK;
    return ((f32)buf[i0] + ((f32)buf[i1] - (f32)buf[i0]) * f) * (1.0f / 16384.0f);
}

static APART void shrub_ott_band(f32 x_l, f32 x_r, int b, f32 *o_l, f32 *o_r)
{
    f32 pk = maxf(absf(x_l), absf(x_r));
    f32 e = post_ott_env[b];
    f32 k_env = pk > e ? 0.035f : 0.0005f;
    f32 tgt = 1.0f, gate_w;
    e += (pk - e) * k_env;
    if (e < 1.0e-12f) e = 0.0f;
    post_ott_env[b] = e;

    /* Noise floor gate strictly above -54 dB (~0.0020); +9 dB upward cap; 4:1 down above -12 dB (0.25) */
    if (e > 0.25f) {
        tgt = (0.25f + (e - 0.25f) * 0.25f) / e;
    } else if (e > 0.0020f && e < 0.08f) {
        f32 up = minf(2.818f, sqrtfx(0.08f / e));
        gate_w = sat((e - 0.0020f) * (1.0f / 0.0040f));
        tgt = 1.0f + (up - 1.0f) * gate_w;
    }
    post_ott_gain[b] += (tgt - post_ott_gain[b]) * 0.015f;
    *o_l = x_l * post_ott_gain[b];
    *o_r = x_r * post_ott_gain[b];
}

static SMALL void shrub_post(const Blk *b, f32 *l, f32 *r, int n)
{
    int algo = (uint32_t)b->algo < NALGO ? b->algo : 0;
    f32 k2 = sat(b->k[1]), k3 = sat(b->k[2]), k4 = sat(b->k[3]);
    f32 inv_n = 1.0f / (f32)n;
    f32 sig_pk = 0.0f;
    int i;

    if (b->sr != post_sr) {
        post_sr = b->sr;
        sh_svf_set(&post_xo_sub, 140.0f, 0.5f, b->isr);
        sh_svf_set(&post_ott_lo, 220.0f, 0.5f, b->isr);
        sh_svf_set(&post_ott_hi, 2800.0f, 0.5f, b->isr);
    }

    {
        int post_mode = (algo << 1) | (BP.flt_type == 11 ? 1 : 0);
        if (post_mode != post_algo) {
            shrub_post_clear();
            post_algo = post_mode;
            post_idle = 0u;
            post_dl_p = (algo == SH_COMB || BP.flt_type == 11) ? 350.0f : (algo == SH_CELL ? 120.0f : 320.0f);
            post_dr_p = post_dl_p * 1.012f;
        }
    }
    for (i = 0; i < n; i++) {
        f32 a = maxf(absf(l[i]), absf(r[i]));
        if (a > sig_pk) sig_pk = a;
    }
    if (sig_pk < 1.0e-7f) {
        post_idle++;
        if (post_idle == 320u)
            shrub_post_clear();
    } else {
        post_idle = 0u;
    }

    /* Tuned stereo COMB +/- resonator in dedicated wt_dly[2][2048] (when Algo 7 or FILTER == COMB -/+; isolated from URCHIN) */
    if (algo == SH_COMB || BP.flt_type == 11) {
        f32 pol = k3 < 0.50f ? -1.0f : 1.0f;
        f32 dist = absf(k3 - 0.50f) * 2.0f;
        f32 fc = 82.4f * exp2fx(dist * 4.30f);
        f32 dl_tgt = clampf(b->sr / fc, 8.0f, (f32)(SHRUB_DLY_N - 4u));
        f32 dr_tgt = clampf(dl_tgt * (1.010f + 0.015f * k4), 8.0f, (f32)(SHRUB_DLY_N - 4u));
        f32 fb = clampf(0.42f + 0.45f * sat(0.40f + 0.60f * dist), 0.0f, 0.875f);
        f32 dk = onepole_k(1.0f / (H1_TAU * lerpf(9000.0f, 3400.0f, k2 * 0.7f)), b->sr);
        f32 dl = post_dl_p, dr_ = post_dr_p;
        f32 ddl = (dl_tgt - dl) * inv_n, ddr = (dr_tgt - dr_) * inv_n;
        post_dl_p = dl_tgt;
        post_dr_p = dr_tgt;

        for (i = 0; i < n; i++) {
            uint32_t w = post_w & SHRUB_DLY_MASK;
            f32 xl = l[i], xr = r[i], lo_l, bp_l, lo_r, bp_r, sub, hi_l, hi_r;
            f32 tap_l = shrub_dly_read(wt_dly[0], post_w, dl);
            f32 tap_r = shrub_dly_read(wt_dly[1], post_w, dr_);
            f32 fb_l, fb_r;

            /* 140 Hz LR2 crossover: clean mono sub bypasses stereo comb to prevent low-end cancellation */
            lo_l = sh_svf_tick(&post_xo_sub, post_xo_l, xl, &bp_l);
            lo_r = sh_svf_tick(&post_xo_sub, post_xo_r, xr, &bp_r);
            sub = 0.5f * (lo_l + lo_r);
            hi_l = -(xl - lo_l - post_xo_sub.k * bp_l);
            hi_r = -(xr - lo_r - post_xo_sub.k * bp_r);

            post_lp_l += (tap_l - post_lp_l) * dk;
            post_lp_r += (tap_r - post_lp_r) * dk;
            if (absf(post_lp_l) < 1.0e-12f) post_lp_l = 0.0f;
            if (absf(post_lp_r) < 1.0e-12f) post_lp_r = 0.0f;

            fb_l = softclip((hi_l + pol * fb * post_lp_l) * 0.60f) * (1.0f / 0.60f);
            fb_r = softclip((hi_r + pol * fb * post_lp_r) * 0.60f) * (1.0f / 0.60f);
            wt_dly[0][w] = (int16_t)clampf(fb_l * 16384.0f, -32767.0f, 32767.0f);
            wt_dly[1][w] = (int16_t)clampf(fb_r * 16384.0f, -32767.0f, 32767.0f);

            l[i] = softclip(sub + hi_l * 0.56f + post_lp_l * 0.72f);
            r[i] = softclip(sub + hi_r * 0.56f + post_lp_r * 0.72f);
            post_w++;
            dl += ddl;
            dr_ += ddr;
        }
        for (i = 0; i < 2; i++) {
            if (absf(post_xo_l[i]) < 1.0e-12f) post_xo_l[i] = 0.0f;
            if (absf(post_xo_r[i]) < 1.0e-12f) post_xo_r[i] = 0.0f;
        }
        return;
    }

    /* Hoisted 140 Hz LR2 mono-sub crossover; 0..50% = clean dry mono sub, 50..100% = chorus/flanger/OTT */
    if (k4 <= 0.50f) {
        for (i = 0; i < n; i++) {
            f32 xl = l[i], xr = r[i], lo_l, bp_l, lo_r, bp_r, sub, hi_l, hi_r;
            lo_l = sh_svf_tick(&post_xo_sub, post_xo_l, xl, &bp_l);
            lo_r = sh_svf_tick(&post_xo_sub, post_xo_r, xr, &bp_r);
            sub = 0.5f * (lo_l + lo_r);
            hi_l = -(xl - lo_l - post_xo_sub.k * bp_l);
            hi_r = -(xr - lo_r - post_xo_sub.k * bp_r);
            l[i] = sub + hi_l;
            r[i] = sub + hi_r;
        }
        for (i = 0; i < 2; i++) {
            if (absf(post_xo_l[i]) < 1.0e-12f) post_xo_l[i] = 0.0f;
            if (absf(post_xo_r[i]) < 1.0e-12f) post_xo_r[i] = 0.0f;
        }
        return;
    }

    {
        f32 kw = (k4 - 0.50f) * 2.0f;
        f32 wet, dry, rate, base_dly, depth, fb_amt = 0.0f;
        f32 dl_tgt, dr_tgt, dl, dr_, ddl, ddr;
        int is_flange = (algo == SH_CELL);
        int is_ott = (algo == SH_GROWL || algo == SH_RAVE);
        f32 ott_wet = (algo == SH_RAVE ? 0.58f : 0.45f) * sat(kw * 1.15f);

        if (is_flange) {
            rate = 0.34f; base_dly = 96.0f; depth = 64.0f;
            wet = 0.36f * kw; dry = 1.0f - 0.25f * wet;
            fb_amt = (k2 < 0.50f ? -1.0f : 1.0f) * (0.25f + 0.35f * kw);
        } else if (algo == SH_OXIDE) {
            rate = 0.55f; base_dly = 280.0f; depth = 88.0f;
            wet = 0.44f * kw; dry = 1.0f - 0.25f * wet;
        } else if (algo == SH_SYNC || algo == SH_SPEC) {
            rate = 0.32f; base_dly = 420.0f; depth = 24.0f;
            wet = (algo == SH_SPEC ? 0.52f : 0.38f) * kw; dry = 1.0f - 0.22f * wet;
        } else {
            rate = 0.48f; base_dly = 340.0f; depth = 95.0f;
            wet = (algo == SH_REESE || algo == SH_RAVE ? 0.50f : 0.36f) * kw;
            dry = 1.0f - 0.25f * wet;
        }

        post_lfo_ph = fractf(post_lfo_ph + rate * (f32)n * b->isr);
        dl_tgt = clampf(base_dly + depth * tsin(post_lfo_ph), 16.0f, (f32)(SHRUB_DLY_N - 4u));
        dr_tgt = clampf(base_dly + depth * tsin(post_lfo_ph + 0.37f), 16.0f, (f32)(SHRUB_DLY_N - 4u));
        dl = post_dl_p; dr_ = post_dr_p;
        ddl = (dl_tgt - dl) * inv_n; ddr = (dr_tgt - dr_) * inv_n;
        post_dl_p = dl_tgt; post_dr_p = dr_tgt;

        for (i = 0; i < n; i++) {
            uint32_t w = post_w & SHRUB_DLY_MASK;
            f32 xl = l[i], xr = r[i], lo_l, bp_l, lo_r, bp_r, sub, hi_l, hi_r;
            f32 cl, cr, ol, or_;

            lo_l = sh_svf_tick(&post_xo_sub, post_xo_l, xl, &bp_l);
            lo_r = sh_svf_tick(&post_xo_sub, post_xo_r, xr, &bp_r);
            sub = 0.5f * (lo_l + lo_r);
            hi_l = -(xl - lo_l - post_xo_sub.k * bp_l);
            hi_r = -(xr - lo_r - post_xo_sub.k * bp_r);

            cl = shrub_dly_read(wt_dly[0], post_w, dl);
            cr = shrub_dly_read(wt_dly[1], post_w, dr_);

            if (is_flange) {
                f32 fl_in_l = softclip(hi_l + fb_amt * cl);
                f32 fl_in_r = softclip(hi_r + fb_amt * cr);
                wt_dly[0][w] = (int16_t)clampf(fl_in_l * 16384.0f, -32767.0f, 32767.0f);
                wt_dly[1][w] = (int16_t)clampf(fl_in_r * 16384.0f, -32767.0f, 32767.0f);
                ol = sub + hi_l * dry + cl * wet;
                or_ = sub + hi_r * dry + cr * wet;
            } else {
                wt_dly[0][w] = (int16_t)clampf(hi_l * 16384.0f, -32767.0f, 32767.0f);
                wt_dly[1][w] = (int16_t)clampf(hi_r * 16384.0f, -32767.0f, 32767.0f);
                ol = sub + hi_l * dry + cr * wet;
                or_ = sub + hi_r * dry + cl * wet;
            }

            if (is_ott && ott_wet > 0.005f) {
                f32 l_lo, l_bp1, r_lo, r_bp1, l_mh, r_mh;
                f32 l_mid, l_bp2, r_mid, r_bp2, l_hi, r_hi;
                f32 b0_l, b0_r, b1_l, b1_r, b2_l, b2_r;
                l_lo = sh_svf_tick(&post_ott_lo, post_ott_lo_s[0], ol, &l_bp1);
                r_lo = sh_svf_tick(&post_ott_lo, post_ott_lo_s[1], or_, &r_bp1);
                l_mh = -(ol - l_lo - post_ott_lo.k * l_bp1);
                r_mh = -(or_ - r_lo - post_ott_lo.k * r_bp1);
                l_mid = sh_svf_tick(&post_ott_hi, post_ott_hi_s[0], l_mh, &l_bp2);
                r_mid = sh_svf_tick(&post_ott_hi, post_ott_hi_s[1], r_mh, &r_bp2);
                l_hi = -(l_mh - l_mid - post_ott_hi.k * l_bp2);
                r_hi = -(r_mh - r_mid - post_ott_hi.k * r_bp2);
                shrub_ott_band(l_lo, r_lo, 0, &b0_l, &b0_r);
                shrub_ott_band(l_mid, r_mid, 1, &b1_l, &b1_r);
                shrub_ott_band(l_hi, r_hi, 2, &b2_l, &b2_r);
                ol = lerpf(ol, softclip(b0_l + b1_l + b2_l), ott_wet);
                or_ = lerpf(or_, softclip(b0_r + b1_r + b2_r), ott_wet);
            }

            l[i] = ol;
            r[i] = or_;
            post_w++;
            dl += ddl;
            dr_ += ddr;
        }

        for (i = 0; i < 2; i++) {
            if (absf(post_xo_l[i]) < 1.0e-12f) post_xo_l[i] = 0.0f;
            if (absf(post_xo_r[i]) < 1.0e-12f) post_xo_r[i] = 0.0f;
            if (absf(post_ott_lo_s[0][i]) < 1.0e-12f) post_ott_lo_s[0][i] = 0.0f;
            if (absf(post_ott_lo_s[1][i]) < 1.0e-12f) post_ott_lo_s[1][i] = 0.0f;
            if (absf(post_ott_hi_s[0][i]) < 1.0e-12f) post_ott_hi_s[0][i] = 0.0f;
            if (absf(post_ott_hi_s[1][i]) < 1.0e-12f) post_ott_hi_s[1][i] = 0.0f;
        }
    }

    /* Post-FX stereo pan & M/S width (OSC A + OSC B blend + flt_stereo) */
    {
        f32 bw = (f32)BP.osc[1].level * 0.005f;
        f32 pan_c = clampf(((f32)BP.osc[0].pan + (f32)BP.osc[1].pan * bw) * 0.02f, -1.0f, 1.0f);
        f32 wid_c = (f32)BP.osc[0].width + (f32)BP.osc[1].width * bw;
        if (absf(pan_c) > 0.001f || absf(wid_c) > 0.5f || BP.flt_stereo > 0) {
            f32 gl = pan_c > 0.0f ? (1.0f - 0.5f * pan_c) : 1.0f;
            f32 gr = pan_c < 0.0f ? (1.0f + 0.5f * pan_c) : 1.0f;
            f32 w_sc = clampf(1.0f + wid_c * 0.005f + (f32)BP.flt_stereo * 0.003f, 0.25f, 1.65f);
            for (i = 0; i < n; i++) {
                f32 mid = 0.5f * (l[i] + r[i]);
                f32 side = 0.5f * (l[i] - r[i]) * w_sc;
                l[i] = (mid + side) * gl;
                r[i] = (mid - side) * gr;
            }
        }
    }
}

/* ---- V4 Mirrored Wavetable Canyon Visual + HYPER SCANNER Easter Egg (~2.1 KiB stack) ---- */
static uint32_t vis_seen_notes, vis_seen_hand;
static f32 vis_hit_flare, vis_lev_s;
static f32 egg_hit_t[6];
static int egg_hit_idx, egg_hit_n;
static f32 egg_morph_lo, egg_morph_hi, egg_morph_t;
static int egg_active;
static f32 egg_t, egg_cd;

static APART f32 v4_pow_sat(f32 x, f32 e)
{
    x = sat(x);
    if (x <= 1e-6f) return 0.0f;
    return exp2fx(log2fx(x) * e);
}

static APART f32 v4_rom_sample(int bank, f32 ph, f32 morph)
{
    f32 fpos = sat(morph) * 7.0f;
    int f0 = iclamp(ifloor(fpos), 0, 6);
    f32 ff = fpos - (f32)f0;
    f32 pos = fractf(ph) * 64.0f;
    int j0 = (int)pos & 63;
    int j1 = (j0 + 1) & 63;
    f32 pf = pos - (f32)(int)pos;
    f32 a0 = (f32)SHRUB_WT_64[bank][f0][j0];
    f32 a1 = (f32)SHRUB_WT_64[bank][f0][j1];
    f32 b0 = (f32)SHRUB_WT_64[bank][f0 + 1][j0];
    f32 b1 = (f32)SHRUB_WT_64[bank][f0 + 1][j1];
    return lerpf(a0 + (a1 - a0) * pf, b0 + (b1 - b0) * pf, ff) * (1.0f / 24000.0f);
}

static APART f32 v4_wt_sample(int algo, f32 xu, f32 ph, f32 morph, f32 warp, f32 cut, f32 sub)
{
    static const int8_t ALGO_BANK[NALGO] = {0, 1, 2, 3, 4, -1, -1, 5, -1};
    int bank = (uint32_t)algo < NALGO ? ALGO_BANK[algo] : 0;
    f32 p = fractf(ph);
    f32 bend = warp * 0.22f * sin_turns(p) - warp * 0.10f * sin_turns(p * 2.0f);
    f32 pw = fractf(p + bend);
    f32 hi = 0.30f + 0.70f * sat(cut);
    f32 w;

    if (bank >= 0) {
        w = v4_rom_sample(bank, pw, morph);
        if (algo == SH_MORPH)
            w = lerpf(w, shrubby_math(pw, morph) * 0.95f, 0.42f);
        /* Cutoff tilts upper harmonic contrast smoothly */
        w = lerpf(sin_turns(pw) * 0.72f, w, hi);
    } else if (algo == SH_CELL) {
        uint16_t r1 = 0;
        f32 cb = 0.0f;
        uint16_t r0 = ca_pick_row(morph, warp, &cb, &r1);
        int cell = (int)(pw * 16.0f) & 15;
        f32 v0 = ((r0 >> cell) & 1u) ? 0.85f : -0.85f;
        f32 v1 = ((r1 >> cell) & 1u) ? 0.85f : -0.85f;
        w = lerpf(sin_turns(pw) * 0.65f, lerpf(v0, v1, cb), 0.35f + 0.65f * hi);
    } else if (algo == SH_SPEC) {
        f32 h1 = sin_turns(pw);
        f32 h2 = sin_turns(pw * 2.0f) * (0.20f + 0.45f * morph);
        f32 h3 = sin_turns(pw * 3.0f) * (0.15f + 0.40f * warp);
        f32 h5 = sin_turns(pw * 5.0f + xu * 0.4f) * (0.12f + 0.32f * (1.0f - 0.5f * morph)) * hi;
        w = (h1 * 0.72f + h2 * 0.42f + h3 * 0.34f + h5) * 0.95f;
    } else {                                     /* SH_RAVE: Saw <-> PWM unison stack */
        f32 duty = lerpf(0.50f, 0.22f, sat((morph - 0.45f) * 1.8f));
        f32 p_mix = sat((morph - 0.35f) * 1.6f);
        f32 sw = 1.0f - 2.0f * pw;
        f32 sq = pw < duty ? 0.90f : -0.90f;
        w = lerpf(sw, sq, p_mix) * (0.55f + 0.45f * hi) + 0.24f * (1.0f - 2.0f * fractf(p * 2.0f));
    }

    if (warp > 0.25f) {
        f32 fold_amt = (warp - 0.25f) * 1.333f;
        f32 wf = sin_turns(w * (0.44f + 0.36f * fold_amt));
        w = lerpf(w, wf, 0.55f * fold_amt);
    }
    /* Algo-aware ridge shaping (SYNC teeth, GROWL formants, OXIDE bipolar HP+tape drive) */
    if (algo == SH_SYNC) {
        f32 tooth = 1.0f - 2.0f * fractf(p * (2.0f + 3.0f * warp));
        w = lerpf(w, tooth * (0.5f + 0.5f * absf(sin_turns(p))), 0.45f);
    } else if (algo == SH_GROWL) {
        f32 r1 = exp2fx(-(xu - 0.34f) * (xu - 0.34f) * 42.0f);
        f32 r2 = exp2fx(-(xu - 0.66f) * (xu - 0.66f) * 42.0f);
        w = w * 0.65f + (r1 + r2) * (0.55f + 0.40f * cut);
    } else if (algo == SH_OXIDE) {
        f32 hp_d = sat((cut - 0.50f) * 2.0f);
        if (hp_d > 0.01f)
            w = lerpf(w, tape_drive(w, 1.0f + 2.0f * hp_d, 0.16f * hp_d) + 0.20f * hp_d * sin_turns(p * 6.0f), hp_d * 0.78f);
    }

    if (sub > 0.02f) {
        f32 s = sin_turns(p * 0.5f + 0.125f);
        w = w * (1.0f - 0.18f * sub) + 0.30f * sub * s;
    }
    return clampf(w, -1.25f, 1.25f);
}

/* Exact raw mathematical single-cycle UI wave evaluator for SHRUB 3D isometric stack (OSC A & OSC B) */
SMALL f32 bush_wt_ui_sample(int bank_algo, f32 u, f32 pos01, int warp_mode, f32 warp01)
{
    static const int8_t ALGO_BANK[NALGO] = {0, 1, 2, 3, 4, -1, -1, 5, -1};
    int a = iclamp(bank_algo, 0, NALGO - 1);
    int bank = ALGO_BANK[a];
    f32 win = 1.0f;
    f32 mod_osc = sin_turns(u * 2.0f);
    f32 mod_sub = sin_turns(u);
    f32 mod_nz  = sin_turns(u * 11.0f) * 0.7f;
    f32 pw = bush_warp_eval(iclamp(warp_mode, 0, BW_NWARP - 1), u, sat(warp01), 0.005f,
                            mod_osc, mod_sub, mod_nz, 1.0f, &win);
    f32 w;
    if (bank >= 0) {
        w = v4_rom_sample(bank, pw, sat(pos01));
        if (a == SH_MORPH)
            w = lerpf(w, shrubby_math(pw, sat(pos01)) * 0.95f, 0.42f);
    } else if (a == SH_CELL) {
        uint16_t r1 = 0;
        f32 cb = 0.0f;
        uint16_t r0 = ca_pick_row(sat(pos01), sat(warp01), &cb, &r1);
        int cell = (int)(pw * 16.0f) & 15;
        f32 v0 = ((r0 >> cell) & 1u) ? 0.85f : -0.85f;
        f32 v1 = ((r1 >> cell) & 1u) ? 0.85f : -0.85f;
        w = lerpf(v0, v1, cb);
    } else if (a == SH_SPEC) {
        w = (sin_turns(pw) * 0.70f
           + sin_turns(pw * 2.0f) * (0.20f + 0.42f * sat(pos01))
           + sin_turns(pw * 3.0f) * (0.18f + 0.36f * sat(warp01))
           + sin_turns(pw * 5.0f) * (0.14f + 0.28f * sat(pos01))) * 0.78f;
    } else {
        f32 duty = lerpf(0.50f, 0.22f, sat((pos01 - 0.45f) * 1.8f));
        f32 p_mix = sat((pos01 - 0.35f) * 1.6f);
        f32 sw = 1.0f - 2.0f * pw;
        f32 sq = pw < duty ? 0.88f : -0.88f;
        w = lerpf(sw, sq, p_mix);
    }
    return clampf(w * win, -1.05f, 1.05f);
}

/* Exact log-frequency transfer response evaluator for all 14 FILTER topologies */
SMALL f32 bush_flt_ui_mag(int flt_type, f32 u, f32 cut01, f32 res01, f32 morph01)
{
    f32 c = 0.12f + 0.76f * sat(cut01);
    f32 d = u - c;
    f32 pk = sat(res01) * 0.40f * sh_exp2fx(-d * d * 170.0f);
    switch (iclamp(flt_type, 0, 13)) {
    case 0:
    case 4:
        return clampf((d < 0.0f ? 0.58f : maxf(0.0f, 0.58f - d * 1.75f)) + pk, 0.0f, 1.0f);
    case 1:
    case 5:
    case 6:
    case 7:
        return clampf((d < 0.0f ? 0.58f : maxf(0.0f, 0.58f - d * 2.95f)) + pk, 0.0f, 1.0f);
    case 2:
        return clampf(0.06f + (0.58f + 0.36f * res01) * sh_exp2fx(-d * d * (36.0f + 90.0f * res01)), 0.0f, 1.0f);
    case 3:
        return clampf((d > 0.0f ? 0.58f : maxf(0.0f, 0.58f + d * 2.40f)) + pk, 0.0f, 1.0f);
    case 8:
        return clampf(0.62f - 0.54f * sh_exp2fx(-d * d * (55.0f + 90.0f * res01)), 0.0f, 1.0f);
    case 9:
        return clampf(0.42f + (0.20f + 0.38f * res01) * sh_exp2fx(-d * d * 95.0f), 0.0f, 1.0f);
    case 10: {
        if (cut01 <= 0.50f) {
            f32 cl = 0.12f + 0.76f * (cut01 * 2.0f), dl = u - cl;
            return clampf((dl < 0.0f ? 0.58f : maxf(0.0f, 0.58f - dl * 2.6f)) + res01 * 0.30f * sh_exp2fx(-dl * dl * 140.0f), 0.0f, 1.0f);
        } else {
            f32 ch = 0.10f + 0.68f * ((cut01 - 0.50f) * 2.0f), dh = u - ch;
            return clampf((dh > 0.0f ? 0.58f : maxf(0.0f, 0.58f + dh * 2.6f)) + res01 * 0.30f * sh_exp2fx(-dh * dh * 140.0f), 0.0f, 1.0f);
        }
    }
    case 11: {
        f32 pol = cut01 < 0.5f ? -1.0f : 1.0f;
        f32 tooth = sin_turns(u * (3.5f + 5.0f * absf(cut01 - 0.5f)));
        return clampf(0.46f + pol * (0.18f + 0.28f * res01) * tooth, 0.05f, 0.98f);
    }
    default: {
        f32 vm = 0.5f * sat(cut01) + 0.5f * sat(morph01);
        f32 sh = flt_type == 12 ? -0.05f : 0.02f;
        f32 c1 = 0.22f + sh + 0.18f * vm, c2 = 0.50f + sh + 0.20f * vm, c3 = 0.76f + sh + 0.10f * vm;
        f32 qk = 80.0f + 90.0f * res01;
        return clampf(0.10f
            + 0.74f * sh_exp2fx(-(u - c1) * (u - c1) * qk)
            + 0.62f * sh_exp2fx(-(u - c2) * (u - c2) * (qk * 1.25f))
            + 0.38f * sh_exp2fx(-(u - c3) * (u - c3) * (qk * 1.50f)), 0.0f, 1.0f);
    }
    }
}

static APART f32 v4_sample_fb_bilinear(const uint8_t *buf, int w, int h, f32 fx, f32 fy)
{
    int x0, y0, x1, y1;
    f32 tx, ty, v00, v10, v01, v11;
    if (!(fx >= 0.0f && fx <= (f32)(w - 1) && fy >= 0.0f && fy <= (f32)(h - 1)))
        return 0.0f;
    x0 = ifloor(fx);
    y0 = ifloor(fy);
    x1 = imin(w - 1, x0 + 1);
    y1 = imin(h - 1, y0 + 1);
    tx = fx - (f32)x0;
    ty = fy - (f32)y0;
    v00 = (f32)buf[y0 * w + x0];
    v10 = (f32)buf[y0 * w + x1];
    v01 = (f32)buf[y1 * w + x0];
    v11 = (f32)buf[y1 * w + x1];
    return lerpf(lerpf(v00, v10, tx), lerpf(v01, v11, tx), ty) * (1.0f / 255.0f);
}

static APART void v4_slice_geom(int s, int ns, f32 hz_y, f32 *xl, f32 *xr, f32 *yb, f32 *persp)
{
    f32 zm = (f32)s / (f32)(ns - 1);
    f32 Z = lerpf(1.94f, 1.00f, zm);
    f32 p = 1.0f / Z;
    f32 p_norm = (p - (1.0f / 1.94f)) / (1.0f - (1.0f / 1.94f));
    f32 half_w = lerpf(56.0f, 104.0f, p_norm);
    *persp = p;
    *yb = lerpf(52.0f, hz_y - 4.0f, p_norm);
    *xl = 120.0f - half_w;
    *xr = 120.0f + half_w;
}

static APART void v4_corner_brackets(f32 len, f32 pad, f32 w, f32 a)
{
    f32 p0 = pad, p1 = 239.0f - pad;
    g_line(p0, p0, p0 + len, p0, w, a);
    g_line(p0, p0, p0, p0 + len, w, a);
    g_line(p1, p0, p1 - len, p0, w, a);
    g_line(p1, p0, p1, p0 + len, w, a);
    g_line(p0, p1, p0 + len, p1, w, a);
    g_line(p0, p1, p0, p1 - len, w, a);
    g_line(p1, p1, p1 - len, p1, w, a);
    g_line(p1, p1, p1, p1 - len, w, a);
}

static APART void v4_draw_laser_scanner_plane(int algo, f32 scan_zm, f32 scan_env,
                                              f32 morph, f32 warp, f32 cut, f32 sub, f32 u)
{
    enum { NLC = 72 };
    f32 px[NLC], py[NLC];
    f32 Z = lerpf(1.94f, 1.00f, scan_zm);
    f32 p, p_norm, half_w, yb, lx, rx, y_ceil, zm_c, h_scale;
    int i, t, r;
    if (scan_env <= 0.01f) return;
    if (Z < 0.72f) Z = 0.72f;
    p = 1.0f / Z;
    p_norm = (p - (1.0f / 1.94f)) / (1.0f - (1.0f / 1.94f));
    half_w = lerpf(56.0f, 104.0f, p_norm);
    yb = lerpf(52.0f, 128.0f, p_norm);
    lx = 120.0f - half_w;
    rx = 120.0f + half_w;
    y_ceil = maxf(13.0f, yb - 50.0f * p);

    /* 1. Additive wireframe laser curtain threads */
    g_mode(G_ADD);
    for (t = 1; t < 8; t++) {
        f32 tx = lerpf(lx, rx, (f32)t * (1.0f / 8.0f));
        g_beam(tx, yb, tx, y_ceil, 1.8f, 1.4f, 0.12f * scan_env, 0.08f * scan_env, 1.0f);
    }
    for (r = 1; r <= 2; r++) {
        f32 ry = lerpf(yb, y_ceil, (f32)r * (1.0f / 3.0f));
        g_beam(lx, ry, rx, ry, 2.2f, 2.2f, 0.14f * scan_env, 0.14f * scan_env, 1.0f);
    }

    /* 2. Laser-intersection wavetable curve across the canyon plane */
    zm_c = sat(scan_zm);
    h_scale = lerpf(0.84f, 1.04f, zm_c);
    for (i = 0; i < NLC; i++) {
        f32 xu = (f32)i / (f32)(NLC - 1);
        f32 win = smooth01(xu / 0.11f) * smooth01((1.0f - xu) / 0.11f);
        f32 dist_mid = absf(xu - 0.5f) * 2.0f;
        f32 canyon_flank = 0.44f + 0.78f * smooth01(dist_mid / 0.76f);
        f32 ph = xu * (1.28f + 0.68f * warp) + 0.14f * sin_turns(u + zm_c * 0.35f) + (1.0f - zm_c) * 0.22f;
        f32 local_morph = clampf(lerpf(zm_c, morph, 0.40f), 0.0f, 1.0f);
        f32 w = v4_wt_sample(algo, xu, ph, local_morph, warp * 0.80f, cut, sub);
        f32 h = (9.5f + 25.0f * canyon_flank * (0.40f + 0.60f * absf(w))
                 + 9.5f * maxf(0.0f, w)
                 + 22.0f * (0.35f + 0.65f * absf(w))) * win * p * h_scale;
        px[i] = lerpf(lx, rx, xu);
        py[i] = yb - h;
    }
    g_mode(G_ADD);
    for (i = 0; i < NLC - 1; i++)
        g_beam(px[i], py[i], px[i + 1], py[i + 1], 6.5f * scan_env, 6.5f * scan_env,
               0.38f * scan_env, 0.38f * scan_env, 1.0f);
    g_mode(G_MAX);
    for (i = 0; i < NLC - 1; i++)
        g_line(px[i], py[i], px[i + 1], py[i + 1], 1.75f, scan_env);

    /* 3. Outer laser frame rails & corner nodes */
    g_mode(G_ADD);
    g_beam(lx, yb, rx, yb, 5.0f, 5.0f, 0.38f * scan_env, 0.38f * scan_env, 1.0f);
    g_beam(lx, y_ceil, rx, y_ceil, 4.4f, 4.4f, 0.34f * scan_env, 0.34f * scan_env, 1.0f);
    g_beam(lx, yb, lx, y_ceil, 4.8f, 4.8f, 0.44f * scan_env, 0.44f * scan_env, 1.0f);
    g_beam(rx, yb, rx, y_ceil, 4.8f, 4.8f, 0.44f * scan_env, 0.44f * scan_env, 1.0f);
    g_mode(G_MAX);
    g_line(lx, yb, rx, yb, 1.25f, 0.92f * scan_env);
    g_line(lx, y_ceil, rx, y_ceil, 1.25f, 0.92f * scan_env);
    g_line(lx, yb, lx, y_ceil, 1.45f, scan_env);
    g_line(rx, yb, rx, y_ceil, 1.45f, scan_env);
    g_disc(lx, y_ceil, 1.65f, scan_env);
    g_disc(rx, y_ceil, 1.65f, scan_env);
    g_disc(lx, yb, 1.65f, scan_env);
    g_disc(rx, yb, 1.65f, scan_env);

    /* 4. Flanking double caliper rails */
    {
        f32 cw = 12.0f * (0.75f + 0.45f * p_norm);
        f32 lx_out = lx - cw - 2.0f;
        f32 rx_out = rx + cw + 2.0f;
        f32 y_jaw_top = lerpf(yb, y_ceil, 0.42f);
        f32 y_jaw_bot = yb + 4.5f;
        g_mode(G_ADD);
        g_beam(lx_out, yb - 2.6f, lx - 1.5f, yb - 2.6f, 3.2f, 3.2f, 0.42f * scan_env, 0.42f * scan_env, 1.0f);
        g_beam(lx_out, yb + 2.6f, lx - 1.5f, yb + 2.6f, 3.2f, 3.2f, 0.42f * scan_env, 0.42f * scan_env, 1.0f);
        g_beam(rx + 1.5f, yb - 2.6f, rx_out, yb - 2.6f, 3.2f, 3.2f, 0.42f * scan_env, 0.42f * scan_env, 1.0f);
        g_beam(rx + 1.5f, yb + 2.6f, rx_out, yb + 2.6f, 3.2f, 3.2f, 0.42f * scan_env, 0.42f * scan_env, 1.0f);
        g_mode(G_MAX);
        g_line(lx_out, yb - 2.6f, lx - 1.5f, yb - 2.6f, 1.35f, scan_env);
        g_line(lx_out, yb + 2.6f, lx - 1.5f, yb + 2.6f, 1.35f, scan_env);
        g_line(rx + 1.5f, yb - 2.6f, rx_out, yb - 2.6f, 1.35f, scan_env);
        g_line(rx + 1.5f, yb + 2.6f, rx_out, yb + 2.6f, 1.35f, scan_env);
        g_line(lx_out - 2.0f, y_jaw_top, lx_out - 2.0f, y_jaw_bot, 1.35f, scan_env);
        g_line(rx_out + 2.0f, y_jaw_top, rx_out + 2.0f, y_jaw_bot, 1.35f, scan_env);
        g_disc(lx_out - 2.0f, yb - 2.6f, 1.6f, scan_env);
        g_disc(lx_out - 2.0f, yb + 2.6f, 1.6f, scan_env);
        g_disc(rx_out + 2.0f, yb - 2.6f, 1.6f, scan_env);
        g_disc(rx_out + 2.0f, yb + 2.6f, 1.6f, scan_env);
    }

    /* 5. Ceiling HUD scanline ticks */
    g_mode(G_MAX);
    for (t = 0; t <= 8; t++) {
        f32 tx = lerpf(lx, rx, (f32)t * (1.0f / 8.0f));
        f32 th = (t == 4) ? 5.0f : ((t % 2 == 0) ? 3.5f : 2.2f);
        g_line(tx, y_ceil - th, tx, y_ceil + 1.5f, 1.0f, (t == 4 ? 1.0f : 0.78f) * scan_env);
    }
}

static SMALL void shrub_draw(const Vis *vis)
{
    enum { NS = 16, NP = 112, HZ_I = 132, NSHOCK = 4 };
    const f32 hz_y = (f32)HZ_I;
    f32 sx[2][NP], sy[2][NP];
    f32 sh_rx[NSHOCK], sh_ry[NSHOCK], sh_a[NSHOCK];
    f32 dt = clampf(vis->dt, 0.0f, 0.1f);
    f32 u = fractf(vis->t * (1.0f / 2.4f));
    f32 morph = sat(vis->k[0]), warp = sat(vis->k[1]), cut = sat(vis->k[2]), sub = sat(vis->k[3]);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 flare, xl0, xr0, yb0, p0_g, xl_last, xr_last, yb_last, p_last;
    f32 scan_env = 0.0f, scan_zm = -0.2f;
    int algo = (uint32_t)vis->algo < NALGO ? vis->algo : 0;
    int best_s = 0, plane_drawn = 0, any_shock = 0, s, i, y, x, t, k;
    f32 best_d = 99.0f;

    if (vis->fresh) {
        vis_seen_notes = vis->notes;
        vis_seen_hand = vis->hand;
        vis_hit_flare = 0.0f;
        vis_lev_s = 0.0f;
        egg_hit_idx = 0;
        egg_hit_n = 0;
        egg_morph_lo = morph;
        egg_morph_hi = morph;
        egg_morph_t = 0.0f;
        egg_active = 0;
        egg_t = 0.0f;
        egg_cd = 0.0f;
    }
    if (vis->notes != vis_seen_notes) {
        vis_seen_notes = vis->notes;
        vis_hit_flare = 1.0f;
    } else {
        vis_hit_flare *= exp2fx(-dt * 8.0f);
    }
    vis_lev_s += (sat(vis->level * 2.2f) - vis_lev_s) * minf(1.0f, dt * 12.0f);
    flare = vis_hit_flare;

    /* HYPER SCANNER Easter Egg trigger (EGGS_ON & played hand notes or rapid MORPH whip) */
    if (!EGGS_ON) {
        egg_active = 0;
        egg_t = 0.0f;
        egg_hit_n = 0;
    } else {
        if (egg_cd > 0.0f) egg_cd = maxf(0.0f, egg_cd - dt);
        if (vis->hand != vis_seen_hand) {
            uint32_t dh = vis->hand - vis_seen_hand;
            vis_seen_hand = vis->hand;
            if (dh > 6u) dh = 6u;
            while (dh--) {
                egg_hit_t[egg_hit_idx] = vis->t;
                egg_hit_idx = (egg_hit_idx + 1) % 6;
                if (egg_hit_n < 6) egg_hit_n++;
            }
        }
        if (vis->enter > 0.8f) {
            if (morph < egg_morph_lo) egg_morph_lo = morph;
            if (morph > egg_morph_hi) egg_morph_hi = morph;
            egg_morph_t += dt;
            if (egg_morph_t > 0.65f) {
                egg_morph_lo = morph;
                egg_morph_hi = morph;
                egg_morph_t = 0.0f;
            }
        } else {
            egg_morph_lo = morph;
            egg_morph_hi = morph;
            egg_morph_t = 0.0f;
        }
        if (!egg_active && egg_cd <= 0.0f) {
            int run_trig = (egg_hit_n >= 6 && (vis->t - egg_hit_t[egg_hit_idx]) <= 1.4f);
            int whip_trig = (vis->enter > 0.8f && (egg_morph_hi - egg_morph_lo) >= 0.72f);
            if (run_trig || whip_trig) {
                egg_active = 1;
                egg_t = 0.0f;
                egg_hit_n = 0;
                egg_morph_lo = morph;
                egg_morph_hi = morph;
                egg_morph_t = 0.0f;
            }
        }
        if (egg_active) {
            egg_t += dt;
            if (egg_t >= 3.2f) {
                egg_active = 0;
                egg_t = 0.0f;
                egg_cd = 5.0f;
            } else {
                f32 su = sat(egg_t * (1.0f / 2.65f));
                scan_zm = lerpf(-0.04f, 1.12f, su);
                scan_env = smooth01(egg_t * (1.0f / 0.22f))
                         * (1.0f - smooth01((egg_t - 2.45f) * (1.0f / 0.75f)));
            }
        }
    }

    g_clear();
    g_origin(0.0f, 0.0f);

    for (s = 0; s < NS; s++) {
        f32 zm = (f32)s / (f32)(NS - 1);
        f32 d = absf(zm - morph);
        if (d < best_d) {
            best_d = d;
            best_s = s;
        }
    }

    v4_slice_geom(0, NS, hz_y, &xl0, &xr0, &yb0, &p0_g);
    v4_slice_geom(NS - 1, NS, hz_y, &xl_last, &xr_last, &yb_last, &p_last);

    g_mode(G_MAX);
    g_line(xl0, yb0, xl_last, yb_last, 1.0f, 0.28f + 0.28f * scan_env);
    g_line(xr0, yb0, xr_last, yb_last, 1.0f, 0.28f + 0.28f * scan_env);

    for (s = 0; s < NS; s++) {
        int cur = s & 1, prv = cur ^ 1;
        f32 zm = (f32)s / (f32)(NS - 1);
        f32 d_scan = absf(zm - morph);
        f32 scan_w = smooth01(1.0f - sat(d_scan / 0.125f));
        f32 d_laser = scan_zm - zm;
        f32 hit_w = scan_env > 0.01f ? smooth01(1.0f - sat(absf(d_laser) / 0.095f)) * scan_env : 0.0f;
        f32 wake_w = (scan_env > 0.01f && d_laser > 0.0f) ? smooth01(1.0f - sat(d_laser / 0.25f)) * 0.55f * scan_env : 0.0f;
        f32 hyper = maxf(hit_w, wake_w);
        f32 glow_str = maxf(scan_w, hyper);
        f32 xl, xr, yb, p;

        if (!plane_drawn && scan_env > 0.01f && scan_zm < zm) {
            v4_draw_laser_scanner_plane(algo, scan_zm, scan_env, morph, warp, cut, sub, u);
            plane_drawn = 1;
        }

        v4_slice_geom(s, NS, hz_y, &xl, &xr, &yb, &p);

        for (i = 0; i < NP; i++) {
            f32 xu = (f32)i / (f32)(NP - 1);
            f32 win = smooth01(xu / 0.11f) * smooth01((1.0f - xu) / 0.11f);
            f32 dist_mid = absf(xu - 0.5f) * 2.0f;
            f32 canyon_flank = 0.44f + 0.78f * smooth01(dist_mid / 0.76f);
            f32 ph = xu * (1.28f + 0.68f * warp) + 0.14f * sin_turns(u + zm * 0.35f) + (1.0f - zm) * 0.22f;
            f32 local_morph = clampf(lerpf(zm, morph, 0.40f), 0.0f, 1.0f);
            f32 w = v4_wt_sample(algo, xu, ph, local_morph, warp * 0.80f, cut, sub);
            f32 v_spike = 0.0f;
            f32 sub_lift, h_scale, laser_peak, h;
            int v;

            for (v = 0; v < NVOICE; v++) {
                if (!vis->v[v].on || vis->v[v].env < 0.02f) continue;
                f32 vx = clampf((vis->v[v].pitch - 32.0f) / 48.0f, 0.14f, 0.86f);
                f32 dx = (xu - vx) * 8.0f;
                f32 bell = exp2fx(-dx * dx * 1.45f);
                f32 slice_aff = 0.28f + 0.72f * scan_w;
                v_spike += bell * vis->v[v].env * slice_aff * (1.0f + 0.22f * sin_turns(xu * 6.0f + u * 2.0f));
            }

            sub_lift = beat_p * (2.6f + 4.8f * sub) * zm * win;
            h_scale = lerpf(0.84f, 1.04f, zm) * (algo == SH_RAVE ? 1.12f : 1.0f);
            laser_peak = 13.5f * hit_w * (0.35f + 0.65f * absf(w));
            h = (9.5f + 25.0f * canyon_flank * (0.40f + 0.60f * absf(w))
                 + 9.5f * maxf(0.0f, w)
                 + 14.0f * scan_w * (0.40f + 0.60f * absf(w))
                 + laser_peak
                 + 16.0f * v_spike) * win * p * h_scale + sub_lift;

            sx[cur][i] = lerpf(xl, xr, xu);
            sy[cur][i] = yb - h;
        }

        if (s > 0) {
            f32 rib_a = sat(0.12f + 0.17f * zm + 0.14f * scan_w + 0.26f * hyper);
            g_mode(G_MAX);
            for (i = 8; i < NP - 8; i += 8)
                g_line(sx[prv][i], sy[prv][i], sx[cur][i], sy[cur][i], 0.80f + 0.40f * hit_w, rib_a);
        }

        g_mode(G_PAINT);
        {
            int x0 = iclamp(ifloor(xl), 0, FB_W - 1);
            int x1 = iclamp(ifloor(xr) + 1, 0, FB_W - 1);
            f32 inv_span = 1.0f / maxf(1.0f, xr - xl) * (f32)(NP - 1);
            for (x = x0; x <= x1; x++) {
                f32 pos = ((f32)x - xl) * inv_span;
                int idx = iclamp(ifloor(pos), 0, NP - 2);
                f32 yr = lerpf(sy[cur][idx], sy[cur][idx + 1], sat(pos - (f32)idx));
                g_vspan(x, yr, hz_y, 0.0f);
            }
        }

        if (glow_str > 0.25f) {
            f32 bw = lerpf(5.2f, 7.6f, hit_w);
            f32 ba = (0.17f * scan_w + 0.24f * hyper) * (0.55f + 0.45f * cut);
            g_mode(G_ADD);
            for (i = 0; i < NP - 2; i += 2) {
                int j = imin(NP - 1, i + 2);
                g_beam(sx[cur][i], sy[cur][i], sx[cur][j], sy[cur][j], bw, bw, ba, ba, 1.0f);
            }
        }

        g_mode(G_MAX);
        {
            f32 crest_a = lerpf(0.38f, 0.88f, zm);
            f32 crest_w = lerpf(1.05f, 1.50f, zm);
            if (glow_str > 0.05f) {
                crest_a = lerpf(crest_a, 1.0f, sat(glow_str));
                crest_w = lerpf(crest_w, 2.30f, sat(maxf(scan_w * 0.85f, hit_w)));
            }
            for (i = 0; i < NP - 1; i++)
                g_line(sx[cur][i], sy[cur][i], sx[cur][i + 1], sy[cur][i + 1], crest_w, crest_a);
        }

        g_line(xl - 3.5f, yb, xl, yb, 0.95f, sat(0.26f + 0.65f * glow_str));
        g_line(xr, yb, xr + 3.5f, yb, 0.95f, sat(0.26f + 0.65f * glow_str));

        if (s == best_s && scan_env < 0.70f) {
            f32 cal_a = 1.0f - scan_env;
            f32 bw = 9.5f;
            f32 lx = xl - bw - 3.0f;
            f32 rx = xr + bw + 3.0f;
            g_line(lx, yb, xl - 1.0f, yb, 1.55f, cal_a);
            g_line(xr + 1.0f, yb, rx, yb, 1.55f, cal_a);
            g_line(lx - 2.0f, yb - 3.5f, lx - 2.0f, yb + 3.5f, 1.15f, 0.94f * cal_a);
            g_line(rx + 2.0f, yb - 3.5f, rx + 2.0f, yb + 3.5f, 1.15f, 0.94f * cal_a);
            g_disc(lx - 2.0f, yb, 1.75f, cal_a);
            g_disc(rx + 2.0f, yb, 1.75f, cal_a);
        }

        if (s == best_s && flare > 0.08f && scan_env < 0.40f) {
            int last_spike_i = -99;
            for (i = 10; i < NP - 10; i++) {
                f32 peak_d = yb - sy[cur][i];
                int is_local_peak = (sy[cur][i] <= sy[cur][i - 2] && sy[cur][i] <= sy[cur][i + 2]
                                     && sy[cur][i] <= sy[cur][i - 4] && sy[cur][i] <= sy[cur][i + 4]);
                if (is_local_peak && peak_d > 14.5f * p && (i - last_spike_i) >= 7) {
                    f32 sp_h = (16.0f + 32.0f * flare) * p;
                    f32 top_y = maxf(18.0f, sy[cur][i] - sp_h);
                    g_mode(G_ADD);
                    g_beam(sx[cur][i], sy[cur][i], sx[cur][i], top_y,
                           3.4f, 0.8f, 0.48f * flare, 0.12f * flare, 0.85f);
                    g_mode(G_MAX);
                    g_line(sx[cur][i], sy[cur][i], sx[cur][i], top_y, 1.15f, 0.96f * flare);
                    g_disc(sx[cur][i], top_y, 1.55f, flare);
                    last_spike_i = i;
                }
            }
        }

        if (hit_w > 0.48f) {
            int last_laser_i = -99;
            for (i = 10; i < NP - 10; i++) {
                f32 peak_d = yb - sy[cur][i];
                int is_local_peak = (sy[cur][i] <= sy[cur][i - 2] && sy[cur][i] <= sy[cur][i + 2]
                                     && sy[cur][i] <= sy[cur][i - 5] && sy[cur][i] <= sy[cur][i + 5]);
                if (is_local_peak && peak_d > 16.0f * p && (i - last_laser_i) >= 14) {
                    f32 sp_h = (13.0f + 20.0f * hit_w) * p;
                    f32 top_y = maxf(16.0f, sy[cur][i] - sp_h);
                    g_mode(G_ADD);
                    g_beam(sx[cur][i], sy[cur][i], sx[cur][i], top_y,
                           3.2f, 0.35f, 0.54f * hit_w, 0.14f * hit_w, 0.88f);
                    g_mode(G_MAX);
                    g_line(sx[cur][i], sy[cur][i], sx[cur][i], top_y, 1.10f, hit_w);
                    g_disc(sx[cur][i], top_y, 0.95f, hit_w);
                    last_laser_i = i;
                }
            }
        }
    }

    if (!plane_drawn && scan_env > 0.01f)
        v4_draw_laser_scanner_plane(algo, scan_zm, scan_env, morph, warp, cut, sub, u);

    /* Staggered concentric shock-ripples on the lake during HYPER SCANNER (0 B upper_fb) */
    for (k = 0; k < NSHOCK; k++) {
        f32 t0 = 0.08f + (f32)k * 0.56f;
        f32 dur = 1.25f;
        if (egg_active && egg_t > t0 && egg_t < t0 + dur) {
            f32 uk = (egg_t - t0) * (1.0f / dur);
            f32 ease = 1.0f - (1.0f - uk) * (1.0f - uk);
            sh_rx[k] = lerpf(12.0f, 148.0f, ease);
            sh_ry[k] = sh_rx[k] * 0.32f;
            sh_a[k] = smooth01(uk * 10.0f) * (1.0f - smooth01((uk - 0.30f) * (1.0f / 0.70f))) * sat(scan_env * 1.35f);
            if (sh_a[k] > 0.01f) any_shock = 1;
        } else {
            sh_rx[k] = 0.0f;
            sh_ry[k] = 0.0f;
            sh_a[k] = 0.0f;
        }
    }

    /* Direct in-place reflection sampling g_fb (0..HZ_I-1 -> HZ_I..FB_H-1) + clipped shock-rings */
    for (y = HZ_I; y < FB_H; y++) {
        f32 fy = (f32)y;
        f32 dy = fy - hz_y;
        f32 u_y = dy * (1.0f / (f32)(FB_H - 1 - HZ_I));
        f32 wz = 32.0f / (dy + 3.2f);
        f32 ripple_band = 0.74f + 0.26f * cos_turns(wz * 0.70f - u * 2.0f);
        f32 refl_fade = lerpf(0.80f, 0.22f, v4_pow_sat(u_y, 0.76f))
                      * smooth01((f32)(FB_H - 1 - y) / 14.0f);

        if ((y & 7) == 0) G_POLL();

        for (x = 0; x < FB_W; x += 2) {
            f32 fx = (f32)x;
            f32 wave_ph = wz * 0.44f - u * 2.0f + 0.22f * sin_turns(fx * (1.0f / 115.0f) + u);
            f32 dx_rip = (0.65f + 2.6f * u_y + 1.4f * sub) * sin_turns(wave_ph);
            f32 dy_rip = 0.90f * sin_turns(wz * 0.52f - u * 2.0f + fx * (1.0f / 180.0f));
            f32 shock_boost = 1.0f, ring_add = 0.0f, src_y, v = 0.0f;
            int q;

            if (any_shock) {
                f32 ex = fx - 120.0f;
                f32 ey = (fy - 178.0f) * (1.0f / 0.32f);
                f32 r_ell = sqrtfx(ex * ex + ey * ey);
                f32 inv_r = r_ell > 1.0f ? 1.0f / r_ell : 0.0f;
                for (k = 0; k < NSHOCK; k++) {
                    f32 dr, ad;
                    if (sh_a[k] <= 0.01f) continue;
                    dr = r_ell - sh_rx[k];
                    ad = absf(dr);
                    if (ad < 11.0f) {
                        f32 w_ring = smooth01(1.0f - ad * (1.0f / 11.0f)) * sh_a[k];
                        f32 push = sin_turns(dr * 0.10f) * 3.2f * w_ring;
                        dx_rip += ex * inv_r * push;
                        dy_rip += ey * inv_r * push * 0.45f;
                        shock_boost += 0.28f * w_ring;
                        ring_add += 0.14f * w_ring * (0.65f + 0.35f * u_y);
                        if (ad < 5.2f)
                            ring_add += 0.22f * sh_a[k] * (1.0f - ad * (1.0f / 5.2f));
                        if (ad < 1.8f)
                            ring_add += 0.58f * sh_a[k] * (1.0f - ad * (1.0f / 1.8f));
                    }
                    if (sh_rx[k] > 24.0f) {
                        f32 ad2 = absf(r_ell - sh_rx[k] * 0.70f);
                        if (ad2 < 1.8f)
                            ring_add += 0.26f * sh_a[k] * (1.0f - ad2 * (1.0f / 1.8f));
                    }
                }
            }

            src_y = hz_y - 1.0f - (dy * 0.97f + dy_rip);
            if (src_y >= 16.0f && src_y < (f32)(HZ_I - 1))
                v = v4_sample_fb_bilinear(g_fb, FB_W, HZ_I, fx + dx_rip, src_y);
            q = (int)(sat(v * ripple_band * refl_fade * shock_boost + ring_add * g_get_dim()) * 255.0f + 0.5f);
            g_fb[y * FB_W + x] = (uint8_t)iclamp(q, 0, 255);
            g_fb[y * FB_W + x + 1] = g_fb[y * FB_W + x];
        }
    }

    g_mode(G_ADD);
    g_beam(16.0f, hz_y, 224.0f, hz_y, 2.2f + 1.2f * scan_env, 2.2f + 1.2f * scan_env,
           0.30f + 0.18f * beat_p + 0.16f * scan_env,
           0.30f + 0.18f * beat_p + 0.16f * scan_env, 0.75f);
    g_mode(G_MAX);
    g_line(14.0f, hz_y, 226.0f, hz_y, 1.15f, sat(0.68f + 0.24f * beat_p + 0.20f * scan_env));
    g_line(7.0f, hz_y, 11.0f, hz_y, 1.0f, 0.38f + 0.22f * beat_p);
    g_line(229.0f, hz_y, 233.0f, hz_y, 1.0f, 0.38f + 0.22f * beat_p);

    v4_corner_brackets(14.0f, 8.0f, 1.15f, sat(0.22f + 0.14f * beat_p + 0.10f * vis_lev_s + 0.16f * scan_env));
    {
        f32 lfo2_p = absf(vis->lfo2) * 0.22f;
        for (t = -4; t <= 4; t++) {
            f32 tx = 120.0f + (f32)t * 24.0f;
            g_line(tx, 14.0f, tx, t == 0 ? 22.0f : 18.0f + 2.0f * lfo2_p,
                   1.0f, (t == 0 ? 0.40f : 0.16f) + lfo2_p);
        }
    }
    if (scan_env > 0.02f) {
        f32 Z_cur = clampf(lerpf(1.94f, 1.00f, scan_zm), 0.75f, 1.94f);
        f32 pn = ((1.0f / Z_cur) - (1.0f / 1.94f)) / (1.0f - (1.0f / 1.94f));
        f32 yb_hud = clampf(lerpf(52.0f, hz_y - 4.0f, pn), 52.0f, hz_y - 2.0f);
        for (s = 0; s < NS; s++) {
            f32 xl_t, xr_t, ys, p_t, near, ta, tw;
            v4_slice_geom(s, NS, hz_y, &xl_t, &xr_t, &ys, &p_t);
            near = smooth01(1.0f - sat(absf(ys - yb_hud) * (1.0f / 14.0f)));
            ta = (0.22f + 0.72f * near) * scan_env;
            tw = 2.5f + 3.0f * near;
            g_line(10.0f, ys, 10.0f + tw, ys, 1.0f, ta);
            g_line(230.0f - tw, ys, 230.0f, ys, 1.0f, ta);
        }
        g_mode(G_ADD);
        g_disc(9.0f, yb_hud, 1.8f, 0.85f * scan_env);
        g_disc(231.0f, yb_hud, 1.8f, 0.85f * scan_env);
        g_mode(G_MAX);
    }
    /* Sub-bar positioned at y = 224.0f to clear draw_seq_mark() at y = 227..239 */
    g_line(xl_last, 224.0f, xr_last, 224.0f, 1.05f, 0.20f + 0.22f * sub + 0.14f * beat_p);
}

const InstDef inst_shrub = {
    "BUSH",
    {255, 198, 76},
    {"MORPH", "WARP", "CUTOFF", "SUB"},
    {"WT MORPH", "WT SYNC", "REESE 666", "NEURO GRWL", "OXIDE MTL", "CELL CA", "SPEC ADD", "COMB RESO", "RAVE STACK"},
    {{28, 35, 68, 42}, 0, {2, 48, 72, 28}, {0, 103, 25, 1}, {16, 3, 24, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.28f,
    shrub_block, shrub_note, shrub_render, shrub_post, shrub_draw,
};
