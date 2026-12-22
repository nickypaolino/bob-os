/* BOB-OS V08 — M7: DUB-CHORD (Crystal-Clear Zero-Div 4-Note Paraphonic Dub/House Chord Engine).
 *
 * Silicon Laws & Studio DSP Upgrades:
 *  - const int8_t CHORD_TAB[8][8][4] (256 B in XIP .rodata) is unpacked strictly on Core 0
 *    inside dub_note() into SRAM Voice.s[0..3]. Core-2 .c1_text dub_render() performs ZERO
 *    XIP Flash reads, uses SRAM tsin() + endpoint-interpolated SVF (2 fdiv.s instead of 32!) +
 *    zero-div tanh_fast(), and OVERWRITES out[i] = sig.
 *  - Eliminates mud & identical-sounding voicings: 180 Hz mud-clearing HPF, open 340 Hz..11.5 kHz
 *    LP->BP morphing SVF, wide +-48 ct lush DETUNE, and distinct timbral DNA across chord families! */
#include "internal.h"
#include "dsp.h"

/* 8 chord families x 8 inversions/extensions x 4 semitone offsets = 256 B exact in XIP .rodata */
const int8_t dub_chord_tab[NALGO][8][4] = {
    /* 0: MINOR 7 (Basic Channel / Mauritzio classic Berlin dub techno) */
    {{ 0, 3, 7, 10}, { 3, 7, 10, 12}, { 7, 10, 12, 15}, {10, 12, 15, 19},
     {-5, 0, 3, 10}, {-2, 3,  7, 12}, { 0,  7, 10, 15}, { 0,  3, 10, 19}},
    /* 1: MIN 9 DUB (spacious Berlin minor 9th / 11th) */
    {{ 0, 3, 10, 14}, { 3, 7, 14, 17}, { 0, 7, 14, 15}, { 7, 10, 14, 19},
     {-5, 0, 3, 14}, { 0, 7, 10, 14}, { 3, 10, 14, 19}, { 0, 10, 14, 22}},
    /* 2: MAJ 7 HOUSE (Detroit warm major 7th / 9th Rhodes-house) */
    {{ 0, 4, 7, 11}, { 4, 7, 11, 12}, { 7, 11, 12, 16}, { 0, 4, 11, 14},
     { 4, 7, 11, 14}, {-5, 0, 4, 11}, { 0,  7, 11, 16}, { 4, 11, 14, 19}},
    /* 3: DOM 7 (funky Chicago / garage dominant 7th & 13th) */
    {{ 0, 4, 10, 14}, { 4, 7, 10, 12}, { 7, 10, 12, 16}, {10, 12, 16, 19},
     { 0, 4, 10, 17}, { 4, 10, 14, 21}, {-5, 0, 4, 10}, { 0,  7, 10, 16}},
    /* 4: SUS4 TECH (hypnotic Detroit open sus4 / sus2 quartal voicing) */
    {{ 0, 5, 7, 12}, { 0, 2, 7, 14}, { 5, 7, 10, 17}, { 2, 7, 12, 19},
     {-5, 0, 5, 10}, { 0, 5, 10, 15}, { 0, 7, 12, 17}, { 5, 10, 14, 19}},
    /* 5: FIFTH RAVE (90s rave stacked wide power 5ths & octaves) */
    {{ 0, 7, 12, 19}, { 0, 7, 14, 24}, {-5, 0, 7, 19}, { 0, 7, 12, 24},
     { 0, 5, 12, 19}, {-12, 0, 7, 19}, { 0, 7, 15, 22}, { 0, 7, 14, 26}},
    /* 6: ORGAN STAB (Korg M1 / classic 90s house percussive 2-Op organ stab) */
    {{ 0, 3, 7, 12}, { 3, 7, 12, 15}, { 7, 12, 15, 19}, { 0, 4, 7, 12},
     { 0, 3, 7, 10}, { 0, 5, 7, 12}, {-5, 0, 3, 12}, { 0, 7, 12, 15}},
    /* 7: DARK CLUST (cinematic dark techno minor-2nd / tritone cluster) */
    {{ 0, 1, 6, 13}, { 0, 3, 6, 11}, { 0, 6, 7, 13}, { 0, 2, 3, 10},
     {-6, 0, 1, 7}, { 0, 1, 6, 12}, { 0, 3, 7, 13}, { 0, 6, 10, 13}}
};

/* Per-family timbral character unpacked on Core 0 inside dub_note() */
typedef struct DubChar {
    f32 wave_bias;       /* saw <-> organ blend offset */
    f32 bright_oct;      /* cutoff clarity lift in octaves */
    f32 stab_dec;        /* internal stab filter decay s */
    f32 fm_ratio;        /* 2-Op organ harmonic multiplier (2.0 = M1 organ, 3.0 = glassy) */
} DubChar;

static const DubChar DUB_CHAR[NALGO] = {
    /* 0: MINOR 7  */ { 0.00f, 0.00f, 0.16f, 2.0f},
    /* 1: MIN 9    */ { 0.18f, 0.45f, 0.22f, 2.0f},
    /* 2: MAJ 7    */ { 0.32f, 0.65f, 0.26f, 2.0f},
    /* 3: DOM 7    */ {-0.12f, 0.35f, 0.14f, 2.0f},
    /* 4: SUS4     */ { 0.22f, 0.55f, 0.20f, 3.0f},
    /* 5: 5TH RAVE */ {-0.35f, 1.05f, 0.13f, 2.0f},
    /* 6: ORGAN    */ { 0.72f, 0.85f, 0.11f, 2.0f},
    /* 7: CLUSTER  */ { 0.40f, 0.75f, 0.28f, 3.0f}
};

static void dub_block(const Blk *b) { (void)b; }

static void dub_note(Voice *v, const Blk *b)
{
    int a = (b->algo >= 0 && b->algo < NALGO) ? b->algo : 0;
    int inv = iclamp((int)(b->k[0] * 7.99f), 0, 7);
    const DubChar *dc = &DUB_CHAR[a];
    int i;
    for (i = 0; i < 4; i++) {
        v->ph[i] = (f32)i * 0.23f;               /* decorrelated phases prevent startup DC spike */
        v->s[i] = (f32)dub_chord_tab[a][inv][i]; /* SRAM unpacked chord semitone offsets */
    }
    v->s[4] = 0.0f; v->s[5] = 0.0f;              /* morphing Cytomic SVF state ic1/ic2 */
    v->s[6] = 1.0f;                              /* crisp stab filter envelope */
    v->s[7] = dc->wave_bias;
    v->s[8] = (f32)inv * (1.0f / 7.0f);          /* initial K1 voicing snapshot */
    v->s[9] = 0.0f;                              /* smoothed SVF g */
    v->s[10] = 0.0f;                             /* 180 Hz mud-clearing HPF state */
    v->s[11] = dc->bright_oct;
    v->s[12] = dc->stab_dec;
    v->s[13] = dc->fm_ratio;
    v->u[0] = (uint32_t)a;
}

static H1_RAM_DSP void dub_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 isr = b->isr;
    f32 base_p = v->pitch + b->bend;
    f32 voice_shift = (b->k[0] - v->s[8]) * 12.0f;
    f32 wave_k = clampf(b->k[1] + v->s[7], 0.0f, 1.0f);
    f32 det_k = b->k[2];
    f32 morph_k = b->k[3];

    /* Wide lush symmetrical detune spread (up to +-48 cents — unmistakable!) */
    f32 d_sp = det_k * 0.48f + absf(voice_shift) * 0.02f;
    f32 dt0 = clampf(mtof(base_p + v->s[0] - d_sp * 0.85f) * isr, 0.0001f, 0.44f);
    f32 dt1 = clampf(mtof(base_p + v->s[1] + d_sp * 0.45f) * isr, 0.0001f, 0.44f);
    f32 dt2 = clampf(mtof(base_p + v->s[2] - d_sp * 0.40f) * isr, 0.0001f, 0.44f);
    f32 dt3 = clampf(mtof(base_p + v->s[3] + d_sp * 1.00f) * isr, 0.0001f, 0.44f);

    /* Crystal-clear open LP -> BP morphing SVF (340 Hz .. 11.5 kHz, endpoint-interpolated: 2 divs total!) */
    f32 stab_e = v->s[6];
    f32 denv = exp2fx(-1.442695f * isr / maxf(0.05f, v->s[12]));
    f32 fc = clampf(340.0f * exp2fx(morph_k * 4.4f + stab_e * 2.5f + v->s[11]), 140.0f, 12500.0f);
    f32 q = 0.82f + morph_k * 2.6f;
    f32 g_tgt = tanfx(H1_PI * clampf(fc * isr, 0.0005f, 0.42f));
    f32 k_svf = 1.0f / q;
    f32 g0 = v->s[9] > 0.0f ? v->s[9] : g_tgt;
    f32 a1_0 = 1.0f / (1.0f + g0 * (g0 + k_svf));
    f32 a2_0 = g0 * a1_0, a3_0 = g0 * a2_0;
    f32 a1_1 = 1.0f / (1.0f + g_tgt * (g_tgt + k_svf));
    f32 a2_1 = g_tgt * a1_1, a3_1 = g_tgt * a2_1;
    f32 inv_n = 1.0f / (f32)n;
    f32 da1 = (a1_1 - a1_0) * inv_n, da2 = (a2_1 - a2_0) * inv_n, da3 = (a3_1 - a3_0) * inv_n;
    f32 bp_mix = clampf((morph_k - 0.36f) * 1.56f, 0.0f, 1.0f);
    f32 hpf_k = H1_TAU * 180.0f * isr;           /* 180 Hz mud-clearing HPF keeps chords crisp above kick/bass! */
    f32 fmr = v->s[13];

    Svf f;
    f32 p0 = v->ph[0], p1 = v->ph[1], p2 = v->ph[2], p3 = v->ph[3];
    f32 st0[2] = {v->s[4], v->s[5]};
    f32 hpf_s = v->s[10];
    int i;

    f.g = g0; f.k = k_svf; f.a1 = a1_0; f.a2 = a2_0; f.a3 = a3_0;

    for (i = 0; i < n; i++) {
        f32 o0, o1, o2, o3, x, lp, bp, y;

        p0 += dt0; if (p0 >= 1.0f) p0 -= 1.0f;
        p1 += dt1; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += dt2; if (p2 >= 1.0f) p2 -= 1.0f;
        p3 += dt3; if (p3 >= 1.0f) p3 -= 1.0f;

        if (wave_k < 0.06f) {
            o0 = saw_bl(p0, dt0);
            o1 = saw_bl(p1, dt1);
            o2 = saw_bl(p2, dt2);
            o3 = saw_bl(p3, dt3);
        } else if (wave_k > 0.94f) {
            /* Crisp 2-Op FM House Organ harmonics via fast SRAM tsin() (5x faster than sin_turns!) */
            f32 idx = 0.16f + 0.24f * stab_e;
            o0 = tsin(p0 + idx * tsin(p0 * fmr));
            o1 = tsin(p1 + idx * tsin(p1 * fmr));
            o2 = tsin(p2 + idx * tsin(p2 * fmr));
            o3 = tsin(p3 + idx * tsin(p3 * fmr));
        } else {
            f32 sw = 1.0f - wave_k;
            f32 idx = 0.14f + 0.22f * stab_e;
            o0 = saw_bl(p0, dt0) * sw + tsin(p0 + idx * tsin(p0 * fmr)) * wave_k;
            o1 = saw_bl(p1, dt1) * sw + tsin(p1 + idx * tsin(p1 * fmr)) * wave_k;
            o2 = saw_bl(p2, dt2) * sw + tsin(p2 + idx * tsin(p2 * fmr)) * wave_k;
            o3 = saw_bl(p3, dt3) * sw + tsin(p3 + idx * tsin(p3 * fmr)) * wave_k;
        }

        /* Balance upper chord extensions (o2, o3) prominently so MIN7/MIN9/MAJ7/DOM7 shine distinctly! */
        x = (o0 * 0.92f + o1 * 0.96f + o2 * 1.00f + o3 * 1.06f) * 0.27f;
        hpf_s += (x - hpf_s) * hpf_k;
        x -= hpf_s;

        f.a1 += da1; f.a2 += da2; f.a3 += da3;
        SVF_TICK(f, st0, x, lp, bp);

        y = lp * (1.0f - bp_mix * 0.80f) + bp * (bp_mix * 1.25f);
        out[i] = tanh_fast(y * 1.05f);           /* zero-div clean saturation; overwrite vt[i] */
        stab_e *= denv;
    }

    if (absf(st0[0]) < 1.0e-7f) st0[0] = 0.0f;
    if (absf(st0[1]) < 1.0e-7f) st0[1] = 0.0f;
    if (absf(hpf_s) < 1.0e-7f) hpf_s = 0.0f;
    if (stab_e < 1.0e-5f) stab_e = 0.0f;

    v->ph[0] = p0; v->ph[1] = p1; v->ph[2] = p2; v->ph[3] = p3;
    v->s[4] = st0[0]; v->s[5] = st0[1]; v->s[6] = stab_e; v->s[9] = g_tgt; v->s[10] = hpf_s;
}

static void dub_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

const InstDef mach_dub_chord = {
    "DUBCHRD", {240, 240, 240},
    {"VOICING", "WAVE", "DETUNE", "MORPH"},
    {"MINOR 7", "MIN 9", "MAJ 7", "DOM 7", "SUS4", "5TH RAVE", "ORGAN", "CLUSTER"},
    {{14, 38, 42, 48}, 0, {0, 62, 38, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.27f, dub_block, dub_note, dub_render, 0, dub_draw, 0
};
