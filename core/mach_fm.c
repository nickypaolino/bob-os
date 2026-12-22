/* BOB-OS V08 — M5: FM-4OP (Digitone-Style 8-Algorithm 4-Operator FM Synthesizer).
 *
 * Silicon Laws enforced:
 *  - 32 curated musical ratio tuples live in XIP .rodata and are unpacked strictly on Core 0
 *    inside fm_note() into SRAM Voice.s[0..3].
 *  - Core-2-safe .c1_text fm_render() performs ZERO XIP Flash reads, uses strictly H1_INL
 *    sin_turns() / exp2fx() (zero bare <math.h>), and OVERWRITES out[i] = sig (never +=). */
#include "internal.h"
#include "dsp.h"

/* 32 curated Digitone/DX7 harmonic & inharmonic 4-operator ratio tuples (512 B XIP .rodata) */
static const f32 FM_RAT[32][4] = {
    /* 0..7: Classic harmonic / E.Piano / Bass */
    {1.0f, 1.0f, 2.0f, 1.0f},    {1.0f, 2.0f, 1.0f, 4.0f},
    {1.0f, 1.0f, 3.0f, 2.0f},    {0.5f, 1.0f, 2.0f, 3.0f},
    {1.0f, 14.0f, 1.0f, 1.0f},   {1.0f, 2.0f, 4.0f, 8.0f},
    {1.0f, 1.5f, 2.0f, 3.0f},    {0.5f, 0.5f, 1.0f, 2.0f},
    /* 8..15: Brass / Keys / Organ / Pluck */
    {1.0f, 1.0f, 1.0f, 1.0f},    {1.0f, 3.0f, 1.0f, 5.0f},
    {1.0f, 2.0f, 3.0f, 4.0f},    {1.0f, 0.5f, 2.0f, 4.0f},
    {1.0f, 4.0f, 2.0f, 6.0f},    {1.0f, 3.0f, 5.0f, 7.0f},
    {2.0f, 1.0f, 3.0f, 5.0f},    {1.0f, 1.5f, 3.0f, 4.5f},
    /* 16..23: Bells / Glass / Chimes / Marimba */
    {1.0f, 3.5f, 1.0f, 7.0f},    {1.0f, 2.756f, 1.0f, 5.404f},
    {1.0f, 1.414f, 2.0f, 4.242f},{1.0f, 2.41f, 3.83f, 6.12f},
    {1.0f, 4.0f, 1.0f, 9.0f},    {1.0f, 5.0f, 2.0f, 11.0f},
    {1.0f, 1.5f, 2.5f, 3.5f},    {1.0f, 2.0f, 5.0f, 12.0f},
    /* 24..31: Techno / Industrial / Metallic / Sci-Fi */
    {1.0f, 1.618f, 2.618f, 4.236f},{1.0f, 3.14f, 1.57f, 6.28f},
    {0.5f, 1.414f, 2.828f, 5.656f},{1.0f, 2.33f, 3.67f, 7.33f},
    {1.0f, 0.75f, 1.5f, 3.0f},   {1.0f, 6.0f, 3.0f, 9.0f},
    {1.0f, 1.25f, 2.5f, 5.0f},   {1.0f, 7.0f, 1.0f, 13.0f}
};

/* Base ratio index bias per FM algorithm (unpacked on Core 0 inside fm_note()) */
static const uint8_t FM_ALGO_BIAS[NALGO] = {0, 4, 17, 8, 3, 10, 18, 25};

static void fm_block(const Blk *b) { (void)b; }

static void fm_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    int ridx = (FM_ALGO_BIAS[a] + (int)(b->k[0] * 31.99f)) & 31;
    int i;
    for (i = 0; i < 4; i++) {
        v->ph[i] = 0.0f;
        v->s[i] = FM_RAT[ridx][i];               /* SRAM unpacked operator ratios (zero XIP on C2) */
    }
    v->s[4] = 1.0f;                              /* fast mod env A (Op2 / timbre transient) */
    v->s[5] = 1.0f;                              /* slower mod env B (Op3/Op4 harmonic tail) */
    v->s[6] = 0.0f;                              /* Op4 feedback memory */
    v->s[7] = b->k[0];                           /* remember K1 at note-on for smooth live shift */
    v->s[8] = VEL_FM(v);                         /* velocity timbre scaling */
    v->u[0] = (uint32_t)a;
}

static H1_RAM_DSP void fm_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    f32 freq = mtof(v->pitch + b->bend);
    f32 kshift = exp2fx(clampf((b->k[0] - v->s[7]) * 2.0f, -1.5f, 1.5f)); /* live K1 harmonic sweep */
    f32 r0 = v->s[0];
    f32 r1 = v->s[1] * kshift;
    f32 r2 = v->s[2] * (0.5f + 0.5f * kshift);
    f32 r3 = v->s[3] * kshift;

    f32 d0 = clampf(freq * r0 * isr, 0.0001f, 0.45f);
    f32 d1 = clampf(freq * r1 * isr, 0.0001f, 0.45f);
    f32 d2 = clampf(freq * r2 * isr, 0.0001f, 0.45f);
    f32 d3 = clampf(freq * r3 * isr, 0.0001f, 0.45f);

    /* Pitch anti-alias taper keeps high notes crystalline without folding into hash */
    f32 ptaper = clampf((112.0f - v->pitch) * (1.0f / 40.0f), 0.25f, 1.0f);
    f32 idx_a = b->k[1] * 1.45f * v->s[8] * ptaper;
    f32 idx_b = b->k[2] * 1.35f * v->s[8] * ptaper;
    f32 fb_g  = b->k[2] * 0.34f * ptaper;
    f32 dec_s = 0.025f * exp2fx(b->k[3] * 6.5f); /* 25 ms pluck .. 2.3 s pad */
    f32 dm_a  = exp2fx(-1.442695f * isr / maxf(0.018f, dec_s));
    f32 dm_b  = exp2fx(-1.442695f * isr / maxf(0.030f, dec_s * 1.75f));
    f32 sus_m = b->k[3] > 0.85f ? ((b->k[3] - 0.85f) * 5.0f) : 0.0f;
    uint32_t algo = v->u[0];

    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3];
    f32 ea = v->s[4], eb = v->s[5], fb = v->s[6];
    int i;

    for (i = 0; i < n; i++) {
        f32 m_a = idx_a * (ea + sus_m * (1.0f - ea));
        f32 m_b = idx_b * (eb + sus_m * (1.0f - eb));
        f32 o1, o2, o3, o4, sig;

        p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
        p3 += d3; if (p3 >= 1.0f) p3 -= 1.0f;

        /* Op4 always has safe phase-wrapped self-feedback via sin_turns() */
        o4 = sin_turns(p3 + fb_g * fb);
        fb = 0.5f * (fb + o4);                   /* 1-pole damped feedback prevents Nyquist oscillation! */

        /* Explicit if/else-if chain guarantees ZERO .rodata jump table in .c1_text on pi32v2! */
        if (algo == 0u) {                        /* STACK 4: Op4 -> Op3 -> Op2 -> Op1 */
            o3 = sin_turns(p2 + m_b * o4);
            o2 = sin_turns(p1 + m_a * o3);
            sig = sin_turns(p0 + m_a * o2);
        } else if (algo == 1u) {                 /* 2x2 E.PIANO: (Op2 -> Op1) + (Op4 -> Op3) */
            o2 = sin_turns(p1);
            o1 = sin_turns(p0 + m_a * o2);
            o3 = sin_turns(p2 + m_b * 0.75f * o4);
            sig = (o1 * 0.62f + o3 * 0.44f);
        } else if (algo == 2u) {                 /* BELL PLUCK: (Op2 + Op3 + Op4) -> Op1 */
            o2 = sin_turns(p1);
            o3 = sin_turns(p2);
            sig = sin_turns(p0 + m_a * 0.55f * o2 + m_b * 0.45f * (o3 + o4 * 0.7f));
        } else if (algo == 3u) {                 /* 3-MOD BRASS: (Op4 -> Op3 -> Op1) + (Op2 -> Op1) */
            o3 = sin_turns(p2 + m_b * o4);
            o2 = sin_turns(p1);
            sig = sin_turns(p0 + m_a * 0.65f * o2 + m_b * 0.65f * o3);
        } else if (algo == 4u) {                 /* DX BASS: Op4 -> Op2 -> Op1 + Op3 -> Op1 */
            o2 = sin_turns(p1 + m_b * o4);
            o3 = sin_turns(p2);
            sig = sin_turns(p0 + m_a * 0.80f * o2 + m_b * 0.40f * o3);
        } else if (algo == 5u) {                 /* ORGAN 4: 4-drawbar additive + Op4 harmonic chime */
            o1 = sin_turns(p0);
            o2 = sin_turns(p1) * (0.25f + 0.75f * b->k[1]);
            o3 = sin_turns(p2) * (0.15f + 0.85f * b->k[2]);
            sig = (o1 + o2 * 0.65f + o3 * 0.50f + o4 * 0.38f * eb) * 0.45f;
        } else if (algo == 6u) {                 /* GLASS PAD: (Op2 -> Op1) + Op3 + Op4 */
            o2 = sin_turns(p1);
            o1 = sin_turns(p0 + m_a * 0.7f * o2);
            o3 = sin_turns(p2) * (0.35f + 0.45f * eb);
            sig = (o1 * 0.58f + o3 * 0.30f + o4 * 0.24f * eb);
        } else {                                 /* 7: FEEDBACK: Op4(heavy FB) -> Op3 -> (Op1 + Op2) */
            o3 = sin_turns(p2 + (m_b * 1.15f + 0.25f) * o4);
            o1 = sin_turns(p0 + m_a * o3);
            o2 = sin_turns(p1 + m_b * 0.65f * o3);
            sig = (o1 * 0.60f + o2 * 0.42f);
        }

        out[i] = softclip(sig * 0.92f);          /* overwrite vt[i], never += */
        ea *= dm_a;
        eb *= dm_b;
    }

    if (ea < 1.0e-5f) ea = 0.0f;
    if (eb < 1.0e-5f) eb = 0.0f;
    if (absf(fb) < 1.0e-7f) fb = 0.0f;

    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3;
    v->s[4] = ea; v->s[5] = eb; v->s[6] = fb;
}

static void fm_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_fm_4op = {
    "FM-4OP", {240, 240, 240},
    {"RATIOS", "TIMBRE", "HARM FB", "MOD DEC"},
    {"STACK 4", "2X2 EPNO", "BELL PLK", "3M BRASS", "DX BASS", "ORGAN 4", "GLAS PAD", "FEEDBACK"},
    {{12, 48, 36, 46}, 1, {2, 76, 36, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.24f, fm_block, fm_note, fm_render, 0, fm_draw
};
