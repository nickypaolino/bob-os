/* BOB-OS V08 — M4: BASS-303 (Zero-Div 2x-Oversampled PolyBLEP + Screaming 18dB Diode / 24dB Moog Ladder).
 *
 * Silicon Laws & Studio DSP Upgrades:
 *  - Core-0 b303_note() unpacks variant constants from XIP .rodata into SRAM Voice.s[]/u[].
 *  - Core-2-safe .c1_text b303_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    mathx.h/dsp.h (zero bare <math.h>), endpoint-interpolates (G, inv_den) across the 2x block
 *    (2 fdiv.s instead of 320!), uses zero-div tanh_fast(), and OVERWRITES out[i] = sig.
 *  - Authentic 3-pole Diode feedback up to k=7.1 (true screaming TB-303 acid resonance up to RESO=100!)
 *    and crisp 4-pole Moog ladder up to k=3.86 with wide beating D&B REESE detune. */
#include "internal.h"
#include "dsp.h"

typedef struct B303Cfg {
    uint8_t is_moog;     /* 0 = 18dB TB-303 diode ladder, 1 = 24dB Moog transistor ladder */
    uint8_t osc_mode;    /* 0=saw, 1=303 sqr, 2=sub, 3=hollow, 4=dual, 5=reese */
    f32 drive;           /* pre-ladder analog saturation */
    f32 res_max;         /* max ladder feedback k (3-pole diode ~7.1, 4-pole moog ~3.86) */
    f32 env_dec_s;       /* base filter envelope decay time */
} B303Cfg;

/* Unpacked ONLY on Core 0 inside b303_note() — never read from Core 2! */
static const B303Cfg B303_CFG[NALGO] = {
    /* 0: 303 SAW    */ {0, 0, 1.18f, 7.10f, 0.24f},
    /* 1: 303 SQR    */ {0, 1, 1.22f, 7.20f, 0.22f},
    /* 2: 303 SUB    */ {0, 2, 1.15f, 6.90f, 0.28f},
    /* 3: 303 HOLLOW */ {0, 3, 1.25f, 7.35f, 0.19f},
    /* 4: MOOG SAW   */ {1, 0, 1.12f, 3.86f, 0.34f},
    /* 5: MOOG DUAL  */ {1, 4, 1.14f, 3.82f, 0.36f},
    /* 6: MOOG SUB   */ {1, 2, 1.10f, 3.78f, 0.40f},
    /* 7: REESE MONO */ {1, 5, 1.22f, 3.55f, 0.44f}
};

static void b303_block(const Blk *b) { (void)b; }

static void b303_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    const B303Cfg *c = &B303_CFG[a];
    f32 acc = (v->vel >= 115u) ? 1.0f : 0.0f;    /* TB-303 Accent threshold */
    v->ph[0] = 0.0f;
    v->ph[1] = 0.27f;
    v->ph[2] = 0.0f;
    v->s[0] = 0.0f; v->s[1] = 0.0f;              /* 4-pole ZDF ladder states s0..s3 */
    v->s[2] = 0.0f; v->s[3] = 0.0f;
    v->s[4] = 1.0f;                              /* main diode filter envelope */
    v->s[5] = acc;                               /* accent capacitor charge */
    v->s[6] = 0.0f;                              /* diode feedback HPF state */
    v->s[7] = 0.0f;                              /* smoothed ladder G */
    v->s[8] = c->drive;
    v->s[9] = c->res_max;
    v->s[10] = c->env_dec_s;
    v->s[11] = acc;                              /* remembered accent flag */
    v->u[0] = (uint32_t)c->is_moog;
    v->u[1] = (uint32_t)c->osc_mode;
}

static H1_RAM_DSP void b303_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr2 = b->isr * 0.5f;                    /* 2x oversampled internal step! */
    f32 freq = mtof(v->pitch + b->bend);
    f32 dt0 = clampf(freq * isr2, 0.0001f, 0.38f);
    f32 wave_k = b->k[0];
    f32 cut_k = b->k[1];
    f32 res_k = b->k[2];
    f32 emod_k = b->k[3];
    uint32_t is_moog = v->u[0];
    uint32_t omode = v->u[1];
    f32 drv = v->s[8];
    f32 acc_flag = v->s[11];

    /* 303 Accent tightens decay & boosts cutoff/reso like the real analog accent cap! */
    f32 dec_s = v->s[10] * (0.30f + 1.45f * emod_k) * (acc_flag > 0.5f ? 0.60f : 1.0f);
    f32 denv = exp2fx(-1.442695f * isr2 / maxf(0.022f, dec_s));
    f32 dacc = exp2fx(-1.442695f * isr2 / 0.045f);

    /* Wide lush beating for REESE MONO (~32..75 ct) & tight punchy spread for MOOG DUAL (~10..26 ct) */
    f32 det_r = (omode == 5u) ? (1.0185f + 0.026f * wave_k) : (1.0055f + 0.010f * wave_k);
    f32 dt1 = clampf(dt0 * det_r, 0.0001f, 0.38f);
    f32 dt_sub = dt0 * 0.5f;
    f32 pw = clampf(0.16f + 0.36f * wave_k, 0.14f, 0.54f);

    /* Linear+curved resonance response so top 50..100 of RESO screams dramatically! */
    f32 res_eff = clampf(res_k + 0.12f * acc_flag * emod_k, 0.0f, 1.0f);
    f32 res_c = res_eff * (0.35f + 0.65f * res_eff);
    f32 k_fb = res_c * v->s[9];
    f32 bass_comp = is_moog ? (1.0f + 0.52f * res_eff) : (1.0f + 0.36f * res_eff);

    f32 ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2];
    f32 s0 = v->s[0], s1 = v->s[1], s2 = v->s[2], s3 = v->s[3];
    f32 fenv = v->s[4], aenv = v->s[5], fb_hp = v->s[6], G_cur = v->s[7];
    int i;

    /* Endpoint-interpolated ladder coefficients across 2x block (2 fdiv.s instead of 320!) */
    f32 env_push = (emod_k * 5.6f + acc_flag * 1.80f) * fenv + acc_flag * 0.90f * aenv;
    f32 base_hz = is_moog ? 72.0f : 62.0f;
    f32 fc = clampf(base_hz * exp2fx(cut_k * 7.2f + env_push), 42.0f, 16000.0f);
    f32 g_tgt = tanfx(H1_PI * clampf(fc * isr2, 0.0005f, 0.38f));
    f32 G_tgt = g_tgt / (1.0f + g_tgt);
    if (G_cur <= 0.0f) G_cur = G_tgt;
    {
        f32 inv_2n = 1.0f / (f32)(n * 2);
        f32 dG = (G_tgt - G_cur) * inv_2n;
        f32 G_start = G_cur;
        f32 Gn0 = is_moog ? (G_start * G_start * G_start * G_start) : (G_start * G_start * G_start);
        f32 Gn1 = is_moog ? (G_tgt * G_tgt * G_tgt * G_tgt) : (G_tgt * G_tgt * G_tgt);
        f32 iden0 = 1.0f / (1.0f + k_fb * Gn0);
        f32 iden1 = 1.0f / (1.0f + k_fb * Gn1);
        f32 diden = (iden1 - iden0) * inv_2n;
        f32 inv_den = iden0;
        f32 out_scale = is_moog ? 0.90f : (0.94f / (1.0f + 0.14f * res_eff));

        for (i = 0; i < n; i++) {
            f32 sum = 0.0f;
            int os;
            for (os = 0; os < 2; os++) {
                f32 osc, x, G, one_m_G, S, u, y0, y1, y2, y3;
                ph0 += dt0; if (ph0 >= 1.0f) ph0 -= 1.0f;
                ph1 += dt1; if (ph1 >= 1.0f) ph1 -= 1.0f;
                ph2 += dt_sub; if (ph2 >= 1.0f) ph2 -= 1.0f;

                if (omode == 0u) {
                    f32 sw = saw_bl(ph0, dt0);
                    f32 sq = pulse_bl(ph0, dt0, 0.5f);
                    osc = sw * (1.0f - wave_k * 0.70f) + sq * (wave_k * 0.70f);
                } else if (omode == 1u) {
                    osc = pulse_bl(ph0, dt0, pw) * 0.86f + saw_bl(ph0, dt0) * 0.22f;
                } else if (omode == 2u) {
                    f32 sub = pulse_bl(ph2, dt_sub, 0.5f) * 0.58f;
                    osc = saw_bl(ph0, dt0) * 0.72f + sub * (0.28f + 0.58f * wave_k);
                } else if (omode == 3u) {
                    osc = pulse_bl(ph0, dt0, clampf(0.11f + 0.37f * wave_k, 0.10f, 0.48f)) * 0.92f;
                } else if (omode == 5u) {
                    /* REESE MONO: wide detuned dual saws + crisp -1 oct sub body for authentic D&B growl */
                    f32 a0 = saw_bl(ph0, dt0);
                    f32 a1 = saw_bl(ph1, dt1);
                    f32 sub = tsin(ph2) * 0.34f;
                    osc = (a0 + a1) * 0.48f + sub;
                } else {
                    f32 a0 = saw_bl(ph0, dt0);
                    f32 a1 = saw_bl(ph1, dt1);
                    osc = (a0 + a1) * 0.54f;
                }

                G_cur += dG;
                inv_den += diden;
                G = G_cur;
                one_m_G = 1.0f - G;

                if (!is_moog) {
                    /* 18 dB TB-303 Diode Ladder: true screaming k up to 7.1 + rubbery HPF feedback! */
                    f32 G2 = G * G;
                    S = one_m_G * (G2 * s0 + G * s1 + s2);
                    fb_hp += (S - fb_hp) * 0.032f;
                    x = tanh_fast(osc * (drv + 0.35f * aenv));
                    u = (x * bass_comp - k_fb * (S - fb_hp * 0.35f)) * inv_den;
                    /* Gentle asymmetric diode clip on resonance peak keeps self-osc silky, never harsh */
                    u = tanh_fast(u * 0.78f) * 1.28f;
                    {
                        f32 v0 = (u - s0) * G; y0 = v0 + s0; s0 = y0 + v0;
                        f32 v1 = (y0 - s1) * G; y1 = v1 + s1; s1 = y1 + v1;
                        f32 v2 = (y1 - s2) * G; y2 = v2 + s2; s2 = y2 + v2;
                        sum += tanh_fast(y2 * out_scale);
                    }
                } else {
                    /* 24 dB Moog Transistor Ladder: clean punchy bass + singing harmonic resonance */
                    f32 G2 = G * G, G3 = G2 * G;
                    S = one_m_G * (G3 * s0 + G2 * s1 + G * s2 + s3);
                    x = tanh_fast(osc * (drv + 0.24f * aenv));
                    u = (x * bass_comp - k_fb * S) * inv_den;
                    u = tanh_fast(u * 0.85f) * 1.18f;
                    {
                        f32 v0 = (u - s0) * G; y0 = v0 + s0; s0 = y0 + v0;
                        f32 v1 = (y0 - s1) * G; y1 = v1 + s1; s1 = y1 + v1;
                        f32 v2 = (y1 - s2) * G; y2 = v2 + s2; s2 = y2 + v2;
                        f32 v3 = (y2 - s3) * G; y3 = v3 + s3; s3 = y3 + v3;
                        sum += tanh_fast(y3 * out_scale);
                    }
                }

                fenv *= denv;
                aenv *= dacc;
            }
            out[i] = sum * 0.5f;                 /* 2x decimation; overwrite vt[i], never += */
        }
    }

    if (absf(s0) < 1.0e-7f) s0 = 0.0f;
    if (absf(s1) < 1.0e-7f) s1 = 0.0f;
    if (absf(s2) < 1.0e-7f) s2 = 0.0f;
    if (absf(s3) < 1.0e-7f) s3 = 0.0f;
    if (absf(fb_hp) < 1.0e-7f) fb_hp = 0.0f;
    if (fenv < 1.0e-5f) fenv = 0.0f;
    if (aenv < 1.0e-5f) aenv = 0.0f;

    v->ph[0] = ph0; v->ph[1] = ph1; v->ph[2] = ph2;
    v->s[0] = s0; v->s[1] = s1; v->s[2] = s2; v->s[3] = s3;
    v->s[4] = fenv; v->s[5] = aenv; v->s[6] = fb_hp; v->s[7] = G_tgt;
}

static void b303_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

static void b303_accent(Voice *v)
{
    v->s[5] = 1.0f;
    v->s[11] = 1.0f;
}

const InstDef mach_bass_303 = {
    "BASS303", {240, 240, 240},
    {"WAVE", "CUTOFF", "RESO", "ENVMOD"},
    {"303 SAW", "303 SQR", "303 SUB", "303 HLLW", "MOOG SAW", "MOOG DUL", "MOOG SUB", "REESE"},
    {{18, 36, 62, 68}, 0, {0, 68, 22, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.26f, b303_block, b303_note, b303_render, 0, b303_draw, b303_accent
};
