/* BOB-OS V08 — Universal 9-Machine Metadata & Milestone 1 Machine Table (M1..M8).
 *
 * M0: DT-SMP lives in core/mach_dtsmp.c (full ADPCM + 32-SCW Sampler in Milestone 1).
 * M1..M8 register their permanent V08 MachineId slots, parameter names, variants, voice modes,
 * LPT Core-2 weights, and clean .c1_text Milestone 1 preview DSP renderers (using strictly H1_INL
 * mathx.h/dsp.h, zero bare <math.h>, overwriting out[n] = sig). Dedicated M1..M3 drum synths
 * drop in during Milestone 2, and M4..M8 melodic synths drop in during Milestone 3 without
 * changing a single struct or Song/State v12 slot! */
#include "internal.h"
#include "dsp.h"

const MachineMeta mach_meta[MACH_COUNT] = {
    /* M0: DT-SMP    */ {VMODE_MONO,        1, 0, 4, {100,  0, 50, FLT_LP2}, { 0,  96, 20,  0}},
    /* M1: BD-ANALOG */ {VMODE_MONO,        1, 1, 4, {100,  0, 50, FLT_LP2}, { 0,  62, 18, 15}},
    /* M2: SD-CLAP   */ {VMODE_MONO,        1, 1, 5, {100,  0, 50, FLT_LP2}, { 0,  52, 16, 10}},
    /* M3: HH-METAL  */ {VMODE_MONO,        1, 0, 6, { 88, 10, 50, FLT_HP2}, { 0,  36, 14,  0}},
    /* M4: BASS-303  */ {VMODE_MONO_LEGATO, 0, 1, 9, { 54, 42, 74, FLT_LP4}, { 0,  58, 18, 22}},
    /* M5: FM-4OP    */ {VMODE_POLY,        0, 0, 8, { 86,  8, 56, FLT_LP2}, { 2,  76, 36,  0}},
    /* M6: VA-POLY   */ {VMODE_POLY,        0, 0, 7, { 72, 18, 64, FLT_LP2}, { 6,  96, 44,  8}},
    /* M7: DUB-CHORD */ {VMODE_CHORD1,      0, 0, 7, { 62, 30, 72, FLT_LP2}, { 2,  66, 38, 12}},
    /* M8: WAVE-SCW  */ {VMODE_POLY,        0, 0, 6, { 76, 16, 62, FLT_LP2}, { 4,  96, 36,  6}},
};

static void m1_noop_block(const Blk *b) { (void)b; }

static void m1_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

/* ---- M1..M3 Milestone 1 clean .c1_text drum previews (replaced by full engines in M2) ---- */
static void m1_kick_note(Voice *v, const Blk *b)
{
    (void)b;
    v->ph[0] = 0.0f;
    v->s[0] = 1.0f;
    v->u[0] = 0x9E3779B9u ^ ((uint32_t)v->idx * 2654435761u) ^ v->serial;
}

static H1_RAM_DSP void m1_kick_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 fbase = 34.0f + b->k[0] * 66.0f;
    f32 sweep = b->k[1] * 380.0f;
    f32 clk = b->k[2];
    f32 penv = v->s[0], ph = v->ph[0];
    uint32_t rng = v->u[0];
    int i;
    for (i = 0; i < n; i++) {
        f32 f = fbase + sweep * penv * penv;
        f32 sig;
        ph += f * b->isr;
        if (ph >= 1.0f) ph -= 1.0f;
        sig = sin_turns(ph) + clk * noise_s(&rng) * penv * penv * 0.45f;
        penv *= 0.9965f;
        out[i] = softclip(sig * 1.25f);
    }
    v->ph[0] = ph;
    v->s[0] = penv;
    v->u[0] = rng;
}

static H1_RAM_DSP void m1_snare_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 f1 = 130.0f + b->k[0] * 240.0f;
    f32 snap = b->k[1];
    f32 penv = v->s[0], ph = v->ph[0];
    uint32_t rng = v->u[0];
    int i;
    for (i = 0; i < n; i++) {
        f32 nz = noise_s(&rng);
        f32 body;
        ph += f1 * b->isr;
        if (ph >= 1.0f) ph -= 1.0f;
        body = sin_turns(ph) * penv * (1.0f - 0.5f * snap);
        penv *= 0.9985f;
        out[i] = softclip((body + nz * (0.35f + 0.65f * snap)) * 0.9f);
    }
    v->ph[0] = ph;
    v->s[0] = penv;
    v->u[0] = rng;
}

static H1_RAM_DSP void m1_hat_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 f = 260.0f + b->k[0] * 900.0f;
    f32 ph0 = v->ph[0], ph1 = v->ph[1], lp = v->s[0];
    uint32_t rng = v->u[0];
    int i;
    for (i = 0; i < n; i++) {
        f32 x, hp;
        ph0 += f * b->isr;
        if (ph0 >= 1.0f) ph0 -= 1.0f;
        ph1 += f * (1.4471f + 0.5f * b->k[1]) * b->isr;
        if (ph1 >= 1.0f) ph1 -= 1.0f;
        x = ((ph0 < 0.5f ? 0.5f : -0.5f) * (ph1 < 0.5f ? 1.0f : -1.0f)) * 0.6f + noise_s(&rng) * 0.5f;
        lp += (x - lp) * 0.35f;
        hp = x - lp;
        out[i] = hp * 0.85f;
    }
    v->ph[0] = ph0;
    v->ph[1] = ph1;
    v->s[0] = lp;
    v->u[0] = rng;
}

/* ---- M4..M8 Milestone 1 clean .c1_text melodic previews (replaced by full engines in M3) ---- */
static void m1_synth_note(Voice *v, const Blk *b)
{
    (void)b;
    v->ph[0] = 0.0f;
    v->ph[1] = 0.13f;
    v->ph[2] = 0.37f;
    v->ph[3] = 0.61f;
}

static H1_RAM_DSP void m1_synth_render(Voice *v, const Blk *b, f32 *out, int n)
{
    f32 freq = mtof(v->pitch + b->bend);
    f32 dt0 = clampf(freq * b->isr, 0.0001f, 0.45f);
    f32 det = 1.0f + b->k[1] * 0.012f;
    f32 dt1 = clampf(dt0 * det, 0.0001f, 0.45f);
    f32 pw = clampf(0.15f + 0.70f * b->k[0], 0.1f, 0.9f);
    f32 ph0 = v->ph[0], ph1 = v->ph[1];
    int i;
    for (i = 0; i < n; i++) {
        f32 a, c;
        ph0 += dt0;
        if (ph0 >= 1.0f) ph0 -= 1.0f;
        ph1 += dt1;
        if (ph1 >= 1.0f) ph1 -= 1.0f;
        a = saw_bl(ph0, dt0);
        c = pulse_bl(ph1, dt1, pw);
        out[i] = (a * 0.55f + c * 0.45f) * 0.7f;
    }
    v->ph[0] = ph0;
    v->ph[1] = ph1;
}

static H1_RAM_DSP void m1_chord_render(Voice *v, const Blk *b, f32 *out, int n)
{
    /* 1-slot 4-note minor 7 preview chord (register scalars: zero .rodata XIP reads on Core 2) */
    f32 dt0 = clampf(mtof(v->pitch + b->bend) * b->isr, 0.0001f, 0.45f);
    f32 dt1 = clampf(mtof(v->pitch + 3.0f + b->bend) * b->isr, 0.0001f, 0.45f);
    f32 dt2 = clampf(mtof(v->pitch + 7.0f + b->bend) * b->isr, 0.0001f, 0.45f);
    f32 dt3 = clampf(mtof(v->pitch + 10.0f + b->bend) * b->isr, 0.0001f, 0.45f);
    f32 ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2], ph3 = v->ph[3];
    int i;
    for (i = 0; i < n; i++) {
        f32 acc;
        ph0 += dt0; if (ph0 >= 1.0f) ph0 -= 1.0f;
        ph1 += dt1; if (ph1 >= 1.0f) ph1 -= 1.0f;
        ph2 += dt2; if (ph2 >= 1.0f) ph2 -= 1.0f;
        ph3 += dt3; if (ph3 >= 1.0f) ph3 -= 1.0f;
        acc = saw_bl(ph0, dt0) + saw_bl(ph1, dt1) + saw_bl(ph2, dt2) + saw_bl(ph3, dt3);
        out[i] = acc * 0.24f;
    }
    v->ph[0] = ph0; v->ph[1] = ph1; v->ph[2] = ph2; v->ph[3] = ph3;
}

const InstDef mach_bd_analog = {
    "BD-ANLG", {240, 240, 240},
    {"TUNE", "SWEEP", "CLICK", "DECAY"},
    {"909 PUNCH", "808 LONG", "RUMBLE", "HARD TECH", "PLASTIC", "SUB SINE", "KNOCK", "GABBER"},
    {{45, 55, 40, 50}, 0, {0, 62, 18, 15}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    1.10f, m1_noop_block, m1_kick_note, m1_kick_render, 0, m1_draw
};

const InstDef mach_sd_clap = {
    "SD-CLAP", {240, 240, 240},
    {"TUNE", "SNAP", "NOISE", "DECAY"},
    {"909 SNARE", "808 SNARE", "TIGHT RIM", "909 CLAP", "808 CLAP", "FAT CRACK", "ELECTRO", "BRUSH"},
    {{40, 45, 55, 45}, 0, {0, 52, 16, 10}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    1.00f, m1_noop_block, m1_kick_note, m1_snare_render, 0, m1_draw
};

const InstDef mach_hh_metal = {
    "HH-METL", {240, 240, 240},
    {"TUNE", "RATIO", "GRIT", "DECAY"},
    {"808 HAT", "606 METAL", "909ISH", "COWBELL", "CYMBAL", "EFM BELL", "EFM CLANG", "SHAKER"},
    {{50, 45, 30, 35}, 0, {0, 36, 14, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.85f, m1_noop_block, m1_kick_note, m1_hat_render, 0, m1_draw
};

const InstDef mach_bass_303 = {
    "BASS303", {240, 240, 240},
    {"WAVE", "CUTOFF", "RESO", "ENV MOD"},
    {"303 SAW", "303 SQR", "303 SUB", "303 HOLLO", "MOOG SAW", "MOOG DUAL", "MOOG SUB", "REESE"},
    {{30, 50, 45, 60}, 0, {0, 58, 18, 22}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.95f, m1_noop_block, m1_synth_note, m1_synth_render, 0, m1_draw
};

const InstDef mach_fm_4op = {
    "FM-4OP", {240, 240, 240},
    {"RATIOS", "TIMB A", "HARM B", "MOD DEC"},
    {"STACK 4", "2X2 EPNO", "BELL PLK", "3M BRASS", "DX BASS", "ORGAN 4", "GLASS PAD", "FEEDBACK"},
    {{35, 50, 40, 55}, 0, {2, 76, 36, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.92f, m1_noop_block, m1_synth_note, m1_synth_render, 0, m1_draw
};

const InstDef mach_va_poly = {
    "VA-POLY", {240, 240, 240},
    {"SHAPE", "DETUNE", "SUB", "CHORUS"},
    {"JUNO SAW", "PWM PAD", "SUPER DET", "PROPH 5TH", "SYNC LEAD", "POLY BRS", "WARM STR", "BELL SAW"},
    {{40, 35, 30, 45}, 0, {6, 96, 44, 8}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.90f, m1_noop_block, m1_synth_note, m1_synth_render, 0, m1_draw
};

const InstDef mach_dub_chord = {
    "DUBCHRD", {240, 240, 240},
    {"VOICING", "WAVE", "DETUNE", "MORPH"},
    {"MINOR 7", "MIN 9 DUB", "MAJ 7 HSE", "DOM 7", "SUS4 TECH", "5TH RAVE", "ORGAN STB", "DARK CLST"},
    {{25, 30, 35, 55}, 0, {2, 66, 38, 12}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.95f, m1_noop_block, m1_synth_note, m1_chord_render, 0, m1_draw
};

const InstDef mach_wave_scw = {
    "WAVESCW", {240, 240, 240},
    {"POS", "FOLD", "WARP", "SUB"},
    {"BASIC", "FORMANT", "PPG DIGI", "ORG BELL", "ACID MRP", "PWM TAB", "METALLIC", "SCW BANK"},
    {{30, 25, 20, 35}, 0, {4, 96, 36, 6}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.92f, m1_noop_block, m1_synth_note, m1_synth_render, 0, m1_draw
};

const InstDef *const insts[NINST] = {
    &mach_dt_smp,
    &mach_bd_analog,
    &mach_sd_clap,
    &mach_hh_metal,
    &mach_bass_303,
    &mach_fm_4op,
    &mach_va_poly,
    &mach_dub_chord,
    &mach_wave_scw
};
