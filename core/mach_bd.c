/* BOB-OS V08 — M1: BD-ANALOG (Dual-Slope 909/808/Syntakt Rumble & Punch Kick Engine).
 *
 * V08 recovery: the original engine from 0424647, DSP unchanged. Only the ALGO order differs, so saved
 * patterns keep pointing at the same kind of drum when the upstream ports land in the same slots.
 *
 * Silicon Laws enforced:
 *  - Core-0 bd_note() unpacks variant constants from XIP .rodata into SRAM Voice.s[].
 *  - Core-2-safe .c1_text bd_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    mathx.h/dsp.h (zero bare <math.h>), and OVERWRITES out[i] = sig (never +=). */
#include "internal.h"
#include "dsp.h"

typedef struct BdCfg {
    f32 f_mul;       /* base pitch multiplier */
    f32 sw_mul;      /* pitch sweep depth multiplier */
    f32 dec_mul;     /* body decay time scale */
    f32 drive;       /* character saturation (>= 1.0) */
    f32 rumble;      /* Berlin techno sub-rumble bed depth */
    f32 fm_wood;     /* woody FM / harmonic body character */
    f32 click_mul;   /* transient click scale */
} BdCfg;

/* Unpacked ONLY on Core 0 inside bd_note() — never read from Core 2! */
static const BdCfg BD_CFG[NALGO] = {
    /* 0: 909 PUNCH */ {1.00f, 1.05f, 0.88f, 1.25f, 0.00f, 0.14f, 1.05f},
    /* 1: 808 LONG  */ {0.84f, 0.52f, 1.85f, 1.12f, 0.00f, 0.04f, 0.45f},
    /* 2: RUMBLE    */ {0.92f, 1.00f, 1.25f, 1.55f, 0.68f, 0.10f, 0.90f},
    /* 3: HARD TECH */ {1.08f, 1.38f, 0.80f, 2.35f, 0.22f, 0.22f, 1.35f},
    /* 4: PLASTIC   */ {1.16f, 0.92f, 0.72f, 1.30f, 0.00f, 0.62f, 0.85f},
    /* 5: SUB SINE  */ {0.76f, 0.32f, 1.60f, 1.00f, 0.00f, 0.00f, 0.22f},
    /* 6: KNOCK     */ {1.28f, 1.25f, 0.52f, 1.42f, 0.00f, 0.36f, 1.40f},
    /* 7: GABBER    */ {1.12f, 1.65f, 1.15f, 4.40f, 0.18f, 0.30f, 1.45f}
};

static void bd_block(const Blk *b) { (void)b; }

static void bd_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    const BdCfg *c = &BD_CFG[a];
    v->ph[0] = 0.0f;
    v->ph[1] = 0.0f;
    v->ph[2] = 0.0f;
    v->s[0] = 1.0f;                              /* penv1: fast transient snap */
    v->s[1] = 1.0f;                              /* penv2: body pitch drop */
    v->s[2] = 1.0f;                              /* benv: internal body amp */
    v->s[3] = 1.0f;                              /* cenv: beater click env */
    v->s[4] = 0.0f;                              /* renv: rumble swell env */
    v->s[5] = 0.0f;                              /* click LP state */
    v->s[6] = 0.0f;                              /* rumble LP1 */
    v->s[7] = 0.0f;                              /* rumble LP2 */
    v->s[8] = c->f_mul;
    v->s[9] = c->sw_mul;
    v->s[10] = c->dec_mul;
    v->s[11] = c->drive;
    v->s[12] = c->rumble;
    v->s[13] = c->fm_wood;
    v->u[0] = 0xA511E9B3u ^ ((uint32_t)v->idx * 2654435761u) ^ (v->serial * 2246822519u);
    v->u[1] = (uint32_t)a;
    v->u[2] = (uint32_t)(c->click_mul * 1024.0f);
}

static H1_RAM_DSP void bd_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    f32 semi = clampf((v->pitch - 60.0f) + b->bend, -24.0f, 36.0f);
    f32 fbase = (34.0f + b->k[0] * 76.0f) * v->s[8] * exp2fx(semi * (1.0f / 12.0f));
    f32 sweep = (35.0f + b->k[1] * 565.0f) * v->s[9];
    f32 clk_g = b->k[2] * ((f32)v->u[2] * (1.0f / 1024.0f));
    f32 dec_s = (0.042f * exp2fx(b->k[3] * 4.9f)) * v->s[10];
    f32 drv = v->s[11];
    f32 drv_comp = 1.0f / (1.0f + 0.42f * (drv - 1.0f));
    f32 rumble_g = v->s[12] * (0.45f + 0.55f * b->k[3]);
    f32 fm_wood = v->s[13];

    /* Decay factors computed once per CTRL=32 block via H1_INL exp2fx (zero libm!) */
    f32 dp1  = exp2fx(-1.442695f * isr / 0.0042f);                 /* 4.2 ms beater snap */
    f32 dp2  = exp2fx(-1.442695f * isr / (0.022f + 0.032f * b->k[1])); /* 22..54 ms body sweep */
    f32 dbod = exp2fx(-1.442695f * isr / maxf(0.025f, dec_s));
    f32 dclk = exp2fx(-1.442695f * isr / 0.0028f);                 /* 2.8 ms crisp click */
    f32 drlp = 1.0f - exp2fx(-1.442695f * H1_TAU * 105.0f * isr);  /* 105 Hz rumble lowpass */

    f32 ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2];
    f32 p1 = v->s[0], p2 = v->s[1], benv = v->s[2], cenv = v->s[3], renv = v->s[4];
    f32 clp = v->s[5], rlp1 = v->s[6], rlp2 = v->s[7];
    uint32_t rng = v->u[0];
    int i;

    for (i = 0; i < n; i++) {
        f32 f = fbase + sweep * (0.42f * p1 * p1 + 0.58f * p2 * p2);
        f32 body, click, sig, nz;
        if (f > 9000.0f) f = 9000.0f;

        ph0 += f * isr;
        if (ph0 >= 1.0f) ph0 -= (f32)ifloor(ph0);

        /* Secondary modulator for woody PLASTIC/KNOCK or detuned RUMBLE sub */
        ph1 += (fm_wood > 0.05f ? (f * 1.498f) : (fbase * 0.992f)) * isr;
        if (ph1 >= 1.0f) ph1 -= (f32)ifloor(ph1);

        if (fm_wood > 0.05f) {
            f32 mod = tsin(ph1) * fm_wood * (0.25f + 0.75f * p2);
            body = tsin(ph0 + mod * 0.35f) * benv;
        } else {
            f32 s0 = tsin(ph0);
            body = (s0 + 0.08f * tsin(ph0 + ph0) * p2) * benv;
        }

        /* Crisp beater click: pitched punch + high-passed noise transient */
        nz = noise_s(&rng);
        clp += (nz - clp) * 0.28f;
        ph2 += (1150.0f + 1600.0f * p1) * isr;
        if (ph2 >= 1.0f) ph2 -= (f32)ifloor(ph2);
        click = (tsin(ph2) * 0.42f + (nz - clp) * 0.65f) * cenv * clk_g;

        sig = body + click;

        /* Berlin Techno Rolling Sub-Rumble tail (swells smoothly behind the transient) */
        if (rumble_g > 0.01f) {
            f32 r_in = nz * 0.95f + tsin(ph1) * 0.45f;
            rlp1 += (r_in - rlp1) * drlp;
            rlp2 += (rlp1 - rlp2) * drlp;
            renv += ((1.0f - p2) * benv - renv) * 0.0025f;
            sig += tanh_fast(rlp2 * 2.1f) * renv * rumble_g;
        }

        if (drv > 1.01f)
            sig = tanh_fast(sig * drv + 0.06f * (drv - 1.0f) * sig * sig) * drv_comp;
        else
            sig = tanh_fast(sig);

        p1 *= dp1;
        p2 *= dp2;
        benv *= dbod;
        cenv *= dclk;
        out[i] = sig;                            /* overwrite vt[i], never += */
    }

    if (p1 < 0.0003f) p1 = 0.0f;
    if (p2 < 0.0003f) p2 = 0.0f;
    if (benv < 0.0003f) benv = 0.0f;
    if (cenv < 0.0003f) cenv = 0.0f;
    if (renv < 0.0003f) renv = 0.0f;
    if (absf(clp) < 1.0e-7f) clp = 0.0f;
    if (absf(rlp1) < 1.0e-7f) rlp1 = 0.0f;
    if (absf(rlp2) < 1.0e-7f) rlp2 = 0.0f;

    v->ph[0] = ph0; v->ph[1] = ph1; v->ph[2] = ph2;
    v->s[0] = p1; v->s[1] = p2; v->s[2] = benv; v->s[3] = cenv; v->s[4] = renv;
    v->s[5] = clp; v->s[6] = rlp1; v->s[7] = rlp2;
    v->u[0] = rng;
    if (benv == 0.0f && cenv == 0.0f && renv == 0.0f) {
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
    {"TUNE", "SWEEP", "CLICK", "DECAY"},
    {"909 PUNCH", "808 LONG", "RUMBLE", "HARD TECH", "PLASTIC", "SUB SINE", "KNOCK", "GABBER"},
    {{45, 55, 42, 54}, 0, {0, 96, 22, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.27f, bd_block, bd_note, bd_render, 0, bd_draw, 0
};
