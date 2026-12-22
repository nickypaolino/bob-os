/* BOB-OS V08 — Universal 9-Machine Metadata & 32-Preset Sound Pool (core/machines.c).
 *
 * All 9 V08 Universal Machines are 100% live .c1_text Core-2-safe DSP engines:
 *  - M0: DT-SMP    (core/mach_dtsmp.c)  — 85 IMA ADPCM + 32 SCW Digitakt Sampler
 *  - M1: BD-ANALOG (core/mach_bd.c)     — Dual-Slope 909/808/Syntakt Rumble & Punch Kick
 *  - M2: SD-CLAP   (core/mach_sd.c)     — Dual-Modal Snare / Rim / 4-Tap 11 ms Handclap
 *  - M3: HH-METAL  (core/mach_hh.c)     — 6-Osc Schmitt Metallic / Phase-Wrapped 2-Op EFM
 *  - M4: BASS-303  (core/mach_303.c)    — 2x-OS PolyBLEP 18dB Diode / 24dB Moog Ladder
 *  - M5: FM-4OP    (core/mach_fm.c)     — Digitone-Style 8-Algo 4-Operator FM
 *  - M6: VA-POLY   (core/mach_va.c)     — Dual PolyBLEP Saw/PWM Poly + Stereo Juno Chorus
 *  - M7: DUB-CHORD (core/mach_dub.c)    — 1-Slot 4-Note Paraphonic Dub/House Chord Stab
 *  - M8: WAVE-SCW  (core/mach_wave.c)   — 2D Wavetable + Pitch-Tapered West-Coast Folder */
#include "internal.h"
#include "dsp.h"

const MachineMeta mach_meta[MACH_COUNT] = {
    /* M0: DT-SMP    */ {VMODE_MONO,        1, 0, 4, {100,  0, 50, FLT_LP2}, { 0,  96, 20,  0}},
    /* M1: BD-ANALOG */ {VMODE_MONO,        1, 1, 4, {100,  0, 50, FLT_LP2}, { 0,  82, 22,  0}},
    /* M2: SD-CLAP   */ {VMODE_MONO,        1, 1, 5, {100,  0, 50, FLT_LP2}, { 0,  80, 20,  0}},
    /* M3: HH-METAL  */ {VMODE_MONO,        1, 0, 6, {100,  0, 50, FLT_LP2}, { 0,  82, 18,  0}},
    /* M4: BASS-303  */ {VMODE_MONO_LEGATO, 0, 1, 9, { 88, 12, 56, FLT_LP2}, { 0,  62, 18, 10}},
    /* M5: FM-4OP    */ {VMODE_POLY,        0, 0, 8, { 88,  8, 56, FLT_LP2}, { 2,  76, 36,  0}},
    /* M6: VA-POLY   */ {VMODE_POLY,        0, 0, 7, { 72, 18, 64, FLT_LP2}, { 6,  96, 44,  4}},
    /* M7: DUB-CHORD */ {VMODE_CHORD1,      0, 0, 7, { 78, 16, 62, FLT_LP2}, { 0,  62, 38,  6}},
    /* M8: WAVE-SCW  */ {VMODE_POLY,        0, 0, 6, { 78, 14, 62, FLT_LP2}, { 4,  96, 36,  4}},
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

    /* Page 4 (25..32): Perc & M3 Melodic Synth Showcase (BASS-303, FM-4OP, VA-POLY, DUB-CHORD, WAVE-SCW) */
    {"909 LTOM",    MACH_DT_SMP,    56, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 95,  0},
    {"ZAP PERC",    MACH_DT_SMP,    65, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 95,  0},
    {"DUB MIN7",    MACH_DUB_CHORD,  0, {14, 38, 34, 42}, { 78, 16, 62, FLT_LP2}, 62,  6},
    {"HOUSE ORG",   MACH_DUB_CHORD,  6, { 0, 85, 22, 58}, { 84, 10, 58, FLT_LP2}, 58,  4},
    {"ACID 303",    MACH_BASS_303,   0, {18, 36, 66, 72}, { 88, 12, 56, FLT_LP2}, 60, 12},
    {"JUNO SAW",    MACH_VA_POLY,    0, {32, 26, 22, 52}, { 72, 18, 64, FLT_LP2}, 82,  4},
    {"DX EPNO",     MACH_FM_4OP,     1, { 8, 52, 34, 46}, { 88,  8, 56, FLT_LP2}, 78,  0},
    {"PPG WAVE",    MACH_WAVE_SCW,   2, {34, 32, 20, 24}, { 78, 14, 62, FLT_LP2}, 78,  4}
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
