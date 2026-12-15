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

/* ---- Aliasing-safe phase warps ---------------------------------------------------------- */

static APART f32 shrub_warp_phase(int algo, f32 p, f32 w, f32 dt, f32 mod_sig, f32 vel_fm, f32 *win_out)
{
    *win_out = 1.0f;
    if (w <= 0.0005f)
        return p;

    switch (algo) {
    case SH_MORPH: {                             /* BEND +/- */
        f32 b = w * 0.28f * sh_tsin(p) - w * 0.11f * sh_tsin(p * 2.0f);
        return fractf(p + b);
    }
    case SH_SYNC: {                              /* SYNC WIN */
        f32 r = 1.0f + w * 4.5f;
        *win_out = 0.5f - 0.5f * sh_tsin(p + 0.25f);
        return fractf(p * r);
    }
    case SH_REESE: {                             /* ASYM + */
        f32 d = 0.5f - 0.40f * w;
        f32 pw = p < d ? (0.5f * p / d) : (0.5f + 0.5f * (p - d) / (1.0f - d));
        return fractf(pw + 0.08f * w * sh_tsin(pw * 2.0f));
    }
    case SH_GROWL: {                             /* FM (SUB) + FLIP */
        f32 fm = nyq_guard(dt) * (w * 0.42f) * vel_fm * mod_sig;
        f32 pw = fractf(p + fm);
        if (w > 0.45f) {
            f32 flip = sat((w - 0.45f) * (1.0f / 0.55f));
            f32 pm = 1.0f - absf(2.0f * pw - 1.0f);
            pw = lerpf(pw, pm, 0.55f * flip);
        }
        return pw;
    }
    case SH_OXIDE: {                             /* FM (OSC B) + QUANT */
        f32 fm = nyq_guard(dt) * (w * 0.55f) * vel_fm * mod_sig;
        f32 pw = fractf(p + fm);
        if (w > 0.50f) {
            f32 qamt = sat((w - 0.50f) * 2.0f) * nyq_guard(dt * 1.4f);
            f32 steps = 32.0f - 24.0f * qamt;
            f32 pq = (f32)ifloor(clampf(pw * steps, 0.0f, 32.0f)) / steps;
            pw = lerpf(pw, pq, 0.65f * qamt);
        }
        return pw;
    }
    case SH_CELL: {                              /* MIRROR + QUANTIZE */
        f32 pm = 1.0f - absf(2.0f * fractf(p * (1.0f + 1.5f * w)) - 1.0f);
        f32 pw = lerpf(p, pm, sat(w * 1.35f));
        f32 steps = 32.0f - 26.0f * w;
        f32 pq = (f32)ifloor(clampf(pw * steps, 0.0f, 32.0f)) / steps;
        return lerpf(pw, pq, 0.70f * w * nyq_guard(dt * 1.5f));
    }
    case SH_COMB: {                              /* ASYM - */
        f32 d = 0.5f + 0.40f * w;
        return p < d ? (0.5f * p / d) : (0.5f + 0.5f * (p - d) / (1.0f - d));
    }
    default:
        return p;
    }
}

/* ---- SHRUB-Style Extra Params (OSC A/B, SUB/NOISE, FILTER, CHAOS 1/2, MATRIX) ----------- */
/* 0=A_WARP_MODE(0..5), 1=A_LVL(75), 2=B_POS(0), 3=B_WARP_MODE(0..5), 4=B_AMT(0), 5=B_LVL(0),
 * 6=SUB_SHAPE(0..3), 7=SUB_OCT(0..2:-2/-1/0), 8=NOISE(0), 9=FLT_RES(10), 10=FLT_DRV(0),
 * 11=FLT_MIX(100), 12=CH1_RATE(35), 13=CH1_BPM(0..1), 14=CH2_RATE(35), 15=CH2_BPM(0..1) */
static const uint8_t BUSH_P_DEF[16] = {
    0, 75, 0, 0, 0, 0, 0, 1, 0, 10, 0, 100, 35, 0, 35, 0
};
static const uint8_t BUSH_P_MAX[16] = {
    5, 100, 100, 5, 100, 100, 3, 2, 100, 100, 100, 100, 100, 1, 100, 1
};
static uint8_t bush_p[16] = {0, 75, 0, 0, 0, 0, 0, 1, 0, 10, 0, 100, 35, 0, 35, 0};
/* 4 Mod Matrix slots: {src(0..5: LFO1/LFO2/ENV2/CH1/CH2/VEL), dst(0..7: A_POS/A_WARP/B_POS/B_LVL/CUT/RES/DRV/SUB), amt(0..100, 50=0)} */
static uint8_t bush_mat[4][3] = {
    {3, 0, 50}, {4, 4, 50}, {0, 1, 50}, {2, 4, 50}
};
static f32 ch1_x = 0.1f, ch1_y = 0.0f, ch1_z = 0.0f; /* Lorenz attractor */
static f32 ch2_x = 0.2f, ch2_y = 0.1f, ch2_z = 0.0f; /* Rossler attractor */

static struct {
    f32 a_lvl, b_pos, b_amt, b_lvl;
    f32 noise_lvl, flt_res, flt_drv, flt_mix;
    int sub_shape, sub_oct;
    f32 ch1, ch2;
    f32 mod_pos, mod_warp, mod_cut, mod_blvl;
} SB;

SMALL int bush_p_get(int idx)
{
    return (uint32_t)idx < 16u ? (int)bush_p[idx] : 0;
}
SMALL void bush_p_set(int idx, int val)
{
    if ((uint32_t)idx < 16u)
        bush_p[idx] = (uint8_t)iclamp(val, 0, (int)BUSH_P_MAX[idx]);
}
SMALL void bush_mat_get(int slot, uint8_t out[3])
{
    int s = iclamp(slot, 0, 3);
    out[0] = bush_mat[s][0]; out[1] = bush_mat[s][1]; out[2] = bush_mat[s][2];
}
SMALL void bush_mat_set(int slot, int field, int val)
{
    int s = iclamp(slot, 0, 3);
    if (field == 0) bush_mat[s][0] = (uint8_t)iclamp(val, 0, 5);
    else if (field == 1) bush_mat[s][1] = (uint8_t)iclamp(val, 0, 7);
    else if (field == 2) bush_mat[s][2] = (uint8_t)iclamp(val, 0, 100);
}
SMALL int bush_osc_b_active(void)
{
    return bush_p[5] > 0;
}
SMALL void bush_chaos_state(f32 out[4])
{
    out[0] = clampf(ch1_x * 0.045f, -1.0f, 1.0f);
    out[1] = clampf((ch1_z - 25.0f) * 0.045f, -1.0f, 1.0f);
    out[2] = clampf(ch2_x * 0.085f, -1.0f, 1.0f);
    out[3] = clampf(ch2_y * 0.085f, -1.0f, 1.0f);
}
SMALL void bush_state_pack(uint8_t *dst)
{
    int i;
    dst[0] = 0xB5u;
    dst[1] = 1u;
    for (i = 0; i < 16; i++) dst[2 + i] = bush_p[i];
    for (i = 0; i < 4; i++) {
        dst[18 + i * 3 + 0] = bush_mat[i][0];
        dst[18 + i * 3 + 1] = bush_mat[i][1];
        dst[18 + i * 3 + 2] = bush_mat[i][2];
    }
}
SMALL void bush_state_unpack(const uint8_t *src)
{
    int i;
    if (src[0] != 0xB5u) {
        for (i = 0; i < 16; i++) bush_p[i] = BUSH_P_DEF[i];
        bush_mat[0][0] = 3; bush_mat[0][1] = 0; bush_mat[0][2] = 50;
        bush_mat[1][0] = 4; bush_mat[1][1] = 4; bush_mat[1][2] = 50;
        bush_mat[2][0] = 0; bush_mat[2][1] = 1; bush_mat[2][2] = 50;
        bush_mat[3][0] = 2; bush_mat[3][1] = 4; bush_mat[3][2] = 50;
        return;
    }
    for (i = 0; i < 16; i++)
        bush_p[i] = (uint8_t)iclamp((int)src[2 + i], 0, (int)BUSH_P_MAX[i]);
    for (i = 0; i < 4; i++) {
        bush_mat[i][0] = (uint8_t)iclamp((int)src[18 + i * 3 + 0], 0, 5);
        bush_mat[i][1] = (uint8_t)iclamp((int)src[18 + i * 3 + 1], 0, 7);
        bush_mat[i][2] = (uint8_t)iclamp((int)src[18 + i * 3 + 2], 0, 100);
    }
}

/* ---- Sound Engine ----------------------------------------------------------------------- */

static void shrub_block(const Blk *b)
{
    /* Control-rate Lorenz (CHAOS 1) & Rossler (CHAOS 2) attractors + 4-slot Matrix on Core 0.
     * SB is strictly read-only during shrub_render() -> 100% dual-core bit-exact. */
    f32 dt1 = (0.002f + 0.018f * ((f32)bush_p[12] * 0.01f)) * (bush_p[13] ? (b->bpm * (1.0f / 120.0f)) : 1.0f);
    f32 dt2 = (0.004f + 0.032f * ((f32)bush_p[14] * 0.01f)) * (bush_p[15] ? (b->bpm * (1.0f / 120.0f)) : 1.0f);
    f32 dx1 = 10.0f * (ch1_y - ch1_x);
    f32 dy1 = ch1_x * (28.0f - ch1_z) - ch1_y;
    f32 dz1 = ch1_x * ch1_y - (8.0f / 3.0f) * ch1_z;
    f32 dx2 = -ch2_y - ch2_z;
    f32 dy2 = ch2_x + 0.2f * ch2_y;
    f32 dz2 = 0.2f + ch2_z * (ch2_x - 5.7f);
    int s;
    ch1_x = clampf(ch1_x + dx1 * dt1, -24.0f, 24.0f);
    ch1_y = clampf(ch1_y + dy1 * dt1, -30.0f, 30.0f);
    ch1_z = clampf(ch1_z + dz1 * dt1, 0.0f, 52.0f);
    ch2_x = clampf(ch2_x + dx2 * dt2, -14.0f, 14.0f);
    ch2_y = clampf(ch2_y + dy2 * dt2, -14.0f, 14.0f);
    ch2_z = clampf(ch2_z + dz2 * dt2, -2.0f, 24.0f);

    SB.a_lvl     = (f32)bush_p[1] * (1.0f / 75.0f);
    SB.b_pos     = (f32)bush_p[2] * 0.01f;
    SB.b_amt     = (f32)bush_p[4] * 0.01f;
    SB.b_lvl     = (f32)bush_p[5] * 0.01f;
    SB.sub_shape = (int)bush_p[6];
    SB.sub_oct   = (int)bush_p[7];
    SB.noise_lvl = (f32)bush_p[8] * 0.01f;
    SB.flt_res   = (f32)bush_p[9] * 0.01f;
    SB.flt_drv   = (f32)bush_p[10] * 0.01f;
    SB.flt_mix   = (f32)bush_p[11] * 0.01f;
    SB.ch1       = clampf(ch1_x * 0.045f, -1.0f, 1.0f);
    SB.ch2       = clampf(ch2_x * 0.085f, -1.0f, 1.0f);
    SB.mod_pos = SB.mod_warp = SB.mod_cut = SB.mod_blvl = 0.0f;
    for (s = 0; s < 4; s++) {
        f32 amt = ((f32)bush_mat[s][2] - 50.0f) * 0.02f;
        f32 sv;
        if (absf(amt) < 0.01f) continue;
        sv = bush_mat[s][0] == 3 ? SB.ch1 : bush_mat[s][0] == 4 ? SB.ch2 : 0.0f;
        if (bush_mat[s][1] == 0) SB.mod_pos  += sv * amt * 0.45f;
        if (bush_mat[s][1] == 1) SB.mod_warp += sv * amt * 0.45f;
        if (bush_mat[s][1] == 3) SB.mod_blvl += sv * amt * 0.45f;
        if (bush_mat[s][1] == 4) SB.mod_cut  += sv * amt * 0.45f;
    }
}

static void shrub_note(Voice *v, const Blk *b)
{
    int i;
    if (!v->u[0])
        v->u[0] = 0x5482B101u + (uint32_t)v->idx * 7919u + (uint32_t)v->note * 131u;
    if (v->env < 0.001f) {
        static const f32 GPHI[4] = {0.00f, 0.27f, 0.59f, 0.83f};
        for (i = 0; i < 4; i++)
            v->ph[i] = fractf(GPHI[i] + v->r1 * 0.23f);
        v->ph[4] = fractf(v->r2 * 0.37f);
        v->ph[5] = 0.0f;
        for (i = 0; i < 7; i++)
            v->s[i] = 0.0f;
        v->s[11] = 0.0f;
        v->s[13] = 0.0f;
        v->u[1] = 0u;
    }
    /* Sub-block interpolation start points + transient envelope */
    v->s[7] = sat(b->k[0]);
    v->s[8] = sat(b->k[1]);
    v->s[9] = sat(b->k[2]);
    v->s[10] = sat(b->k[3]);
    v->s[12] = 1.0f;
}

/* 4-pole ZDF Ladder / Acid Diode step in v->s[0..3] */
static APART f32 zdf_ladder_tick(f32 s[4], f32 sig, f32 G, f32 k_res, int acid)
{
    f32 Gc = 1.0f - G;
    f32 G2 = G * G, G3 = G2 * G, G4 = G2 * G2;
    f32 S = Gc * (G3 * s[0] + G2 * s[1] + G * s[2] + s[3]);
    /* Bass & passband gain compensation (offsets 1/(1+k_res) drop cleanly) */
    f32 comp = sig * (1.0f + 0.85f * k_res);
    f32 fb = acid ? softclip(S * 1.18f + 0.10f * S * S) : S;
    f32 u = (comp - k_res * fb) / (1.0f + k_res * G4);
    f32 y0, y1, y2, y3;
    u = softclip(u * 0.65f) * (1.0f / 0.65f);
    y0 = G * u + Gc * s[0];  s[0] = 2.0f * y0 - s[0];
    y1 = G * y0 + Gc * s[1]; s[1] = 2.0f * y1 - s[1];
    y2 = G * y1 + Gc * s[2]; s[2] = 2.0f * y2 - s[2];
    y3 = G * y2 + Gc * s[3]; s[3] = 2.0f * y3 - s[3];
    return y3;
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
    static const f32 UNI_OFF[4] = {-1.0f, 1.0f, -0.45f, 0.45f};
    static const int8_t NUNI[NALGO] = {2, 2, 3, 1, 1, 1, 2, 1, 4};

    int algo = (uint32_t)b->algo < NALGO ? b->algo : 0;
    f32 m0 = v->s[7], w0 = v->s[8], c0 = v->s[9], s0 = v->s[10];
    f32 m1 = sat(b->k[0]), w1 = sat(b->k[1]), c1 = sat(b->k[2]), s1 = sat(b->k[3]);
    f32 inv_n = 1.0f / (f32)n;
    f32 dm = (m1 - m0) * inv_n, dw = (w1 - w0) * inv_n;
    f32 dc_k = (c1 - c0) * inv_n, ds = (s1 - s0) * inv_n;
    int morph_sweep = absf(m1 - m0) > 0.002f || (algo == SH_SPEC && absf(w1 - w0) > 0.002f);

    f32 pitch = v->pitch + b->bend;
    f32 dt0 = clampf(mtof(pitch) * b->isr, 0.0001f, 0.45f);
    f32 vel_fm = VEL_FM(v);
    f32 vel_n = (f32)v->vel * (1.0f / 127.0f);
    f32 atk_e = v->s[12];
    f32 dc_st = v->s[11];
    f32 noise_st = v->s[6];
    f32 sh_val = v->s[13];
    uint32_t rng = v->u[0] ? v->u[0] : (0x5482B101u + (uint32_t)v->idx * 7919u);
    uint32_t ncnt = v->u[1];

    int n_osc = NUNI[algo];
    f32 p[4], d[4], p_sub, d_sub, p_mod, d_mod;
    f32 det_st, fc0, fc1, dfc, lad_G0 = 0.0f, lad_dG = 0.0f;
    Svf f1, f2, f3;
    int16_t wf_a[128], wf_b[128];
    int filt_sweep = absf(c1 - c0) > 0.002f || (algo == SH_OXIDE && absf(w1 - w0) > 0.002f);
    f32 cell_m0 = m0, cell_m1 = m1;
    uint32_t cell_sh_per = 4096u;
    int i, k;

    /* SH_CELL: deterministic pitch+warp rate-coupled S&H stepped morph on v->u[1] / v->s[13] */
    if (algo == SH_CELL && w1 > 0.65f) {
        f32 sh_wt = sat((w1 - 0.65f) * (1.0f / 0.35f));
        f32 sh_hz = clampf(4.0f + 56.0f * sh_wt * (0.5f + 0.5f * sat((pitch - 36.0f) * (1.0f / 48.0f))), 4.0f, 60.0f);
        cell_sh_per = (uint32_t)iclamp((int)(b->sr / sh_hz), 512, 12000);
        if (ncnt >= cell_sh_per) {
            ncnt -= cell_sh_per;
            sh_val = rng_s(&rng);
        }
        cell_m0 = sat(m0 + sh_val * sh_wt * 0.48f);
        cell_m1 = sat(m1 + sh_val * sh_wt * 0.48f);
    }

    /* Shared unison stack wavetable frame(s) */
    if (algo != SH_RAVE && (algo != SH_CELL || dt0 * 16.0f > 0.30f)) {
        f32 fm0 = algo == SH_CELL ? cell_m0 : m0;
        f32 fm1 = algo == SH_CELL ? cell_m1 : m1;
        if (morph_sweep) {
            shrub_build_frame(algo, fm0, w0, dt0, wf_a);
            shrub_build_frame(algo, fm1, w1, dt0, wf_b);
        } else {
            shrub_build_frame(algo, fm1, w1, dt0, wf_a);
        }
    }

    /* Unison / sub / FM modulator increments */
    if (algo == SH_RAVE)
        det_st = 0.05f + 0.34f * m1;
    else if (algo == SH_REESE)
        det_st = 0.07f + 0.19f * s1;
    else if (algo == SH_SYNC)
        det_st = 0.03f + 0.09f * s1;
    else
        det_st = 0.04f + 0.14f * s1;

    for (k = 0; k < n_osc; k++) {
        f32 off = n_osc == 1 ? 0.0f : UNI_OFF[k] * det_st;
        d[k] = clampf(mtof(pitch + off) * b->isr, 0.0001f, 0.45f);
        p[k] = v->ph[k];
    }
    p_sub = v->ph[4];
    d_sub = dt0 * 0.25f;                         /* -2 oct clock; fractf(p_sub * 2.0f) gives continuous -1 oct */
    p_mod = v->ph[5];
    d_mod = clampf(dt0 * (algo == SH_OXIDE ? (1.0f + (f32)(int)(m1 * 5.0f)) : 1.0f), 0.0001f, 0.45f);

    /* Filter endpoints computed once per block */
    fc0 = clampf(75.0f * sh_exp2fx(c0 * 7.75f + (pitch - 60.0f) * (1.0f / 30.0f) + (vel_n - 0.5f) * 0.65f),
                 55.0f, 16500.0f);
    fc1 = clampf(75.0f * sh_exp2fx(c1 * 7.75f + (pitch - 60.0f) * (1.0f / 30.0f) + (vel_n - 0.5f) * 0.65f),
                 55.0f, 16500.0f);
    dfc = (fc1 - fc0) * inv_n;

    if (algo == SH_SYNC || algo == SH_RAVE || algo == SH_REESE) {
        f32 x0 = clampf(fc0 * b->isr, 0.0002f, 0.38f);
        f32 x1 = clampf(fc1 * b->isr, 0.0002f, 0.38f);
        f32 g0 = tanfx(H1_PI * x0), g1 = tanfx(H1_PI * x1);
        lad_G0 = g0 / (1.0f + g0);
        lad_dG = (g1 / (1.0f + g1) - lad_G0) * inv_n;
    } else if (algo == SH_MORPH) {
        f32 q = svf_q_tuck(fc0, 0.72f + 0.88f * sat(1.0f - absf(c1 - 0.55f) * 1.4f));
        sh_svf_set(&f1, fc0, q, b->isr);
        sh_svf_set(&f2, fc0, maxf(0.707f, q * 0.92f), b->isr);
    } else if (algo == SH_OXIDE) {
        oxide_svf_update(&f1, &f2, c0, w0, pitch, vel_n, b->isr);
    } else if (algo == SH_SPEC) {
        sh_svf_set(&f1, fc0, 0.78f + 0.45f * w1, b->isr);
    } else if (algo == SH_CELL) {
        sh_svf_set(&f1, fc0, svf_q_tuck(fc0, 1.50f + 1.60f * w1), b->isr);
    } else if (algo == SH_COMB) {
        f32 damp = clampf(1600.0f + 13500.0f * (1.0f - 0.45f * w1), 600.0f, 16000.0f);
        sh_svf_set(&f1, damp, 0.65f, b->isr);
    } else if (algo == SH_GROWL) {
        f32 vp = sat(c0) * 4.0f;
        int vi = iclamp((int)vp, 0, 3);
        f32 vf = vp - (f32)vi;
        f32 sc = 0.75f + 0.55f * c0;
        sh_svf_set(&f1, lerpf(FORM_F[vi][0], FORM_F[vi + 1][0], vf) * sc, 4.2f, b->isr);
        sh_svf_set(&f2, lerpf(FORM_F[vi][1], FORM_F[vi + 1][1], vf) * sc, 5.5f, b->isr);
        sh_svf_set(&f3, lerpf(FORM_F[vi][2], FORM_F[vi + 1][2], vf) * sc, 6.5f, b->isr);
    }

    /* CA row state if SH_CELL */
    uint16_t ca_r0 = 0, ca_r1 = 0;
    f32 ca_blend = 0.0f, ca_blep_w = 0.0f;
    if (algo == SH_CELL) {
        ca_r0 = ca_pick_row(cell_m1, w1, &ca_blend, &ca_r1);
        ca_blep_w = 1.0f - sat((dt0 * 16.0f - 0.30f) * (1.0f / 0.15f));
    }

    for (i = 0; i < n; i++) {
        f32 u_blk = (f32)i * inv_n;
        f32 mk = m0 + dm * (f32)i;
        f32 wk = w0 + dw * (f32)i;
        f32 ck = c0 + dc_k * (f32)i;
        f32 sk = s0 + ds * (f32)i;
        f32 fc = fc0 + dfc * (f32)i;
        f32 sig = 0.0f, mod_sig = 0.0f, sub_sig = 0.0f, post_sub = 0.0f;
        f32 pitch_mul = 1.0f;

        if (algo == SH_GROWL && wk > 0.25f && atk_e > 0.01f) {
            f32 ae3 = atk_e * atk_e * atk_e;
            pitch_mul = sh_exp2fx(ae3 * (5.0f + 7.0f * vel_n) * (1.0f / 12.0f));
        } else if (algo == SH_SYNC && wk > 0.50f && atk_e > 0.01f) {
            f32 ae2 = atk_e * atk_e;
            pitch_mul = sh_exp2fx(ae2 * (3.0f + 3.0f * vel_n) * (1.0f / 12.0f));
        }

        if (algo == SH_OXIDE)
            mod_sig = tsin(p_mod) * (0.35f + 0.85f * atk_e);
        else if (algo == SH_GROWL)
            mod_sig = tsin(p_sub);

        /* Primary Oscillator / Unison */
        if (algo == SH_RAVE) {
            f32 duty = lerpf(0.50f, 0.22f, sat((mk - 0.45f) * 1.8f));
            f32 p_mix = sat((mk - 0.35f) * 1.6f);
            f32 r_sync = 1.0f + wk * 2.5f;
            f32 sheen_g = wk * nyq_guard(dt0 * 1.8f) * 0.32f;
            for (k = 0; k < 4; k++) {
                f32 sw = saw_bl(p[k], d[k]);
                f32 pw = pulse_bl(p[k], d[k], duty);
                sig += lerpf(sw, pw, p_mix) * 0.62f;
            }
            if (sheen_g > 0.002f) {
                f32 win = 0.5f - 0.5f * tsin(p[0] + 0.25f);
                f32 sh_p = fractf(p[0] * r_sync);
                sig += saw_bl(sh_p, minf(d[0] * r_sync, 0.45f)) * win * sheen_g;
            }
        } else if (algo == SH_CELL) {
            f32 win, pw = shrub_warp_phase(algo, p[0], wk, d[0], 0.0f, vel_fm, &win);
            f32 c_bl = 0.0f;
            if (ca_blep_w > 0.001f) {
                f32 c0_v = ca_blep_row(ca_r0, pw, d[0]);
                f32 c1_v = ca_blep_row(ca_r1, pw, d[0]);
                c_bl = lerpf(c0_v, c1_v, ca_blend);
            }
            if (ca_blep_w < 0.999f) {
                f32 wt = wt_read_128(wf_a, pw);
                if (morph_sweep)
                    wt = lerpf(wt, wt_read_128(wf_b, pw), u_blk);
                sig = lerpf(wt, c_bl, ca_blep_w);
            } else {
                sig = c_bl;
            }
        } else {
            f32 osc_g = n_osc == 1 ? 1.15f : (n_osc == 2 ? 0.72f : 0.56f);
            for (k = 0; k < n_osc; k++) {
                f32 win, pw = shrub_warp_phase(algo, p[k], wk, d[k], mod_sig, vel_fm, &win);
                f32 val = wt_read_128(wf_a, pw);
                if (morph_sweep)
                    val = lerpf(val, wt_read_128(wf_b, pw), u_blk);
                sig += val * win * osc_g;
            }
        }

        /* SH_SPEC: PPG Glass Pluck odd-harmonic bell sparkle on attack */
        if (algo == SH_SPEC && atk_e > 0.005f) {
            f32 sw_spot = sat(1.0f - absf(mk - 0.30f) * 2.2f) * sat(1.0f - absf(wk - 0.32f) * 2.2f);
            f32 bell_a = atk_e * atk_e * vel_n * (0.08f + 0.18f * sw_spot);
            sig += bell_a * (0.50f * nyq_guard(d[0] * 5.0f) * tsin(p[0] * 5.0f)
                           + 0.32f * nyq_guard(d[0] * 7.0f) * tsin(p[0] * 7.0f)
                           + 0.18f * nyq_guard(d[0] * 9.0f) * tsin(p[0] * 9.0f));
        }

        /* Gated OSC B (reuses SHRUB_WT_64 ROM tables; 0% CPU when LEVEL == 0) + LFSR Noise */
        if (SB.b_lvl > 0.005f) {
            f32 bp = fractf(p[0] + 0.15f * SB.b_amt * tsin(p[0] * 2.0f));
            int bf = iclamp((int)(SB.b_pos * 6.999f), 0, 6);
            int bi = (int)(bp * 64.0f) & 63;
            f32 b_s = (f32)SHRUB_WT_64[0][bf][bi] * (1.0f / 32768.0f);
            sig = sig * SB.a_lvl + b_s * sat(SB.b_lvl + SB.mod_blvl) * 0.72f;
        }
        if (SB.noise_lvl > 0.005f)
            sig += rng_s(&rng) * SB.noise_lvl * 0.34f;
        if (SB.flt_drv > 0.005f)
            sig = tape_drive(sig, 1.0f + 2.8f * SB.flt_drv, 0.12f * SB.flt_drv) * (1.0f / (1.0f + 0.40f * SB.flt_drv));

        /* 70-100% Warp saturation/fold (DC-compensated asymmetric Padé tape warmth on MORPH/RAVE) */
        if (wk > 0.70f) {
            f32 fold = sat((wk - 0.70f) * (1.0f / 0.30f));
            f32 drv = (algo == SH_MORPH || algo == SH_RAVE)
                    ? tape_drive(sig, 1.0f + 1.6f * fold, 0.14f * fold) * 1.12f
                    : softclip(sig * (1.0f + 1.6f * fold)) * 1.12f;
            sig = lerpf(sig, drv, fold);
        }

        /* Sub & Noise exciter (K4: 0..50% sub/body, 50..100% extra grit/noise; clean post-filter sub on GROWL/OXIDE/CELL/COMB) */
        if (sk > 0.005f) {
            f32 p_s1 = fractf(p_sub * 2.0f);
            f32 sub_amt = sat(sk * 2.0f) * 0.45f;
            f32 hi_k4 = sat((sk - 0.50f) * 2.0f);
            f32 sub2_ok = sat((dt0 - 0.0020f) * 500.0f);
            f32 clean_sub = lerpf(tsin(p_s1), 0.70f * tsin(p_s1) + 0.30f * tsin(p_sub), hi_k4 * sub2_ok);

            if (algo == SH_GROWL || algo == SH_OXIDE || algo == SH_CELL || algo == SH_COMB) {
                post_sub = clean_sub * sub_amt;
            } else if (algo == SH_REESE) {
                f32 s1_w = saw_bl(p_s1, d_sub * 2.0f) * 0.55f + tsin(p_s1) * 0.45f;
                f32 s2_w = saw_bl(p_sub, d_sub) * 0.45f + tsin(p_sub) * 0.55f;
                sub_sig = lerpf(s1_w, 0.60f * s1_w + 0.45f * s2_w, hi_k4 * sub2_ok);
                sig += sub_sig * (sub_amt * 0.50f);
                post_sub = clean_sub * (sub_amt * 0.50f);
            } else if (algo == SH_RAVE) {
                sub_sig = saw_bl(p_s1, d_sub * 2.0f) * 0.55f + tsin(p_s1) * 0.45f;
                sig += sub_sig * sub_amt;
            } else if (algo == SH_SYNC) {
                sub_sig = 1.0f - 4.0f * absf(fractf(p_s1 + 0.25f) - 0.5f);
                sig += sub_sig * sub_amt;
            } else {
                sig += clean_sub * sub_amt;
            }

            if (algo == SH_SPEC && hi_k4 > 0.005f) {
                f32 shim_p = fractf(p[0] * 2.0f);
                sig += tsin(shim_p) * hi_k4 * 0.22f * nyq_guard(dt0 * 2.0f);
            }
        }

        /* Transient/LFSR noise for OXIDE, COMB, CELL (CELL decimated noise moved to noise_st -> frees sh_val for S&H morph) */
        if (algo == SH_OXIDE || algo == SH_COMB || algo == SH_CELL) {
            f32 nz = rng_s(&rng);
            if (algo == SH_CELL) {
                int dec = 3 + (int)(wk * 12.0f);
                if ((i % dec) == 0)
                    noise_st = nz;
                sig += noise_st * sat((sk - 0.35f) * 1.54f) * 0.24f;
                if (w1 > 0.65f) {
                    ncnt++;
                    if (ncnt >= cell_sh_per) {
                        ncnt = 0u;
                        sh_val = rng_s(&rng);
                    }
                }
            } else {
                f32 burst = atk_e * atk_e;
                f32 n_amt = (algo == SH_COMB) ? (0.14f + 0.34f * sk) * burst : (0.16f * burst * (0.4f + 0.6f * sk));
                noise_st += (nz - noise_st) * 0.42f;
                sig += noise_st * n_amt;
            }
        }

        /* Per-voice ZDF filter */
        if (algo == SH_SYNC || algo == SH_RAVE || algo == SH_REESE) {
            f32 G = lad_G0 + lad_dG * (f32)i;
            f32 kres = (algo == SH_REESE) ? (0.65f + 1.75f * wk)
                     : (algo == SH_SYNC)  ? (0.45f + 1.45f * sat(1.0f - absf(ck - 0.5f) * 1.5f))
                                          : (0.25f + 0.70f * wk);
            sig = zdf_ladder_tick(v->s, sig, G, kres, algo == SH_REESE);
        } else if (algo == SH_MORPH) {
            f32 lo1, lo2;
            if (filt_sweep && (i & 3) == 0) {
                f32 q = svf_q_tuck(fc, 0.72f + 0.88f * sat(1.0f - absf(ck - 0.55f) * 1.4f));
                sh_svf_set(&f1, fc, q, b->isr);
                sh_svf_set(&f2, fc, maxf(0.707f, q * 0.92f), b->isr);
            }
            lo1 = sh_svf_tick(&f1, &v->s[0], sig, 0);
            lo1 = softclip(lo1 * 1.10f) * (1.0f / 1.10f);
            lo2 = sh_svf_tick(&f2, &v->s[2], lo1, 0);
            sig = lo2;
        } else if (algo == SH_OXIDE) {
            f32 lp, hp_bp, hp_lp, hp, t_hp;
            if (filt_sweep && (i & 3) == 0)
                oxide_svf_update(&f1, &f2, ck, wk, pitch, vel_n, b->isr);
            lp = sh_svf_tick(&f1, &v->s[0], sig, 0);
            hp_lp = sh_svf_tick(&f2, &v->s[2], lp, &hp_bp);
            hp = lp - hp_lp - f2.k * hp_bp;
            t_hp = sat((ck - 0.50f) * 2.0f);
            sig = lerpf(lp, hp, smooth01(t_hp * 5.0f));
            if (t_hp > 0.002f)
                sig = tape_drive(sig, 1.0f + 2.4f * t_hp, 0.16f * t_hp) * (1.0f / (1.0f + 0.35f * t_hp));
        } else if (algo == SH_GROWL) {
            f32 lp1, bp1, bp2, bp3;
            if (filt_sweep && (i & 3) == 0) {
                f32 vp = sat(ck) * 4.0f;
                int vi = iclamp((int)vp, 0, 3);
                f32 vf = vp - (f32)vi;
                f32 sc = 0.75f + 0.55f * ck;
                sh_svf_set(&f1, lerpf(FORM_F[vi][0], FORM_F[vi + 1][0], vf) * sc, 4.2f, b->isr);
                sh_svf_set(&f2, lerpf(FORM_F[vi][1], FORM_F[vi + 1][1], vf) * sc, 5.5f, b->isr);
                sh_svf_set(&f3, lerpf(FORM_F[vi][2], FORM_F[vi + 1][2], vf) * sc, 6.5f, b->isr);
            }
            lp1 = sh_svf_tick(&f1, &v->s[0], sig, &bp1);
            (void)sh_svf_tick(&f2, &v->s[2], sig, &bp2);
            (void)sh_svf_tick(&f3, &v->s[4], sig, &bp3);
            sig = softclip((bp1 * 1.05f + bp2 * 0.85f + bp3 * 0.45f + lp1 * 0.15f) * (1.0f + 0.5f * wk));
        } else if (algo == SH_CELL) {
            f32 lp, bp, hp;
            if (filt_sweep && (i & 3) == 0)
                sh_svf_set(&f1, fc, svf_q_tuck(fc, 1.50f + 1.60f * wk), b->isr);
            lp = sh_svf_tick(&f1, &v->s[0], sig, &bp);
            hp = sig - lp - f1.k * bp;
            sig = ck < 0.5f ? lerpf(lp, bp, ck * 2.0f) : lerpf(bp, hp, (ck - 0.5f) * 2.0f);
            sig += lp * 0.22f;
        } else {
            if (algo != SH_COMB && filt_sweep && (i & 3) == 0)
                sh_svf_set(&f1, fc, 0.78f + 0.45f * wk, b->isr);
            sig = sh_svf_tick(&f1, &v->s[0], sig, 0);
        }

        /* Mix clean post-filter sub before DC blocker */
        sig += post_sub;

        /* DC blocker & output */
        dc_st += (sig - dc_st) * 0.0012f;
        out[i] = softclip((sig - dc_st) * 1.35f);

        /* Advance phases (with phase-locked pitch transient on GROWL/SYNC) */
        for (k = 0; k < n_osc; k++) {
            p[k] += minf(d[k] * pitch_mul, 0.45f);
            if (p[k] >= 1.0f) p[k] -= 1.0f;
        }
        p_sub += minf(d_sub * pitch_mul, 0.225f);
        if (p_sub >= 1.0f) p_sub -= 1.0f;
        p_mod += d_mod;
        if (p_mod >= 1.0f) p_mod -= 1.0f;
        atk_e *= 0.9990f;
    }

    for (k = 0; k < n_osc; k++)
        v->ph[k] = p[k];
    v->ph[4] = p_sub;
    v->ph[5] = p_mod;
    for (k = 0; k < 6; k++)
        if (absf(v->s[k]) < 1.0e-12f) v->s[k] = 0.0f;
    if (absf(noise_st) < 1.0e-12f) noise_st = 0.0f;
    if (absf(dc_st) < 1.0e-12f) dc_st = 0.0f;
    if (absf(sh_val) < 1.0e-12f) sh_val = 0.0f;
    if (atk_e < 1.0e-6f) atk_e = 0.0f;
    v->s[6] = noise_st;
    v->s[7] = m1;
    v->s[8] = w1;
    v->s[9] = c1;
    v->s[10] = s1;
    v->s[11] = dc_st;
    v->s[12] = atk_e;
    v->s[13] = sh_val;
    v->u[0] = rng;
    v->u[1] = ncnt;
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

    if (algo != post_algo) {
        shrub_post_clear();
        post_algo = algo;
        post_idle = 0u;
        post_dl_p = (algo == SH_COMB) ? 350.0f : (algo == SH_CELL ? 120.0f : 320.0f);
        post_dr_p = post_dl_p * 1.012f;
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

    /* Tuned stereo COMB +/- resonator on Algo 7 (K3 drives pitch, polarity & resonance) */
    if (algo == SH_COMB) {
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

SMALL f32 bush_wt_eval(int algo, f32 u, f32 pos01, f32 warp01)
{
    return v4_wt_sample(algo, u, u, sat(pos01), sat(warp01), 0.72f, 0.0f);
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

        for (x = 0; x < FB_W; x++) {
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
