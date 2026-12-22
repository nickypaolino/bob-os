/* BOB-OS V08 — Universal 9-Machine Metadata, 32-Preset Sound Pool & M4..M8 Preview Table.
 *
 * Finished V08 Machines (M1 + M2):
 *  - M0: DT-SMP    (core/mach_dtsmp.c)  — 85 IMA ADPCM + 32 SCW Digitakt Sampler
 *  - M1: BD-ANALOG (core/mach_bd.c)     — Dual-Slope 909/808/Syntakt Rumble & Punch Kick
 *  - M2: SD-CLAP   (core/mach_sd.c)     — Dual-Modal Snare / Rim / 4-Tap 11 ms Handclap
 *  - M3: HH-METAL  (core/mach_hh.c)     — 6-Osc Schmitt Metallic / Phase-Wrapped 2-Op EFM
 *
 * M4..M8 (BASS303, FM-4OP, VA-POLY, DUBCHRD, WAVESCW) remain clean .c1_text placeholders
 * until Milestone 3 drops in their dedicated engines without changing any Song/State v12 slot. */
#include "internal.h"
#include "dsp.h"

const MachineMeta mach_meta[MACH_COUNT] = {
    /* M0: DT-SMP    */ {VMODE_MONO,        1, 0, 4, {100,  0, 50, FLT_LP2}, { 0,  96, 20,  0}},
    /* M1: BD-ANALOG */ {VMODE_MONO,        1, 1, 4, {100,  0, 50, FLT_LP2}, { 0,  82, 22,  0}},
    /* M2: SD-CLAP   */ {VMODE_MONO,        1, 1, 5, {100,  0, 50, FLT_LP2}, { 0,  80, 20,  0}},
    /* M3: HH-METAL  */ {VMODE_MONO,        1, 0, 6, {100,  0, 50, FLT_LP2}, { 0,  82, 18,  0}},
    /* M4: BASS-303  */ {VMODE_MONO_LEGATO, 0, 1, 9, { 54, 42, 74, FLT_LP4}, { 0,  58, 18, 16}},
    /* M5: FM-4OP    */ {VMODE_POLY,        0, 0, 8, { 86,  8, 56, FLT_LP2}, { 2,  76, 36,  0}},
    /* M6: VA-POLY   */ {VMODE_POLY,        0, 0, 7, { 72, 18, 64, FLT_LP2}, { 6,  96, 44,  6}},
    /* M7: DUB-CHORD */ {VMODE_CHORD1,      0, 0, 7, { 62, 30, 72, FLT_LP2}, { 2,  66, 38, 10}},
    /* M8: WAVE-SCW  */ {VMODE_POLY,        0, 0, 6, { 76, 16, 62, FLT_LP2}, { 4,  96, 36,  4}},
};

/* ---- 32 Curated Factory Sound Pool Presets (100% XIP .rodata — 768 B exact!) ---------- */
const SoundPreset sound_pool[SOUND_POOL_COUNT] = {
    /* Page 1 (01..08): Kicks & Subs */
    {"909 PUNCH",   MACH_BD_ANALOG,  0, {45, 58, 46, 52}, {100,  0, 50, FLT_LP2}, 82,  0},
    {"808 DEEP",    MACH_BD_ANALOG,  1, {34, 38, 22, 82}, { 92,  0, 50, FLT_LP2}, 90,  0},
    {"BERLIN RMBL", MACH_BD_ANALOG,  2, {40, 60, 44, 72}, { 88, 12, 50, FLT_LP2}, 86,  8},
    {"HARD TECH",   MACH_BD_ANALOG,  3, {50, 72, 62, 48}, { 96, 10, 50, FLT_LP2}, 78, 18},
    {"ACID KNOCK",  MACH_BD_ANALOG,  6, {56, 64, 68, 36}, {100,  0, 50, FLT_LP2}, 70, 10},
    {"GABBER BD",   MACH_BD_ANALOG,  7, {54, 78, 70, 62}, { 94, 15, 50, FLT_LP2}, 82, 32},
    {"SMP 909 BD",  MACH_DT_SMP,     0, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 95,  0},
    {"SUB DROP",    MACH_DT_SMP,    75, {50,  0, 99,  0}, { 84,  0, 50, FLT_LP2}, 95,  0},

    /* Page 2 (09..16): Snares, Rims & 4-Tap Claps */
    {"909 SNARE",   MACH_SD_CLAP,    0, {44, 42, 60, 48}, {100,  0, 50, FLT_LP2}, 80,  0},
    {"808 SNARE",   MACH_SD_CLAP,    1, {38, 35, 52, 42}, {100,  0, 50, FLT_LP2}, 78,  0},
    {"TIGHT RIM",   MACH_SD_CLAP,    2, {48, 30, 35, 24}, {100,  0, 50, FLT_LP2}, 62,  0},
    {"909 CLAP",    MACH_SD_CLAP,    3, {50, 48, 62, 54}, {100,  0, 50, FLT_LP2}, 84,  0},
    {"808 CLAP",    MACH_SD_CLAP,    4, {46, 44, 58, 46}, {100,  0, 50, FLT_LP2}, 80,  0},
    {"FAT CRACK",   MACH_SD_CLAP,    5, {40, 52, 70, 52}, { 96,  8, 50, FLT_LP2}, 82, 14},
    {"ELEC SNARE",  MACH_SD_CLAP,    6, {54, 62, 56, 44}, {100,  0, 50, FLT_LP2}, 76,  8},
    {"BRUSH SWSH",  MACH_SD_CLAP,    7, {52, 25, 68, 66}, {100,  0, 50, FLT_LP2}, 88,  0},

    /* Page 3 (17..24): Hats, Cowbell, EFM Metal & Cymbals */
    {"808 CH",      MACH_HH_METAL,   0, {50, 46, 26, 20}, {100,  0, 50, FLT_LP2}, 65,  0},
    {"808 OH",      MACH_HH_METAL,   0, {50, 46, 28, 72}, {100,  0, 50, FLT_LP2}, 88,  0},
    {"606 CH",      MACH_HH_METAL,   1, {54, 52, 38, 18}, {100,  0, 50, FLT_LP2}, 62,  0},
    {"909 CH SMP",  MACH_DT_SMP,    33, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 95,  0},
    {"909 OH SMP",  MACH_DT_SMP,    42, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 95,  0},
    {"808 COWBL",   MACH_HH_METAL,   3, {50, 50, 22, 46}, {100,  0, 50, FLT_LP2}, 78,  0},
    {"EFM BELL",    MACH_HH_METAL,   5, {48, 50, 34, 68}, {100,  0, 50, FLT_LP2}, 88,  0},
    {"CYMBAL RIDE", MACH_HH_METAL,   4, {46, 56, 32, 78}, {100,  0, 50, FLT_LP2}, 90,  0},

    /* Page 4 (25..32): Perc, Breaks, Dub Stabs & Melodic SCWs */
    {"909 LTOM",    MACH_DT_SMP,    56, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 95,  0},
    {"909 HTOM",    MACH_DT_SMP,    58, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 95,  0},
    {"ZAP PERC",    MACH_DT_SMP,    65, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 95,  0},
    {"DUB MIN7",    MACH_DT_SMP,    67, {50,  0, 99,  0}, { 78, 22, 58, FLT_LP2}, 95,  0},
    {"RAVE 5TH",    MACH_DT_SMP,    70, {50,  0, 99,  0}, { 86, 16, 56, FLT_LP2}, 95,  6},
    {"ACID 303",    MACH_DT_SMP,    91, {50,  0,100,  0}, { 48, 44, 78, FLT_LP4}, 60, 18},
    {"JUNO SAW",    MACH_DT_SMP,    87, {50,  0,100,  0}, { 68, 18, 64, FLT_LP2}, 78,  6},
    {"PPG BELL",    MACH_DT_SMP,   108, {50,  0,100,  0}, { 82, 12, 60, FLT_LP2}, 74,  0}
};

static void m1_noop_block(const Blk *b) { (void)b; }

static void m1_draw(const Vis *vis)
{
    ui_draw_oled_dashboard(vis, st.active_trk, st.chromatic);
}

/* ---- M4..M8 clean .c1_text melodic placeholders (replaced by full engines in M3) ------ */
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
        out[i] = (a * 0.55f + c * 0.45f) * 0.65f;
    }
    v->ph[0] = ph0;
    v->ph[1] = ph1;
}

static H1_RAM_DSP void m1_chord_render(Voice *v, const Blk *b, f32 *out, int n)
{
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

const InstDef mach_bass_303 = {
    "BASS303", {240, 240, 240},
    {"WAVE", "CUTOFF", "RESO", "ENV MOD"},
    {"303 SAW", "303 SQR", "303 SUB", "303 HOLLO", "MOOG SAW", "MOOG DUAL", "MOOG SUB", "REESE"},
    {{30, 50, 45, 60}, 0, {0, 58, 18, 16}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.34f, m1_noop_block, m1_synth_note, m1_synth_render, 0, m1_draw
};

const InstDef mach_fm_4op = {
    "FM-4OP", {240, 240, 240},
    {"RATIOS", "TIMB A", "HARM B", "MOD DEC"},
    {"STACK 4", "2X2 EPNO", "BELL PLK", "3M BRASS", "DX BASS", "ORGAN 4", "GLASS PAD", "FEEDBACK"},
    {{35, 50, 40, 55}, 0, {2, 76, 36, 0}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.28f, m1_noop_block, m1_synth_note, m1_synth_render, 0, m1_draw
};

const InstDef mach_va_poly = {
    "VA-POLY", {240, 240, 240},
    {"SHAPE", "DETUNE", "SUB", "CHORUS"},
    {"JUNO SAW", "PWM PAD", "SUPER DET", "PROPH 5TH", "SYNC LEAD", "POLY BRS", "WARM STR", "BELL SAW"},
    {{40, 35, 30, 45}, 0, {6, 96, 44, 6}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.28f, m1_noop_block, m1_synth_note, m1_synth_render, 0, m1_draw
};

const InstDef mach_dub_chord = {
    "DUBCHRD", {240, 240, 240},
    {"VOICING", "WAVE", "DETUNE", "MORPH"},
    {"MINOR 7", "MIN 9 DUB", "MAJ 7 HSE", "DOM 7", "SUS4 TECH", "5TH RAVE", "ORGAN STB", "DARK CLST"},
    {{25, 30, 35, 55}, 0, {2, 66, 38, 10}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.36f, m1_noop_block, m1_synth_note, m1_chord_render, 0, m1_draw
};

const InstDef mach_wave_scw = {
    "WAVESCW", {240, 240, 240},
    {"POS", "FOLD", "WARP", "SUB"},
    {"BASIC", "FORMANT", "PPG DIGI", "ORG BELL", "ACID MRP", "PWM TAB", "METALLIC", "SCW BANK"},
    {{30, 25, 20, 35}, 0, {4, 96, 36, 4}, {0, 40, 50, 0}, {0, 3, 0, 50}, {0, 3, 1, 75}, {0, 0, 0}},
    0.28f, m1_noop_block, m1_synth_note, m1_synth_render, 0, m1_draw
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
