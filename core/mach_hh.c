/* BOB-OS V08 Wave 2 — M3: METAL (Plaits HiHat 6-Osc Bank + Ring-Mod + Cowbell + FM Bell + Shaker).
 *
 * Adapted from Mutable Instruments Plaits HiHat topology (MIT), re-timed strictly to H1_SR_HZ
 * (44,117.65 Hz) with 3 shared Core-2 code paths across 8 ALGOs:
 *   Path 0 (HHM_METALLIC): 6-osc Schmitt square bank + ring-mod matrix -> 2-stage BP+HPF + swing VCA
 *                          (808 CH, 808 OH, RING HAT, RIDE, CRASH)
 *   Path 1 (HHM_BELL):     2-osc 808 Cowbell (540/800 Hz) & phase-wrapped 2-op feedback FM Bell (COWBELL, FM BELL)
 *   Path 2 (HHM_SHAKER):   Dual-peak soft-attack filtered shaker (SHAKER)
 *
 * Silicon Laws enforced:
 *  - Core-0 hh_note() unpacks variant table from XIP .rodata into SRAM Voice.s[] / Voice.u[].
 *  - Core-2-safe .c1_text hh_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    mathx.h/dsp.h (zero bare <math.h>, zero doubles), and OVERWRITES out[i] = sig. */
#include "internal.h"
#include "dsp.h"

enum {
    HHM_METALLIC = 0,    /* Plaits HiHat 6-osc Schmitt bank + ring-mod + BP/HPF */
    HHM_BELL     = 1,    /* 808 Cowbell (flags=0) or 2-Op Feedback FM Bell (flags=1) */
    HHM_SHAKER   = 2     /* Dual-envelope soft-attack bead shaker */
};

typedef struct HhCfg {
    uint8_t mode;
    uint8_t flags;       /* bit 0 = FM Bell (in HHM_BELL) or Ride ping (in HHM_METALLIC), bit 1 = Crash splash */
    f32 f_mul;           /* base frequency multiplier */
    f32 spread;          /* metallic ratio spread / FM mod ratio */
    f32 nz_mix;          /* noise air shimmer blend */
    f32 flt_hz;          /* internal HPF / BP center Hz */
    f32 flt_q;           /* internal filter Q */
    f32 dec_mul;         /* decay scale */
    f32 gain;            /* P2-2: per-ALGO level trim */
} HhCfg;

/* Unpacked ONLY on Core 0 inside hh_note() — never read from Core 2! */
static const HhCfg HH_CFG[NALGO] = {
    /* 0: 808 CH   */ {HHM_METALLIC, 0, 0.94f, 1.00f, 0.22f, 5900.0f, 1.40f, 0.36f, 2.20f},
    /* 1: 808 OH   */ {HHM_METALLIC, 0, 0.94f, 1.00f, 0.28f, 5500.0f, 1.32f, 1.45f, 1.85f},
    /* 2: RING HAT */ {HHM_METALLIC, 0, 1.10f, 1.24f, 0.18f, 5200.0f, 1.75f, 0.52f, 1.95f},
    /* 3: RIDE     */ {HHM_METALLIC, 1, 0.88f, 1.18f, 0.24f, 4400.0f, 1.60f, 2.25f, 1.85f},
    /* 4: CRASH    */ {HHM_METALLIC, 2, 0.82f, 1.38f, 0.62f, 3800.0f, 1.15f, 2.40f, 1.65f},
    /* 5: COWBELL  */ {HHM_BELL,     0, 1.00f, 1.481f,0.00f,  780.0f, 3.15f, 0.65f, 1.00f},
    /* 6: SHAKER   */ {HHM_SHAKER,   0, 1.00f, 1.00f, 1.00f, 5200.0f, 1.45f, 0.55f, 1.90f},
    /* 7: FM BELL  */ {HHM_BELL,     1, 0.96f, 2.756f,0.05f, 1850.0f, 0.95f, 1.45f, 1.18f}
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
    v->s[1] = 1.0f;                              /* fast transient / ping / mod index env */
    v->s[2] = (c->mode == HHM_SHAKER) ? 0.0f : 1.0f; /* shaker soft attack */
    v->s[3] = 0.0f;                              /* FM feedback last mod sample */
    v->s[4] = 0.0f;                              /* internal SVF ic1 */
    v->s[5] = 0.0f;                              /* internal SVF ic2 */
    v->s[6] = c->f_mul;
    v->s[7] = c->spread;
    v->s[8] = c->nz_mix;
    v->s[9] = c->flt_hz;
    v->s[10] = c->flt_q;
    v->s[11] = c->dec_mul;
    v->s[12] = c->gain;
    v->s[13] = 0.0f;                             /* 2nd-stage HPF / shaker bead state */
    v->u[0] = 0x6C8E9CF5u ^ ((uint32_t)v->idx * 2654435761u) ^ (v->serial * 2869860233u);
    v->u[1] = (uint32_t)c->mode | ((uint32_t)c->flags << 8);
    v->u[2] = 0u;
}

static H1_RAM_DSP void hh_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    uint32_t mode = v->u[1] & 0xFFu;
    uint32_t flags = (v->u[1] >> 8) & 0xFFu;
    f32 semi = clampf((v->pitch - 60.0f) + b->bend, -24.0f, 36.0f);
    f32 pitch_mul = exp2fx(semi * (1.0f / 12.0f));
    /* K1 TUNE: 180 Hz .. 2100 Hz exponential sweep */
    f32 fbase = (190.0f * exp2fx(b->k[0] * 3.45f)) * v->s[6] * pitch_mul;
    f32 tone_k = b->k[1];
    /* P2-1: direct full-range GRIT 0..1 with zero additive clamp */
    f32 grit = b->k[2];
    f32 out_g = v->s[12];
    /* K4 DECAY: P2-6 lowered floors (2 ms / 0.8 ms) so 808 CH 0..14 is 100% live */
    f32 dec_s = (0.010f * exp2fx(b->k[3] * 6.75f)) * v->s[11];
    f32 denv = exp2fx(-1.442695f * isr / maxf(0.002f, dec_s));
    f32 dfast = exp2fx(-1.442695f * isr / maxf(0.0008f, dec_s * 0.24f));

    Svf flt;
    /* P2-8: SHAKER TUNE sweeps wide 3-octave resonant band */
    f32 flt_fc = (mode == HHM_SHAKER)
        ? clampf(1350.0f * exp2fx(b->k[0] * 3.15f) * (0.65f + 0.70f * tone_k) * pitch_mul, 600.0f, 13200.0f)
        : clampf(v->s[9] * (0.58f + 0.92f * tone_k) * (0.78f + 0.44f * b->k[0]), 260.0f, 13000.0f);
    svf_set(&flt, flt_fc, v->s[10], isr);

    {
        f32 env = v->s[0], fenv = v->s[1], aenv = v->s[2], last_m = v->s[3];
        f32 st0[2] = {v->s[4], v->s[5]};
        f32 hp2 = v->s[13];
        uint32_t rng = v->u[0];
        int i;

        if (mode == HHM_METALLIC) {
            /* Path 0: Plaits HiHat 6-Osc Metallic Square Bank + Ring-Mod + Swing VCA + HPF */
            f32 sp = v->s[7] * (0.72f + 0.58f * tone_k);
            f32 d0 = clampf(fbase * isr, 0.0005f, 0.46f);
            f32 d1 = clampf(fbase * (1.0f + 0.4471f * sp) * isr, 0.0005f, 0.46f);
            f32 d2 = clampf(fbase * (1.0f + 0.6170f * sp) * isr, 0.0005f, 0.46f);
            f32 d3 = clampf(fbase * (1.0f + 0.9265f * sp) * isr, 0.0005f, 0.46f);
            f32 d4 = clampf(fbase * (1.0f + 1.5028f * sp) * isr, 0.0005f, 0.46f);
            f32 d5 = clampf(fbase * (1.0f + 1.6637f * sp) * isr, 0.0005f, 0.46f);
            f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2];
            f32 p3 = v->ph[3], p4 = v->ph[4], p5 = v->ph[5];
            f32 nz_m = v->s[8] * (0.35f + 1.55f * grit) * (0.72f + 0.56f * tone_k);
            f32 ring_m = 0.08f + 0.86f * grit;
            f32 grit_drv = 1.0f + 2.40f * grit;
            f32 grit_comp = 1.0f / (1.0f + 0.55f * grit);
            int is_ride = (flags & 1u) != 0u;
            int is_crash = (flags & 2u) != 0u;

            for (i = 0; i < n; i++) {
                f32 s0, s1, s2, s3, s4, s5, metal, ring, x, lp, bp, hp, vca, sig;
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
                x = metal * (1.0f - ring_m) + ring * ring_m + noise_s(&rng) * nz_m;
                if (is_ride) x += tsin(p2) * fenv * 0.42f; /* distinct ride stick ping */

                SVF_TICK(flt, st0, x, lp, bp);
                hp = x - flt.k * bp - lp;
                /* Plaits-style swing VCA nonlinearity + crisp 2nd-stage HPF + P2-1/P2-2 grit & level trim */
                vca = is_crash ? (0.52f * env + 0.48f * fenv) : (0.65f * env + 0.35f * fenv);
                sig = (hp * (0.72f + 0.28f * tone_k) + bp * (0.38f - 0.22f * tone_k)) * vca;
                hp2 += (sig - hp2) * 0.22f;
                out[i] = drum_diode((sig - hp2) * out_g * grit_drv) * grit_comp;
                env *= denv;
                fenv *= dfast;
            }
            v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2;
            v->ph[3] = p3; v->ph[4] = p4; v->ph[5] = p5;

        } else if (mode == HHM_BELL) {
            /* Path 1: TR-808 2-Osc Cowbell (540/800 Hz) OR 2-Op Feedback FM Bell */
            int is_fm = (flags & 1u) != 0u;
            if (!is_fm) {
                f32 f_cb = clampf(380.0f * exp2fx(b->k[0] * 1.05f) * pitch_mul, 200.0f, 2200.0f);
                f32 d0 = clampf(f_cb * isr, 0.0005f, 0.45f);
                f32 d1 = clampf(f_cb * (1.36f + 0.24f * tone_k) * isr, 0.0005f, 0.45f);
                f32 p0 = v->ph[0], p1 = v->ph[1];
                svf_set(&flt, clampf(f_cb * 1.48f, 320.0f, 3800.0f), 2.8f + 1.4f * grit, isr);
                for (i = 0; i < n; i++) {
                    f32 sq0, sq1, x, lp, bp, amp;
                    p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
                    p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
                    sq0 = p0 < 0.5f ? 0.5f : -0.5f;
                    sq1 = p1 < 0.5f ? 0.5f : -0.5f;
                    x = (sq0 + sq1) * (1.0f - 0.35f * grit) + (sq0 * sq1 * 2.0f) * (0.35f * grit);
                    SVF_TICK(flt, st0, x, lp, bp);
                    (void)lp;
                    amp = 0.58f * fenv + 0.42f * env;
                    out[i] = tanh_fast(bp * amp * 1.12f);
                    env *= denv;
                    fenv *= dfast;
                }
                v->ph[0] = p0; v->ph[1] = p1;
            } else {
                f32 f_car = clampf(fbase * 0.72f, 95.0f, 4500.0f);
                f32 mod_r = v->s[7] * (0.60f + 1.05f * tone_k);
                f32 d0 = clampf(f_car * isr, 0.0005f, 0.45f);
                f32 d1 = clampf(f_car * mod_r * isr, 0.0005f, 0.45f);
                f32 p0 = v->ph[0], p1 = v->ph[1];
                f32 fm_idx = 0.38f + 2.65f * grit;
                f32 fb_amt = 0.28f * grit;
                for (i = 0; i < n; i++) {
                    f32 mod, car, lp, bp, hp;
                    p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
                    p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
                    mod = tsin(p1 + fb_amt * last_m);
                    last_m = mod;
                    car = tsin(p0 + fm_idx * fenv * mod);
                    SVF_TICK(flt, st0, car + noise_s(&rng) * v->s[8] * fenv, lp, bp);
                    hp = car - lp * 0.52f;
                    out[i] = tanh_fast((hp * 0.65f + bp * 0.45f) * env * 0.92f * out_g);
                    env *= denv;
                    fenv *= dfast;
                }
                v->ph[0] = p0; v->ph[1] = p1;
            }

        } else {
            /* Path 2: Dual-Peak Soft-Attack Filtered Shaker (P2-1 GRIT + P2-2 level + P2-8 TUNE) */
            f32 atk_inc = isr / (0.010f + 0.024f * (1.0f - tone_k));
            f32 sh_drv = 1.0f + 2.40f * grit;
            f32 sh_comp = 1.0f / (1.0f + 0.50f * grit);
            for (i = 0; i < n; i++) {
                f32 nz = noise_s(&rng), lp, bp, hp, s_raw;
                if (aenv < 1.0f) {
                    aenv += atk_inc;
                    if (aenv > 1.0f) aenv = 1.0f;
                }
                SVF_TICK(flt, st0, nz, lp, bp);
                hp = nz - flt.k * bp - lp;
                s_raw = (bp * (0.85f - 0.45f * grit) + hp * (0.15f + 0.85f * grit)) * aenv * env;
                out[i] = drum_diode(s_raw * out_g * sh_drv) * sh_comp;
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
    {"TUNE", "TONE", "GRIT", "DECAY"},
    {"808 CH", "808 OH", "RING HAT", "RIDE", "CRASH", "COWBELL", "SHAKER", "FM BELL"},
    {{50, 48, 32, 38}, 0, {0, 96, 18, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.27f, hh_block, hh_note, hh_render, 0, hh_draw, 0
};
