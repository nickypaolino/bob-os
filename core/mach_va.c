/* BOB-OS V08 — M6: VA-POLY (Dual PolyBLEP Saw/PWM Poly + Per-Track Stereo Juno Dimension Chorus).
 *
 * Silicon Laws enforced:
 *  - Core-0 va_note() unpacks variant config from XIP .rodata into SRAM Voice.s[]/u[].
 *  - Core-2-safe .c1_text va_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    PolyBLEP/mathx/dsp (zero bare <math.h>), and OVERWRITES out[i] = sig (never +=).
 *  - K4 CHORUS drives the 512-sample int16_t stereo Juno BBD chorus on the VA track bus in synth.c. */
#include "internal.h"
#include "dsp.h"

typedef struct VaCfg {
    uint8_t mode;        /* 0=juno_saw, 1=pwm, 2=super_det, 3=5th, 4=sync, 5=brass, 6=strings, 7=bell_saw */
    f32 osc2_st;         /* osc2 semitone interval (0, +7, +12) */
    f32 det_scale;       /* detune spread multiplier */
    f32 sub_bias;        /* default sub weight */
} VaCfg;

/* Unpacked ONLY on Core 0 inside va_note() — never read from Core 2! */
static const VaCfg VA_CFG[NALGO] = {
    /* 0: JUNO SAW */ {0,  0.0f, 0.70f, 0.25f},
    /* 1: PWM PAD  */ {1,  0.0f, 0.85f, 0.20f},
    /* 2: SUPR DET */ {2,  0.0f, 1.55f, 0.12f},
    /* 3: PROPH 5T */ {3,  7.0f, 0.75f, 0.15f},
    /* 4: SYNC LD  */ {4,  0.0f, 0.45f, 0.10f},
    /* 5: POLY BRS */ {5,  0.0f, 0.95f, 0.18f},
    /* 6: WARM STR */ {6,  0.0f, 1.15f, 0.10f},
    /* 7: BELL SAW */ {7, 12.0f, 0.65f, 0.08f}
};

static void va_block(const Blk *b) { (void)b; }

static void va_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    const VaCfg *c = &VA_CFG[a];
    /* Slight per-voice free-running phase spread prevents phase cancellation on unison chords */
    v->ph[0] = v->r1 * 0.5f;
    v->ph[1] = v->r2 * 0.5f;
    v->ph[2] = 0.0f;                             /* -1 oct sub phase */
    v->ph[3] = v->r1 * 0.37f;                    /* 3rd detuned shimmer phase (SUPR DET / STR) */
    v->s[0] = 1.0f;                              /* pitch/sync transient envelope (BRS / SYNC) */
    v->s[1] = c->osc2_st;
    v->s[2] = c->det_scale;
    v->s[3] = c->sub_bias;
    v->s[4] = 0.0f;                              /* gentle air-noise LP state */
    v->u[0] = (uint32_t)c->mode;
    v->u[1] = 0x9E3779B9u ^ ((uint32_t)v->idx * 2654435761u) ^ (v->serial * 3266489917u);
}

static H1_RAM_DSP void va_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    uint32_t mode = v->u[0];
    f32 shape = b->k[0];                         /* K1 SHAPE / PWM */
    f32 det_k = b->k[1] * v->s[2];               /* K2 DETUNE (0..45 cents scaled) */
    f32 sub_k = b->k[2];                         /* K3 SUB / NOISE */
    f32 pitch = v->pitch + b->bend;
    f32 penv = v->s[0];
    f32 dp = exp2fx(-1.442695f * isr / (mode == 5u ? 0.055f : 0.16f));

    /* Brass slight upward pitch bloom on attack */
    if (mode == 5u) pitch -= 0.22f * penv;

    {
        f32 f0 = mtof(pitch);
        f32 det_st = det_k * 0.45f;              /* 0..45 cents */
        f32 dt0 = clampf(f0 * isr, 0.0001f, 0.45f);
        f32 dt1 = clampf(mtof(pitch + v->s[1] + det_st) * isr, 0.0001f, 0.45f);
        f32 dt2 = dt0 * 0.5f;                    /* -1 oct square sub */
        f32 dt3 = clampf(mtof(pitch - det_st * 0.85f) * isr, 0.0001f, 0.45f);
        f32 pw0 = clampf(0.12f + 0.76f * shape, 0.10f, 0.90f);
        f32 pw1 = clampf(0.88f - 0.72f * shape, 0.12f, 0.88f);
        f32 sync_dt = clampf(f0 * (1.15f + shape * 3.8f + penv * 1.4f) * isr, 0.0001f, 0.45f);

        f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3];
        f32 air_lp = v->s[4];
        uint32_t rng = v->u[1];
        f32 sub_lvl = clampf(sub_k * 0.85f + v->s[3] * 0.35f, 0.0f, 0.90f);
        f32 air_lvl = maxf(0.0f, (sub_k - 0.55f) * 0.40f);
        int i;

        for (i = 0; i < n; i++) {
            f32 o0, o1, sub, sig;
            int wrapped = 0;

            p0 += dt0;
            if (p0 >= 1.0f) { p0 -= 1.0f; wrapped = 1; }
            p1 += (mode == 4u ? sync_dt : dt1);
            if (mode == 4u && wrapped) p1 = p0 * (sync_dt / maxf(dt0, 1.0e-5f));
            if (p1 >= 1.0f) p1 -= (f32)ifloor(p1);
            p2 += dt2; if (p2 >= 1.0f) p2 -= 1.0f;
            p3 += dt3; if (p3 >= 1.0f) p3 -= 1.0f;

            if (mode == 0u) {
                /* JUNO SAW: iconic Roland DCO saw + PWM layer */
                o0 = saw_bl(p0, dt0);
                o1 = pulse_bl(p1, dt1, pw0);
                sig = o0 * (0.78f - 0.35f * shape) + o1 * (0.28f + 0.42f * shape);
            } else if (mode == 1u) {
                /* PWM PAD: dual counter-phase animated pulse widths */
                o0 = pulse_bl(p0, dt0, pw0);
                o1 = pulse_bl(p1, dt1, pw1);
                sig = (o0 + o1) * 0.52f;
            } else if (mode == 2u) {
                /* SUPER DETUNE: 3-osc detuned supersaw cluster */
                sig = (saw_bl(p0, dt0) + saw_bl(p1, dt1) + saw_bl(p3, dt3)) * 0.38f;
            } else if (mode == 3u) {
                /* PROPHET 5TH: root saw/pulse + fifth harmonic */
                o0 = saw_bl(p0, dt0) * (1.0f - shape * 0.5f) + pulse_bl(p0, dt0, 0.35f) * (shape * 0.5f);
                o1 = saw_bl(p1, dt1);
                sig = o0 * 0.60f + o1 * 0.45f;
            } else if (mode == 4u) {
                /* SYNC LEAD: biting hard-sync slave saw + fundamental body */
                o0 = saw_bl(p0, dt0);
                o1 = saw_bl(p1, sync_dt);
                sig = o0 * 0.38f + o1 * 0.68f;
            } else if (mode == 5u) {
                /* POLY BRASS: punchy detuned dual saws */
                sig = (saw_bl(p0, dt0) + saw_bl(p1, dt1) * 0.92f) * 0.52f;
            } else if (mode == 6u) {
                /* WARM STRINGS: triple ensemble saw + soft hollow pulse */
                sig = (saw_bl(p0, dt0) * 0.40f + pulse_bl(p1, dt1, pw0) * 0.35f + saw_bl(p3, dt3) * 0.35f);
            } else {
                /* BELL SAW: warm root + octave chime */
                o0 = saw_bl(p0, dt0) * (0.75f - 0.30f * shape) + sin_turns(p0) * (0.25f + 0.30f * shape);
                o1 = sin_turns(p1) * 0.42f + pulse_bl(p1, dt1, 0.25f) * 0.22f;
                sig = o0 * 0.65f + o1 * 0.55f;
            }

            /* -1 oct square sub + subtle high-shelf air noise */
            sub = pulse_bl(p2, dt2, 0.5f) * sub_lvl * 0.46f;
            if (air_lvl > 0.002f) {
                f32 nz = noise_s(&rng);
                air_lp += (nz - air_lp) * 0.24f;
                sig += (nz - air_lp) * air_lvl;
            }

            out[i] = softclip((sig + sub) * 0.78f); /* overwrite vt[i], never += */
            penv *= dp;
        }

        if (penv < 1.0e-5f) penv = 0.0f;
        if (absf(air_lp) < 1.0e-7f) air_lp = 0.0f;

        v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3;
        v->s[0] = penv; v->s[4] = air_lp; v->u[1] = rng;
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
    {{32, 26, 22, 48}, 0, {6, 96, 44, 4}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.23f, va_block, va_note, va_render, 0, va_draw
};
