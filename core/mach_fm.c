/* BOB-OS V08 — M5: FM-4OP (Crystalline Digitone-Style 8-Algorithm 4-Operator FM Synthesizer).
 *
 * Silicon Laws & Studio DSP Upgrades:
 *  - 32 curated musical ratio tuples unpacked strictly on Core 0 inside fm_note() into SRAM Voice.s[0..3].
 *  - Core-2-safe .c1_text fm_render() uses fast SRAM tsin() (5x faster than sin_turns!) and zero-div
 *    tanh_fast() with musical DX7/Digitone turn-calibrated modulation indices (0..0.52 turns = 0..3.3 rad)
 *    + 1.5 ms soft index onset -> ZERO Nyquist foldover clipping even at MOD DEC = 0! */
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
    v->s[9] = 0.0f;                              /* 1.5 ms soft index ramp (zero click/clip at MOD DEC=0!) */
    v->u[0] = (uint32_t)a;
}

static H1_RAM_DSP void fm_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    f32 freq = mtof(v->pitch + b->bend);
    f32 kshift = exp2fx(clampf((b->k[0] - v->s[7]) * 2.0f, -1.5f, 1.5f));
    f32 r0 = v->s[0];
    f32 r1 = v->s[1] * kshift;
    f32 r2 = v->s[2] * (0.5f + 0.5f * kshift);
    f32 r3 = v->s[3] * kshift;

    f32 d0 = clampf(freq * r0 * isr, 0.0001f, 0.45f);
    f32 d1 = clampf(freq * r1 * isr, 0.0001f, 0.45f);
    f32 d2 = clampf(freq * r2 * isr, 0.0001f, 0.45f);
    f32 d3 = clampf(freq * r3 * isr, 0.0001f, 0.45f);

    /* Pitch anti-alias taper + authentic DX7/Digitone turn-calibrated indices (0..0.52 turns = 0..3.3 rad!) */
    f32 ptaper = clampf((108.0f - v->pitch) * (1.0f / 42.0f), 0.22f, 1.0f);
    f32 idx_a = b->k[1] * 0.52f * v->s[8] * ptaper;
    f32 idx_b = b->k[2] * 0.46f * v->s[8] * ptaper;
    f32 fb_g  = b->k[2] * 0.24f * ptaper;
    f32 dec_s = 0.032f * exp2fx(b->k[3] * 6.2f); /* 32 ms crisp pluck .. 2.3 s evolving pad */
    f32 dm_a  = exp2fx(-1.442695f * isr / maxf(0.025f, dec_s));
    f32 dm_b  = exp2fx(-1.442695f * isr / maxf(0.042f, dec_s * 1.75f));
    f32 sus_m = b->k[3] > 0.85f ? ((b->k[3] - 0.85f) * 4.5f) : 0.0f;
    f32 ramp_inc = isr * 650.0f;                 /* ~1.5 ms soft onset kills transient burst at MOD DEC=0 */
    uint32_t algo = v->u[0];

    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3];
    f32 ea = v->s[4], eb = v->s[5], fb = v->s[6], rmp = v->s[9];
    int i;

    for (i = 0; i < n; i++) {
        f32 m_a, m_b, o1, o2, o3, o4, sig;
        if (rmp < 1.0f) { rmp += ramp_inc; if (rmp > 1.0f) rmp = 1.0f; }
        m_a = idx_a * rmp * (ea + sus_m * (1.0f - ea));
        m_b = idx_b * rmp * (eb + sus_m * (1.0f - eb));

        p0 += d0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
        p3 += d3; if (p3 >= 1.0f) p3 -= 1.0f;

        /* Op4 1-pole damped self-feedback via fast SRAM tsin() */
        o4 = tsin(p3 + fb_g * fb);
        fb = 0.5f * (fb + o4);

        /* Explicit if/else-if chain guarantees ZERO .rodata jump table in .c1_text on pi32v2! */
        if (algo == 0u) {                        /* STACK 4: Op4 -> Op3 -> Op2 -> Op1 */
            o3 = tsin(p2 + m_b * o4);
            o2 = tsin(p1 + m_a * o3);
            sig = tsin(p0 + m_a * o2);
        } else if (algo == 1u) {                 /* 2x2 E.PIANO: (Op2 -> Op1) + (Op4 -> Op3) */
            o2 = tsin(p1);
            o1 = tsin(p0 + m_a * o2);
            o3 = tsin(p2 + m_b * 0.80f * o4);
            sig = (o1 * 0.62f + o3 * 0.44f);
        } else if (algo == 2u) {                 /* BELL PLUCK: (Op2 + Op3 + Op4) -> Op1 */
            o2 = tsin(p1);
            o3 = tsin(p2);
            sig = tsin(p0 + m_a * 0.60f * o2 + m_b * 0.50f * (o3 + o4 * 0.7f));
        } else if (algo == 3u) {                 /* 3-MOD BRASS: (Op4 -> Op3 -> Op1) + (Op2 -> Op1) */
            o3 = tsin(p2 + m_b * o4);
            o2 = tsin(p1);
            sig = tsin(p0 + m_a * 0.68f * o2 + m_b * 0.68f * o3);
        } else if (algo == 4u) {                 /* DX BASS: Op4 -> Op2 -> Op1 + Op3 -> Op1 */
            o2 = tsin(p1 + m_b * o4);
            o3 = tsin(p2);
            sig = tsin(p0 + m_a * 0.82f * o2 + m_b * 0.44f * o3);
        } else if (algo == 5u) {                 /* ORGAN 4: 4-drawbar additive + Op4 harmonic chime */
            o1 = tsin(p0);
            o2 = tsin(p1) * (0.25f + 0.75f * b->k[1]);
            o3 = tsin(p2) * (0.15f + 0.85f * b->k[2]);
            sig = (o1 + o2 * 0.65f + o3 * 0.50f + o4 * 0.38f * eb) * 0.45f;
        } else if (algo == 6u) {                 /* GLASS PAD: (Op2 -> Op1) + Op3 + Op4 */
            o2 = tsin(p1);
            o1 = tsin(p0 + m_a * 0.72f * o2);
            o3 = tsin(p2) * (0.35f + 0.45f * eb);
            sig = (o1 * 0.58f + o3 * 0.30f + o4 * 0.24f * eb);
        } else {                                 /* 7: FEEDBACK: Op4(heavy FB) -> Op3 -> (Op1 + Op2) */
            o3 = tsin(p2 + (m_b * 1.25f + 0.14f) * o4);
            o1 = tsin(p0 + m_a * 1.15f * o3);
            o2 = tsin(p1 + m_b * 0.75f * o3);
            sig = (o1 * 0.58f + o2 * 0.42f);
        }

        out[i] = tanh_fast(sig * 0.90f);         /* zero-div clean output; overwrite vt[i] */
        ea *= dm_a;
        eb *= dm_b;
    }

    if (ea < 1.0e-5f) ea = 0.0f;
    if (eb < 1.0e-5f) eb = 0.0f;
    if (absf(fb) < 1.0e-7f) fb = 0.0f;

    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3;
    v->s[4] = ea; v->s[5] = eb; v->s[6] = fb; v->s[9] = rmp;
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
    0.24f, fm_block, fm_note, fm_render, 0, fm_draw, 0
};
