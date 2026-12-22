/* BOB-OS V08 — M6: VA-POLY (Crystal-Clear PolyBLEP Analog Poly + Authentic Stereo Juno Chorus).
 *
 * Silicon Laws & Studio DSP Upgrades:
 *  - Core-0 va_note() unpacks variant config from XIP .rodata into SRAM Voice.s[]/u[].
 *  - Core-2-safe .c1_text va_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    PolyBLEP/tsin/tanh_fast (zero bare <math.h>, zero inner-loop fdiv.s), and OVERWRITES out[i].
 *  - Eliminates chord low-end mud: zero forced sub bleed when K3 SUB=0, gentle 115 Hz HPF on
 *    upper chord notes, wide unmistakable SHAPE/DETUNE (up to +-62 ct supersaw), and 8 truly
 *    distinct classic analog voices! */
#include "internal.h"
#include "dsp.h"

typedef struct VaCfg {
    uint8_t mode;        /* 0=juno_saw, 1=pwm, 2=super_det, 3=5th, 4=sync, 5=brass, 6=strings, 7=bell_saw */
    f32 osc2_st;         /* osc2 semitone interval (0, +7, +12) */
    f32 det_scale;       /* detune spread multiplier */
    f32 sub_bias;        /* subtle character sub floor (0 on bright pads to prevent chord mud!) */
} VaCfg;

/* Unpacked ONLY on Core 0 inside va_note() — never read from Core 2! */
static const VaCfg VA_CFG[NALGO] = {
    /* 0: JUNO SAW */ {0,  0.0f, 1.00f, 0.00f},
    /* 1: PWM PAD  */ {1,  0.0f, 1.15f, 0.00f},
    /* 2: SUPR DET */ {2,  0.0f, 1.95f, 0.00f},
    /* 3: PROPH 5T */ {3,  7.0f, 1.05f, 0.00f},
    /* 4: SYNC LD  */ {4,  0.0f, 0.75f, 0.00f},
    /* 5: POLY BRS */ {5,  0.0f, 1.25f, 0.06f},
    /* 6: WARM STR */ {6, 12.0f, 1.45f, 0.00f},
    /* 7: BELL SAW */ {7, 12.0f, 0.90f, 0.00f}
};

static void va_block(const Blk *b) { (void)b; }

static void va_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    const VaCfg *c = &VA_CFG[a];
    v->ph[0] = v->r1 * 0.5f;
    v->ph[1] = v->r2 * 0.5f;
    v->ph[2] = 0.0f;                             /* -1 oct sub phase */
    v->ph[3] = v->r1 * 0.37f;                    /* 3rd detuned shimmer / +19st chime phase */
    v->ph[4] = v->r2 * 0.71f;                    /* internal slow PWM animation phase */
    v->s[0] = 1.0f;                              /* pitch/sync transient envelope (BRS / SYNC / BELL) */
    v->s[1] = c->osc2_st;
    v->s[2] = c->det_scale;
    v->s[3] = c->sub_bias;
    v->s[4] = 0.0f;                              /* air-noise LP state */
    v->s[5] = 0.0f;                              /* 115 Hz chord-clarity HPF state */
    v->u[0] = (uint32_t)c->mode;
    v->u[1] = 0x9E3779B9u ^ ((uint32_t)v->idx * 2654435761u) ^ (v->serial * 3266489917u);
}

static H1_RAM_DSP void va_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    uint32_t mode = v->u[0];
    f32 shape = b->k[0];                         /* K1 SHAPE / PWM / SYNC */
    f32 det_k = b->k[1] * v->s[2];               /* K2 DETUNE (dramatic up to +-65 cents!) */
    f32 sub_k = b->k[2];                         /* K3 SUB / AIR NOISE */
    f32 pitch = v->pitch + b->bend;
    f32 penv = v->s[0];
    f32 dp = exp2fx(-1.442695f * isr / (mode == 5u ? 0.065f : (mode == 7u ? 0.32f : 0.14f)));

    /* Brass iconic upward pitch bloom on attack */
    if (mode == 5u) pitch -= 0.32f * penv;

    {
        f32 f0 = mtof(pitch);
        f32 det_st = det_k * 0.52f;              /* wide musical spread */
        f32 dt0 = clampf(f0 * isr, 0.0001f, 0.45f);
        f32 dt1 = clampf(mtof(pitch + v->s[1] + det_st) * isr, 0.0001f, 0.45f);
        f32 dt2 = dt0 * 0.5f;                    /* -1 oct square sub */
        f32 dt3 = clampf(mtof(pitch + (mode == 7u ? 19.0f : -det_st * 0.92f)) * isr, 0.0001f, 0.45f);
        f32 lfo_p = v->ph[4];
        f32 pw_mod = (mode == 1u) ? (0.14f * tsin(lfo_p)) : 0.0f;
        f32 pw0 = clampf(0.10f + 0.78f * shape + pw_mod, 0.08f, 0.92f);
        f32 pw1 = clampf(0.88f - 0.74f * shape - pw_mod, 0.08f, 0.92f);
        f32 sync_ratio = 1.05f + shape * 5.2f + penv * 2.2f;
        f32 sync_dt = clampf(f0 * sync_ratio * isr, 0.0001f, 0.45f);
        f32 inv_dt0 = (mode == 4u) ? (sync_dt / maxf(dt0, 1.0e-5f)) : 0.0f;

        f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3];
        f32 air_lp = v->s[4], hpf_s = v->s[5];
        uint32_t rng = v->u[1];
        /* Zero forced sub mud when K3=0; smooth linear sub when dialed in */
        f32 sub_lvl = clampf(sub_k * 0.78f + v->s[3], 0.0f, 0.82f);
        f32 air_lvl = maxf(0.0f, (sub_k - 0.50f) * 0.42f);
        /* Gentle 115 Hz chord-clarity HPF on upper poly notes when SUB is low */
        f32 hpf_k = (pitch >= 54.0f && sub_k < 0.25f) ? (H1_TAU * 115.0f * isr) : 0.0f;
        int i;

        lfo_p += 0.62f * (f32)n * isr;
        if (lfo_p >= 1.0f) lfo_p -= 1.0f;

        for (i = 0; i < n; i++) {
            f32 o0, o1, sub, sig;
            int wrapped = 0;

            p0 += dt0;
            if (p0 >= 1.0f) { p0 -= 1.0f; wrapped = 1; }
            p1 += (mode == 4u ? sync_dt : dt1);
            if (mode == 4u && wrapped) p1 = p0 * inv_dt0;
            if (p1 >= 1.0f) p1 -= (f32)ifloor(p1);
            p2 += dt2; if (p2 >= 1.0f) p2 -= 1.0f;
            p3 += dt3; if (p3 >= 1.0f) p3 -= 1.0f;

            if (mode == 0u) {
                /* 0 JUNO SAW: crisp Roland DCO saw <-> dramatic hollow pulse sweep */
                o0 = saw_bl(p0, dt0);
                o1 = pulse_bl(p1, dt1, pw0);
                sig = o0 * (0.92f - 0.72f * shape) + o1 * (0.14f + 0.78f * shape);
            } else if (mode == 1u) {
                /* 1 PWM PAD: lush animated dual counter-phase PWM hollow pad */
                o0 = pulse_bl(p0, dt0, pw0);
                o1 = pulse_bl(p1, dt1, pw1);
                sig = (o0 + o1) * 0.54f;
            } else if (mode == 2u) {
                /* 2 SUPR DET: massive JP-8000 detuned supersaw stack */
                f32 s0 = saw_bl(p0, dt0);
                f32 s1 = saw_bl(p1, dt1);
                f32 s2 = saw_bl(p3, dt3);
                f32 s3 = pulse_bl(p0, dt0, pw0) * shape * 0.35f;
                sig = (s0 * 0.36f + s1 * 0.34f + s2 * 0.34f) + s3;
            } else if (mode == 3u) {
                /* 3 PROPH 5T: bold Prophet saw + loud resonant fifth (+7 st) */
                o0 = saw_bl(p0, dt0) * (1.0f - shape * 0.55f) + pulse_bl(p0, dt0, 0.25f) * (shape * 0.55f);
                o1 = saw_bl(p1, dt1);
                sig = o0 * 0.56f + o1 * (0.48f + 0.22f * shape);
            } else if (mode == 4u) {
                /* 4 SYNC LD: screaming Prophet-5 hard-sync slave saw */
                o0 = saw_bl(p0, dt0);
                o1 = saw_bl(p1, sync_dt);
                sig = o0 * 0.24f + o1 * 0.80f;
            } else if (mode == 5u) {
                /* 5 POLY BRS: punchy fat dual-saw brass with crisp harmonic bite */
                o0 = saw_bl(p0, dt0);
                o1 = saw_bl(p1, dt1);
                sig = (o0 * 0.56f + o1 * 0.54f) * (0.85f + 0.28f * penv);
            } else if (mode == 6u) {
                /* 6 WARM STR: Solina/Juno ensemble strings (root + airy +12 st octave shimmer!) */
                o0 = saw_bl(p0, dt0) * 0.42f + saw_bl(p3, dt3) * 0.38f;
                o1 = pulse_bl(p1, dt1, pw0) * (0.28f + 0.30f * shape);
                sig = o0 + o1;
            } else {
                /* 7 BELL SAW: crystalline FM-tinged chime (+12 st & +19 st) over warm saw body */
                f32 bell = (tsin(p1 + 0.22f * penv * tsin(p3)) * 0.55f + tsin(p3) * 0.28f * penv);
                o0 = saw_bl(p0, dt0) * (0.58f - 0.38f * shape) + tsin(p0) * (0.24f + 0.22f * shape);
                sig = o0 + bell * (0.35f + 0.52f * shape);
            }

            if (sub_lvl > 0.005f) {
                sub = pulse_bl(p2, dt2, 0.5f) * sub_lvl * 0.44f;
                sig += sub;
            }
            if (air_lvl > 0.002f) {
                f32 nz = noise_s(&rng);
                air_lp += (nz - air_lp) * 0.24f;
                sig += (nz - air_lp) * air_lvl;
            }
            if (hpf_k > 0.0f) {
                hpf_s += (sig - hpf_s) * hpf_k;
                sig -= hpf_s;
            }

            out[i] = tanh_fast(sig * 0.82f);     /* zero-div smooth saturation; overwrite vt[i] */
            penv *= dp;
        }

        if (penv < 1.0e-5f) penv = 0.0f;
        if (absf(air_lp) < 1.0e-7f) air_lp = 0.0f;
        if (absf(hpf_s) < 1.0e-7f) hpf_s = 0.0f;

        v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3; v->ph[4] = lfo_p;
        v->s[0] = penv; v->s[4] = air_lp; v->s[5] = hpf_s; v->u[1] = rng;
    }
}

static void va_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_va_poly = {
    "VA-POLY", {240, 240, 240},
    {"SHAPE", "DETUNE", "SUB/NZ", "CHORUS"},
    {"JUNO SAW", "PWM PAD", "SUPR DET", "PROPH 5T", "SYNC LD", "POLY BRS", "WARM STR", "BELL SAW"},
    {{32, 30, 0, 48}, 0, {4, 96, 44, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.23f, va_block, va_note, va_render, 0, va_draw, 0
};
