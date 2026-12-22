/* BOB-OS V08 Wave 2 — M1: KICK (Plaits AnalogBassDrum Bridged-T + SyntheticBassDrum + 2-Op FM).
 *
 * Adapted from Mutable Instruments Plaits AnalogBassDrum & SyntheticBassDrum topologies (MIT),
 * re-timed strictly to H1_SR_HZ (44,117.65 Hz) with 3 shared Core-2 code paths across 8 ALGOs:
 *   Path 0 (BDM_ANALOG): Bridged-T self-damped resonator w/ FM punch + asymmetric diode sat (808, 808 GLIDE, DEEP)
 *   Path 1 (BDM_SYNTH):  Phase-continuous sine/tri + dual pitch env + beater click + clipper (909, HARD, KNOCK, GABBER)
 *   Path 2 (BDM_FM):     2-Op FM transient-to-sub punch kick (FM PUNCH)
 *
 * Silicon Laws enforced:
 *  - Core-0 bd_note() unpacks variant table from XIP .rodata into SRAM Voice.s[] / Voice.u[].
 *  - Core-2-safe .c1_text bd_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    mathx.h/dsp.h (zero bare <math.h>, zero doubles), and OVERWRITES out[i] = sig. */
#include "internal.h"
#include "dsp.h"

enum {
    BDM_SYNTH  = 0,  /* Plaits SyntheticBassDrum: phase-cont osc + dual pitch sweep + click + clipper */
    BDM_ANALOG = 1,  /* Plaits AnalogBassDrum: bridged-T resonator + FM attack + diode saturation */
    BDM_FM     = 2   /* 2-Op FM Punch kick: pitched FM attack into tight sine sub */
};

typedef struct BdCfg {
    uint8_t mode;
    uint8_t flags;   /* bit 0 = hard clipper (HARD/GABBER), bit 1 = 808 glide tail */
    f32 f_mul;       /* base pitch multiplier */
    f32 punch_mul;   /* pitch-env depth / FM attack punch scale */
    f32 click_mul;   /* transient click / impulse scale */
    f32 dec_mul;     /* body decay time scale */
    f32 drive;       /* post asymmetric/hard saturation (>= 1.0) */
    f32 dirt;        /* harmonic warmth / FM ratio / sub character */
    f32 gain;        /* P2-3: per-ALGO level trim */
} BdCfg;

/* Unpacked ONLY on Core 0 inside bd_note() — never read from Core 2! */
static const BdCfg BD_CFG[NALGO] = {
    /* 0: 909       */ {BDM_SYNTH,  0, 1.00f, 1.10f, 1.05f, 0.88f, 1.32f, 0.14f, 1.06f},
    /* 1: 808       */ {BDM_ANALOG, 0, 0.86f, 0.85f, 0.55f, 1.65f, 1.28f, 0.25f, 1.00f},
    /* 2: 808 GLIDE */ {BDM_ANALOG, 2, 0.80f, 1.15f, 0.48f, 1.95f, 1.40f, 0.35f, 1.02f},
    /* 3: HARD      */ {BDM_SYNTH,  1, 1.06f, 1.42f, 1.30f, 0.86f, 2.65f, 0.28f, 1.12f},
    /* 4: FM PUNCH  */ {BDM_FM,     0, 1.08f, 1.15f, 0.85f, 0.78f, 1.45f, 1.498f,1.06f},
    /* 5: DEEP      */ {BDM_ANALOG, 0, 0.76f, 0.55f, 0.32f, 1.38f, 1.08f, 0.12f, 1.04f},
    /* 6: KNOCK     */ {BDM_SYNTH,  0, 1.26f, 1.25f, 1.38f, 0.50f, 1.50f, 0.34f, 1.10f},
    /* 7: GABBER    */ {BDM_SYNTH,  1, 1.12f, 1.65f, 1.45f, 1.18f, 4.60f, 0.42f, 1.12f}
};

static void bd_block(const Blk *b) { (void)b; }

static void bd_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    const BdCfg *c = &BD_CFG[a];
    v->ph[0] = 0.0f;
    v->ph[1] = 0.0f;
    v->ph[2] = 0.0f;
    v->s[0] = 1.0f;                              /* penv1 / fast pulse / FM env */
    v->s[1] = 1.0f;                              /* penv2 / body pitch sweep */
    v->s[2] = 1.0f;                              /* benv: body amplitude / sustain */
    v->s[3] = 1.0f;                              /* cenv: beater click env */
    v->s[4] = 0.0f;                              /* bridged-T resonator ic1 / click LP */
    v->s[5] = 0.0f;                              /* bridged-T resonator ic2 */
    v->s[6] = 0.0f;                              /* pulse shaper LP state / glide phase */
    v->s[7] = 1.0f;                              /* exciter pulse decay (AnalogBassDrum) */
    v->s[8] = c->f_mul;
    v->s[9] = c->punch_mul;
    v->s[10] = c->dec_mul;
    v->s[11] = c->drive;
    v->s[12] = c->dirt;
    v->s[13] = c->click_mul;
    v->s[14] = c->gain;
    v->u[0] = 0xA511E9B3u ^ ((uint32_t)v->idx * 2654435761u) ^ (v->serial * 2246822519u);
    v->u[1] = (uint32_t)c->mode | ((uint32_t)c->flags << 8);
    v->u[2] = (uint32_t)a;
}

static H1_RAM_DSP void bd_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    uint32_t mode = v->u[1] & 0xFFu;
    uint32_t flags = (v->u[1] >> 8) & 0xFFu;
    f32 semi = clampf((v->pitch - 60.0f) + b->bend, -24.0f, 36.0f);
    f32 fbase = (32.0f + b->k[0] * 78.0f) * v->s[8] * exp2fx(semi * (1.0f / 12.0f));
    f32 punch = b->k[1] * v->s[9];
    /* P2-9: progressive quadratic click curve so K3 CLICK stays expressive across 30..100 */
    f32 k2_crv = b->k[2] * (0.28f + 0.92f * b->k[2]);
    f32 clk_g = k2_crv * v->s[13];
    f32 dec_s = (0.045f * exp2fx(b->k[3] * 4.85f)) * v->s[10];
    f32 drv = v->s[11];
    f32 drv_comp = 1.0f / (1.0f + 0.42f * (drv - 1.0f));
    f32 dirt = v->s[12];
    f32 out_g = v->s[14];

    f32 ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2];
    f32 p1 = v->s[0], p2 = v->s[1], benv = v->s[2], cenv = v->s[3];
    f32 st0[2] = {v->s[4], v->s[5]};
    f32 lp_s = v->s[6], exc = v->s[7];
    uint32_t rng = v->u[0];
    int i;

    if (mode == BDM_ANALOG) {
        /* Path 0: Plaits AnalogBassDrum — Bridged-T Self-Damped Resonator + FM Attack + Diode Sat */
        f32 f_res_base = clampf(fbase, 26.0f, 320.0f);
        /* Bridged-T Q sets authentic 808 ringing decay; re-timed via isr (44,117.65 Hz) */
        f32 q_res = clampf(H1_PI * f_res_base * dec_s * 0.85f, 3.5f, 220.0f);
        f32 k_res = 1.0f / q_res;
        f32 d_exc = exp2fx(-1.442695f * isr / 0.0018f);             /* 1.8 ms trigger pulse */
        f32 d_fm  = exp2fx(-1.442695f * isr / (0.012f + 0.026f * b->k[1])); /* FM punch decay */
        f32 d_gld = exp2fx(-1.442695f * isr / (0.14f + 0.22f * b->k[3]));   /* 808 glide droop */
        f32 d_clk = exp2fx(-1.442695f * isr / 0.0024f);
        f32 d_env = exp2fx(-1.442695f * isr / maxf(0.055f, dec_s * 1.15f));
        f32 fm_depth = 0.45f + punch * 3.8f;
        f32 glide_amt = (flags & 2u) ? (0.38f * (0.35f + 0.65f * b->k[1])) : 0.0f;

        for (i = 0; i < n; i++) {
            /* Frequency-modulated bridged-T center frequency (attack pitch punch + optional 808 glide) */
            f32 f_inst = f_res_base * (1.0f + fm_depth * p1 * p1 + glide_amt * p2);
            f32 g_inst = tanfx(H1_PI * clampf(f_inst * isr, 0.0004f, 0.36f));
            f32 nz = noise_s(&rng);
            f32 pulse_in = exc * (1.25f + 0.85f * clk_g);
            f32 res_out, sub_boost, click, sig;

            /* 1-pole smooth trigger pulse avoids raw DC click while exciting resonator warmly */
            lp_s += (pulse_in - lp_s) * 0.35f;
            res_out = tbridge_tick(st0, lp_s * 0.65f, g_inst, k_res);

            /* Subtle self-sustained phase-locked sub reinforcement for rock-solid club low end */
            ph0 += f_inst * isr;
            if (ph0 >= 1.0f) ph0 -= (f32)ifloor(ph0);
            sub_boost = tsin(ph0) * benv * (0.28f + 0.18f * dirt);

            /* Crisp analog attack transient (pre + post saturation so K3 30..100 keeps brightening) */
            ph2 += (1050.0f + 1600.0f * b->k[2] + 1200.0f * p1) * isr;
            if (ph2 >= 1.0f) ph2 -= (f32)ifloor(ph2);
            click = (tsin(ph2) * 0.45f + nz * 0.35f) * cenv * clk_g * 0.65f;

            sig = res_out * 1.55f + sub_boost + click * 0.65f;
            sig = drum_diode(sig * drv) * drv_comp + click * 0.45f;
            sig = tanh_fast(sig * out_g);

            exc *= d_exc;
            p1 *= d_fm;
            p2 *= d_gld;
            benv *= d_env;
            cenv *= d_clk;
            out[i] = sig;                        /* overwrite vt[i], never += */
        }
    } else if (mode == BDM_FM) {
        /* Path 2: 2-Op FM Punch Kick (IDM/Electro woody/metallic attack into clean sub) */
        f32 dp1  = exp2fx(-1.442695f * isr / 0.0045f);
        f32 dp2  = exp2fx(-1.442695f * isr / (0.018f + 0.032f * b->k[1]));
        f32 dbod = exp2fx(-1.442695f * isr / maxf(0.025f, dec_s));
        f32 dclk = exp2fx(-1.442695f * isr / 0.0026f);
        f32 sweep = 45.0f + punch * 480.0f;
        f32 mod_ratio = dirt + b->k[2] * 1.65f;  /* K3 CLICK also enriches FM harmonic bite */
        f32 fm_idx = 0.45f + b->k[1] * 2.40f;

        for (i = 0; i < n; i++) {
            f32 f = clampf(fbase + sweep * (0.45f * p1 * p1 + 0.55f * p2 * p2), 24.0f, 8500.0f);
            f32 nz = noise_s(&rng), mod, body, click, sig;
            ph0 += f * isr;
            if (ph0 >= 1.0f) ph0 -= (f32)ifloor(ph0);
            ph1 += f * mod_ratio * isr;
            if (ph1 >= 1.0f) ph1 -= (f32)ifloor(ph1);

            mod = tsin(ph1) * fm_idx * (0.18f + 0.82f * p2);
            body = tsin(ph0 + mod * 0.38f) * benv;

            lp_s += (nz - lp_s) * 0.30f;
            click = (nz - lp_s) * cenv * clk_g * 0.65f;
            sig = drum_diode((body + click * 0.60f) * drv) * drv_comp + click * 0.45f;
            sig = tanh_fast(sig * out_g);

            p1 *= dp1;
            p2 *= dp2;
            benv *= dbod;
            cenv *= dclk;
            out[i] = sig;
        }
    } else {
        /* Path 1: Plaits SyntheticBassDrum — Phase-Continuous Sine/Tri + Dual Pitch Env + Click + Clipper */
        f32 dp1  = exp2fx(-1.442695f * isr / 0.0038f);                 /* 3.8 ms fast beater snap */
        f32 dp2  = exp2fx(-1.442695f * isr / (0.020f + 0.036f * b->k[1])); /* 20..56 ms 909 drop */
        f32 dbod = exp2fx(-1.442695f * isr / maxf(0.024f, dec_s));
        f32 dclk = exp2fx(-1.442695f * isr / 0.0024f);                 /* 2.4 ms crisp beater click */
        f32 sweep = 40.0f + punch * 560.0f;
        int hard_clip = (flags & 1u) != 0u;

        for (i = 0; i < n; i++) {
            f32 f = clampf(fbase + sweep * (0.45f * p1 * p1 + 0.55f * p2 * p2), 24.0f, 9200.0f);
            f32 s0, tri, body, click, sig, nz;

            ph0 += f * isr;
            if (ph0 >= 1.0f) ph0 -= (f32)ifloor(ph0);

            /* Blend pure sine with soft triangle harmonic (909/Syntakt dirt) */
            s0 = tsin(ph0);
            tri = 1.0f - 4.0f * absf(ph0 - 0.5f);
            body = (s0 * (1.0f - dirt * 0.45f) + tri * (dirt * 0.45f) + 0.08f * tsin(ph0 + ph0) * p2) * benv;

            /* Beater transient: pitched thwack + high-passed noise crack */
            nz = noise_s(&rng);
            lp_s += (nz - lp_s) * 0.28f;
            ph2 += (1100.0f + 2200.0f * b->k[2] + 1600.0f * p1) * isr;
            if (ph2 >= 1.0f) ph2 -= (f32)ifloor(ph2);
            click = (tsin(ph2) * 0.44f + (nz - lp_s) * 0.72f) * cenv * clk_g;

            sig = body + click * 0.65f;
            if (hard_clip) {
                /* Aggressive Berlin/Gabber asymmetric clipping w/ normalized output ceiling (P2-3) */
                f32 x = sig * drv + 0.10f * (drv - 1.0f) * sig * sig;
                sig = clampf(x, -1.65f, 1.65f);
                sig = tanh_fast(sig * 0.90f) * 0.88f + click * 0.35f;
                sig = tanh_fast(sig * out_g);
            } else {
                sig = drum_diode(sig * drv) * drv_comp + click * 0.42f;
                sig = tanh_fast(sig * out_g);
            }

            p1 *= dp1;
            p2 *= dp2;
            benv *= dbod;
            cenv *= dclk;
            out[i] = sig;                        /* overwrite vt[i], never += */
        }
    }

    if (p1 < 0.0003f) p1 = 0.0f;
    if (p2 < 0.0003f) p2 = 0.0f;
    if (benv < 0.0003f) benv = 0.0f;
    if (cenv < 0.0003f) cenv = 0.0f;
    if (exc < 0.0003f) exc = 0.0f;
    if (absf(st0[0]) < 1.0e-6f) st0[0] = 0.0f;
    if (absf(st0[1]) < 1.0e-6f) st0[1] = 0.0f;
    if (absf(lp_s) < 1.0e-7f) lp_s = 0.0f;

    v->ph[0] = ph0; v->ph[1] = ph1; v->ph[2] = ph2;
    v->s[0] = p1; v->s[1] = p2; v->s[2] = benv; v->s[3] = cenv;
    v->s[4] = st0[0]; v->s[5] = st0[1]; v->s[6] = lp_s; v->s[7] = exc;
    v->u[0] = rng;
    if (benv == 0.0f && cenv == 0.0f && st0[0] == 0.0f && st0[1] == 0.0f) {
        v->gate = 0;
        v->stage = 4;
        v->env = 0.0f;
    }
}

static void bd_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_bd_analog = {
    "KICK", {240, 240, 240},
    {"TUNE", "PUNCH", "CLICK", "DECAY"},
    {"909", "808", "808 GLIDE", "HARD", "FM PUNCH", "DEEP", "KNOCK", "GABBER"},
    {{45, 55, 42, 54}, 0, {0, 96, 22, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.27f, bd_block, bd_note, bd_render, 0, bd_draw, 0
};
