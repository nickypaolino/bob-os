/* BOB-OS V08 — M3: HH-METAL (6-Osc Schmitt Metallic Matrix + Phase-Wrapped 2-Op EFM).
 *
 * V08 recovery: the original engine from 0424647, DSP unchanged. Only the ALGO order differs, so saved
 * patterns keep pointing at the same kind of drum when the upstream ports land in the same slots.
 *
 * Silicon Laws enforced:
 *  - Core-0 hh_note() unpacks variant constants from XIP .rodata into SRAM Voice.s[].
 *  - Core-2-safe .c1_text hh_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    mathx.h/dsp.h (zero bare <math.h>), wraps ALL EFM phases safely via sin_turns(),
 *    and OVERWRITES out[i] = sig (never +=). */
#include "internal.h"
#include "dsp.h"

enum {
    HHM_6OSC_HP = 0,     /* 6-oscillator Schmitt metallic bank -> resonant HPF */
    HHM_COWBELL,         /* 2-oscillator 808 cowbell (1:1.481) -> focused BP */
    HHM_EFM,             /* Phase-wrapped 2-Op Feedback FM bell / clang */
    HHM_SHAKER           /* Soft-attack dual-peak filtered shaker */
};

typedef struct HhCfg {
    uint8_t mode;
    f32 f_mul;           /* base frequency multiplier */
    f32 spread;          /* metallic ratio spread / EFM mod ratio */
    f32 nz_mix;          /* noise air shimmer blend */
    f32 flt_hz;          /* internal HPF or BP center Hz */
    f32 flt_q;           /* internal filter Q */
    f32 dec_mul;         /* decay scale */
    f32 grit_def;        /* base ring-mod / FM feedback */
} HhCfg;

/* Unpacked ONLY on Core 0 inside hh_note() — never read from Core 2! */
static const HhCfg HH_CFG[NALGO] = {
    /* 0: 808 HAT   */ {HHM_6OSC_HP, 0.92f, 1.00f, 0.24f, 5600.0f, 1.35f, 0.62f, 0.28f},
    /* 1: 606 METAL */ {HHM_6OSC_HP, 1.12f, 1.18f, 0.22f, 5400.0f, 1.55f, 0.42f, 0.45f},
    /* 2: 909ISH    */ {HHM_6OSC_HP, 1.04f, 1.08f, 0.58f, 5800.0f, 1.15f, 0.52f, 0.35f},
    /* 3: EFM CLANG */ {HHM_EFM,     0.82f, 3.414f,0.12f, 2200.0f, 1.40f, 1.10f, 0.72f},
    /* 4: CYMBAL    */ {HHM_6OSC_HP, 0.86f, 1.32f, 0.34f, 4100.0f, 1.25f, 1.95f, 0.38f},
    /* 5: COWBELL   */ {HHM_COWBELL, 1.00f, 1.481f,0.00f,  780.0f, 3.10f, 0.65f, 0.18f},
    /* 6: SHAKER    */ {HHM_SHAKER,  1.00f, 1.00f, 1.00f, 5200.0f, 1.45f, 0.55f, 0.20f},
    /* 7: EFM BELL  */ {HHM_EFM,     0.95f, 2.756f,0.04f, 1800.0f, 0.90f, 1.35f, 0.25f}
};

static void hh_block(const Blk *b) { (void)b; }

static void hh_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    const HhCfg *c = &HH_CFG[a];
    int i;
    for (i = 0; i < 6; i++)
        v->ph[i] = (f32)i * 0.137f;              /* decorrelated start phases eliminate startup DC spike */
    v->s[0] = 1.0f;                              /* main amp env */
    v->s[1] = 1.0f;                              /* fast transient / mod index env */
    v->s[2] = (c->mode == HHM_SHAKER) ? 0.0f : 1.0f; /* shaker soft attack */
    v->s[3] = 0.0f;                              /* EFM last mod sample (feedback) */
    v->s[4] = 0.0f;                              /* internal SVF ic1 */
    v->s[5] = 0.0f;                              /* internal SVF ic2 */
    v->s[6] = c->f_mul;
    v->s[7] = c->spread;
    v->s[8] = c->nz_mix;
    v->s[9] = c->flt_hz;
    v->s[10] = c->flt_q;
    v->s[11] = c->dec_mul;
    v->s[12] = c->grit_def;
    v->s[13] = 0.0f;                             /* second-stage HPF state */
    v->u[0] = 0x6C8E9CF5u ^ ((uint32_t)v->idx * 2654435761u) ^ (v->serial * 2869860233u);
    v->u[1] = (uint32_t)c->mode;
    v->u[2] = 0u;
}

static H1_RAM_DSP void hh_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    uint32_t mode = v->u[1];
    f32 semi = clampf((v->pitch - 60.0f) + b->bend, -24.0f, 36.0f);
    f32 pitch_mul = exp2fx(semi * (1.0f / 12.0f));
    /* K1 TUNE: 160 Hz .. 2400 Hz exponential sweep */
    f32 fbase = (180.0f * exp2fx(b->k[0] * 3.55f)) * v->s[6] * pitch_mul;
    f32 ratio_k = b->k[1];
    f32 grit = clampf(b->k[2] * 0.85f + v->s[12] * 0.35f, 0.0f, 1.0f);
    /* K4 DECAY: 14 ms tight CH .. 1.1 s OH/Ride */
    f32 dec_s = (0.014f * exp2fx(b->k[3] * 6.3f)) * v->s[11];
    f32 denv = exp2fx(-1.442695f * isr / maxf(0.010f, dec_s));
    f32 dfast = exp2fx(-1.442695f * isr / maxf(0.008f, dec_s * 0.28f));

    Svf flt;
    f32 flt_fc = clampf(v->s[9] * (0.65f + 0.80f * b->k[0]), 260.0f, 12500.0f);
    svf_set(&flt, flt_fc, v->s[10], isr);

    {
        f32 env = v->s[0], fenv = v->s[1], aenv = v->s[2], last_m = v->s[3];
        f32 st0[2] = {v->s[4], v->s[5]};
        f32 hp2 = v->s[13];
        uint32_t rng = v->u[0];
        int i;

        if (mode == HHM_6OSC_HP) {
            /* Classic 6-oscillator Schmitt-trigger square metallic matrix (register scalars, zero XIP!) */
            f32 sp = v->s[7] * (0.65f + 0.75f * ratio_k);
            f32 d0 = clampf(fbase * isr, 0.0005f, 0.46f);
            f32 d1 = clampf(fbase * (1.0f + 0.4471f * sp) * isr, 0.0005f, 0.46f);
            f32 d2 = clampf(fbase * (1.0f + 0.6170f * sp) * isr, 0.0005f, 0.46f);
            f32 d3 = clampf(fbase * (1.0f + 0.9265f * sp) * isr, 0.0005f, 0.46f);
            f32 d4 = clampf(fbase * (1.0f + 1.5028f * sp) * isr, 0.0005f, 0.46f);
            f32 d5 = clampf(fbase * (1.0f + 1.6637f * sp) * isr, 0.0005f, 0.46f);
            f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2];
            f32 p3 = v->ph[3], p4 = v->ph[4], p5 = v->ph[5];
            f32 nz_m = v->s[8];

            for (i = 0; i < n; i++) {
                f32 s0, s1, s2, s3, s4, s5, metal, ring, x, lp, bp, hp;
                p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
                p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
                p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
                p3 += d3; if (p3 >= 1.0f) p3 -= 1.0f;
                p4 += d4; if (p4 >= 1.0f) p4 -= 1.0f;
                p5 += d5; if (p5 >= 1.0f) p5 -= 1.0f;

                s0 = p0 < 0.5f ? 1.0f : -1.0f;
                s1 = p1 < 0.5f ? 1.0f : -1.0f;
                s2 = p2 < 0.5f ? 1.0f : -1.0f;
                s3 = p3 < 0.5f ? 1.0f : -1.0f;
                s4 = p4 < 0.5f ? 1.0f : -1.0f;
                s5 = p5 < 0.5f ? 1.0f : -1.0f;

                metal = (s0 + s1 + s2 + s3 + s4 + s5) * (1.0f / 6.0f);
                ring = (s0 * s3 + s1 * s4 + s2 * s5) * (1.0f / 3.0f);
                x = metal * (1.0f - 0.55f * grit) + ring * (0.55f * grit) + noise_s(&rng) * nz_m;

                SVF_TICK(flt, st0, x, lp, bp);
                hp = x - flt.k * bp - lp;
                /* Extra gentle HPF keeps hats crystal crisp without low thump */
                hp2 += (hp - hp2) * 0.22f;
                out[i] = tanh_fast((hp - hp2) * (0.65f * env + 0.35f * fenv) * 0.94f);
                env *= denv;
                fenv *= dfast;
            }
            v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2;
            v->ph[3] = p3; v->ph[4] = p4; v->ph[5] = p5;

        } else if (mode == HHM_COWBELL) {
            /* Authentic TR-808 2-Oscillator Cowbell (540 Hz + 800 Hz default, BP filtered) */
            f32 f_cb = clampf(320.0f * exp2fx(b->k[0] * 1.55f) * pitch_mul, 160.0f, 2400.0f);
            f32 d0 = clampf(f_cb * isr, 0.0005f, 0.45f);
            f32 d1 = clampf(f_cb * (1.30f + 0.36f * ratio_k) * isr, 0.0005f, 0.45f);
            f32 p0 = v->ph[0], p1 = v->ph[1];
            svf_set(&flt, clampf(f_cb * 1.45f, 320.0f, 3800.0f), 2.8f + 1.4f * grit, isr);
            for (i = 0; i < n; i++) {
                f32 sq0, sq1, x, lp, bp, amp;
                p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
                p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
                sq0 = p0 < 0.5f ? 0.5f : -0.5f;
                sq1 = p1 < 0.5f ? 0.5f : -0.5f;
                x = (sq0 + sq1) * (1.0f - 0.35f * grit) + (sq0 * sq1 * 2.0f) * (0.35f * grit);
                SVF_TICK(flt, st0, x, lp, bp);
                (void)lp;
                amp = 0.55f * fenv + 0.45f * env;
                out[i] = tanh_fast(bp * amp * 1.10f);
                env *= denv;
                fenv *= dfast;
            }
            v->ph[0] = p0; v->ph[1] = p1;

        } else if (mode == HHM_EFM) {
            /* Phase-Wrapped 2-Op Feedback FM (sin_turns auto-wraps any phase: zero blowup!) */
            f32 f_car = clampf(fbase * 0.72f, 90.0f, 4500.0f);
            f32 mod_r = v->s[7] * (0.55f + 1.15f * ratio_k);
            f32 d0 = clampf(f_car * isr, 0.0005f, 0.45f);
            f32 d1 = clampf(f_car * mod_r * isr, 0.0005f, 0.45f);
            f32 p0 = v->ph[0], p1 = v->ph[1];
            f32 fm_idx = (0.35f + 2.60f * grit);
            f32 fb_amt = 0.28f * grit;
            for (i = 0; i < n; i++) {
                f32 mod, car, lp, bp, hp;
                p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
                p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
                mod = tsin(p1 + fb_amt * last_m);
                last_m = mod;
                car = tsin(p0 + fm_idx * fenv * mod);
                SVF_TICK(flt, st0, car + noise_s(&rng) * v->s[8] * fenv, lp, bp);
                hp = car - lp * 0.55f;
                out[i] = tanh_fast((hp * 0.65f + bp * 0.45f) * env * 0.90f);
                env *= denv;
                fenv *= dfast;
            }
            v->ph[0] = p0; v->ph[1] = p1;

        } else {
            /* SHAKER: soft-attack dual-peak filtered noise */
            f32 atk_inc = isr / (0.012f + 0.024f * (1.0f - ratio_k));
            for (i = 0; i < n; i++) {
                f32 nz = noise_s(&rng), lp, bp, hp;
                if (aenv < 1.0f) {
                    aenv += atk_inc;
                    if (aenv > 1.0f) aenv = 1.0f;
                }
                SVF_TICK(flt, st0, nz, lp, bp);
                hp = nz - flt.k * bp - lp;
                out[i] = tanh_fast((bp * 0.72f + hp * (0.28f + 0.35f * grit)) * aenv * env * 0.95f);
                env *= denv;
            }
        }

        if (env < 0.0003f) env = 0.0f;
        if (fenv < 0.0003f) fenv = 0.0f;
        if (absf(st0[0]) < 1.0e-7f) st0[0] = 0.0f;
        if (absf(st0[1]) < 1.0e-7f) st0[1] = 0.0f;
        if (absf(hp2) < 1.0e-7f) hp2 = 0.0f;

        v->s[0] = env; v->s[1] = fenv; v->s[2] = aenv; v->s[3] = last_m;
        v->s[4] = st0[0]; v->s[5] = st0[1]; v->s[13] = hp2;
        v->u[0] = rng;
        if (env == 0.0f && fenv == 0.0f) {
            v->gate = 0;
            v->stage = 4;
            v->env = 0.0f;
        }
    }
}

static void hh_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_hh_metal = {
    "METAL", {240, 240, 240},
    {"TUNE", "RATIO", "GRIT", "DECAY"},
    {"808 HAT", "606 METAL", "909ISH", "EFM CLANG", "CYMBAL", "COWBELL", "SHAKER", "EFM BELL"},
    {{50, 48, 32, 38}, 0, {0, 96, 18, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.27f, hh_block, hh_note, hh_render, 0, hh_draw, 0
};
