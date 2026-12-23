/* BOB-OS V08 — machine metadata and the 64-sound factory pool (core/machines.c). */
#include "drums.h"
#include "juno.h"

#define DRUM_ROW(protect) {VMODE_MONO, 1, protect, 5, 0, {100, 0, 50, FLT_LP2}, {0, 96, 0, 0}}
const MachineMeta mach_meta[MACH_COUNT] = {
    /* M0:  SAMPLER   */ {VMODE_MONO,        1, 0, 4, 0, {100,  0, 50, FLT_LP2}, { 0,  96, 20,  0}},
    /* M1:  KICK      */ DRUM_ROW(1),
    /* M2:  SNARE     */ DRUM_ROW(1),
    /* M3:  CLAP      */ DRUM_ROW(0),
    /* M4:  HATS      */ DRUM_ROW(0),
    /* M5:  CYMBAL    */ DRUM_ROW(0),
    /* M6:  TOM       */ DRUM_ROW(0),
    /* M7:  PERC      */ DRUM_ROW(0),
    /* M8:  BASS-303  (its AMP page: ACCENT, ACCENT DECAY, SLIDE, DRIVE) */
                         {VMODE_MONO_LEGATO, 0, 1, 10, 1, {100,  0, 50, FLT_LP2}, {79,   6, 17, 87}},
    /* M9:  FM-4OP    */ {VMODE_POLY,        0, 0, 6, 0, { 94,  4, 54, FLT_LP2}, { 2,  76, 36,  0}},
    /* M10: JUNO      (its pages come from the patch: juno_strip) */
                         {VMODE_POLY,        0, 0, 9, 0, { 29,  0, 83, 0},       { 0,  67, 59, 49}},
    /* M11: DUB-CHORD */ {VMODE_CHORD1,      0, 0, 6, 0, { 94,  6, 56, FLT_LP2}, { 0,  64, 38,  0}},
};
_Static_assert(sizeof(mach_meta) / sizeof(mach_meta[0]) == MACH_COUNT, "mach_meta size mismatch");

/* ---- 64 factory sounds: 8 banks of 8 ---------------------------------------------------
 *  0 KICKS  1 SNARE  2 HATS  3 PERC  4 BASS  5 LEADS  6 CHORD  7 PADS
 * 255: the drum's or the Juno patch's own setting (sound_preset_src). */
const SoundPreset sound_pool[SOUND_POOL_COUNT] = {
    /* 01..08 KICKS */
    {"909 KICK",    MACH_KICK,       0, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 KICK",    MACH_KICK,       1, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"RUMBLE BD",   MACH_KICK,       2, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"TECHNO BD",   MACH_KICK,       3, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"ROTTERDAM",   MACH_KICK,       4, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"TERROR BD",   MACH_KICK,       5, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"FM KICK",     MACH_KICK,       9, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"606 KICK",    MACH_KICK,      12, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},

    /* 09..16 SNARES AND CLAPS */
    {"909 SNARE",   MACH_SNARE,      0, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 SNARE",   MACH_SNARE,      1, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"GABBER SD",   MACH_SNARE,      7, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"GATED 80S",   MACH_SNARE,      9, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"SIMMONS SD",  MACH_SNARE,     11, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"909 CLAP",    MACH_CLAP,       0, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 CLAP",    MACH_CLAP,       1, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"909 RIM",     MACH_CLAP,       6, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},

    /* 17..24 HATS AND CYMBALS */
    {"909 CLOSED",  MACH_HATS,       0, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"909 OPEN",    MACH_HATS,       1, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 CLOSED",  MACH_HATS,       2, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 OPEN",    MACH_HATS,       3, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"606 CLOSED",  MACH_HATS,       4, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"909 RIDE",    MACH_CYMBAL,     0, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 CYMBAL",  MACH_CYMBAL,     1, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"SIZZLE CYM",  MACH_CYMBAL,     9, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},

    /* 25..32 TOMS AND PERC */
    {"909 TOM",     MACH_TOM,        0, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 TOM",     MACH_TOM,        1, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"SIMMONS TM",  MACH_TOM,        7, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 CONGA",   MACH_PERC,       0, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 COWBL",   MACH_PERC,       4, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"SHAKER",      MACH_PERC,       8, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"GONG",        MACH_PERC,      14, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"NOISE ZAP",   MACH_PERC,      15, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},

    /* 33..40 BASS (the 303: CUTOFF RESO ENVMOD DECAY, then ACCENT DECAY and DRIVE) */
    {"ACID 303",    MACH_BASS_303,   0, {38, 79, 67, 50}, {100,  0, 50, FLT_LP2},  6, 87},
    {"ACID SQUARE", MACH_BASS_303,   1, {38, 79, 67, 50}, {100,  0, 50, FLT_LP2},  6, 87},
    {"303 SCREAM",  MACH_BASS_303,   0, {56, 96, 82, 40}, {100,  0, 50, FLT_LP2},  6, 96},
    {"303 DEEP",    MACH_BASS_303,   0, {16, 60, 44, 30}, {100,  0, 50, FLT_LP2},  6, 70},
    {"303 SOFT",    MACH_BASS_303,   2, {38, 79, 67, 50}, {100,  0, 50, FLT_LP2},  6, 60},
    {"303 RUBBER",  MACH_BASS_303,   3, {26, 86, 74, 64}, {100,  0, 50, FLT_LP2},  6, 50},
    {"303 CLEAN",   MACH_BASS_303,   4, {38, 79, 67, 50}, {100,  0, 50, FLT_LP2},  6,  0},
    {"DX FM BASS",  MACH_FM_4OP,     4, { 6, 62, 32, 34}, { 96,  0, 50, FLT_LP2}, 62,  0},

    /* Bank 5 (41..48): LEADS AND STABS (the JUNO, FM) */
    {"DARK SYNTH",  MACH_JUNO,      1, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"CHORUS FUNK", MACH_JUNO,      3, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"DARK PLUCK",  MACH_JUNO,      4, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"SYNTH BASS",  MACH_JUNO,      2, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"JUNO BRASS",  MACH_JUNO,      7, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"FM BRASS",    MACH_FM_4OP,     3, {20, 58, 42, 48}, { 92,  6, 56, FLT_LP2}, 76,  0},
    {"PLUCK SWEEP", MACH_JUNO,     15, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"JUNO LEAD",   MACH_JUNO,     66, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},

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
    {"SYNTH PAD",   MACH_JUNO,      0, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"DARK ENSMBL", MACH_JUNO,      6, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"PLUCK BELL",  MACH_JUNO,      5, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"DX E.PIANO",  MACH_FM_4OP,     1, {12, 52, 34, 48}, { 96,  4, 52, FLT_LP2}, 82,  0},
    {"FM BELL PLK", MACH_FM_4OP,     2, {22, 58, 44, 42}, { 98,  0, 50, FLT_LP2}, 84,  0},
    {"GLASS PAD",   MACH_FM_4OP,     6, {18, 44, 38, 84}, { 94,  6, 52, FLT_LP2}, 96,  0},
    {"LOW DARK ST", MACH_JUNO,     28, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"CHOIR",       MACH_JUNO,     32, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255}
};

const InstDef *const insts[NINST] = {
    &mach_dt_smp, &mach_kick, &mach_snare, &mach_clap, &mach_hats, &mach_cymbal, &mach_tom, &mach_perc,
    &mach_bass_303, &mach_fm_4op, &mach_juno, &mach_dub_chord
};
_Static_assert(sizeof(insts) / sizeof(insts[0]) == MACH_COUNT, "insts size mismatch");

SMALL void sound_preset_src(const SoundPreset *sp, uint8_t src[4], uint8_t *drv)
{
    TrackStrip own;
    int k, drum = DR_IS(sp->inst) || sp->inst == MACH_JUNO;
    if (drum) strip_algo(&own, sp->inst, sp->algo);
    for (k = 0; k < 4; k++) src[k] = sp->src[k] <= 100u || !drum ? sp->src[k] : own.src[k];
    *drv = sp->amp_drv <= 100u || !drum ? sp->amp_drv : own.amp[3];
}
