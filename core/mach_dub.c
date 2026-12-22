/* BOB-OS V08 — M7: DUB-CHORD (1-Slot 4-Note Paraphonic Dub/House Chord Stab Engine).
 *
 * Silicon Laws enforced:
 *  - const int8_t CHORD_TAB[8][8][4] (256 B in XIP .rodata) is unpacked strictly on Core 0
 *    inside dub_note() into SRAM Voice.s[0..3]. Core-2 .c1_text dub_render() performs ZERO
 *    XIP Flash reads, uses strictly H1_INL mathx.h/dsp.h, and OVERWRITES out[i] = sig. */
#include "internal.h"
#include "dsp.h"

/* 8 chord families x 8 inversions/extensions x 4 semitone offsets = 256 B exact in XIP .rodata */
static const int8_t CHORD_TAB[NALGO][8][4] = {
    /* 0: MINOR 7 (Basic Channel / Mauritzio classic dub techno) */
    {{ 0, 3, 7, 10}, { 3, 7, 10, 12}, { 7, 10, 12, 15}, {10, 12, 15, 19},
     {-5, 0, 3, 10}, {-2, 3,  7, 12}, { 0,  7, 10, 15}, { 0,  3, 10, 19}},
    /* 1: MIN 9 DUB (deep Berlin dub minor 9th / 11th) */
    {{ 0, 3, 7, 14}, { 0, 3, 10, 14}, { 3, 10, 14, 19}, { 7, 10, 14, 15},
     {-5, 0, 3, 14}, { 0, 7, 10, 14}, { 3,  7, 14, 17}, { 0, 10, 14, 19}},
    /* 2: MAJ 7 HOUSE (Detroit deep-house warm major 7th / 9th) */
    {{ 0, 4, 7, 11}, { 4, 7, 11, 12}, { 7, 11, 12, 16}, {11, 12, 16, 19},
     { 0, 4, 11, 14}, { 4, 7, 11, 14}, {-5, 0,  4, 11}, { 0,  7, 11, 16}},
    /* 3: DOM 7 (funky Chicago / classic acid-house dominant 7th/9th) */
    {{ 0, 4, 7, 10}, { 4, 7, 10, 12}, { 7, 10, 12, 16}, {10, 12, 16, 19},
     { 0, 4, 10, 14}, { 4, 10, 14, 19}, {-5, 0, 4, 10}, { 0,  7, 10, 16}},
    /* 4: SUS4 TECH (hypnotic Detroit techno sus4 / sus2) */
    {{ 0, 5, 7, 10}, { 0, 2, 7, 12}, { 5, 7, 10, 12}, { 2, 7, 12, 17},
     {-5, 0, 5, 10}, { 0, 5, 10, 14}, { 0, 7, 12, 17}, { 5, 7, 12, 19}},
    /* 5: FIFTH RAVE (90s rave stacked 5ths / power stabs) */
    {{ 0, 7, 12, 19}, { 0, 7, 14, 19}, {-5, 0, 7, 12}, { 0, 7, 12, 24},
     { 0, 5, 12, 19}, {-12, 0, 7, 12}, { 0, 7, 15, 19}, { 0, 7, 14, 24}},
    /* 6: ORGAN STAB (Korg M1 / classic house 2-Op organ chord) */
    {{ 0, 3, 7, 12}, { 3, 7, 12, 15}, { 7, 12, 15, 19}, { 0, 4, 7, 12},
     { 0, 3, 7, 10}, { 0, 5, 7, 12}, {-5, 0,  3, 12}, { 0, 7, 12, 15}},
    /* 7: DARK CLUST (atmospheric dark techno minor-2nd / tritone cluster) */
    {{ 0, 1, 7, 10}, { 0, 3, 6, 10}, { 0, 6, 7, 13}, { 0, 2, 3, 10},
     {-6, 0, 1,  7}, { 0, 1, 6, 12}, { 0, 3, 7, 13}, { 0, 6, 10, 13}}
};

static void dub_block(const Blk *b) { (void)b; }

static void dub_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    int inv = iclamp((int)(b->k[0] * 7.99f), 0, 7);
    int i;
    for (i = 0; i < 4; i++) {
        v->ph[i] = (f32)i * 0.23f;               /* decorrelated phases prevent startup DC spike */
        v->s[i] = (f32)CHORD_TAB[a][inv][i];     /* SRAM unpacked chord semitone offsets */
    }
    v->s[4] = 0.0f; v->s[5] = 0.0f;              /* morphing Cytomic SVF state ic1/ic2 */
    v->s[6] = 1.0f;                              /* crisp stab filter envelope */
    v->s[7] = (a == 6) ? 1.0f : 0.0f;            /* organ bias for ALGO 6 (ORGAN STAB) */
    v->s[8] = (f32)inv * (1.0f / 7.0f);          /* initial K1 voicing snapshot for smooth live shift */
    v->s[9] = 0.0f;                              /* smoothed SVF g */
    v->u[0] = (uint32_t)a;
}

static H1_RAM_DSP void dub_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    f32 base_p = v->pitch + b->bend;
    f32 voice_shift = (b->k[0] - v->s[8]) * 12.0f; /* live K1 sweep shifts upper chord notes smoothly */
    f32 wave_k = clampf(b->k[1] + v->s[7] * 0.55f, 0.0f, 1.0f);
    f32 det_k = b->k[2];
    f32 morph_k = b->k[3];

    /* 4 chord oscillator phase increments with lush symmetrical detune spread (smooth live K1 harmonic shimmer) */
    f32 d_sp = det_k * 0.22f + absf(voice_shift) * 0.015f;
    f32 dt0 = clampf(mtof(base_p + v->s[0] - d_sp * 0.9f) * isr, 0.0001f, 0.44f);
    f32 dt1 = clampf(mtof(base_p + v->s[1] + d_sp * 0.5f) * isr, 0.0001f, 0.44f);
    f32 dt2 = clampf(mtof(base_p + v->s[2] - d_sp * 0.4f) * isr, 0.0001f, 0.44f);
    f32 dt3 = clampf(mtof(base_p + v->s[3] + d_sp * 1.0f) * isr, 0.0001f, 0.44f);

    /* Internal LP -> BP morphing Cytomic SVF (K4 = 0 deep warm dub LP; K4 = 100 resonant mid stab BP) */
    f32 stab_e = v->s[6];
    f32 denv = exp2fx(-1.442695f * isr / 0.14f);
    f32 fc = clampf(220.0f * exp2fx(morph_k * 4.4f + stab_e * 2.4f), 90.0f, 9500.0f);
    f32 q = 0.85f + morph_k * 2.4f;
    f32 g_tgt = tanfx(H1_PI * clampf(fc * isr, 0.0005f, 0.42f));
    f32 k_svf = 1.0f / q;
    f32 g_cur = v->s[9] > 0.0f ? v->s[9] : g_tgt;
    f32 dg = (g_tgt - g_cur) * (1.0f / (f32)n);
    f32 bp_mix = clampf((morph_k - 0.35f) * 1.54f, 0.0f, 1.0f);

    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3];
    f32 st0[2] = {v->s[4], v->s[5]};
    int i;

    for (i = 0; i < n; i++) {
        f32 o0, o1, o2, o3, x, lp, bp, y;
        Svf f;

        p0 += dt0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += dt1; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += dt2; if (p2 >= 1.0f) p2 -= 1.0f;
        p3 += dt3; if (p3 >= 1.0f) p3 -= 1.0f;

        if (wave_k < 0.05f) {
            o0 = saw_bl(p0, dt0);
            o1 = saw_bl(p1, dt1);
            o2 = saw_bl(p2, dt2);
            o3 = saw_bl(p3, dt3);
        } else if (wave_k > 0.95f) {
            /* 2-Op FM Dub Organ harmonics (warm fundamental + 2nd/3rd partial chime) */
            f32 idx = 0.25f + 0.35f * stab_e;
            o0 = sin_turns(p0 + idx * sin_turns(p0 + p0));
            o1 = sin_turns(p1 + idx * sin_turns(p1 + p1));
            o2 = sin_turns(p2 + idx * sin_turns(p2 + p2));
            o3 = sin_turns(p3 + idx * sin_turns(p3 + p3));
        } else {
            f32 sw = 1.0f - wave_k;
            f32 idx = 0.22f + 0.32f * stab_e;
            o0 = saw_bl(p0, dt0) * sw + sin_turns(p0 + idx * sin_turns(p0 + p0)) * wave_k;
            o1 = saw_bl(p1, dt1) * sw + sin_turns(p1 + idx * sin_turns(p1 + p1)) * wave_k;
            o2 = saw_bl(p2, dt2) * sw + sin_turns(p2 + idx * sin_turns(p2 + p2)) * wave_k;
            o3 = saw_bl(p3, dt3) * sw + sin_turns(p3 + idx * sin_turns(p3 + p3)) * wave_k;
        }

        x = (o0 * 1.05f + o1 * 0.92f + o2 * 0.92f + o3 * 0.85f) * 0.28f;

        g_cur += dg;
        f.g = g_cur;
        f.k = k_svf;
        f.a1 = 1.0f / (1.0f + g_cur * (g_cur + k_svf));
        f.a2 = g_cur * f.a1;
        f.a3 = g_cur * f.a2;
        SVF_TICK(f, st0, x, lp, bp);

        y = lp * (1.0f - bp_mix * 0.85f) + bp * (bp_mix * 1.25f);
        out[i] = softclip(y * 1.15f);            /* overwrite vt[i], never += */
        stab_e *= denv;
    }

    if (absf(st0[0]) < 1.0e-7f) st0[0] = 0.0f;
    if (absf(st0[1]) < 1.0e-7f) st0[1] = 0.0f;
    if (stab_e < 1.0e-5f) stab_e = 0.0f;

    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3;
    v->s[4] = st0[0]; v->s[5] = st0[1]; v->s[6] = stab_e; v->s[9] = g_cur;
}

static void dub_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_dub_chord = {
    "DUBCHRD", {240, 240, 240},
    {"VOICING", "WAVE", "DETUNE", "MORPH"},
    {"MINOR 7", "MIN 9", "MAJ 7", "DOM 7", "SUS4", "5TH RAVE", "ORGAN", "CLUSTER"},
    {{14, 38, 34, 42}, 0, {0, 62, 38, 6}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.27f, dub_block, dub_note, dub_render, 0, dub_draw
};
