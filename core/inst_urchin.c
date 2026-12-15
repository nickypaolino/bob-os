/* h1 - URCHIN: Elektron Digitone II / Digitakt II-inspired 4-Op FM Engine (FM TONE-first).
 * Four-operator FM & drum machines with Nyquist-guarded feedback scream, bipolar Base-Width
 * SVF filter, zero-DC asymmetric overdrive/bit-crush, and stereo Comb-/+ / mono-sub chorus post.
 *
 *   K1 RATIO   morphs operator ratios A / B1 / B2, carrier harmonics & swarm detune
 *   K2 DEPTH   0-70% exponential 4-Op FM index (VEL_FM), 70-100% feedback & cross-mod scream
 *   K3 BASE-W  bipolar Base-Width filter (<45% LPF, 45-55% neutral, >55% HPF; COMB: delay/pol)
 *   K4 DRIVE   0-65% zero-DC asymmetric overdrive + drum snap, 65-100% hot sat + SRR/bitcrush
 */
#include "internal.h"
#include "seq.h"
#include "dsp.h"
#include "seq.h"

/* ---- sound ------------------------------------------------------------------------------ */
typedef struct UAlgo {
    f32 crat;                    /* carrier ratio */
    f32 rat[6];                  /* RATIO walks slot A through these (silent-slot crossfade) */
    f32 b1[6];                   /* RATIO morphs Op3 (B1) through these */
    f32 b2[6];                   /* RATIO morphs Op4 (B2) through these */
    f32 idx;                     /* peak modulation index at 70% DEPTH, in turns */
    f32 mrate;                   /* FM index envelope decay rate */
    f32 mfloor;                  /* FM index sustain floor */
    f32 adec;                    /* internal voice decay rate (0 = sustains) */
    uint8_t mode;                /* 0..8 matching inst_urchin.algo */
} UAlgo;

static const UAlgo UA[NALGO] = {
    /* 0 FM TONE   */ {1.00f, {0.5f, 1.0f, 2.0f, 3.0f, 5.0f, 7.0f},
                              {1.0f, 1.0f, 2.0f, 3.0f, 4.0f, 6.0f},
                              {1.0f, 2.0f, 3.0f, 4.0f, 7.0f, 11.0f}, 0.58f, 2.2f, 0.22f, 0.0f, 0},
    /* 1 FM BASS   */ {0.50f, {1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f},
                              {1.5f, 1.5f, 2.0f, 3.0f, 4.5f, 6.0f},
                              {2.0f, 3.0f, 4.0f, 5.0f, 7.0f, 9.0f}, 0.75f, 14.0f, 0.06f, 2.4f, 1},
    /* 2 DUB CHORD */ {1.00f, {1.189f, 1.189f, 1.335f, 1.189f, 1.498f, 1.498f},
                              {1.782f, 1.782f, 1.498f, 2.245f, 2.000f, 2.000f},
                              {2.0f, 2.0f, 3.0f, 4.0f, 4.0f, 6.0f}, 0.54f, 4.5f, 0.14f, 1.1f, 2},
    /* 3 ACID FM   */ {1.00f, {1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f},
                              {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 7.0f},
                              {2.0f, 3.0f, 4.0f, 5.0f, 7.0f, 9.0f}, 0.72f, 9.5f, 0.12f, 1.8f, 3},
    /* 4 FM BRASS  */ {1.00f, {1.0f, 1.0f, 2.0f, 2.0f, 3.0f, 4.0f},
                              {1.0f, 2.0f, 2.0f, 3.0f, 4.0f, 5.0f},
                              {2.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f}, 0.62f, 1.6f, 0.32f, 0.0f, 4},
    /* 5 FM BELL   */ {1.00f, {1.5f, 3.0f, 4.0f, 5.0f, 7.0f, 9.0f},
                              {1.003f, 1.003f, 1.003f, 1.003f, 1.003f, 1.003f},
                              {5.0f, 7.0f, 7.0f, 9.0f, 11.0f, 14.0f}, 0.52f, 1.8f, 0.15f, 0.85f, 5},
    /* 6 FM CHAOS  */ {1.414f, {2.718f, 2.718f, 3.14f, 3.77f, 4.41f, 5.63f},
                               {3.53f, 3.53f, 4.19f, 5.07f, 6.13f, 7.41f},
                               {5.19f, 5.19f, 6.31f, 7.77f, 8.93f, 10.6f}, 0.78f, 4.2f, 0.18f, 1.6f, 6},
    /* 7 FM COMB   */ {1.00f, {0.5f, 1.0f, 2.0f, 3.14f, 4.7f, 7.1f},
                              {1.0f, 2.0f, 3.0f, 4.2f, 5.5f, 8.0f},
                              {2.0f, 3.0f, 4.5f, 6.1f, 7.9f, 11.0f}, 0.68f, 32.0f, 0.05f, 14.0f, 7},
    /* 8 FM SWARM  */ {1.00f, {0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f},
                              {1.0f, 1.0f, 2.0f, 2.0f, 3.0f, 4.0f},
                              {2.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f}, 0.50f, 1.4f, 0.35f, 0.0f, 8},
};

static struct {
    int preset;                  /* 0..8 preset envelope/ratio table */
    int algo_id;                 /* 1..8 active 4-Op wiring topology */
    int is_init;
    f32 ratio, depth, basew, drive;
    f32 ra, rb, wb, rb1, rb2;    /* operator ratio slots */
    f32 idx, scream, fb;
    f32 harm, snap, mix, detn, res;
} B;

/* Preset 0..8 -> default 4-Op Algorithm (1..8) and default FM 1/2 macros {HARM, SNAP, MIX, DETN, RES} */
static const uint8_t URCH_DEF_ALGO[NALGO] = {1, 2, 5, 2, 3, 4, 6, 7, 8};
static const uint8_t URCH_DEF_FM[NALGO][5] = {
    {50, 40, 50, 50, 20},        /* 0 FM TONE  (Algo 1: Dual-Bus X/Y) */
    {25, 72, 48, 50, 25},        /* 1 FM BASS  (Algo 2: Serial Stack + Hollow Donk) */
    {65, 25, 50, 56, 20},        /* 2 DUB CHORD(Algo 5: 3-Carrier Chord) */
    {75, 58, 25, 50, 48},        /* 3 ACID FM  (Algo 2: Serial Acid Screamer) */
    {72, 15, 55, 58, 18},        /* 4 FM BRASS (Algo 3: Parallel Dual-Mod) */
    {60, 20, 42, 54, 15},        /* 5 FM BELL  (Algo 4: Dual 2-Op Stacks) */
    {70, 35, 62, 65, 35},        /* 6 FM CHAOS (Algo 6: Cross-FB Ring Matrix) */
    {62, 85, 45, 50, 30},        /* 7 FM COMB  (Algo 7: Comb Resonator Exciter) */
    {64, 10, 55, 68, 20},        /* 8 FM SWARM (Algo 8: 4-Carrier Unison Swarm) */
};

static uint8_t urch_fm_p[5] = {50, 40, 50, 50, 20}; /* 0=HARM, 1=SNAP, 2=MIX, 3=DETN, 4=RES */
static uint8_t urch_algo_id = 1;                    /* 1..8 live algorithm override */
static uint8_t urch_init_on = 0;                    /* 1 when INIT SINE loaded */
static int     urch_last_preset = -1;

SMALL int urchin_preset_default_algo(int preset)
{
    return (int)URCH_DEF_ALGO[iclamp(preset, 0, NALGO - 1)];
}
SMALL void urchin_fm_get(uint8_t out[5])
{
    int i;
    for (i = 0; i < 5; i++) out[i] = urch_fm_p[i];
}
SMALL void urchin_fm_set(int idx, int val)
{
    if ((uint32_t)idx < 5u) {
        urch_fm_p[idx] = (uint8_t)iclamp(val, 0, 100);
        sq_touch();
    }
}
SMALL int urchin_algo_get(void)
{
    return iclamp((int)urch_algo_id, 1, 8);
}
SMALL void urchin_algo_set(int algo1_8)
{
    urch_algo_id = (uint8_t)iclamp(algo1_8, 1, 8);
    sq_touch();
}
SMALL void urchin_load_preset(int preset)
{
    int p = iclamp(preset, 0, NALGO - 1), i;
    urch_algo_id = URCH_DEF_ALGO[p];
    for (i = 0; i < 5; i++)
        urch_fm_p[i] = URCH_DEF_FM[p][i];
    urch_init_on = 0;
    urch_last_preset = p;
}
SMALL void urchin_load_init(void)
{
    urch_algo_id = 1;
    urch_fm_p[0] = 50;           /* HARM 0 (pure sine) */
    urch_fm_p[1] = 0;            /* SNAP 0 */
    urch_fm_p[2] = 50;           /* MIX 50 (center) */
    urch_fm_p[3] = 50;           /* DETN 0 */
    urch_fm_p[4] = 0;            /* RES 0 */
    urch_init_on = 1;
    sq_touch();
}
SMALL int urchin_is_init(void)
{
    return (int)urch_init_on;
}
SMALL void urchin_state_pack(uint8_t out[7])
{
    int i;
    out[0] = (uint8_t)iclamp((int)urch_algo_id, 1, 8);
    for (i = 0; i < 5; i++)
        out[1 + i] = (uint8_t)(iclamp((int)urch_fm_p[i], 0, 100) + 1);
    out[6] = urch_init_on ? 1u : 0u;
}
SMALL void urchin_state_unpack(const uint8_t in[7], int preset)
{
    int p = iclamp(preset, 0, NALGO - 1), i;
    /* Legacy bank guard: algo_id == 0 (or > 8) falls back to the preset's default algorithm & macros */
    if (in[0] < 1u || in[0] > 8u) {
        urchin_load_preset(p);
        return;
    }
    urch_algo_id = in[0];
    for (i = 0; i < 5; i++)
        urch_fm_p[i] = (in[1 + i] >= 1u && in[1 + i] <= 101u) ? (uint8_t)(in[1 + i] - 1u) : URCH_DEF_FM[p][i];
    urch_init_on = in[6] ? 1u : 0u;
    urch_last_preset = p;
}

static inline f32 nyq_guard(f32 d)
{
    return sat((0.40f - d) * 8.0f);
}

static inline f32 urch_harm(f32 base_ph, f32 mod_ph, f32 d, f32 h)
{
    f32 ph = base_ph + mod_ph;
    f32 s = tsin(ph);
    h = clampf(h, -1.0f, 1.0f);
    if (h > 1.0e-4f) {
        /* Digitone asymmetric phase-distorted saw: self-bounded [-1,1], 1 extra tsin() */
        f32 k = h * 0.145f * nyq_guard(d * 3.5f);
        return tsin(ph + k * s);
    }
    if (h < -1.0e-4f) {
        /* Hollow odd-harmonic square/wood: 3x carrier freq at 1x FM bandwidth */
        f32 a = (-h) * 0.42f * nyq_guard(d * 3.0f);
        return clampf(s + a * tsin(3.0f * base_ph + mod_ph), -1.0f, 1.0f);
    }
    return s;
}

static SMALL void urchin_block(const Blk *b)
{
    int preset = iclamp(b->algo, 0, NALGO - 1);
    const UAlgo *a = &UA[preset];
    f32 x = sat(b->k[0]) * 4.999f, fr, d = sat(b->k[1]), d07, scr;
    int i = (int)x;
    fr = x - (f32)i;
    if (urch_last_preset != preset && !urch_init_on)
        urchin_load_preset(preset);
    B.preset = preset;
    B.algo_id = iclamp((int)urch_algo_id, 1, 8);
    B.is_init = (int)urch_init_on;
    B.ratio = sat(b->k[0]);
    B.depth = d;
    B.basew = sat(b->k[2]);
    B.drive = sat(b->k[3]);

    /* Even ratios live in slot A, odd in slot B: a slot only changes ratio while silent */
    if (B.is_init) {
        static const f32 INIT_R[6] = {0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};
        B.ra = INIT_R[2 * ((i + 1) / 2)];
        B.rb = INIT_R[2 * (i / 2) + 1];
        B.wb = (i & 1) ? 1.0f - fr : fr;
        B.rb1 = lerpf(INIT_R[i], INIT_R[i + 1], fr);
        B.rb2 = B.rb1;
    } else {
        B.ra = a->rat[2 * ((i + 1) / 2)];
        B.rb = a->rat[2 * (i / 2) + 1];
        B.wb = (i & 1) ? 1.0f - fr : fr;
        B.rb1 = lerpf(a->b1[i], a->b1[i + 1], fr);
        B.rb2 = lerpf(a->b2[i], a->b2[i + 1], fr);
    }

    /* 0-70% exponential FM index; 70-100% operator self-feedback & cross-mod scream */
    d07 = sat(d * (1.0f / 0.70f));
    scr = sat((d - 0.70f) * (1.0f / 0.30f));
    B.idx = (B.is_init ? 0.58f : a->idx) * (0.04f + 0.96f * (exp2fx(d07 * 3.2f) - 1.0f) * (1.0f / 8.1912f)) * (1.0f + 0.55f * scr);
    B.scream = scr;
    B.fb = 0.14f * d07 + 0.78f * scr;
    B.harm = ((f32)urch_fm_p[0] - 50.0f) * 0.02f;
    B.snap = (f32)urch_fm_p[1] * 0.01f;
    B.mix  = (f32)urch_fm_p[2] * 0.01f;
    B.detn = ((f32)urch_fm_p[3] - 50.0f) * 0.02f;
    B.res  = (f32)urch_fm_p[4] * 0.01f;
}

static SMALL void urchin_note(Voice *v, const Blk *b)
{
    int algo_id = B.algo_id;
    int i;
    (void)b;
    if (!v->u[0])
        v->u[0] = 0x55524348u + (uint32_t)v->idx * 7919u;
    v->u[1] = 0;                                 /* sample counter for phase-locked transient */
    if (v->env < 0.001f || algo_id == 2 || algo_id == 7 || B.snap > 0.35f) {
        if (algo_id == 8) {                      /* Algo 8 Swarm: slight phase stagger avoids cancellation */
            v->ph[0] = 0.00f;
            v->ph[1] = 0.09f;
            v->ph[2] = 0.21f;
            v->ph[3] = 0.34f;
            v->ph[4] = 0.00f;
            v->ph[5] = 0.00f;
        } else {
            for (i = 0; i < 6; i++)
                v->ph[i] = 0.0f;
        }
    }
    if (v->env < 0.001f) {
        for (i = 0; i < 14; i++)
            v->s[i] = 0.0f;
    } else {
        v->s[0] = 0.0f;
        v->s[11] = 0.0f;
        v->s[13] = 0.0f;
    }
    v->s[6] = 1.0f;
    v->s[12] = 1.0f;
}

static void urchin_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const UAlgo *a = &UA[B.preset];
    const SqVoice *sv = &sq_voice[v->idx];
    uint8_t um = v->seq ? sv->urch_mask : 0u;
    int algo_id = (um & 32u) ? iclamp((int)sv->urch[5], 1, 8) : B.algo_id;
    f32 v_harm = (um & 1u)  ? ((f32)sv->urch[0] - 50.0f) * 0.02f : B.harm;
    f32 v_snap = (um & 2u)  ? (f32)sv->urch[1] * 0.01f           : B.snap;
    f32 v_mix  = (um & 4u)  ? (f32)sv->urch[2] * 0.01f           : B.mix;
    f32 v_detn = (um & 8u)  ? ((f32)sv->urch[3] - 50.0f) * 0.02f : B.detn;
    f32 v_res  = (um & 16u) ? (f32)sv->urch[4] * 0.01f           : B.res;
    int i;
    f32 pitch = v->pitch + b->bend, f, ks, vel_fm = VEL_FM(v);
    f32 dc, da, db, d3, d4, d5 = 0.0f;
    f32 g_c, g_a, g_b, g_3, g_4;
    f32 menv, menv_hi, I = v->s[0], I1, dI, amp = v->s[6], amp1, damp;
    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3], p4 = v->ph[4], p5 = v->ph[5];
    f32 z2a = v->s[1], z2b = v->s[2], z1 = v->s[3], z3 = v->s[4], z4 = v->s[5], z4_p = v->s[13];
    f32 wa = 1.0f - B.wb, wb = B.wb, fb = B.fb, scr = B.scream;
    f32 dr = B.drive, bw = B.basew;
    f32 pm = 1.0f, dpm = 0.0f, p_st = 0.0f, p_rate = 95.0f;
    Svf nf, bwf;
    int use_nf = (algo_id == 7);
    int use_lp = (algo_id != 7 && bw < 0.45f), use_hp = (algo_id != 7 && bw > 0.55f);
    int use_pk = (algo_id != 7 && !use_lp && !use_hp && v_res > 0.08f);
    f32 bw_mix = 0.0f, bw_u = 0.0f;
    f32 det_p = exp2fx(v_detn * (18.0f / 1200.0f));
    f32 det_m = exp2fx(-v_detn * (18.0f / 1200.0f));

    /* Universal step-free per-sample SNAP pitch transient (live on ALL 8 algos) */
    p_st = 12.0f * v_snap * v_snap * (0.65f + 0.35f * sat(dr * 1.4f));
    if (algo_id == 7) p_rate = 110.0f;
    if (p_st > 0.02f && v->age < 0.25f) {
        f32 pm0 = exp2fx(p_st * exp2fx(-v->age * p_rate) * (1.0f / 12.0f));
        f32 pm1 = exp2fx(p_st * exp2fx(-(v->age + (f32)n * b->isr) * p_rate) * (1.0f / 12.0f));
        pm = pm0;
        dpm = (pm1 - pm0) / (f32)n;
    }

    ks = clampf(exp2fx((60.0f - pitch) * (1.0f / 24.0f)), 0.28f, 1.55f);
    f = mtof(pitch);

    if (algo_id == 5) {                          /* ALGO 5: 3-Carrier Chord (root, 3rd/4th, 5th/7th/9th) + Op4 mod */
        static const f32 C2[4] = {1.1892f, 1.3348f, 1.1892f, 1.4983f};
        static const f32 C3[4] = {1.7818f, 1.4983f, 2.2449f, 2.0000f};
        f32 u = sat(B.ratio) * 2.999f;
        int ci = (int)u;
        f32 cf = u - (f32)ci;
        dc = minf(f * b->isr, 0.45f);
        da = minf(f * lerpf(C2[ci], C2[ci + 1], cf) * det_p * b->isr, 0.45f);
        db = minf(f * lerpf(C3[ci], C3[ci + 1], cf) * det_m * b->isr, 0.45f);
        d3 = minf(f * B.rb1 * b->isr, 0.45f);
        d4 = minf(f * B.rb2 * b->isr, 0.45f);
    } else if (algo_id == 6) {                   /* ALGO 6: Cross-FB Ring Matrix (inharmonic 1.414:2.718:3.53:5.19) */
        f32 sc = 0.60f + 0.80f * B.ratio;
        dc = minf(f * 1.414f * sc * b->isr, 0.45f);
        da = minf(f * 2.718f * sc * det_p * b->isr, 0.45f);
        db = da;
        d3 = minf(f * 3.53f * sc * det_m * b->isr, 0.45f);
        d4 = minf(f * 5.19f * sc * b->isr, 0.45f);
    } else if (algo_id == 8) {                   /* ALGO 8: 4-Carrier Unison Swarm (-14/-5/+5/+14 ct * DETN/RATIO) */
        f32 spread = clampf(0.30f + 1.20f * B.ratio + 1.10f * v_detn, 0.05f, 2.60f);
        dc = minf(f * exp2fx(-14.0f * spread * (1.0f / 1200.0f)) * b->isr, 0.45f);
        da = minf(f * exp2fx(-5.0f * spread * (1.0f / 1200.0f)) * b->isr, 0.45f);
        db = minf(f * exp2fx(5.0f * spread * (1.0f / 1200.0f)) * b->isr, 0.45f);
        d3 = minf(f * exp2fx(14.0f * spread * (1.0f / 1200.0f)) * b->isr, 0.45f);
        d4 = minf(f * B.rb1 * b->isr, 0.45f);
        d5 = minf(f * B.rb2 * b->isr, 0.45f);
    } else {
        f32 crat = B.is_init ? 1.0f : a->crat;
        dc = minf(f * crat * b->isr, 0.45f);
        da = minf(f * B.ra * det_p * b->isr, 0.45f);
        db = minf(f * B.rb * det_m * b->isr, 0.45f);
        d3 = minf(f * B.rb1 * det_p * b->isr, 0.45f);
        d4 = minf(f * B.rb2 * det_m * b->isr, 0.45f);
    }

    g_c = nyq_guard(dc);
    g_a = nyq_guard(da);
    g_b = nyq_guard(db);
    g_3 = nyq_guard(d3);
    g_4 = nyq_guard(d4);

    /* Exponential FM index envelope (VEL_FM-scaled so soft notes are darker) */
    {
        f32 mr_base = B.is_init ? 2.2f : a->mrate;
        f32 mf_base = B.is_init ? 0.35f : a->mfloor;
        f32 mrate = mr_base * (1.35f - 0.55f * sat(B.depth * (1.0f / 0.70f)));
        menv = mf_base + (1.0f - mf_base) * exp2fx(-v->age * mrate * 1.4427f);
        menv_hi = exp2fx(-v->age * (mrate * 1.85f + 4.0f) * 1.4427f);
    }
    I1 = B.idx * ks * menv * vel_fm;
    amp1 = (!B.is_init && a->adec > 0.0f) ? exp2fx(-v->age * a->adec * (0.55f + 0.45f / ks)) : 1.0f;
    /* Snap-on-Trig: sample 0 of every triggered step/note snaps FM index & amp immediately (no 1-pole lag) */
    if (v->age == 0.0f) {
        I = I1;
        dI = 0.0f;
        amp = amp1;
        damp = 0.0f;
    } else {
        dI = (I1 - I) / (f32)n;
        damp = (amp1 - amp) / (f32)n;
    }

    if (use_nf)
        svf_set(&nf, 3400.0f, 1.25f, b->isr);
    if (use_lp) {
        bw_u = sat(bw * (1.0f / 0.45f));
        bw_mix = sat((0.45f - bw) * (1.0f / 0.04f));
        svf_set(&bwf, 140.0f * exp2fx(bw_u * 6.8365f), clampf(0.75f + 3.6f * v_res, 0.70f, 4.5f), b->isr);
    } else if (use_hp) {
        bw_u = sat((bw - 0.55f) * (1.0f / 0.45f));
        bw_mix = sat((bw - 0.55f) * (1.0f / 0.04f));
        svf_set(&bwf, 30.0f * exp2fx(bw_u * 6.3219f), clampf(0.75f + 3.6f * v_res, 0.70f, 4.5f), b->isr);
    } else if (use_pk) {
        /* Resonant body even at neutral TONE=50 so RES is always audibly live */
        f32 pk_fc = clampf(f * (1.8f + 3.0f * B.ratio), 260.0f, 4800.0f);
        svf_set(&bwf, pk_fc, clampf(1.2f + 3.2f * v_res, 1.2f, 4.5f), b->isr);
    }

    for (i = 0; i < n; i++) {
        f32 o = 0.0f, nz = 0.0f, nlo, nbp;
        if (use_nf) {
            nz = noise_s(&v->u[0]);
            SVF_TICK(nf, &v->s[7], nz, nlo, nbp);
            (void)nlo;
        } else {
            nbp = 0.0f;
        }

        switch (algo_id) {
        default:
        case 1: {                                /* ALGO 1: Dual-Bus X/Y (4->2, 4->3->1; C=1,2) */
            f32 fb4 = 0.5f * (z4 + z4_p);
            f32 hm = clampf(v_harm, -1.0f, 1.0f);
            f32 m4 = urch_harm(p4, fb * g_4 * fb4 + 0.35f * scr * g_4 * z1, d4, hm);
            f32 m3 = urch_harm(p3, (0.34f * I * menv_hi + 0.20f * scr) * g_4 * m4 + 0.55f * fb * g_3 * z3, d3, hm * 0.7f);
            f32 mod3 = (0.45f * I * menv_hi + 0.16f * scr) * g_3 * m3;
            f32 m2a = tsin(p1 + mod3 + fb * g_a * z2a);
            f32 m2b = tsin(p2 + mod3 + fb * g_b * z2b);
            f32 mod = wa * g_a * m2a + wb * g_b * m2b;
            f32 cfb = (0.14f + 0.24f * sat(B.depth) + 0.22f * scr) * g_c * z1;
            f32 bus_x = tsin(p0 + I * mod + cfb);
            f32 bus_y = urch_harm(p0, (0.58f * I * menv_hi + 0.18f * scr) * g_3 * m3 + 0.5f * cfb, dc, clampf(hm * 0.85f + 0.25f * B.depth, -1.0f, 1.0f));
            o = lerpf(bus_x, bus_y, v_mix);
            z4_p = z4; z4 = m4;
            z3 = 0.5f * (z3 + m3);
            z2a = 0.5f * (z2a + m2a);
            z2b = 0.5f * (z2b + m2b);
            z1 = 0.5f * (z1 + o);
            break;
        }
        case 2: {                                /* ALGO 2: Serial Stack (4->3->2->1; C=1; MIX = FM <-> Sub) */
            f32 fb4 = 0.5f * (z4 + z4_p);
            f32 m4 = urch_harm(p4, (fb + 0.40f * scr) * g_4 * fb4 + 0.30f * scr * g_4 * z1, d4, v_harm);
            f32 m3 = urch_harm(p3, (0.50f * I + 0.30f * scr) * g_4 * m4 + 0.50f * fb * g_3 * z3, d3, v_harm * 0.85f);
            f32 m2a = urch_harm(p1, (0.48f * I + 0.22f * scr) * g_3 * m3 + fb * g_a * z2a, da, v_harm);
            f32 m2b = urch_harm(p2, (0.48f * I + 0.22f * scr) * g_3 * m3 + fb * g_b * z2b, db, v_harm);
            f32 mod = wa * g_a * m2a + wb * g_b * m2b;
            f32 cfb = (0.18f + 0.28f * scr) * g_c * z1;
            f32 fm_o = tsin(p0 + I * mod + cfb);
            f32 sub = tsin(p0);
            o = lerpf(fm_o, 0.72f * fm_o + 0.45f * sub, v_mix);
            z4_p = z4; z4 = m4;
            z3 = 0.5f * (z3 + m3);
            z2a = 0.5f * (z2a + m2a);
            z2b = 0.5f * (z2b + m2b);
            z1 = 0.5f * (z1 + fm_o);
            break;
        }
        case 3: {                                /* ALGO 3: Parallel Dual-Mod (4+3 -> 2 -> 1; MIX balances 4 vs 3) */
            f32 fb4 = 0.5f * (z4 + z4_p);
            f32 bloom = 1.0f - 0.55f * exp2fx(-v->age * 16.0f);
            f32 m4 = urch_harm(p4, fb * g_4 * fb4, d4, v_harm);
            f32 m3 = urch_harm(p3, 0.45f * fb * g_3 * z3, d3, clampf(v_harm * 0.75f + 0.25f * B.ratio, -1.0f, 1.0f));
            f32 sum_m = (1.0f - v_mix) * g_4 * m4 + v_mix * g_3 * m3;
            f32 m2a = tsin(p1 + 0.65f * I * sum_m + 0.35f * fb * g_a * z2a);
            f32 m2b = tsin(p2 + 0.65f * I * sum_m + 0.35f * fb * g_b * z2b);
            f32 mod = bloom * I * (wa * g_a * m2a + wb * g_b * m2b + 0.45f * sum_m);
            o = tsin(p0 + mod + 0.16f * g_c * z1);
            z4_p = z4; z4 = m4;
            z3 = 0.5f * (z3 + m3);
            z2a = 0.5f * (z2a + m2a);
            z2b = 0.5f * (z2b + m2b);
            z1 = 0.5f * (z1 + o);
            break;
        }
        case 4: {                                /* ALGO 4: Dual 2-Op Stacks (4->2, 3->1; C=1,2; MIX = X/Y) */
            f32 fb4 = 0.5f * (z4 + z4_p);
            f32 m2a = urch_harm(p1, fb * g_a * z2a, da, v_harm * 0.65f);
            f32 m2b = urch_harm(p2, fb * g_b * z2b, db, v_harm * 0.65f);
            f32 mod_a = wa * g_a * m2a + wb * g_b * m2b;
            f32 m4 = urch_harm(p4, fb * g_4 * fb4 + 0.25f * scr * g_4 * mod_a, d4, v_harm);
            f32 c1 = tsin(p0 + I * mod_a + 0.10f * g_c * z1);
            f32 c2 = tsin(p3 + (0.85f * I * menv_hi + 0.15f * scr) * g_4 * m4);
            o = 1.12f * lerpf(c1, c2, v_mix);
            z2a = 0.5f * (z2a + m2a);
            z2b = 0.5f * (z2b + m2b);
            z4_p = z4; z4 = m4;
            z1 = 0.5f * (z1 + c1);
            break;
        }
        case 5: {                                /* ALGO 5: 3-Carrier Chord (4->3, 2, 1; MIX = Root <-> Full Chord) */
            f32 fb4 = 0.5f * (z4 + z4_p);
            f32 m4 = urch_harm(p4, fb * g_4 * fb4, d4, v_harm);
            f32 mod = I * g_4 * m4;
            f32 c1 = tsin(p0 + mod + 0.14f * g_c * z1);
            f32 c2 = tsin(p1 + mod * 0.92f);
            f32 c3 = tsin(p2 + mod * 0.85f);
            f32 chord = 0.52f * (c1 + c2 + c3);
            o = lerpf(0.85f * c1, chord, 0.25f + 0.75f * v_mix);
            z4_p = z4; z4 = m4;
            z1 = 0.5f * (z1 + c1);
            break;
        }
        case 6: {                                /* ALGO 6: Cross-FB Ring Matrix (MIX = FM <-> Ring Mod) */
            f32 fb4 = 0.5f * (z4 + z4_p);
            f32 m4 = urch_harm(p4, (0.25f + 0.65f * fb) * g_4 * fb4 + (0.18f + 0.35f * scr) * g_4 * z1, d4, v_harm);
            f32 m3 = tsin(p3 + (0.48f * I + 0.20f * scr) * g_4 * m4 + 0.45f * fb * g_3 * z3);
            f32 m2 = tsin(p1 + (0.58f * I + 0.22f * scr) * g_3 * m3 + 0.45f * fb * g_a * z2a);
            f32 fm_c = tsin(p0 + I * (0.65f * g_a * m2 + 0.35f * g_3 * m3));
            f32 ring = fm_c * (0.45f + 0.55f * (0.55f * g_a * m2 + 0.45f * g_4 * m4));
            o = lerpf(fm_c, ring, v_mix);
            z4_p = z4; z4 = m4;
            z3 = 0.5f * (z3 + m3);
            z2a = 0.5f * (z2a + m2);
            z1 = 0.5f * (z1 + fm_c);
            break;
        }
        case 7: {                                /* ALGO 7: Comb Resonator Exciter (MIX = FM Exc <-> Noise Burst) */
            f32 fb4 = 0.5f * (z4 + z4_p);
            f32 m4 = urch_harm(p4, fb * g_4 * fb4, d4, v_harm);
            f32 m3 = tsin(p3 + 0.45f * I * g_4 * m4);
            f32 m2 = wa * g_a * tsin(p1 + 0.55f * I * g_3 * m3 + fb * g_a * z2a)
                   + wb * g_b * tsin(p2 + 0.55f * I * g_3 * m3 + fb * g_b * z2b);
            f32 exc = tsin(p0 + I * m2);
            f32 nz_b = nbp * 1.15f * exp2fx(-v->age * 55.0f) * vel_fm;
            o = lerpf(exc * 0.90f, exc * 0.55f + nz_b, v_mix);
            z4_p = z4; z4 = m4;
            z2a = 0.5f * (z2a + m2);
            z2b = z2a;
            break;
        }
        case 8: {                                /* ALGO 8: 4-Carrier Unison Swarm (MIX = Core <-> Wide Swarm) */
            f32 fb4 = 0.5f * (z4 + z4_p);
            f32 g5 = nyq_guard(d4), g6 = nyq_guard(d5);
            f32 m6 = urch_harm(p5, fb * g6 * fb4, d5, v_harm);
            f32 m5 = urch_harm(p4, (0.42f * I * menv_hi + 0.18f * scr) * g6 * m6 + 0.6f * fb * g5 * z3, d4, v_harm * 0.7f);
            f32 mod = I * g5 * m5;
            f32 c1 = tsin(p0 + mod + 0.14f * g_c * z1);
            f32 c2 = tsin(p1 + mod * 0.92f);
            f32 c3 = tsin(p2 + mod * 0.92f);
            f32 c4 = tsin(p3 + mod);
            f32 core = 0.62f * (c1 + c2);
            f32 wide = 0.48f * (c1 + c2 + c3 + c4);
            o = lerpf(core, wide, v_mix);
            z4_p = z4; z4 = m6;
            z3 = 0.5f * (z3 + m5);
            z1 = 0.5f * (z1 + c1);
            break;
        }
        }

        o *= amp;

        /* Bipolar Elektron Base-Width Filter + neutral-center RES formant body */
        if (use_lp) {
            f32 lo, bp;
            SVF_TICK(bwf, &v->s[9], o, lo, bp);
            (void)bp;
            o = lerpf(o, lo, bw_mix);
        } else if (use_hp) {
            f32 lo, bp, hp;
            SVF_TICK(bwf, &v->s[9], o, lo, bp);
            hp = o - lo - bwf.k * bp;
            o = lerpf(o, hp + (0.28f * bw_u) * bp, bw_mix);
        } else if (use_pk) {
            f32 lo, bp;
            SVF_TICK(bwf, &v->s[9], o, lo, bp);
            (void)lo;
            o = softclip((o + (0.36f * v_res) * bp) * (1.0f / (1.0f + 0.28f * v_res)));
        }

        /* Zero-DC asymmetric overdrive (0-65%) + hot saturation (65-100%) */
        if (algo_id != 7 && dr > 0.002f) {
            f32 d01 = sat(dr * (1.0f / 0.65f));
            f32 hot = sat((dr - 0.65f) * (1.0f / 0.35f));
            f32 drv = 1.0f + 3.6f * d01 * (0.4f + 0.6f * d01) + 2.4f * hot;
            f32 bias = 0.22f * sat(dr * 10.0f);
            f32 sc_b = softclip(bias);
            f32 inv = 1.0f / (lerpf(1.0f, 0.95f, sat(dr * 10.0f)) + 0.44f * (drv - 1.0f));
            o = (softclip(o * drv + bias) - sc_b) * inv;
        }

        out[i] = o;
        I += dI;
        amp += damp;
        if (v->u[1] < 96u) v->u[1]++;
        if (pm > 1.0001f) {
            p0 += minf(dc * pm, 0.45f); if (p0 >= 1.0f) p0 -= 1.0f;
            p1 += minf(da * pm, 0.45f); if (p1 >= 1.0f) p1 -= 1.0f;
            p2 += minf(db * pm, 0.45f); if (p2 >= 1.0f) p2 -= 1.0f;
            p3 += minf(d3 * pm, 0.45f); if (p3 >= 1.0f) p3 -= 1.0f;
            p4 += minf(d4 * pm, 0.45f); if (p4 >= 1.0f) p4 -= 1.0f;
            if (algo_id == 8) { p5 += minf(d5 * pm, 0.45f); if (p5 >= 1.0f) p5 -= 1.0f; }
            pm += dpm;
        } else {
            p0 += dc; if (p0 >= 1.0f) p0 -= 1.0f;
            p1 += da; if (p1 >= 1.0f) p1 -= 1.0f;
            p2 += db; if (p2 >= 1.0f) p2 -= 1.0f;
            p3 += d3; if (p3 >= 1.0f) p3 -= 1.0f;
            p4 += d4; if (p4 >= 1.0f) p4 -= 1.0f;
            if (algo_id == 8) { p5 += d5; if (p5 >= 1.0f) p5 -= 1.0f; }
        }
    }

    /* Digitakt II sample-rate & bit reduction on DRIVE 65-100% */
    if (algo_id != 7 && dr > 0.65f) {
        f32 hot = sat((dr - 0.65f) * (1.0f / 0.35f));
        f32 hstep = 1.0f - hot * 0.85f;
        f32 lv = lerpf(24.0f, 3.5f, hot);
        f32 mix = sat(hot * 6.0f);
        f32 hold = v->s[11], hc = v->s[12];
        for (i = 0; i < n; i++) {
            hc += hstep;
            if (hc >= 1.0f) {
                hc -= 1.0f;
                hold = (f32)ifloor(out[i] * lv + 0.5f) / lv;
            }
            out[i] = lerpf(out[i], hold, mix);
        }
        v->s[11] = hold;
        v->s[12] = hc;
    }

    if (absf(z2a) < 1.0e-12f) z2a = 0.0f;
    if (absf(z2b) < 1.0e-12f) z2b = 0.0f;
    if (absf(z1) < 1.0e-12f) z1 = 0.0f;
    if (absf(z3) < 1.0e-12f) z3 = 0.0f;
    if (absf(z4) < 1.0e-12f) z4 = 0.0f;
    if (absf(z4_p) < 1.0e-12f) z4_p = 0.0f;
    for (i = 7; i <= 10; i++)
        if (absf(v->s[i]) < 1.0e-12f) v->s[i] = 0.0f;
    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3; v->ph[4] = p4; v->ph[5] = p5;
    v->s[0] = I; v->s[1] = z2a; v->s[2] = z2b; v->s[3] = z1; v->s[4] = z3; v->s[5] = z4; v->s[6] = amp; v->s[13] = z4_p;
}

/* ---- stereo Comb-/+ resonator & mono-sub stereo chorus post (4 KiB int16_t buffer) ------- */
#define URCH_COMB_N 1024u
#define URCH_COMB_MASK (URCH_COMB_N - 1u)
static int16_t comb_buf[2][URCH_COMB_N];
static uint32_t comb_w;
static f32 comb_lp_l, comb_lp_r, comb_dl_p = 535.0f, comb_dr_p = 541.0f;
static f32 ch_ph = 0.18f, ch_dl_p = 210.0f, ch_dr_p = 210.0f, xo_l[2], xo_r[2];
static int post_mode = -1;

static SMALL void urchin_post_clear(void)
{
    uint32_t i;
    for (i = 0; i < URCH_COMB_N; i++) {
        comb_buf[0][i] = 0;
        comb_buf[1][i] = 0;
    }
    comb_lp_l = comb_lp_r = 0.0f;
    xo_l[0] = xo_l[1] = xo_r[0] = xo_r[1] = 0.0f;
}

static void urchin_post(const Blk *b, f32 *l, f32 *r, int n)
{
    int algo = B.algo_id, i;
    f32 inv_n = 1.0f / (f32)n;

    if (algo == 7) {                             /* COMB FM: Digitakt II tuned stereo Comb-/+ resonator */
        f32 bw = B.basew, dr = B.drive;
        f32 pol = bw < 0.50f ? -1.0f : 1.0f;
        f32 dist = absf(bw - 0.50f) * 2.0f;
        f32 fc = 82.4f * exp2fx(dist * 4.30f);   /* 82.4 Hz (50%) -> 1623 Hz (0% or 100%) */
        f32 dl_tgt = clampf(b->sr / fc, 8.0f, (f32)(URCH_COMB_N - 4u));
        f32 dr_tgt = clampf(dl_tgt * 1.012f, 8.0f, (f32)(URCH_COMB_N - 4u));
        f32 fb = clampf(0.45f + 0.42f * dr, 0.0f, 0.875f);
        f32 dk = onepole_k(1.0f / (H1_TAU * lerpf(9200.0f, 3600.0f, dr * 0.75f)), b->sr);
        f32 dl, dr_, ddl, ddr;
        if (post_mode != 7) {
            urchin_post_clear();
            comb_dl_p = dl_tgt;
            comb_dr_p = dr_tgt;
            post_mode = 7;
        }
        dl = comb_dl_p;
        dr_ = comb_dr_p;
        ddl = (dl_tgt - dl) * inv_n;
        ddr = (dr_tgt - dr_) * inv_n;
        comb_dl_p = dl_tgt;
        comb_dr_p = dr_tgt;
        for (i = 0; i < n; i++) {
            f32 xl = l[i], xr = r[i], pos_l, pos_r, fl, fr, tap_l, tap_r, fb_l, fb_r;
            uint32_t w = comb_w & URCH_COMB_MASK, i0, i1;
            int32_t il, ir_;

            pos_l = (f32)URCH_COMB_N + (f32)w - dl;
            il = ifloor(pos_l);
            fl = pos_l - (f32)il;
            i0 = (uint32_t)il & URCH_COMB_MASK;
            i1 = (i0 + 1u) & URCH_COMB_MASK;
            tap_l = ((f32)comb_buf[0][i0] + ((f32)comb_buf[0][i1] - (f32)comb_buf[0][i0]) * fl) * (1.0f / 16384.0f);

            pos_r = (f32)URCH_COMB_N + (f32)w - dr_;
            ir_ = ifloor(pos_r);
            fr = pos_r - (f32)ir_;
            i0 = (uint32_t)ir_ & URCH_COMB_MASK;
            i1 = (i0 + 1u) & URCH_COMB_MASK;
            tap_r = ((f32)comb_buf[1][i0] + ((f32)comb_buf[1][i1] - (f32)comb_buf[1][i0]) * fr) * (1.0f / 16384.0f);

            comb_lp_l += (tap_l - comb_lp_l) * dk;
            comb_lp_r += (tap_r - comb_lp_r) * dk;
            if (absf(comb_lp_l) < 1.0e-12f) comb_lp_l = 0.0f;
            if (absf(comb_lp_r) < 1.0e-12f) comb_lp_r = 0.0f;

            fb_l = softclip((xl + pol * fb * comb_lp_l) * 0.60f) * (1.0f / 0.60f);
            fb_r = softclip((xr + pol * fb * comb_lp_r) * 0.60f) * (1.0f / 0.60f);
            comb_buf[0][w] = (int16_t)clampf(fb_l * 16384.0f, -32767.0f, 32767.0f);
            comb_buf[1][w] = (int16_t)clampf(fb_r * 16384.0f, -32767.0f, 32767.0f);

            l[i] = softclip(xl * 0.55f + comb_lp_l * 0.78f);
            r[i] = softclip(xr * 0.55f + comb_lp_r * 0.78f);
            comb_w++;
            dl += ddl;
            dr_ += ddr;
        }
        return;
    }

    if (algo == 4 || algo == 5 || algo == 8) {   /* ALGO 4/5/8 (Bell, Dub Chord, Swarm): stereo chorus + 140 Hz mono-sub */
        Svf xf;
        f32 wet = algo == 8 ? 0.48f : 0.44f;
        f32 dry = 1.0f - 0.30f * wet;
        f32 rate = algo == 8 ? 0.48f : 0.62f;
        f32 depth = algo == 8 ? 84.0f : 72.0f;
        f32 dl_tgt, dr_tgt, dl, dr_, ddl, ddr;
        svf_set(&xf, 140.0f, 0.5f, b->isr);      /* Linkwitz-Riley 2nd-order 140 Hz mono-sub crossover */
        ch_ph = fractf(ch_ph + rate * (f32)n * b->isr);
        dl_tgt = 210.0f + depth * tsin(ch_ph);
        dr_tgt = 210.0f + depth * tsin(ch_ph + 0.33f);
        if (post_mode != 68) {
            urchin_post_clear();
            ch_dl_p = dl_tgt;
            ch_dr_p = dr_tgt;
            post_mode = 68;
        }
        dl = ch_dl_p;
        dr_ = ch_dr_p;
        ddl = (dl_tgt - dl) * inv_n;
        ddr = (dr_tgt - dr_) * inv_n;
        ch_dl_p = dl_tgt;
        ch_dr_p = dr_tgt;
        for (i = 0; i < n; i++) {
            f32 xl = l[i], xr = r[i], lo_l, bp_l, lo_r, bp_r, sub, hi_l, hi_r;
            f32 pos_l, pos_r, fl, fr, cl, cr;
            uint32_t w = comb_w & URCH_COMB_MASK, i0, i1;
            int32_t il, ir_;

            SVF_TICK(xf, xo_l, xl, lo_l, bp_l);
            SVF_TICK(xf, xo_r, xr, lo_r, bp_r);
            if (absf(xo_l[0]) < 1.0e-12f) xo_l[0] = 0.0f;
            if (absf(xo_l[1]) < 1.0e-12f) xo_l[1] = 0.0f;
            if (absf(xo_r[0]) < 1.0e-12f) xo_r[0] = 0.0f;
            if (absf(xo_r[1]) < 1.0e-12f) xo_r[1] = 0.0f;
            sub = 0.5f * (lo_l + lo_r);
            hi_l = -(xl - lo_l - xf.k * bp_l);   /* inverted LR2 HP aligns flat with LP sum */
            hi_r = -(xr - lo_r - xf.k * bp_r);

            comb_buf[0][w] = (int16_t)clampf(hi_l * 16384.0f, -32767.0f, 32767.0f);
            comb_buf[1][w] = (int16_t)clampf(hi_r * 16384.0f, -32767.0f, 32767.0f);

            pos_l = (f32)URCH_COMB_N + (f32)w - dl;
            il = ifloor(pos_l);
            fl = pos_l - (f32)il;
            i0 = (uint32_t)il & URCH_COMB_MASK;
            i1 = (i0 + 1u) & URCH_COMB_MASK;
            cl = ((f32)comb_buf[0][i0] + ((f32)comb_buf[0][i1] - (f32)comb_buf[0][i0]) * fl) * (1.0f / 16384.0f);

            pos_r = (f32)URCH_COMB_N + (f32)w - dr_;
            ir_ = ifloor(pos_r);
            fr = pos_r - (f32)ir_;
            i0 = (uint32_t)ir_ & URCH_COMB_MASK;
            i1 = (i0 + 1u) & URCH_COMB_MASK;
            cr = ((f32)comb_buf[1][i0] + ((f32)comb_buf[1][i1] - (f32)comb_buf[1][i0]) * fr) * (1.0f / 16384.0f);

            l[i] = sub + hi_l * dry + cr * wet;
            r[i] = sub + hi_r * dry + cl * wet;
            comb_w++;
            dl += ddl;
            dr_ += ddr;
        }
        return;
    }

    post_mode = 0;
}

/* ---- picture ---------------------------------------------------------------------------- */
#define URCH_N 160
#define URCH_NECHO 4
static f32 urch_rad[URCH_N], urch_cs[URCH_N][2], urch_pts[2 * URCH_N + 2];
static struct { f32 s, life, rot; } urch_echo[URCH_NECHO];
static f32 urch_kick, urch_kickv, urch_rot, urch_rotv, urch_lev, urch_bump[12], urch_look[2], urch_lookv[2], urch_snap, urch_blink;
static uint32_t urch_seen;
static int urch_dir = 1;
static uint32_t urch_egg_seen;
static f32 urch_egg_t, urch_egg_cd, urch_egg_clk, urch_egg_ht[6];
static int urch_egg_hi, urch_egg_n;

static inline f32 urch_hsh32(uint32_t i)
{
    i = i * 747796405u + 2891336453u;
    i = ((i >> ((i >> 28) + 4u)) ^ i) * 277803737u;
    return (f32)((i ^ (i >> 22)) >> 8) * (1.0f / 16777216.0f);
}

static APART void urch_draw_bolt(f32 x0, f32 y0, f32 x1, f32 y1, f32 w, f32 a, f32 jag_amp, uint32_t seed)
{
    f32 dx = x1 - x0, dy = y1 - y0;
    f32 l2 = dx * dx + dy * dy;
    f32 il, px, py, pts[2 * 11];
    int i;
    if (l2 < 1.0f || a < 0.01f)
        return;
    il = rsqrtf(l2);
    px = -dy * il;
    py = dx * il;
    for (i = 0; i < 11; i++) {
        f32 u = (f32)i / 10.0f;
        f32 env = 1.0f - absf(u * 2.0f - 1.0f);
        f32 jag = (i == 0 || i == 10) ? 0.0f : (urch_hsh32(seed + (uint32_t)i * 37u) - 0.5f) * 2.0f * jag_amp * env;
        pts[2 * i] = lerpf(x0, x1, u) + px * jag;
        pts[2 * i + 1] = lerpf(y0, y1, u) + py * jag;
    }
    g_mode(G_ADD);
    for (i = 0; i < 10; i++)
        g_beam(pts[2 * i], pts[2 * i + 1], pts[2 * i + 2], pts[2 * i + 3], w * 3.4f, w * 3.4f, a * 0.34f, a * 0.34f, 1.0f);
    g_mode(G_MAX);
    g_poly(pts, 11, 0, w, sat(a));
}

static APART void urch_quad_fill(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3, f32 a)
{
    f32 p[8] = {x0, y0, x1, y1, x2, y2, x3, y3};
    g_fill(p, 4, a);
}

static APART void urch_quad_fillv(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3,
                                  f32 ya, f32 a, f32 yb, f32 b)
{
    f32 p[8] = {x0, y0, x1, y1, x2, y2, x3, y3};
    g_fillv(p, 4, ya, a, yb, b);
}

static APART f32 urchin_shape(int algo, f32 th, f32 fm, f32 depth, f32 t)
{
    f32 star5 = cos_turns(5.0f * th + fm);
    f32 sharp = star5 >= 0.0f ? (star5 * star5 * 0.40f + sqrtfx(star5) * 0.60f) : -(-star5 * star5 * 0.65f);
    f32 barb = 0.08f * depth * sin_turns(10.0f * th + t * 0.833f);
    switch (algo) {
    default:                                     /* KEYS: pure razor FM pentagram starfish */
        return sharp + barb;
    case 1:                                      /* BELL: double-scalloped harmonic crests */
        return 0.78f * sharp + 0.28f * (2.0f * absf(star5) - 1.0f) + barb;
    case 2:                                      /* BASS: heavy armored low-end flanks */
        return 0.56f * sharp + 0.46f * clampf(star5 * 2.2f, -1.0f, 1.0f) + barb * 0.5f;
    case 3:                                      /* BRASS: flared horn tips */
        return sharp + 0.22f * maxf(0.0f, star5) * sin_turns(10.0f * th + fm) + barb * 1.4f;
    case 4:                                      /* ORGAN: harmonic 10-tooth ridge */
        return 0.72f * sharp + 0.28f * cos_turns(10.0f * th + fm) + barb;
    case 5: {                                    /* GLASS: hyper-sharp needle spikes */
        f32 gs = star5 >= 0.0f ? (star5 * star5 * star5 * 0.65f + sqrtfx(star5) * 0.45f) : -(-star5 * star5 * 0.85f);
        return gs + barb;
    }
    case 6:                                      /* METAL: serrated gear-razor teeth */
        return 0.75f * sharp + 0.24f * sin_turns(15.0f * th + 2.0f * fm) + barb;
    case 7:                                      /* CHAOS: writhing asymmetric predator */
        return sharp * (0.75f + 0.45f * sin_turns(3.0f * th - t * 0.55f)) + 0.22f * sin_turns(7.0f * th + t * 0.9f);
    }
}

static APART void urchin_eye(f32 r, f32 px, f32 py, f32 slit_w, f32 shut, f32 glow_a, int nspokes, f32 rot_off, f32 lunge_t)
{
    int i;
    g_mode(G_PAINT);
    g_disc(120.0f, 120.0f, r + 9.0f, 0.0f);
    g_mode(G_ADD);
    g_glow(120.0f, 120.0f, r * (1.45f + 0.20f * lunge_t), glow_a);
    g_mode(G_MAX);
    g_ring(120.0f, 120.0f, r + 4.0f, 1.8f, 0.72f + 0.04f * lunge_t);
    g_ellipse(120.0f, 120.0f, r, r * shut, 0.0f, 0.96f);
    if (shut > 0.35f) {
        f32 sp_in = lerpf(0.45f, 0.40f, lunge_t), sp_out = lerpf(0.92f, 0.93f, lunge_t);
        f32 slit_h = lerpf(0.86f, 0.88f, lunge_t);
        g_mode(G_PAINT);
        for (i = 0; i < nspokes; i++) {
            f32 an = (f32)i / (f32)nspokes + urch_rot * 2.0f + rot_off;
            g_line(px + cos_turns(an) * r * sp_in, py + sin_turns(an) * r * sp_in * shut,
                   px + cos_turns(an) * r * sp_out, py + sin_turns(an) * r * sp_out * shut, 1.3f, 0.25f - 0.03f * lunge_t);
        }
        g_ellipse(px, py, slit_w, r * slit_h * shut, 0.0f, 0.0f);
        g_mode(G_MAX);
        g_disc(px - r * 0.36f, py - r * 0.36f * shut, maxf(2.6f, r * 0.085f), 1.0f);
    }
}

static SMALL void urchin_draw(const Vis *vis)
{
    f32 dt = vis->dt, t = vis->t;
    f32 ratio = vis->k[0], depth = vis->k[1], fuzz = vis->k[2], tail = vis->k[3];
    f32 mt = smooth01(vis->algo_t);
    f32 beat_p = (1.0f - vis->beat) * (1.0f - vis->beat);
    f32 tip_x[5], tip_y[5];
    f32 mod_r, idx_fm, amp_fm, R0, shut;
    f32 body_scale = 1.0f, coil_t = 0.0f, lunge_t = 0.0f, snap_jaw = 0.0f, rot_eff, egg_f = 0.0f;
    int i, j, algo = mt < 0.5f ? vis->algo_prev : vis->algo;

    if (vis->fresh) {
        urch_seen = vis->notes;
        urch_kick = urch_kickv = urch_rot = urch_rotv = urch_lev = urch_snap = 0.0f;
        urch_look[0] = urch_look[1] = urch_lookv[0] = urch_lookv[1] = 0.0f;
        urch_blink = 2.0f;
        for (i = 0; i < URCH_NECHO; i++) {
            urch_echo[i].s = 1.0f;
            urch_echo[i].life = 0.0f;
            urch_echo[i].rot = 0.0f;
        }
        for (i = 0; i < 12; i++)
            urch_bump[i] = 0.0f;
        urch_egg_seen = vis->hand;
        urch_egg_t = urch_egg_cd = urch_egg_clk = 0.0f;
        urch_egg_hi = urch_egg_n = 0;
    }

    urch_egg_clk += dt;
    if (urch_egg_cd > 0.0f)
        urch_egg_cd = maxf(0.0f, urch_egg_cd - dt);
    if (urch_egg_t > 0.0f) {
        urch_egg_t = maxf(0.0f, urch_egg_t - dt);
        urch_egg_seen = vis->hand;
        urch_egg_n = 0;
    } else if (vis->hand != urch_egg_seen) {
        urch_egg_seen = vis->hand;
        if (urch_egg_cd <= 0.0f) {
            urch_egg_ht[urch_egg_hi] = urch_egg_clk;
            urch_egg_hi = (urch_egg_hi + 1) % 6;
            if (urch_egg_n < 6)
                urch_egg_n++;
            if (urch_egg_n >= 6 && (urch_egg_clk - urch_egg_ht[urch_egg_hi]) <= 1.5f && EGGS_ON) {
                urch_egg_t = 1.50f;
                urch_egg_cd = 4.0f;
                urch_egg_n = 0;
            }
        } else {
            urch_egg_n = 0;
        }
    }

    {
        f32 want[12] = {0};
        for (i = 0; i < NVOICE; i++) {
            if (vis->v[i].on) {
                int pc = ((int)(vis->v[i].pitch + 0.5f) % 12 + 12) % 12;
                if (vis->v[i].env > want[pc])
                    want[pc] = vis->v[i].env;
            }
        }
        for (i = 0; i < 12; i++)
            urch_bump[i] += (want[i] - urch_bump[i]) * minf(1.0f, dt * (want[i] > urch_bump[i] ? 32.0f : 8.0f));
    }
    urch_lev += (sat(vis->level * 2.5f) - urch_lev) * minf(1.0f, dt * 12.0f);
    urch_snap = maxf(0.0f, urch_snap - dt * 2.8f);

    if (vis->notes != urch_seen) {
        int pc = ((int)(vis->last_pitch + 0.5f) % 12 + 12) % 12, best = 0;
        urch_seen = vis->notes;
        urch_kickv += 3.0f;
        urch_snap = 1.0f;
        urch_dir = -urch_dir;
        urch_rotv += (f32)urch_dir * 0.12f;
        for (i = 1; i < URCH_NECHO; i++)
            if (urch_echo[i].life < urch_echo[best].life)
                best = i;
        urch_echo[best].s = 1.0f;
        urch_echo[best].life = 1.0f;
        urch_echo[best].rot = 0.0f;
        urch_lookv[0] += cos_turns((f32)pc / 12.0f - 0.25f) * 18.0f;
        urch_lookv[1] += sin_turns((f32)pc / 12.0f - 0.25f) * 18.0f;
    }

    {
        f32 tx = 0.5f * sin_turns(t * 0.4166667f * 0.5f) + 0.45f * urch_lev * cos_turns((vis->last_pitch - 48.0f) / 24.0f);
        f32 ty = 0.35f * sin_turns(t * 0.4166667f + 0.2f);
        spring_z(&urch_look[0], &urch_lookv[0], clampf(tx, -0.85f, 0.85f), 14.0f, 0.55f, dt);
        spring_z(&urch_look[1], &urch_lookv[1], clampf(ty, -0.75f, 0.75f), 14.0f, 0.55f, dt);
        spring_z(&urch_kick, &urch_kickv, 0.0f, 20.0f, 0.32f, dt);
    }
    urch_rotv -= urch_rotv * minf(1.0f, dt * 2.4f);
    urch_rot = fractf(urch_rot + dt * (0.0416667f + urch_rotv));
    urch_blink -= dt;
    if (urch_blink < -0.11f)
        urch_blink = 2.0f + 3.0f * (vis->rng ? rng_f(vis->rng) : urch_hsh32((uint32_t)(maxf(0.0f, t) * 20.0f)));
    shut = (urch_blink < 0.0f && urch_lev < 0.35f) ? 0.14f : 1.0f;

    /* Hidden Easter Egg: Apex Predator Lunge */
    rot_eff = urch_rot;
    if (urch_egg_t > 0.0f) {
        egg_f = 11.0f + (1.50f - urch_egg_t) * 20.0f;
        if (egg_f <= 16.0f) {
            coil_t = smooth01((egg_f - 11.0f) / 5.0f);
            body_scale = lerpf(1.0f, 0.50f, coil_t);
            rot_eff += 0.009f * coil_t * sin_turns(egg_f * 0.35f);
            shut = 1.0f;
        } else if (egg_f <= 32.0f) {
            f32 lu = sat((egg_f - 17.0f) / 3.5f);
            f32 ov = sin_turns(sat((egg_f - 17.0f) / 5.5f) * 0.5f) * 0.24f;
            lunge_t = ease_out(lu) + ov * (1.0f - sat((egg_f - 22.0f) / 4.0f));
            body_scale = lerpf(0.50f, 2.65f, lunge_t);
            shut = 1.0f;
            if (egg_f >= 18.0f)
                snap_jaw = 0.5f - 0.5f * cos_turns(sat((egg_f - 18.0f) / 13.0f) * 2.0f);
            if (egg_f >= 18.0f && egg_f <= 24.0f) {
                f32 shk = (1.0f - (egg_f - 18.0f) / 6.0f) * 5.0f;
                g_origin(shk * sin_turns(egg_f * 0.37f), shk * cos_turns(egg_f * 0.43f));
            }
        } else if (egg_f <= 40.0f) {
            f32 ret = smooth01((egg_f - 32.0f) / 8.0f);
            lunge_t = 1.0f - ret;
            body_scale = lerpf(2.65f, 1.0f, ret);
            shut = 1.0f;
        }
    }

    /* Sleek, fierce 5-arm razor starfish geometry (smooth 5 -> 10 FM fold morph, bold negative space) */
    mod_r = 5.0f + 5.0f * smooth01((ratio - 0.24f) / 0.64f);
    idx_fm = 0.10f + depth * (0.24f + 0.16f * urch_lev);
    amp_fm = (42.0f + 16.0f * depth + 12.0f * urch_lev + 7.0f * beat_p) * body_scale;
    R0 = (72.0f + 5.0f * beat_p) * (1.0f + 0.13f * urch_kick) * body_scale;

    for (i = 0; i < URCH_N; i++) {
        f32 th = (f32)i / (f32)URCH_N;
        f32 fm = idx_fm * sin_turns(mod_r * th + t * 0.4166667f);
        f32 sh = urchin_shape(vis->algo, th, fm, depth, t);
        f32 r;
        if (mt < 1.0f)
            sh = lerpf(urchin_shape(vis->algo_prev, th, fm, depth, t), sh, mt);
        r = R0 + amp_fm * sh;
        if (fuzz > 0.12f)
            r += fuzz * fuzz * (1.2f + 1.8f * urch_lev) * sin_turns(20.0f * th + t * 2.5f) * body_scale;
        if (vis->scope && urch_lev > 0.06f) {
            int si = (vis->scope_pos + i * (SCOPE_N / URCH_N)) & (SCOPE_N - 1);
            r += vis->scope[si] * (3.0f + 9.0f * fuzz) * urch_lev;
        }
        urch_rad[i] = r;
        urch_cs[i][0] = cos_turns(th + rot_eff - 0.25f);
        urch_cs[i][1] = sin_turns(th + rot_eff - 0.25f);
    }

    for (j = 0; j < 12; j++) {
        if (urch_bump[j] > 0.02f) {
            f32 cf = fractf((f32)j / 12.0f - rot_eff + 2.0f) * (f32)URCH_N;
            int c = (int)cf;
            for (i = -10; i <= 10; i++) {
                f32 u = 1.0f - absf((f32)(c + i) - cf) / 10.0f;
                if (u > 0.0f)
                    urch_rad[((c + i) % URCH_N + URCH_N) % URCH_N] += urch_bump[j] * 24.0f * u * u * body_scale;
            }
        }
    }

    for (j = 0; j < 5; j++) {
        int idx = ((j * URCH_N) / 5) % URCH_N;
        tip_x[j] = 120.0f + urch_cs[idx][0] * urch_rad[idx];
        tip_y[j] = 120.0f + urch_cs[idx][1] * urch_rad[idx];
    }

    /* 1. TAIL shockwave echoes expanding past bezel */
    for (i = 0; i < URCH_NECHO; i++) {
        if (urch_echo[i].life <= 0.0f) continue;
        urch_echo[i].s += dt * (0.78f + 0.55f * urch_echo[i].s);
        urch_echo[i].rot += dt * 0.03f;
        urch_echo[i].life -= dt / (0.35f + 1.3f * tail);
        if (urch_echo[i].s > 3.2f)
            urch_echo[i].life = 0.0f;
        if (urch_echo[i].life > 0.02f) {
            f32 cd = cos_turns(-urch_echo[i].rot), sd = sin_turns(-urch_echo[i].rot);
            for (j = 0; j < URCH_N; j++) {
                urch_pts[2 * j] = 120.0f + (urch_cs[j][0] * cd - urch_cs[j][1] * sd) * urch_rad[j] * urch_echo[i].s;
                urch_pts[2 * j + 1] = 120.0f + (urch_cs[j][1] * cd + urch_cs[j][0] * sd) * urch_rad[j] * urch_echo[i].s;
            }
            g_poly(urch_pts, URCH_N, 1, 1.8f, 0.58f * urch_echo[i].life * urch_echo[i].life);
        }
    }

    if (coil_t > 0.02f) {
        g_ring(120.0f, 120.0f, lerpf(118.0f, 38.0f, coil_t), 2.2f, 0.75f * coil_t);
        g_ring(120.0f, 120.0f, lerpf(134.0f, 48.0f, coil_t), 1.2f, 0.45f * coil_t);
    }

    /* 2. Inner skeletal harmonic rib(s) + 5 flexing barbed tendrils (0..240) */
    for (i = 0; i < URCH_N; i++) {
        urch_pts[2 * i] = 120.0f + urch_cs[i][0] * urch_rad[i] * 0.70f;
        urch_pts[2 * i + 1] = 120.0f + urch_cs[i][1] * urch_rad[i] * 0.70f;
    }
    g_poly(urch_pts, URCH_N, 1, 1.4f + 0.8f * lunge_t, 0.36f + 0.22f * tail + 0.25f * lunge_t);
    if (tail > 0.25f || lunge_t > 0.1f) {
        f32 sc2 = 0.50f;
        for (i = 0; i < URCH_N; i++) {
            urch_pts[2 * i] = 120.0f + urch_cs[i][0] * urch_rad[i] * sc2;
            urch_pts[2 * i + 1] = 120.0f + urch_cs[i][1] * urch_rad[i] * sc2;
        }
        g_poly(urch_pts, URCH_N, 1, 1.1f + 0.8f * lunge_t, maxf(0.24f * (tail - 0.25f), 0.55f * lunge_t));
    }

    for (j = 0; j < 5; j++) {
        f32 bx = tip_x[j], by = tip_y[j];
        f32 dx = bx - 120.0f, dy = by - 120.0f;
        f32 il = rsqrtf(dx * dx + dy * dy + 1e-4f);
        f32 ux = dx * il, uy = dy * il, px = -uy, py = ux;
        f32 lash[2 * 10];
        f32 lash_len = lerpf(152.0f, 68.0f, coil_t) * lerpf(1.0f, 1.85f, lunge_t);
        for (i = 0; i < 10; i++) {
            f32 u = (f32)i / 9.0f;
            f32 r = lerpf(28.0f * body_scale, lash_len, u);
            f32 whip = (6.0f + 14.0f * depth + 12.0f * urch_lev) * u * u * sin_turns(u * 1.3f - t * 0.833f + (f32)j * 0.2f);
            lash[2 * i] = 120.0f + ux * r + px * whip;
            lash[2 * i + 1] = 120.0f + uy * r + py * whip;
        }
        g_poly(lash, 10, 0, 2.3f + 0.8f * lunge_t, 0.72f + 0.28f * urch_lev);
        if (algo == 5) {                         /* GLASS: crystalline pentagram chord links */
            int k2 = (j + 2) % 5;
            g_line(tip_x[j], tip_y[j], tip_x[k2], tip_y[k2], 1.1f, 0.24f + 0.20f * urch_lev);
        }
    }

    g_mode(G_ADD);
    g_glow(120.0f, 120.0f, (88.0f + 22.0f * urch_lev) * (1.0f + 0.7f * lunge_t),
           0.16f + 0.18f * urch_lev + 0.12f * beat_p + 0.18f * lunge_t);
    g_mode(G_MAX);
    for (i = 0; i < URCH_N; i++) {
        urch_pts[2 * i] = 120.0f + urch_cs[i][0] * urch_rad[i];
        urch_pts[2 * i + 1] = 120.0f + urch_cs[i][1] * urch_rad[i];
    }
    g_poly(urch_pts, URCH_N, 1, 3.2f + 1.0f * lunge_t, 1.0f);

    /* Predator snapping mandibles & fangs during glass lunge */
    if (lunge_t > 0.08f) {
        f32 jaw_open = lerpf(0.088f, 0.022f, snap_jaw);
        f32 jaw_reach = lerpf(112.0f, 54.0f, lunge_t * 0.72f + snap_jaw * 0.28f);
        for (j = 0; j < 5; j++) {
            f32 base_ang = (f32)j * 0.2f - 0.25f + rot_eff + 0.1f;
            int side;
            for (side = -1; side <= 1; side += 2) {
                f32 a_base = base_ang + (f32)side * (0.070f + jaw_open * 0.45f);
                f32 a_mid  = base_ang + (f32)side * (0.048f + jaw_open * 0.32f);
                f32 a_tip  = base_ang + (f32)side * (0.010f + jaw_open * 0.14f);
                f32 r_outer = 158.0f, r_mid = 106.0f, r_tip = jaw_reach;
                f32 ox = 120.0f + cos_turns(a_base) * r_outer;
                f32 oy = 120.0f + sin_turns(a_base) * r_outer;
                f32 mx = 120.0f + cos_turns(a_mid)  * r_mid;
                f32 my = 120.0f + sin_turns(a_mid)  * r_mid;
                f32 tx = 120.0f + cos_turns(a_tip)  * r_tip;
                f32 ty = 120.0f + sin_turns(a_tip)  * r_tip;
                f32 ix = 120.0f + cos_turns(a_base - (f32)side * 0.032f) * (r_outer - 22.0f);
                f32 iy = 120.0f + sin_turns(a_base - (f32)side * 0.032f) * (r_outer - 22.0f);
                g_mode(G_PAINT);
                urch_quad_fill(ox, oy, mx, my, tx, ty, ix, iy, 0.0f);
                g_mode(G_MAX);
                urch_quad_fillv(ox, oy, mx, my, tx, ty, ix, iy,
                                minf(oy, ty), 0.35f * lunge_t, maxf(oy, ty), 0.78f * lunge_t);
                g_line(ox, oy, mx, my, 2.8f, sat(lunge_t));
                g_line(mx, my, tx, ty, 3.2f, sat(lunge_t));
                g_line(tx, ty, ix, iy, 2.4f, sat(0.90f * lunge_t));
                for (i = 1; i <= 2; i++) {
                    f32 u = (f32)i / 3.0f;
                    f32 fx0 = lerpf(tx, ix, u), fy0 = lerpf(ty, iy, u);
                    f32 fnx = fx0 - cos_turns(base_ang) * (12.0f * lunge_t);
                    f32 fny = fy0 - sin_turns(base_ang) * (12.0f * lunge_t);
                    g_line(fx0, fy0, fnx, fny, 2.2f, lunge_t);
                }
            }
            if (snap_jaw > 0.70f) {
                f32 sx = 120.0f + cos_turns(base_ang) * (jaw_reach + 2.0f);
                f32 sy = 120.0f + sin_turns(base_ang) * (jaw_reach + 2.0f);
                urch_draw_bolt(sx - 12.0f, sy - 12.0f, sx + 12.0f, sy + 12.0f, 1.8f, (snap_jaw - 0.70f) * 3.3f, 8.0f,
                               (uint32_t)((int)egg_f * 53 + j * 19));
            }
        }
        if (egg_f >= 18.0f && egg_f <= 31.0f) {
            f32 imp_u = fractf((egg_f - 18.0f) / 7.0f);
            f32 imp_r = 45.0f + imp_u * 126.0f;
            f32 imp_a = (1.0f - imp_u) * 0.78f;
            g_ring(120.0f, 120.0f, imp_r, 2.2f, imp_a);
        }
    }

    /* 3. Clean High-Voltage FUZZ Corona Arcs Snapping Between Barb Tips */
    {
        f32 arc_str = sat(fuzz * 0.80f + urch_snap * 0.80f + urch_lev * 0.40f + (algo == 7 ? 0.22f : 0.0f));
        if (arc_str > 0.22f) {
            uint32_t seed = (uint32_t)(maxf(0.0f, t) * 20.0f) * 7919u + 131u;
            g_mode(G_ADD);
            for (j = 0; j < 5; j++) {
                int k2 = (j + 1) % 5;
                f32 ax = tip_x[j], ay = tip_y[j], bx = tip_x[k2], by = tip_y[k2];
                f32 dx = bx - ax, dy = by - ay, px = -dy, py = dx, il = rsqrtf(dx * dx + dy * dy + 1.0f);
                f32 bolt[2 * 9];
                if (urch_hsh32(seed + (uint32_t)j * 17u) > 0.25f + 0.55f * arc_str) continue;
                px *= il; py *= il;
                for (i = 0; i < 9; i++) {
                    f32 u = (f32)i / 8.0f;
                    f32 jag = (i == 0 || i == 8) ? 0.0f : (urch_hsh32(seed + (uint32_t)(j * 31 + i)) - 0.5f) * (16.0f + 22.0f * fuzz);
                    bolt[2 * i] = lerpf(ax, bx, u) + px * jag;
                    bolt[2 * i + 1] = lerpf(ay, by, u) + py * jag;
                }
                g_poly(bolt, 9, 0, 1.8f + 1.5f * urch_snap, 0.90f * arc_str);
            }
            g_mode(G_MAX);
        }
    }

    /* 4. Watching Vertical Slit-Eye Core */
    {
        f32 r = (27.0f + 4.0f * urch_kick) * lerpf(1.0f, 0.72f, coil_t) * lerpf(1.0f, 2.75f, lunge_t);
        f32 look_scale = (coil_t > 0.05f || lunge_t > 0.05f) ? 0.15f : 1.0f;
        f32 px = 120.0f + urch_look[0] * 7.0f * look_scale;
        f32 py = 120.0f + urch_look[1] * 6.0f * look_scale;
        f32 slit_w = 2.4f + 4.8f * (1.0f - urch_lev) + (algo == 3 ? 1.6f * urch_lev : 0.0f);
        if (coil_t > 0.0f)
            slit_w = lerpf(slit_w, 1.3f, coil_t);
        if (lunge_t > 0.0f)
            slit_w = lerpf(slit_w, 10.5f - 6.8f * snap_jaw, lunge_t);
        urchin_eye(r, px, py, slit_w, shut,
                   0.30f + 0.24f * urch_lev + 0.18f * urch_snap + 0.40f * lunge_t,
                   lunge_t > 0.3f ? 24 : 12, lunge_t * 0.12f, lunge_t);
        if (lunge_t > 0.4f) {
            g_mode(G_MAX);
            g_ring(120.0f, 120.0f, r + 10.0f, 2.0f, 0.75f * lunge_t);
            g_arc(120.0f, 120.0f, r + 16.0f, 0.05f, 0.42f, 1.8f, 0.65f * lunge_t);
            g_arc(120.0f, 120.0f, r + 16.0f, 0.55f, 0.92f, 1.8f, 0.65f * lunge_t);
        }
    }
    g_origin(0.0f, 0.0f);
}

const InstDef inst_urchin = {
    "ELEKTRIK URCHIN",
    {255, 96, 64},
    {"RATIO", "DEPTH", "BASE-W", "DRIVE"},
    {"FM TONE", "FM BASS", "DUB CHORD", "ACID FM", "FM BRASS", "FM BELL", "FM CHAOS", "FM COMB", "FM SWARM"},
    {{20, 45, 50, 22}, 0, {0, 40, 60, 30}, {0, 55, 0, 0}, {18, 3, 20, 50}, {0, 3, 1, 60}, {0, 0, 0}},
    0.26f,
    urchin_block, urchin_note, urchin_render, urchin_post, urchin_draw,
};
