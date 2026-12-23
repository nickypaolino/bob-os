/* BOB-OS V08 — Universal 10-Machine Metadata & 64-Preset Curated Sound Pool (core/machines.c).
 *
 * All 10 V08 Universal Machines are 100% live .c1_text Core-2-safe Zero-Div DSP engines.
 * Open, non-muddying track channel-strip defaults let each engine's native filter/character shine
 * while keeping FLTR | AMP fully expressive on every track. */
#include "internal.h"
#include "dsp.h"

const MachineMeta mach_meta[MACH_COUNT] = {
    /* M0: SAMPLER   */ {VMODE_MONO,        1, 0, 4, 0, -1, {100,  0, 50, FLT_LP2}, { 0,  96, 20,  0}},
    /* M1: KICK      */ {VMODE_MONO,        1, 1, 4, 0, -1, {100,  0, 50, FLT_LP2}, { 0,  96, 22,  0}},
    /* M2: SNARE     */ {VMODE_MONO,        1, 1, 5, 0, -1, {100,  0, 50, FLT_LP2}, { 0,  96, 20,  0}},
    /* M3: METAL     */ {VMODE_MONO,        1, 0, 5, 0, -1, {100,  0, 50, FLT_LP2}, { 0,  96, 18,  0}},
    /* M4: BASS-303  */ {VMODE_MONO_LEGATO, 0, 1, 7, 1, -1, {100,  0, 50, FLT_LP2}, { 0,  68, 22,  0}},
    /* M5: FM-4OP    */ {VMODE_POLY,        0, 0, 6, 0, -1, { 94,  4, 54, FLT_LP2}, { 2,  76, 36,  0}},
    /* M6: VA-POLY   */ {VMODE_POLY,        0, 0, 6, 0,  3, { 82, 12, 60, FLT_LP2}, { 4,  96, 44,  0}},
    /* M7: DUB-CHORD */ {VMODE_CHORD1,      0, 0, 6, 0, -1, { 94,  6, 56, FLT_LP2}, { 0,  64, 38,  0}},
    /* M8: WAVE-SCW  */ {VMODE_POLY,        0, 0, 5, 0, -1, { 92,  8, 56, FLT_LP2}, { 4,  96, 36,  0}},
    /* M9: PERC      */ {VMODE_MONO,        1, 0, 5, 0, -1, {100,  0, 50, FLT_LP2}, { 0,  96, 22,  0}},
};
_Static_assert(sizeof(mach_meta) / sizeof(mach_meta[0]) == MACH_COUNT, "mach_meta size mismatch");

/* ---- 64 Curated Factory Sound Pool Presets (100% XIP .rodata — 1,536 B exact!) --------
 * Organized into 8 musical banks of 8 presets:
 *  Bank 0 (01..08): KICKS   Bank 1 (09..16): SNARE   Bank 2 (17..24): HATS   Bank 3 (25..32): PERC
 *  Bank 4 (33..40): BASS    Bank 5 (41..48): LEADS   Bank 6 (49..56): CHORD  Bank 7 (57..64): PADS */
const SoundPreset sound_pool[SOUND_POOL_COUNT] = {
    /* Bank 0 (01..08): KICKS & SUBS */
    {"909 PUNCH",    MACH_BD_ANALOG,  0, {45, 58, 46, 52}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"808 DEEP",     MACH_BD_ANALOG,  1, {34, 38, 22, 82}, { 96,  0, 50, FLT_LP2}, 96,  0},
    {"BERLIN RMBL",  MACH_BD_ANALOG,  2, {40, 60, 44, 72}, { 92, 10, 50, FLT_LP2}, 96,  6},
    {"HARD TECH",    MACH_BD_ANALOG,  3, {50, 72, 62, 48}, { 96,  8, 50, FLT_LP2}, 96, 14},
    {"ACID KNOCK",   MACH_BD_ANALOG,  6, {56, 64, 68, 36}, {100,  0, 50, FLT_LP2}, 96,  8},
    {"GABBER BD",    MACH_BD_ANALOG,  7, {54, 78, 70, 62}, { 94, 12, 50, FLT_LP2}, 96, 24},
    {"SMP 909 BD",   MACH_DT_SMP,     0, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"SUB DROP",     MACH_DT_SMP,    75, {50,  0, 99,  0}, { 88,  0, 50, FLT_LP2}, 96,  0},

    /* Bank 1 (09..16): SNARES, RIMS & CLAPS */
    {"909 SNARE",    MACH_SD_CLAP,    0, {44, 42, 60, 48}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"808 SNARE",    MACH_SD_CLAP,    1, {38, 35, 52, 42}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"909 CLAP",     MACH_SD_CLAP,    2, {50, 48, 62, 54}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"808 CLAP",     MACH_SD_CLAP,    3, {46, 44, 58, 46}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"TIGHT RIM",    MACH_SD_CLAP,    4, {48, 30, 35, 24}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"ELEC SNARE",   MACH_SD_CLAP,    5, {54, 62, 56, 44}, {100,  0, 50, FLT_LP2}, 96,  6},
    {"BRUSH SWSH",   MACH_SD_CLAP,    6, {52, 25, 68, 66}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"FAT CRACK",    MACH_SD_CLAP,    7, {40, 52, 70, 52}, { 96,  6, 50, FLT_LP2}, 96, 10},

    /* Bank 2 (17..24): HATS, COWBELL & CYMBALS */
    {"808 CH",       MACH_HH_METAL,   0, {50, 48, 32, 34}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"808 OH",       MACH_HH_METAL,   0, {50, 48, 32, 74}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"606 CH",       MACH_HH_METAL,   1, {54, 52, 38, 28}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"909 CH SMP",   MACH_DT_SMP,    33, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"909 OH SMP",   MACH_DT_SMP,    42, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"808 COWBL",    MACH_HH_METAL,   5, {50, 50, 22, 48}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"EFM BELL",     MACH_HH_METAL,   7, {48, 50, 34, 68}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"CYMBAL RIDE",  MACH_HH_METAL,   4, {46, 56, 32, 78}, {100,  0, 50, FLT_LP2}, 96,  0},

    /* Bank 3 (25..32): PERC, TOMS, BREAKS & FX */
    {"SYNTH TOM",   MACH_PERC,       0, {42, 54, 44, 58}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"WARM CONGA",  MACH_PERC,       1, {48, 46, 52, 50}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"WOODBLK",     MACH_PERC,       4, {52, 36, 54, 38}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"TABLA BEND",  MACH_PERC,       5, {46, 72, 56, 62}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"LASER ZAP",   MACH_PERC,       6, {56, 78, 60, 46}, {100,  0, 50, FLT_LP2}, 96,  4},
    {"SHAKER 16",   MACH_HH_METAL,   6, {52, 44, 28, 36}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"AMEN CHOP",   MACH_DT_SMP,    80, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"VOX CHANT",   MACH_DT_SMP,    84, {50,  0, 99,  0}, {100,  0, 50, FLT_LP2}, 96,  0},

    /* Bank 4 (33..40): BASS (303, MOOG, REESE, FM, SUB) */
    {"ACID 303",    MACH_BASS_303,   0, {18, 34, 72, 74}, {100,  0, 50, FLT_LP2}, 64,  0},
    {"303 SQUELCH", MACH_BASS_303,   1, {42, 28, 86, 82}, {100,  0, 50, FLT_LP2}, 58,  0},
    {"303 SUB",     MACH_BASS_303,   2, {55, 36, 54, 62}, {100,  0, 50, FLT_LP2}, 70,  0},
    {"HOLLOW ACID", MACH_BASS_303,   3, {30, 32, 80, 76}, {100,  0, 50, FLT_LP2}, 62,  0},
    {"MOOG SAW",    MACH_BASS_303,   4, {10, 42, 44, 56}, {100,  0, 50, FLT_LP2}, 72,  0},
    {"MOOG FAT",    MACH_BASS_303,   5, {48, 38, 48, 58}, {100,  0, 50, FLT_LP2}, 76,  0},
    {"DNB REESE",   MACH_BASS_303,   7, {64, 46, 36, 42}, {100,  0, 50, FLT_LP2}, 96,  0},
    {"DX FM BASS",  MACH_FM_4OP,     4, { 6, 62, 32, 34}, { 96,  0, 50, FLT_LP2}, 62,  0},

    /* Bank 5 (41..48): LEADS (VA, SYNC, FM, WAVE) */
    {"JUNO SAW",    MACH_VA_POLY,    0, {28, 32,  0, 54}, { 84, 14, 62, FLT_LP2}, 86,  0},
    {"JP SUPERSAW", MACH_VA_POLY,    2, {22, 68,  0, 62}, { 88, 10, 58, FLT_LP2}, 88,  0},
    {"PROPHET 5TH", MACH_VA_POLY,    3, {46, 34,  0, 42}, { 82, 16, 64, FLT_LP2}, 78,  0},
    {"SYNC SCREAM", MACH_VA_POLY,    4, {68, 20,  0, 26}, { 92, 18, 62, FLT_LP2}, 76,  4},
    {"POLY BRASS",  MACH_VA_POLY,    5, {24, 38, 12, 36}, { 78, 14, 70, FLT_LP2}, 84,  0},
    {"FM BRASS",    MACH_FM_4OP,     3, {20, 58, 42, 48}, { 92,  6, 56, FLT_LP2}, 76,  0},
    {"ACID WAVE",   MACH_WAVE_SCW,   4, {38, 42, 36, 18}, { 90, 14, 60, FLT_LP2}, 72,  0},
    {"METAL LEAD",  MACH_WAVE_SCW,   6, {52, 54, 44,  0}, { 94, 10, 58, FLT_LP2}, 74,  0},

    /* Bank 6 (49..56): DUB & HOUSE CHORDS (M7) */
    {"DUB MIN7",    MACH_DUB_CHORD,  0, {14, 34, 42, 46}, { 94,  6, 56, FLT_LP2}, 64,  0},
    {"BERLIN MIN9", MACH_DUB_CHORD,  1, {28, 46, 48, 52}, { 94,  6, 56, FLT_LP2}, 68,  0},
    {"DETROIT MAJ", MACH_DUB_CHORD,  2, {18, 58, 38, 56}, { 96,  4, 54, FLT_LP2}, 72,  0},
    {"CHI DOM7",    MACH_DUB_CHORD,  3, {12, 26, 44, 62}, { 94,  8, 58, FLT_LP2}, 58,  0},
    {"TECH SUS4",   MACH_DUB_CHORD,  4, {24, 42, 52, 54}, { 94,  6, 56, FLT_LP2}, 66,  0},
    {"RAVE 5TH",    MACH_DUB_CHORD,  5, { 4, 12, 64, 68}, { 96,  8, 58, FLT_LP2}, 60,  4},
    {"M1 HOUSE OR", MACH_DUB_CHORD,  6, { 0, 88, 26, 62}, { 96,  4, 54, FLT_LP2}, 58,  0},
    {"DARK CLUST",  MACH_DUB_CHORD,  7, {16, 52, 58, 48}, { 92, 10, 56, FLT_LP2}, 74,  0},

    /* Bank 7 (57..64): PADS, KEYS & BELLS */
    {"PWM DREAM",   MACH_VA_POLY,    1, {48, 44,  0, 74}, { 78, 12, 56, FLT_LP2}, 96,  0},
    {"WARM STRING", MACH_VA_POLY,    6, {44, 52,  0, 78}, { 84,  8, 54, FLT_LP2}, 96,  0},
    {"BELL SAW",    MACH_VA_POLY,    7, {62, 28,  0, 56}, { 92,  8, 56, FLT_LP2}, 84,  0},
    {"DX E.PIANO",  MACH_FM_4OP,     1, {12, 52, 34, 48}, { 96,  4, 52, FLT_LP2}, 82,  0},
    {"FM BELL PLK", MACH_FM_4OP,     2, {22, 58, 44, 42}, { 98,  0, 50, FLT_LP2}, 84,  0},
    {"GLASS PAD",   MACH_FM_4OP,     6, {18, 44, 38, 84}, { 94,  6, 52, FLT_LP2}, 96,  0},
    {"PPG DIGITAL", MACH_WAVE_SCW,   2, {34, 28, 22,  8}, { 94,  8, 56, FLT_LP2}, 88,  0},
    {"VOCAL FORM",  MACH_WAVE_SCW,   1, {42, 18, 28, 12}, { 92, 12, 56, FLT_LP2}, 94,  0}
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
    &mach_wave_scw,
    &mach_perc
};
_Static_assert(sizeof(insts) / sizeof(insts[0]) == MACH_COUNT, "insts size mismatch");
