/* SPDX-License-Identifier: GPL-3.0-only
 * M11: BOB STAB — 5-Mode Chord Stab Synthesizer (core/mach_stab.c).
 *
 * Modes:
 *   0 DUB MIN7     — 4 PolyBLEP saw+pulse, -12 sine sub, liquid 24 dB zdf_ladder4, drv_tape
 *   1 DETROIT CHRD — Velvet swell, Mid/Side spread, warm tri+saw + silky +12 top air, hybrid 12+24 dB
 *   2 RAVE STAB    — 8-osc stereo-paired detuned saws + Hoover PWM + 28 ms pitch snap + drv_diode
 *   3 DUB ORGAN    — Phase-aligned drawbar sine/tri stack + 4 ms HP key-click + resonant LP/BP bite
 *   4 UKG BRASS    — 2-step UKG saw+2:1 FM brass chord stab + 18 ms lip snap + stereo horn spread
 *
 * Controls:
 *   SRC: K1 SHAPE (12 chord voicings), K2 CUTOFF, K3 RESO, K4 DECAY (35 ms..1.40 s)
 *   AMP: K1 ATK (0.5..120 ms), K2 SUB (-12 mono sub), K3 STEREO (Mid/Side width), K4 DRIVE
 *
 * Voice scratch layout (0 B extra per-voice SRAM):
 *   ph[0..3]   : 4 primary chord oscillator phases (turns 0..1)
 *   ph[4]      : -12 sub-octave sine phase
 *   ph[5]      : Hoover PWM LFO phase
 *   s[0..3]    : 4-pole zdf_ladder4 state (Mid)
 *   s[4..5]    : 2-pole SVF state (Side)
 *   s[6]       : internal amplitude envelope aenv (1 -> 0)
 *   s[7]       : internal filter envelope fenv (1 -> 0)
 *   s[8]       : transient / pitch-snap / lip-snap envelope tenv (1 -> 0)
 *   s[9]       : attack ramp atk_env (0 -> 1)
 *   s[10..13]  : 4 secondary phases (RAVE +detuned saws, UKG 2:1 FM mods, DETROIT +12 air / spread, ORGAN 2x/3x)
 *   s[14]      : key-click / transient 1-pole HP state
 *   s[15]      : dynamic velocity scale (0.65 + 0.50 * vel)
 *   s[16]      : smoothed ladder cutoff g (eliminates block zipper)
 *   s[17]      : live envelope level readout for eng_voice_level()
 *   u[0]       : deterministic per-note PRNG state (key-click / brassy snap)
 *   u[1]       : bit 0 = accent (vel >= 115), bits 1..4 = latched chord index (0..11)
 *   u[2]       : packed live AMP strip [atk | (sub<<8) | (stereo<<16) | (drive<<24)] from Core-0 voice_ready() */
#include "mach_stab.h"
#include "dsp.h"

/* 12 Producer Chord Voicings in hot SRAM (48 B) for zero-wait Core-2 reads */
static const int8_t STAB_CHORDS[STAB_NCHORDS][4] H1_HOT = {
    { 0,  3,  7, 12}, /*  0: MIN      */
    { 0,  3,  7, 10}, /*  1: MIN7     */
    { 0,  3,  7, 14}, /*  2: MIN9     */
    { 0,  4,  7, 11}, /*  3: MAJ7     */
    { 0,  2,  7, 12}, /*  4: SUS2     */
    { 0,  5,  7, 12}, /*  5: SUS4     */
    { 0,  7, 12, 19}, /*  6: 5TH+8    */
    { 3,  7, 10, 14}, /*  7: JAZZ9    */
    {-5, -2,  0,  3}, /*  8: MIN7 INV (2nd-inv dub house) */
    {-2,  2,  3,  7}, /*  9: MIN9 INV */
    { 0,  4,  7, 14}, /* 10: MAJ9     */
    { 0,  4, 10, 14}, /* 11: DOM9     */
};

/* Fast semitone ratio lookup for chord intervals -5..+19 (1 mtof() per block instead of 9!) */
static const f32 STAB_SEMI[25] H1_HOT = {
    0.7491535f, 0.7937005f, 0.8408964f, 0.8908987f, 0.9438743f,
    1.0000000f, 1.0594631f, 1.1224620f, 1.1892071f, 1.2599210f,
    1.3348399f, 1.4142136f, 1.4983071f, 1.5874011f, 1.6817928f,
    1.7817974f, 1.8877486f, 2.0000000f, 2.1189262f, 2.2449241f,
    2.3784142f, 2.5198421f, 2.6696797f, 2.8284271f, 2.9966142f
};
/* Precomputed linear detune factors in hot SRAM (eliminates 8 extra mtof() calls per block!) */
static const f32 STAB_DET_SUB_M[4] H1_HOT = { 0.99683f, 1.00260f, 0.99769f, 1.00376f };
static const f32 STAB_DET_DET_M[4] H1_HOT = { 1.00446f, 0.99637f, 1.00324f, 0.99476f };
static const f32 STAB_DET_UKG_M[4] H1_HOT = { 0.99572f, 1.00352f, 0.99689f, 1.00508f };
static const f32 STAB_DET_RV_LO[4] H1_HOT = { 0.99194f, 0.98994f, 0.99108f, 0.98851f };
static const f32 STAB_DET_RV_HI[4] H1_HOT = { 1.00812f, 1.01016f, 1.00900f, 1.01162f };

static const char *const STAB_NAMES[STAB_COUNT] = {
    "DUB MIN7", "DETROIT CHRD", "RAVE STAB", "DUB ORGAN", "UKG BRASS"
};

static const char *const STAB_CHORD_NAMES[STAB_NCHORDS] = {
    "MIN", "MIN7", "MIN9", "MAJ7", "SUS2", "SUS4",
    "5TH+8", "JAZZ9", "MIN7 INV", "MIN9 INV", "MAJ9", "DOM9"
};

static const uint8_t STAB_DEF_SRC[STAB_COUNT][4] = {
    /* SHAPE, CUTOFF, RESO, DECAY */
    {  9, 44, 48, 56 }, /* 0: DUB MIN7     (MIN7) */
    { 73, 48, 42, 68 }, /* 1: DETROIT CHRD (MIN7 INV) */
    {  0, 62, 54, 44 }, /* 2: RAVE STAB    (MIN) */
    {  9, 56, 38, 46 }, /* 3: DUB ORGAN    (MIN7) */
    { 18, 58, 50, 42 }, /* 4: UKG BRASS    (MIN9) */
};

static const uint8_t STAB_DEF_AMP[STAB_COUNT][4] = {
    /* ATK, SUB, STEREO, DRIVE */
    {  4, 48, 36, 38 }, /* 0: DUB MIN7 */
    { 18, 36, 78, 30 }, /* 1: DETROIT CHRD */
    {  0, 32, 86, 68 }, /* 2: RAVE STAB */
    {  0, 26, 44, 42 }, /* 3: DUB ORGAN */
    {  0, 38, 74, 52 }, /* 4: UKG BRASS */
};

static const uint8_t STAB_COSTS[STAB_COUNT] = { 14u, 13u, 14u, 14u, 14u };

SMALL int stab_chord_of(int v)
{
    int c = (iclamp(v, 0, 100) * STAB_NCHORDS) / 101;
    return iclamp(c, 0, STAB_NCHORDS - 1);
}

SMALL int stab_chord_knob(int c)
{
    c = iclamp(c, 0, STAB_NCHORDS - 1);
    return (c * 100 + 5) / (STAB_NCHORDS - 1);
}

SMALL const char *stab_name(int algo)
{
    return STAB_NAMES[(uint32_t)algo < STAB_COUNT ? algo : 0];
}

SMALL const char *stab_chord_name(int c)
{
    return STAB_CHORD_NAMES[(uint32_t)c < STAB_NCHORDS ? c : 0];
}

SMALL const int8_t *stab_chord_notes(int c)
{
    return STAB_CHORDS[(uint32_t)c < STAB_NCHORDS ? c : 0];
}

SMALL const char *stab_src_text(int algo, int k, int v)
{
    (void)algo;
    if (k == 0) return stab_chord_name(stab_chord_of(v));
    return "";
}

SMALL int stab_src_turn(int algo, int k, int v, int d)
{
    (void)algo;
    if (k != 0) return -1;
    return stab_chord_knob(iclamp(stab_chord_of(v) + (d > 0) - (d < 0), 0, STAB_NCHORDS - 1));
}

SMALL void stab_strip(TrackStrip *ts, int algo)
{
    int k, a = (uint32_t)algo < STAB_COUNT ? algo : 0;
    for (k = 0; k < 4; k++) {
        ts->src[k] = STAB_DEF_SRC[a][k];
        ts->amp[k] = STAB_DEF_AMP[a][k];
    }
}

SMALL uint8_t stab_cost(int algo)
{
    return STAB_COSTS[(uint32_t)algo < STAB_COUNT ? algo : 0];
}

SMALL f32 stab_level(const Voice *v)
{
    return v->s[17];
}

SMALL static void stab_note(Voice *v, const Blk *b)
{
    int mode = (uint32_t)b->algo < STAB_COUNT ? b->algo : 0;
    int ci = stab_chord_of((int)(b->k[0] * 100.0f + 0.5f));
    int acc = (v->vel >= 115u) ? 1 : 0;
    f32 vf = (f32)v->vel * (1.0f / 127.0f);
    uint32_t seed = (uint32_t)(v->r1 * 2147483000.0f) ^ (v->serial * 2654435761u) ^ 0xA341316Cu;
    int j;

    if (!seed) seed = 0x13579BDFu;
    v->u[0] = seed;
    v->u[1] = (uint32_t)(acc | ((ci & 15) << 1));

    /* Phase initialization: phase-aligned for ORGAN punch; gently staggered for lush analog chords */
    if (mode == STAB_ORGAN) {
        for (j = 0; j < 4; j++) { v->ph[j] = 0.0f; v->s[10 + j] = 0.0f; }
    } else {
        for (j = 0; j < 4; j++) {
            v->ph[j] = fractf(v->r1 * (0.37f + 0.21f * (f32)j) + 0.17f * (f32)j);
            v->s[10 + j] = fractf(v->r2 * (0.43f + 0.19f * (f32)j) + 0.53f * (f32)j);
        }
    }
    v->ph[4] = 0.0f;
    v->ph[5] = v->r2;

    for (j = 0; j < 6; j++) v->s[j] = 0.0f;
    v->s[6] = 1.0f;                              /* aenv */
    v->s[7] = 1.0f;                              /* fenv */
    v->s[8] = 1.0f;                              /* tenv (pitch/lip/click snap) */
    v->s[9] = 0.0f;                              /* atk_env */
    v->s[14] = 0.0f;                             /* click HPF */
    v->s[15] = 0.65f + 0.50f * vf;               /* dynamic velocity scale */
    v->s[16] = -1.0f;                            /* uninitialized ladder g */
    v->s[17] = 1.0f;                             /* live level readout */
}

/* Fast triangle & zero-divide PolyBLEP (precomputed 1/dt kills all osc fdiv.s!) */
H1_INL f32 stab_tri(f32 p)
{
    return p < 0.5f ? (4.0f * p - 1.0f) : (3.0f - 4.0f * p);
}
H1_INL f32 stab_blep(f32 t, f32 dt, f32 inv_dt)
{
    if (t < dt) {
        t *= inv_dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) * inv_dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}
H1_INL f32 stab_saw(f32 ph, f32 dt, f32 inv_dt)
{
    return 2.0f * ph - 1.0f - stab_blep(ph, dt, inv_dt);
}

/* Hot .c1_text Core-2 safe DSP renderer (-O2): writes Mid -> out[n], Side -> eng_vside[slot][n]
 * Zero hardware float divides inside the 32-sample loop (full 44.1 kHz, zero quality loss!). */
static __attribute__((noinline)) H1_RAM_DSP void stab_render(Voice *v, const Blk *b, f32 *out, int n)
{
    const int mode = (uint32_t)b->algo < STAB_COUNT ? b->algo : 0;
    const int acc = (int)(v->u[1] & 1u);
    const int ci = (int)((v->u[1] >> 1) & 15u);
    const int8_t *ch = STAB_CHORDS[ci < STAB_NCHORDS ? ci : 1];
    const uint32_t ap = v->u[2];
    const f32 atk_k   = (f32)(ap & 0xFFu) * 0.01f;
    const f32 sub_k   = (f32)((ap >> 8) & 0xFFu) * 0.01f;
    const f32 ste_k   = (f32)((ap >> 16) & 0xFFu) * 0.01f;
    const f32 drv_k   = (f32)((ap >> 24) & 0xFFu) * 0.01f;
    const f32 cut_k   = sat(b->k[1]);
    const f32 res_k   = sat(b->k[2]);
    const f32 dec_k   = sat(b->k[3]);
    const f32 isr     = b->isr;
    const f32 vel_s   = v->s[15];
    const f32 vel_amp = (0.60f + 0.40f * ((f32)v->vel * (1.0f / 127.0f))) * (acc ? 1.12f : 1.0f);
    const int vslot   = eng_vside_slot[v->idx];
    f32 *side_out     = vslot >= 0 ? eng_vside[vslot] : 0;

    /* Precompute block-rate envelopes (fixed constants for t_mul & rel_mul save 2 exp2fx() per block!) */
    f32 dec_sec = 0.035f * exp2fx(dec_k * 5.3219f);          /* 35 ms .. 1.40 s */
    f32 fdec_sec = dec_sec * (mode == STAB_RAVE ? 0.42f : mode == STAB_UKG_BRASS ? 0.46f : 0.58f);
    f32 a_mul = exp2fx(-1.442695f * isr / dec_sec);
    f32 f_mul = exp2fx(-1.442695f * isr / maxf(fdec_sec, 0.018f));
    f32 t_mul = mode == STAB_RAVE ? 0.99919f : mode == STAB_UKG_BRASS ? 0.99874f : 0.99497f;
    f32 atk_ms = (mode == STAB_DETROIT ? 0.009f : 0.0018f) + atk_k * atk_k * 0.120f;
    f32 atk_inc = isr / maxf(atk_ms, 0.0018f);

    f32 base_note = clampf(v->pitch + b->bend, 18.0f, 102.0f);
    f32 dt0[4], dt1[4], inv_dt0[4], inv_dt1[4], dt_sub;
    f32 aenv = v->s[6], fenv = v->s[7], tenv = v->s[8], a_ramp = v->s[9];
    f32 l_s[4], sv_l = v->s[4], sv_b = v->s[5];
    f32 ph[4], ph2[4], ph_sub = v->ph[4], ph_lfo = v->ph[5];
    f32 click_lp = v->s[14];
    uint32_t rng = v->u[0];
    f32 ste_w, drv_g, drv_comp, res_lad, fc_base, fc_env_span;
    f32 sv_f = 0.0f, sv_q = 0.5f;
    f32 g_mid, g_tgt, G_cur, dG, inv_den, dinv_den;
    f32 mid_out_g, side_out_g, sub_g;
    int i, j;

    if (!v->gate && a_mul > 0.99970f) a_mul = 0.99970f;      /* crisp 75 ms release when gate lifts */

    /* Single mtof() per block -> 4 chord tones via STAB_SEMI[] + precomputed 1/dt (zero osc fdiv.s!) */
    {
        f32 pitch_snap = 0.0f;
        f32 f_root;
        if (mode == STAB_RAVE)           pitch_snap = 1.65f * tenv;
        else if (mode == STAB_UKG_BRASS) pitch_snap = 0.65f * tenv;
        f_root = mtof(base_note + pitch_snap) * isr;
        dt_sub = f_root * 0.5f;
        for (j = 0; j < 4; j++) {
            f32 fn = f_root * STAB_SEMI[iclamp((int)ch[j] + 5, 0, 24)];
            if (mode == STAB_RAVE) {
                dt0[j] = fn * STAB_DET_RV_LO[j];
                dt1[j] = fn * STAB_DET_RV_HI[j];
            } else if (mode == STAB_UKG_BRASS) {
                dt0[j] = fn * STAB_DET_UKG_M[j];
                dt1[j] = dt0[j] * 2.0f;
            } else if (mode == STAB_DETROIT) {
                dt0[j] = fn * STAB_DET_SUB_M[j];
                dt1[j] = (j == 3) ? (dt0[j] * 2.0f) : (fn * STAB_DET_DET_M[j]);
            } else if (mode == STAB_ORGAN) {
                dt0[j] = fn;
                dt1[j] = fn * (j & 1 ? 3.0f : 2.0f);
            } else {
                dt0[j] = fn * STAB_DET_SUB_M[j];
                dt1[j] = dt0[j];
            }
            if (dt0[j] > 0.45f) dt0[j] = 0.45f;
            if (dt1[j] > 0.45f) dt1[j] = 0.45f;
            inv_dt0[j] = (mode != STAB_ORGAN && dt0[j] > 1.0e-7f) ? (1.0f / dt0[j]) : 0.0f;
            inv_dt1[j] = (mode == STAB_RAVE && dt1[j] > 1.0e-7f)  ? (1.0f / dt1[j]) : 0.0f;
            ph[j] = v->ph[j];
            ph2[j] = v->s[10 + j];
        }
    }

    for (j = 0; j < 4; j++) l_s[j] = v->s[j];

    /* Stereo width (with +15% accent bloom) & dynamic drive */
    ste_w = clampf(ste_k * (acc ? 1.15f : 1.0f), 0.0f, 1.15f) * 0.62f;
    if (!side_out) ste_w = 0.0f;
    else v->flags2 |= VF2_STEREO;

    {
        f32 d_eff = clampf(drv_k * (0.78f + 0.32f * vel_s) + (acc ? 0.14f : 0.0f), 0.0f, 1.25f);
        drv_g = 1.0f + d_eff * (mode == STAB_RAVE ? 3.2f : mode == STAB_UKG_BRASS ? 2.5f : 2.0f);
        drv_comp = 1.0f / (1.0f + 0.34f * (drv_g - 1.0f));
    }
    mid_out_g  = vel_amp * 1.06f;
    side_out_g = (0.95f + 0.55f * drv_k) * ste_w * vel_amp * 0.85f;
    sub_g      = sub_k > 0.01f ? (sub_k * 0.42f) : 0.0f;

    /* Block-rate target filter cutoff & zero-divide ladder coefficients (kills 64 fdiv.s/voice/block!) */
    fc_base = 110.0f * exp2fx(cut_k * 6.80f);
    fc_env_span = (mode == STAB_RAVE ? 6800.0f : mode == STAB_UKG_BRASS ? 6200.0f :
                   mode == STAB_ORGAN ? 4200.0f : 5200.0f) * vel_s * (acc ? 1.18f : 1.0f);
    res_lad = clampf(res_k * 3.55f + (acc ? 0.18f : 0.0f), 0.0f, 3.72f);

    {
        f32 fc_now = clampf(fc_base + fc_env_span * fenv * fenv, 80.0f, 15500.0f);
        f32 x_cut = clampf(fc_now * isr, 0.0018f, 0.38f);
        f32 G0, G1, G0_2, G1_2, id0, id1, inv_n = 1.0f / (f32)n;
        g_tgt = tanfx(H1_PI * x_cut);
        g_mid = v->s[16] >= 0.0f ? v->s[16] : g_tgt;
        G0 = g_mid / (1.0f + g_mid);
        G1 = g_tgt / (1.0f + g_tgt);
        G0_2 = G0 * G0;
        G1_2 = G1 * G1;
        id0 = 1.0f / (1.0f + res_lad * G0_2 * G0_2);
        id1 = 1.0f / (1.0f + res_lad * G1_2 * G1_2);
        G_cur = G0;
        dG = (G1 - G0) * inv_n;
        inv_den = id0;
        dinv_den = (id1 - id0) * inv_n;
        if (side_out) {
            sv_f = minf(0.82f, 2.0f * tsin(0.5f * x_cut));
            sv_q = maxf(0.28f, 1.0f - res_k * 0.65f);
        }
    }

    /* Sample loop: 32 samples, pure SRAM, -O2 optimized, ZERO hardware divides! */
    for (i = 0; i < n; i++) {
        f32 mid = 0.0f, sid = 0.0f;
        f32 y4, y_mid, y_sid, env_now;

        if (a_ramp < 1.0f) {
            a_ramp += atk_inc;
            if (a_ramp > 1.0f) a_ramp = 1.0f;
        }
        env_now = aenv * a_ramp;
        aenv *= a_mul;
        fenv *= f_mul;
        tenv *= t_mul;

        if (mode == STAB_DUB_MIN7) {
            /* Exact algebraic merge of saw_bl*0.68 + pulse_bl(0.42)*0.32: shares p=0 blep, 0 divides! */
            for (j = 0; j < 4; j++) {
                f32 p = ph[j], d = dt0[j], id = inv_dt0[j];
                f32 p2 = p + 0.58f;
                f32 osc;
                if (p2 >= 1.0f) p2 -= 1.0f;
                osc = 1.36f * p - 0.6288f + (p < 0.42f ? 0.32f : -0.32f)
                    - 0.36f * stab_blep(p, d, id) - 0.32f * stab_blep(p2, d, id);
                p += d;
                if (p >= 1.0f) p -= 1.0f;
                ph[j] = p;
                mid += osc;
                sid += (j & 1) ? -osc : osc;
            }
            mid *= 0.25f;
            sid *= 0.25f;
        } else if (mode == STAB_DETROIT) {
            for (j = 0; j < 4; j++) {
                f32 p = ph[j], d = dt0[j], id = inv_dt0[j], p2 = ph2[j], d2 = dt1[j];
                f32 o1 = stab_saw(p, d, id) * 0.52f + stab_tri(p) * 0.48f;
                f32 o2 = (j == 3) ? (tsin(p2) * 0.34f) : (stab_tri(p2) * 0.42f);
                p += d;   if (p >= 1.0f) p -= 1.0f;
                p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
                ph[j] = p; ph2[j] = p2;
                mid += o1 + o2 * 0.45f;
                sid += ((j & 1) ? -o1 : o1) * 0.72f + ((j & 1) ? o2 : -o2) * 0.65f;
            }
            mid *= 0.23f;
            sid *= 0.24f;
        } else if (mode == STAB_RAVE) {
            f32 pwm_lfo = 0.5f + 0.22f * tsin(ph_lfo);
            ph_lfo += 5.4f * isr;
            if (ph_lfo >= 1.0f) ph_lfo -= 1.0f;
            for (j = 0; j < 4; j++) {
                f32 p = ph[j], d = dt0[j], id = inv_dt0[j], p2 = ph2[j], d2 = dt1[j], id2 = inv_dt1[j];
                f32 sL = stab_saw(p, d, id);
                f32 sR = stab_saw(p2, d2, id2);
                if (j == 0) {
                    f32 pw = p + 1.0f - pwm_lfo;
                    f32 sq;
                    if (pw >= 1.0f) pw -= 1.0f;
                    sq = (p < pwm_lfo ? 1.0f : -1.0f) + stab_blep(p, d, id) - stab_blep(pw, d, id) - (2.0f * pwm_lfo - 1.0f);
                    sL = sL * 0.68f + sq * 0.32f;
                }
                p += d;   if (p >= 1.0f) p -= 1.0f;
                p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
                ph[j] = p; ph2[j] = p2;
                mid += (sL + sR) * 0.5f;
                sid += (sL - sR) * 0.88f;
            }
            mid *= 0.26f;
            sid *= 0.26f;
            if (tenv > 0.08f) {
                f32 nz = noise_s(&rng);
                click_lp += (nz - click_lp) * 0.25f;
                mid += (nz - click_lp) * tenv * tenv * (acc ? 0.38f : 0.22f);
            }
        } else if (mode == STAB_ORGAN) {
            for (j = 0; j < 4; j++) {
                f32 p = ph[j], d = dt0[j], p2 = ph2[j], d2 = dt1[j];
                f32 fnd = tsin(p) * 0.66f + stab_tri(p) * 0.34f;
                f32 hrm = tsin(p2) * (j & 1 ? 0.28f : 0.38f);
                f32 osc = fnd + hrm;
                p += d;   if (p >= 1.0f) p -= 1.0f;
                p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
                ph[j] = p; ph2[j] = p2;
                mid += osc;
                sid += (j & 1) ? -osc : osc;
            }
            mid *= 0.25f;
            sid *= 0.25f;
            if (tenv > 0.02f) {
                f32 nz = noise_s(&rng);
                click_lp += (nz - click_lp) * 0.14f;
                mid += (nz - click_lp) * tenv * (acc ? 0.52f : 0.34f);
            }
        } else {
            f32 fm_idx = (0.14f + 0.34f * tenv + 0.18f * fenv) * (acc ? 1.18f : 1.0f);
            for (j = 0; j < 4; j++) {
                f32 p = ph[j], d = dt0[j], id = inv_dt0[j], p2 = ph2[j], d2 = dt1[j];
                f32 fm_horn = tsin(p + fm_idx * tsin(p2));
                f32 brass = stab_saw(p, d, id) * 0.56f + fm_horn * 0.44f;
                p += d;   if (p >= 1.0f) p -= 1.0f;
                p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
                ph[j] = p; ph2[j] = p2;
                mid += brass;
                sid += (j & 1) ? -brass : brass;
            }
            mid *= 0.26f;
            sid *= 0.26f;
            if (tenv > 0.05f) {
                f32 nz = noise_s(&rng);
                click_lp += (nz - click_lp) * 0.22f;
                mid += (nz - click_lp) * tenv * (acc ? 0.28f : 0.16f);
            }
        }

        if (sub_g > 0.0f) {
            mid += tsin(ph_sub) * sub_g;
            ph_sub += dt_sub;
            if (ph_sub >= 1.0f) ph_sub -= 1.0f;
        }

        /* Zero-divide 4-pole ZDF transistor ladder (exact TPT math, pre-interpolated G & inv_den) */
        {
            f32 G = G_cur, G2 = G * G, G3 = G2 * G;
            f32 S = G3 * l_s[0] + G2 * l_s[1] + G * l_s[2] + l_s[3];
            f32 u = tanh_fast((mid - res_lad * S) * inv_den);
            f32 vv, yy;
            vv = (u - l_s[0]) * G;  yy = vv + l_s[0]; l_s[0] = yy + vv;
            vv = (yy - l_s[1]) * G; yy = vv + l_s[1]; l_s[1] = yy + vv;
            vv = (yy - l_s[2]) * G; yy = vv + l_s[2]; l_s[2] = yy + vv;
            vv = (yy - l_s[3]) * G; y4 = vv + l_s[3]; l_s[3] = y4 + vv;
            G_cur += dG;
            inv_den += dinv_den;
        }
        if (mode == STAB_DETROIT)        y_mid = 0.22f * l_s[1] + 0.78f * y4;
        else if (mode == STAB_RAVE)      y_mid = 0.28f * l_s[1] + 0.72f * y4;
        else if (mode == STAB_ORGAN)     y_mid = 0.72f * y4 + 0.28f * (l_s[0] - l_s[1]);
        else if (mode == STAB_UKG_BRASS) y_mid = 0.25f * l_s[1] + 0.75f * y4;
        else                             y_mid = y4;

        if (mode == STAB_RAVE || mode == STAB_UKG_BRASS)
            y_mid = drv_diode(y_mid * drv_g) * drv_comp;
        else
            y_mid = drv_tape(y_mid * drv_g) * drv_comp;

        out[i] = tanh_fast(y_mid * env_now * mid_out_g);

        if (side_out) {
            f32 hp_s = sid - sv_l - sv_q * sv_b;
            sv_b = clampf(sv_b + sv_f * hp_s, -8.0f, 8.0f);
            sv_l = clampf(sv_l + sv_f * sv_b, -8.0f, 8.0f);
            y_sid = (mode == STAB_ORGAN) ? (0.75f * sv_l + 0.25f * sv_b) : sv_l;
            side_out[i] = tanh_fast(y_sid * env_now * side_out_g);
        }
    }

    /* Persist state back to Voice */
    for (j = 0; j < 4; j++) {
        v->ph[j] = ph[j];
        v->s[10 + j] = ph2[j];
        v->s[j] = l_s[j];
    }
    v->s[4] = sv_l;
    v->s[5] = sv_b;
    v->ph[4] = ph_sub;
    v->ph[5] = ph_lfo;
    v->s[6] = aenv < 1.0e-6f ? 0.0f : aenv;
    v->s[7] = fenv < 1.0e-6f ? 0.0f : fenv;
    v->s[8] = tenv < 1.0e-6f ? 0.0f : tenv;
    v->s[9] = a_ramp;
    v->s[14] = click_lp;
    v->s[16] = g_tgt;
    v->s[17] = aenv * a_ramp;
    v->u[0] = rng;

    /* Clean internal voice termination once stab decays silent */
    if (aenv < 0.0003f) {
        v->s[6] = 0.0f;
        v->s[17] = 0.0f;
        v->gate = 0;
        v->stage = 4;
        v->env = 0.0f;
    }
}

const InstDef mach_stab = {
    "STAB", {255, 255, 255},
    {"SHAPE", "CUTOFF", "RESO", "DECAY"},
    {"DUB MIN7", "DETROIT CHRD", "RAVE STAB", "DUB ORGAN", "UKG BRASS", "", "", "", "", "", "", "", "", "", "", ""},
    {{9, 44, 48, 56}, 0, {4, 48, 36, 38}, {0, 35, 50, 0}, {0, 0, 0, 0}, {0, 3, 1, 75}, {0, 0, 0}},
    1.04f,
    0, stab_note, stab_render, 0, 0, 0
};
