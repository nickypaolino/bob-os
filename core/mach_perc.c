/* BOB-OS V08 Wave 2 — M9: PERC (Bridged-T Toms/Congas/Tabla + 3-Mode Modal Wood/Clave + Zap/FM).
 *
 * Full drum-bus one-shot percussion engine (def_drum_bus = 1, plays note 60 by default,
 * never ducked by sidechain; CHROMATIC (ARP | KEYS) and TRIG note still pitch it across 27+ semitones).
 *
 * 3 shared Core-2 code paths across 8 ALGOs (re-timed strictly to H1_SR_HZ = 44,117.65 Hz):
 *   Path 0 (PRM_MEMBRANE): Retuned bridged-T membrane resonator + curved pitch bend + slap noise
 *                          (TOM, CONGA, BONGO, TABLA)
 *   Path 1 (PRM_MODAL):    Plaits-style 3-mode inharmonic wood/clave resonator (CLAVE, WOODBLK)
 *   Path 2 (PRM_ZAPFM):    Pitched electro laser zap & 2-op harmonic/inharmonic FM perc (ZAP, FM PERC)
 *
 * Silicon Laws enforced:
 *  - Core-0 perc_note() unpacks variant table from XIP .rodata into SRAM Voice.s[] / Voice.u[].
 *  - Core-2-safe .c1_text perc_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    mathx.h/dsp.h (zero bare <math.h>, zero doubles), and OVERWRITES out[i] = sig. */
#include "internal.h"
#include "dsp.h"

enum {
    PRM_MEMBRANE = 0,    /* Bridged-T membrane resonator + curved bend + palm slap (TOM/CONGA/BONGO/TABLA) */
    PRM_MODAL    = 1,    /* 3-mode high-Q wood/clave modal bank (CLAVE, WOODBLK) */
    PRM_ZAPFM    = 2     /* Exponential laser zap (flags=0) or 2-Op FM Perc (flags=1) */
};

typedef struct PercCfg {
    uint8_t mode;
    uint8_t flags;       /* PRM_MEMBRANE: bit0=tabla up-bend; PRM_MODAL: bit0=3-mode wood; PRM_ZAPFM: bit0=FM perc */
    f32 f_mul;           /* base frequency multiplier */
    f32 bend_mul;        /* pitch bend depth scale */
    f32 ratio1;          /* 2nd modal ratio / FM mod ratio */
    f32 ratio2;          /* 3rd modal ratio / slap tone */
    f32 slap_mix;        /* mallet / hand slap transient level */
    f32 dec_mul;         /* decay time scale */
} PercCfg;

/* Unpacked ONLY on Core 0 inside perc_note() — never read from Core 2! */
static const PercCfg PERC_CFG[NALGO] = {
    /* 0: TOM     */ {PRM_MEMBRANE, 0, 0.72f, 1.15f, 1.59f, 0.25f, 0.32f, 1.25f},
    /* 1: CONGA   */ {PRM_MEMBRANE, 0, 1.12f, 0.75f, 1.48f, 0.45f, 0.55f, 0.92f},
    /* 2: BONGO   */ {PRM_MEMBRANE, 0, 1.72f, 0.90f, 1.52f, 0.58f, 0.62f, 0.58f},
    /* 3: CLAVE   */ {PRM_MODAL,    0, 3.40f, 0.12f, 2.57f, 0.00f, 0.20f, 0.30f},
    /* 4: WOODBLK */ {PRM_MODAL,    1, 2.20f, 0.18f, 2.756f, 5.404f, 0.35f, 0.44f},
    /* 5: TABLA   */ {PRM_MEMBRANE, 1, 1.05f, 1.35f, 1.50f, 0.50f, 0.48f, 1.15f},
    /* 6: ZAP     */ {PRM_ZAPFM,    0, 0.95f, 2.80f, 1.00f, 0.35f, 0.18f, 0.68f},
    /* 7: FM PERC */ {PRM_ZAPFM,    1, 1.25f, 0.65f, 2.414f, 0.60f, 0.24f, 0.85f}
};

static void perc_block(const Blk *b) { (void)b; }

static void perc_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    const PercCfg *c = &PERC_CFG[a];
    v->ph[0] = 0.0f;                             /* osc phase / modal 2 ic1 */
    v->ph[1] = 0.0f;                             /* mod phase / modal 2 ic2 */
    v->ph[2] = 0.0f;                             /* modal 3 ic1 */
    v->ph[3] = 0.0f;                             /* modal 3 ic2 */
    v->s[0] = 1.0f;                              /* exciter / amp env */
    v->s[1] = 1.0f;                              /* pitch bend env */
    v->s[2] = 1.0f;                              /* slap / fast transient env */
    v->s[3] = 0.0f;                              /* modal 1 ic1 */
    v->s[4] = 0.0f;                              /* modal 1 ic2 */
    v->s[5] = 0.0f;                              /* slap LP / tabla swell state */
    v->s[6] = c->f_mul;
    v->s[7] = c->bend_mul;
    v->s[8] = c->ratio1;
    v->s[9] = c->ratio2;
    v->s[10] = c->slap_mix;
    v->s[11] = c->dec_mul;
    v->s[12] = 0.0f;                             /* FM feedback last mod */
    v->s[13] = 0.0f;
    v->u[0] = 0x3C6EF372u ^ ((uint32_t)v->idx * 2654435761u) ^ (v->serial * 2246822519u);
    v->u[1] = (uint32_t)c->mode | ((uint32_t)c->flags << 8);
    v->u[2] = (uint32_t)a;
}

static H1_RAM_DSP void perc_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    uint32_t mode = v->u[1] & 0xFFu;
    uint32_t flags = (v->u[1] >> 8) & 0xFFu;
    f32 semi = clampf((v->pitch - 60.0f) + b->bend, -24.0f, 36.0f);
    f32 pitch_mul = exp2fx(semi * (1.0f / 12.0f));
    /* K1 TUNE: musical 2.5-octave sweep centered cleanly around 180 Hz * f_mul */
    f32 fbase = clampf((88.0f * exp2fx(b->k[0] * 2.65f)) * v->s[6] * pitch_mul, 42.0f, 5200.0f);
    f32 bend_k = b->k[1];
    f32 tone_k = b->k[2];
    f32 dec_s = (0.016f * exp2fx(b->k[3] * 5.20f)) * v->s[11];

    f32 p0 = v->ph[0], p1 = v->ph[1];
    f32 m3[2] = {v->ph[2], v->ph[3]};
    f32 env = v->s[0], penv = v->s[1], senv = v->s[2];
    f32 m1[2] = {v->s[3], v->s[4]};
    f32 lp_s = v->s[5], last_m = v->s[12];
    uint32_t rng = v->u[0];
    int i;

    if (mode == PRM_MEMBRANE) {
        /* Path 0: Retuned Bridged-T Membrane Resonator + Curved Pitch Bend (TOM, CONGA, BONGO, TABLA) */
        int is_tabla = (flags & 1u) != 0u;
        /* Smoothly saturating Q: monotonically spans DECAY 0..100 at any TUNE with zero cliff or ZDF instability */
        f32 q1_raw = H1_PI * fbase * dec_s * 0.85f;
        f32 q1 = clampf(q1_raw / (1.0f + q1_raw * (1.0f / 900.0f)), 3.0f, 850.0f);
        f32 k1 = 1.0f / q1;
        f32 f2_mul = v->s[8] * (0.90f + 0.25f * tone_k);
        f32 q2_raw = H1_PI * fbase * f2_mul * dec_s * 0.42f;
        f32 q2 = clampf(q2_raw / (1.0f + q2_raw * (1.0f / 550.0f)), 2.5f, 520.0f);
        f32 k2 = 1.0f / q2;
        f32 d_exc  = exp2fx(-1.442695f * isr / 0.0016f);
        f32 d_penv = exp2fx(-1.442695f * isr / (is_tabla ? (0.045f + 0.095f * bend_k) : (0.018f + 0.048f * bend_k)));
        f32 d_slap = exp2fx(-1.442695f * isr / 0.0042f);
        f32 m2[2] = {p0, p1};
        f32 bend_d = (bend_k - (is_tabla ? 0.35f : 0.0f)) * v->s[7];
        f32 slap_g = v->s[10] * (0.35f + 0.95f * tone_k);
        f32 overtone_g = 0.22f + 0.52f * tone_k;

        for (i = 0; i < n; i++) {
            f32 nz = noise_s(&rng), f1_i, f2_i, g1, g2, exc, r1, r2, slap, sig;
            if (is_tabla) {
                /* Tabla curved pitch inflection: rises smoothly then settles */
                f32 curve = penv * (1.0f - penv) * 3.2f + penv * 0.45f;
                f1_i = clampf(fbase * (1.0f + bend_d * curve), 42.0f, 6000.0f);
            } else {
                f1_i = clampf(fbase * (1.0f + bend_d * penv * penv), 42.0f, 6000.0f);
            }
            f2_i = clampf(f1_i * f2_mul, 80.0f, 9500.0f);
            g1 = tanfx(H1_PI * clampf(f1_i * isr, 0.0005f, 0.40f));
            g2 = tanfx(H1_PI * clampf(f2_i * isr, 0.0005f, 0.40f));

            /* Shaped mallet/palm impulse exciting fundamental + membrane overtone */
            lp_s += (env * (1.45f + 0.35f * nz) - lp_s) * (0.28f + 0.45f * tone_k);
            exc = lp_s;
            r1 = tbridge_tick(m1, exc, g1, k1);
            r2 = tbridge_tick(m2, exc * 0.72f, g2, k2);
            slap = (nz - lp_s * 0.25f) * senv * slap_g * 0.45f;

            sig = drum_diode((r1 * 1.35f + r2 * overtone_g + slap) * 0.95f);
            env *= d_exc;
            penv *= d_penv;
            senv *= d_slap;
            out[i] = sig;                        /* overwrite vt[i], never += */
        }
        p0 = m2[0]; p1 = m2[1];

    } else if (mode == PRM_MODAL) {
        /* Path 1: Plaits-Style 3-Mode Modal Woodblock / Clave Resonator */
        int use_m3 = (flags & 1u) != 0u;
        f32 f1_c = clampf(fbase, 180.0f, 5200.0f);
        f32 f2_c = clampf(f1_c * v->s[8] * (0.92f + 0.18f * bend_k), 300.0f, 11500.0f);
        f32 f3_c = clampf(f1_c * v->s[9] * (0.92f + 0.18f * bend_k), 500.0f, 13500.0f);
        f32 q1_raw = H1_PI * f1_c * dec_s * 1.10f;
        f32 q2_raw = H1_PI * f2_c * dec_s * 0.65f;
        f32 q3_raw = H1_PI * f3_c * dec_s * 0.40f;
        f32 q1 = clampf(q1_raw / (1.0f + q1_raw * (1.0f / 950.0f)), 6.0f, 900.0f);
        f32 q2 = clampf(q2_raw / (1.0f + q2_raw * (1.0f / 700.0f)), 5.0f, 660.0f);
        f32 q3 = clampf(q3_raw / (1.0f + q3_raw * (1.0f / 500.0f)), 4.0f, 470.0f);
        Svf s1, s2, s3;
        f32 d_exc = exp2fx(-1.442695f * isr / 0.0009f);
        f32 m2[2] = {p0, p1};
        f32 g_m2 = 0.28f + 0.55f * tone_k;
        f32 g_m3 = use_m3 ? (0.14f + 0.36f * tone_k) : 0.0f;

        svf_set(&s1, f1_c, q1, isr);
        svf_set(&s2, f2_c, q2, isr);
        if (use_m3) svf_set(&s3, f3_c, q3, isr);

        for (i = 0; i < n; i++) {
            f32 nz = noise_s(&rng);
            f32 imp = env * (1.65f + 0.40f * nz * tone_k);
            f32 r1 = tbridge_svf(&s1, m1, imp);
            f32 r2 = tbridge_svf(&s2, m2, imp * 0.85f);
            f32 r3 = use_m3 ? tbridge_svf(&s3, m3, imp * 0.65f) : 0.0f;
            f32 sig = tanh_fast((r1 * 1.10f + r2 * g_m2 + r3 * g_m3) * 0.95f);
            env *= d_exc;
            out[i] = sig;
        }
        p0 = m2[0]; p1 = m2[1];

    } else {
        /* Path 2: Electro Laser Zap (flags=0) OR 2-Op Harmonic/Inharmonic FM Perc (flags=1) */
        int is_fm = (flags & 1u) != 0u;
        f32 d_env  = exp2fx(-1.442695f * isr / maxf(0.015f, dec_s * 1.45f));
        f32 d_penv = exp2fx(-1.442695f * isr / (is_fm ? (0.012f + 0.045f * bend_k) : (0.015f + 0.085f * bend_k)));
        f32 d_slap = exp2fx(-1.442695f * isr / 0.005f);
        f32 mod_r  = v->s[8] * (0.60f + 1.10f * tone_k);
        f32 fm_idx = 0.35f + 2.85f * tone_k;
        f32 bend_oct = 1.0f + bend_k * v->s[7] * 3.0f;

        for (i = 0; i < n; i++) {
            f32 nz = noise_s(&rng), sig;
            f32 f = clampf(fbase * (1.0f + (bend_oct - 1.0f) * penv * penv), 36.0f, 11000.0f);
            p0 += f * isr;
            if (p0 >= 1.0f) p0 -= (f32)ifloor(p0);
            if (is_fm) {
                f32 mod;
                p1 += clampf(f * mod_r * isr, 0.0004f, 0.45f);
                if (p1 >= 1.0f) p1 -= (f32)ifloor(p1);
                mod = tsin(p1 + 0.22f * tone_k * last_m);
                last_m = mod;
                sig = tsin(p0 + fm_idx * (0.20f + 0.80f * penv) * mod) * env;
                sig += nz * senv * v->s[10] * 0.45f;
                sig = drum_diode(sig * 1.05f);
            } else {
                /* Electro laser zap: sine-to-saw morph + steep exponential pitch dive (P2-4 level trimmed) */
                f32 s0 = tsin(p0);
                f32 sw = saw_bl(p0, clampf(f * isr, 0.0005f, 0.45f));
                sig = (s0 * (1.0f - tone_k * 0.65f) + sw * (tone_k * 0.65f)) * env;
                sig += nz * senv * v->s[10] * 0.35f;
                sig = tanh_fast(sig * 1.30f) * 1.48f;
            }
            env *= d_env;
            penv *= d_penv;
            senv *= d_slap;
            out[i] = sig;
        }
    }

    if (env < 0.0003f) env = 0.0f;
    if (penv < 0.0003f) penv = 0.0f;
    if (senv < 0.0003f) senv = 0.0f;
    if (absf(m1[0]) < 1.0e-6f) m1[0] = 0.0f;
    if (absf(m1[1]) < 1.0e-6f) m1[1] = 0.0f;
    if (mode != PRM_ZAPFM) {
        if (absf(p0) < 1.0e-6f) p0 = 0.0f;
        if (absf(p1) < 1.0e-6f) p1 = 0.0f;
    }
    if (absf(m3[0]) < 1.0e-6f) m3[0] = 0.0f;
    if (absf(m3[1]) < 1.0e-6f) m3[1] = 0.0f;
    if (absf(lp_s) < 1.0e-7f) lp_s = 0.0f;

    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = m3[0]; v->ph[3] = m3[1];
    v->s[0] = env; v->s[1] = penv; v->s[2] = senv;
    v->s[3] = m1[0]; v->s[4] = m1[1]; v->s[5] = lp_s; v->s[12] = last_m;
    v->u[0] = rng;
    if (env == 0.0f && m1[0] == 0.0f && m1[1] == 0.0f &&
        (mode == PRM_ZAPFM || (p0 == 0.0f && p1 == 0.0f && m3[0] == 0.0f && m3[1] == 0.0f))) {
        v->gate = 0;
        v->stage = 4;
        v->env = 0.0f;
    }
}

static void perc_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_perc = {
    "PERC", {240, 240, 240},
    {"TUNE", "BEND", "TONE", "DECAY"},
    {"TOM", "CONGA", "BONGO", "CLAVE", "WOODBLK", "TABLA", "ZAP", "FM PERC"},
    {{46, 48, 46, 52}, 0, {0, 96, 22, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.27f, perc_block, perc_note, perc_render, 0, perc_draw, 0
};
