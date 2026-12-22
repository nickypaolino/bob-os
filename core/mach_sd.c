/* BOB-OS V08 Wave 2 — M2: SNARE (Plaits AnalogSnareDrum + SyntheticSnareDrum + 909/808 Clap + Rim).
 *
 * Adapted from Mutable Instruments Plaits AnalogSnareDrum & SyntheticSnareDrum topologies (MIT),
 * re-timed strictly to H1_SR_HZ (44,117.65 Hz) with 3 shared Core-2 code paths across 8 ALGOs:
 *   Path 0 (SDM_ANALOG): Dual coupled bridged-T modal resonators + filtered wire noise (909 SD, 808 SD, RIM, SD+CLAP)
 *   Path 1 (SDM_CLAP):   4-burst 909 / 3-burst 808 multi-tap handclap -> resonant BP + tail (909 CLAP, 808 CLAP)
 *   Path 2 (SDM_SYNTH):  Plaits SyntheticSnareDrum / 2-op FM electro snare (ELECTRO, FM SNARE)
 *
 * Silicon Laws enforced:
 *  - Core-0 sd_note() unpacks variant table from XIP .rodata into SRAM Voice.s[] / Voice.u[].
 *  - Core-2-safe .c1_text sd_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    mathx.h/dsp.h (zero bare <math.h>, zero doubles), and OVERWRITES out[i] = sig. */
#include "internal.h"
#include "dsp.h"

enum {
    SDM_ANALOG = 0,  /* Dual coupled bridged-T resonators + HP/BP wire noise (+ optional clap layer) */
    SDM_CLAP   = 1,  /* Multi-tap 909 (4-hit) / 808 (3-hit) handclap -> BP + sheen + lush tail */
    SDM_SYNTH  = 2   /* Pitched zap / 2-op FM metallic snare body + crisp wire */
};

typedef struct SdCfg {
    uint8_t mode;
    uint8_t flags;   /* bit 0 = 808 3-tap clap, bit 1 = SD+CLAP layer, bit 2 = FM snare vs electro zap, bit 3 = RIM high-Q */
    f32 f_mul;       /* shell fundamental multiplier */
    f32 ratio;       /* 2nd modal frequency ratio (or clap air sheen) */
    f32 body_mix;    /* pitched shell level */
    f32 nz_mix;      /* wire / clap noise level */
    f32 bp_q;        /* noise crack BP Q */
    f32 dec_mul;     /* tail decay scale */
    f32 clap_ms;     /* handclap burst spacing in ms */
} SdCfg;

/* Unpacked ONLY on Core 0 inside sd_note() — never read from Core 2! */
static const SdCfg SD_CFG[NALGO] = {
    /* 0: 909 SD   */ {SDM_ANALOG, 0, 1.00f, 1.755f, 0.78f, 0.96f, 1.45f, 0.92f,  0.0f},
    /* 1: 808 SD   */ {SDM_ANALOG, 0, 0.92f, 1.835f, 0.92f, 0.78f, 1.15f, 0.86f,  0.0f},
    /* 2: 909 CLAP */ {SDM_CLAP,   0, 1.42f, 0.28f,  0.00f, 1.20f, 1.95f, 0.95f, 11.8f},
    /* 3: 808 CLAP */ {SDM_CLAP,   1, 0.76f, 0.06f,  0.00f, 1.24f, 3.45f, 1.45f,  9.5f},
    /* 4: RIM      */ {SDM_ANALOG, 8, 2.15f, 1.980f, 1.12f, 0.26f, 2.50f, 0.30f,  0.0f},
    /* 5: ELECTRO  */ {SDM_SYNTH,  0, 1.18f, 2.350f, 0.90f, 0.88f, 1.85f, 0.80f,  0.0f},
    /* 6: FM SNARE */ {SDM_SYNTH,  4, 1.04f, 2.756f, 0.88f, 0.90f, 1.65f, 0.88f,  0.0f},
    /* 7: SD+CLAP  */ {SDM_ANALOG, 2, 0.98f, 1.780f, 0.76f, 1.12f, 1.75f, 1.05f, 10.8f}
};

static void sd_block(const Blk *b) { (void)b; }

static void sd_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    const SdCfg *c = &SD_CFG[a];
    v->ph[0] = 0.0f;
    v->ph[1] = 0.0f;
    v->ph[2] = 0.0f;                             /* bridged-T mode 2 ic1 */
    v->ph[3] = 0.0f;                             /* bridged-T mode 2 ic2 */
    v->s[0] = 1.0f;                              /* body_env / exciter pulse */
    v->s[1] = 1.0f;                              /* nz_env (retriggered on clap taps) */
    v->s[2] = 1.0f;                              /* penv (pitch drop) */
    v->s[3] = 0.0f;                              /* bridged-T mode 1 ic1 */
    v->s[4] = 0.0f;                              /* bridged-T mode 1 ic2 */
    v->s[5] = 0.0f;                              /* crack BP ic1 */
    v->s[6] = 0.0f;                              /* crack BP ic2 */
    v->s[7] = c->f_mul;
    v->s[8] = c->ratio;
    v->s[9] = c->body_mix;
    v->s[10] = c->nz_mix;
    v->s[11] = c->bp_q;
    v->s[12] = c->dec_mul;
    v->s[13] = c->clap_ms;
    v->u[0] = 0x517CC1B7u ^ ((uint32_t)v->idx * 2654435761u) ^ (v->serial * 3266489917u);
    v->u[1] = 0u;                                /* sample counter for clap bursts */
    v->u[2] = (uint32_t)c->mode | ((uint32_t)c->flags << 4); /* bits 0..3 mode, 4..7 flags, 8..11 taps_done */
}

static H1_RAM_DSP void sd_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    uint32_t mode = v->u[2] & 0x0Fu;
    uint32_t flags = (v->u[2] >> 4) & 0x0Fu;
    uint32_t taps_done = (v->u[2] >> 8) & 0x0Fu;
    f32 semi = clampf((v->pitch - 60.0f) + b->bend, -24.0f, 36.0f);
    f32 pitch_mul = exp2fx(semi * (1.0f / 12.0f));
    f32 f1 = clampf((92.0f + b->k[0] * 380.0f) * v->s[7] * pitch_mul, 60.0f, 4500.0f);
    f32 snap = b->k[1];
    f32 color = b->k[2];
    f32 dec_s = (0.018f * exp2fx(b->k[3] * 5.20f)) * v->s[12];
    f32 body_mix = v->s[9];
    f32 nz_mix = v->s[10];
    f32 clap_ms = v->s[13];
    int is_clap = (mode == SDM_CLAP);
    int has_clap = is_clap || ((flags & 2u) != 0u);
    uint32_t max_taps = is_clap ? ((flags & 1u) ? 2u : 3u) : 2u; /* 909=4 hits (0+3), 808/layer=3 hits (0+2) */

    f32 bp_fc = is_clap
        ? clampf((680.0f * exp2fx(color * 1.45f)) * v->s[7] * (0.42f * exp2fx(b->k[0] * 2.45f)) * pitch_mul, 360.0f, 6800.0f)
        : clampf((460.0f * exp2fx(color * 3.35f)) * (0.72f + 0.56f * b->k[0]), 320.0f, 7800.0f);
    Svf bp;
    f32 dnz_tail = exp2fx(-1.442695f * isr / maxf(0.003f, dec_s));
    f32 dnz_burst = exp2fx(-1.442695f * isr / 0.0038f);
    uint32_t tap_n = 0u;

    svf_set(&bp, bp_fc, v->s[11], isr);
    if (has_clap) {
        f32 sp_ms = clap_ms * (0.75f + 0.65f * snap);
        tap_n = (uint32_t)(sp_ms * 0.001f * b->sr);
        if (tap_n < 260u) tap_n = 260u;
    }

    {
        f32 ph0 = v->ph[0], ph1 = v->ph[1];
        f32 m2[2] = {v->ph[2], v->ph[3]};
        f32 benv = v->s[0], nenv = v->s[1], penv = v->s[2];
        f32 m1[2] = {v->s[3], v->s[4]};
        f32 bpt[2] = {v->s[5], v->s[6]};
        uint32_t rng = v->u[0], scnt = v->u[1];
        int i;

        if (mode == SDM_ANALOG) {
            /* Path 0: Plaits AnalogSnareDrum — Dual Coupled Bridged-T Modal Resonators + Filtered Wire Noise */
            int is_rim = (flags & 8u) != 0u;
            f32 rim_q = is_rim ? 2.4f : 1.0f;
            /* P2-5: lower RIM floor to 1.5 ms so DECAY 0..30 stays fully active */
            f32 mode_tau = maxf(is_rim ? 0.0015f : 0.010f, dec_s * (0.34f + 0.28f * (1.0f - snap)));
            f32 q1 = clampf(H1_PI * f1 * mode_tau * 0.72f * rim_q, 2.8f, 95.0f);
            f32 f2 = clampf(f1 * v->s[8], 120.0f, 9000.0f);
            f32 q2 = clampf(H1_PI * f2 * mode_tau * 0.50f * rim_q, 2.4f, 80.0f);
            f32 d_exc = exp2fx(-1.442695f * isr / 0.0014f);
            f32 d_penv = exp2fx(-1.442695f * isr / 0.0085f);
            f32 k1 = 1.0f / q1, k2 = 1.0f / q2;
            f32 air_mix = 0.16f + 0.28f * color;
            f32 wire_g = (0.38f + 0.85f * snap) * nz_mix;

            for (i = 0; i < n; i++) {
                f32 nz = noise_s(&rng), lp_o, bp_o, dnz = dnz_tail;
                f32 f1_i = f1 * (1.0f + 0.35f * penv * penv);
                f32 f2_i = f2 * (1.0f + 0.22f * penv * penv);
                f32 g1 = tanfx(H1_PI * clampf(f1_i * isr, 0.0005f, 0.40f));
                f32 g2 = tanfx(H1_PI * clampf(f2_i * isr, 0.0005f, 0.40f));
                f32 exc = benv * (1.35f + 0.35f * nz);
                f32 r1, r2, body, wire, sig;

                if (tap_n > 0u && taps_done < max_taps) {
                    if (scnt >= (taps_done + 1u) * tap_n) {
                        taps_done++;
                        nenv = maxf(nenv, 0.92f);
                    }
                    if (taps_done < max_taps) dnz = dnz_burst;
                }

                /* Dual bridged-T shell resonators (coupled mode 1 -> mode 2) */
                r1 = tbridge_tick(m1, exc, g1, k1);
                r2 = tbridge_tick(m2, exc * 0.65f + r1 * 0.12f, g2, k2);
                body = (r1 * 1.05f + r2 * (0.55f + 0.35f * snap)) * body_mix;

                SVF_TICK(bp, bpt, nz, lp_o, bp_o);
                (void)lp_o;
                wire = (bp_o * 1.25f + (nz - lp_o) * air_mix) * nenv * wire_g;

                sig = drum_diode((body + wire) * 0.90f);
                benv *= d_exc;
                nenv *= dnz;
                penv *= d_penv;
                scnt++;
                out[i] = sig;                    /* overwrite vt[i], never += */
            }
        } else if (mode == SDM_CLAP) {
            /* Path 1: Multi-Tap 909 (4-hit) / 808 (3-hit) Handclap */
            f32 air_mix = v->s[8] * (0.18f + 0.82f * b->k[0]);
            f32 wire_g = (0.78f + 0.38f * color) * nz_mix;
            for (i = 0; i < n; i++) {
                f32 nz = noise_s(&rng), lp_o, bp_o, dnz = dnz_tail, sig;
                if (tap_n > 0u && taps_done < max_taps) {
                    if (scnt >= (taps_done + 1u) * tap_n) {
                        taps_done++;
                        nenv = 1.0f;
                    }
                    if (taps_done < max_taps) dnz = dnz_burst;
                }
                SVF_TICK(bp, bpt, nz, lp_o, bp_o);
                (void)lp_o;
                sig = tanh_fast((bp_o * 1.42f + (nz - lp_o) * air_mix) * nenv * wire_g * 0.92f);
                benv = 0.0f;
                nenv *= dnz;
                scnt++;
                out[i] = sig;
            }
        } else {
            /* Path 2: Plaits SyntheticSnareDrum — Pitched Electro Zap / 2-Op FM Metallic Snare */
            int is_fm = (flags & 4u) != 0u;
            f32 dbod = exp2fx(-1.442695f * isr / maxf(0.014f, dec_s * 0.45f));
            f32 dp   = exp2fx(-1.442695f * isr / (is_fm ? 0.011f : (0.012f + 0.016f * snap)));
            /* P2-7: widen ELECTRO SNAP range across pitch sweep, metallic overtone & crisp wire crack */
            f32 wire_g = is_fm
                ? ((0.42f + 0.78f * color) * nz_mix)
                : ((0.18f + 1.15f * snap) * (0.62f + 0.58f * color) * nz_mix);
            f32 zap_d = is_fm ? 0.55f : (0.60f + 2.45f * snap);
            for (i = 0; i < n; i++) {
                f32 nz = noise_s(&rng), lp_o, bp_o, body, wire, sig;
                f32 fm_f = clampf(f1 * (1.0f + zap_d * penv * penv), 60.0f, 8600.0f);
                ph0 += fm_f * isr;
                if (ph0 >= 1.0f) ph0 -= (f32)ifloor(ph0);
                ph1 += fm_f * v->s[8] * isr;
                if (ph1 >= 1.0f) ph1 -= (f32)ifloor(ph1);
                if (is_fm) {
                    f32 mod = tsin(ph1) * (0.45f + 1.85f * snap) * (0.25f + 0.75f * penv);
                    body = tsin(ph0 + mod * 0.36f) * benv * body_mix;
                } else {
                    f32 m_a = tsin(ph0);
                    f32 m_b = tsin(ph1);
                    body = (m_a * (0.88f - 0.35f * snap) + m_b * (0.10f + 0.58f * snap)) * benv * body_mix;
                }
                SVF_TICK(bp, bpt, nz, lp_o, bp_o);
                (void)lp_o;
                wire = (bp_o * 1.24f + (nz - lp_o) * (0.14f + 0.42f * snap)) * nenv * wire_g;
                sig = drum_diode((body + wire) * 0.90f);
                benv *= dbod;
                nenv *= dnz_tail;
                penv *= dp;
                scnt++;
                out[i] = sig;
            }
        }

        if (benv < 0.0003f) benv = 0.0f;
        if (nenv < 0.0003f) nenv = 0.0f;
        if (penv < 0.0003f) penv = 0.0f;
        if (absf(m1[0]) < 1.0e-6f) m1[0] = 0.0f;
        if (absf(m1[1]) < 1.0e-6f) m1[1] = 0.0f;
        if (absf(m2[0]) < 1.0e-6f) m2[0] = 0.0f;
        if (absf(m2[1]) < 1.0e-6f) m2[1] = 0.0f;
        if (absf(bpt[0]) < 1.0e-7f) bpt[0] = 0.0f;
        if (absf(bpt[1]) < 1.0e-7f) bpt[1] = 0.0f;

        v->ph[0] = ph0; v->ph[1] = ph1; v->ph[2] = m2[0]; v->ph[3] = m2[1];
        v->s[0] = benv; v->s[1] = nenv; v->s[2] = penv;
        v->s[3] = m1[0]; v->s[4] = m1[1]; v->s[5] = bpt[0]; v->s[6] = bpt[1];
        v->u[0] = rng; v->u[1] = scnt;
        v->u[2] = mode | (flags << 4) | ((taps_done & 0x0Fu) << 8);
        if (benv == 0.0f && nenv == 0.0f && m1[0] == 0.0f && m1[1] == 0.0f &&
            m2[0] == 0.0f && m2[1] == 0.0f && (tap_n == 0u || taps_done >= max_taps)) {
            v->gate = 0;
            v->stage = 4;
            v->env = 0.0f;
        }
    }
}

static void sd_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_sd_clap = {
    "SNARE", {240, 240, 240},
    {"TUNE", "SNAP", "COLOR", "DECAY"},
    {"909 SD", "808 SD", "909 CLAP", "808 CLAP", "RIM", "ELECTRO", "FM SNARE", "SD+CLAP"},
    {{42, 42, 58, 48}, 0, {0, 96, 20, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.27f, sd_block, sd_note, sd_render, 0, sd_draw, 0
};
