/* BOB-OS V08 — machine metadata and the 64-sound factory pool (core/machines.c). */
#include "drums.h"
#include "juno.h"
#include "mach_fm.h"
#if defined(__clang__) && defined(H1_DEVICE) && !defined(PLAT_HOST) && __clang_major__ >= 5
#pragma clang attribute push (__attribute__((minsize)), apply_to = function)
#endif

#define DRUM_ROW(protect, lvl) {VMODE_MONO, 1, protect, 5, 0, {100, 0, 50, FLT_LP2}, {0, 96, 0, 0}, lvl}
const MachineMeta mach_meta[MACH_COUNT] = {
    /* M0:  SAMPLER   */ {VMODE_MONO,        1, 0, 5, 0, {100,  0, 50, FLT_LP2}, { 0,  96, 20,  0}, 82},
    /* M1:  KICK      */ DRUM_ROW(1,  82),
    /* M2:  SNARE     */ DRUM_ROW(1,  82),
    /* M3:  CLAP      */ DRUM_ROW(0,  82),
    /* M4:  HATS      */ DRUM_ROW(0,  82),
    /* M5:  CYMBAL    */ DRUM_ROW(0,  82),
    /* M6:  TOM       */ DRUM_ROW(0,  82),
    /* M7:  PERC      */ DRUM_ROW(0,  82),
    /* M8:  BASS-303  (its AMP page: ACCENT, ACCENT DECAY, SLIDE, DRIVE) */
                         {VMODE_MONO_LEGATO, 0, 1, 15, 1, {100,  0, 50, FLT_LP2}, {79,   6, 17, 87}, 82},
    /* M9:  SYNTH     (SLOOP 3 e-pianos/organs + Clipper MACRO + Mini-Tone SY CHIP) */
                         {VMODE_POLY,        0, 0, 5, 0, {100,  0, 50, FLT_LP2}, { 0,  52, 20, 28}, 82},
    /* M10: JUNO      (its pages come from the patch: juno_strip) */
                         {VMODE_POLY,        0, 0, 6, 0, { 29,  0, 83, 0},       { 0,  67, 59, 49}, 82},
    /* M11: BOB STAB  (5-mode chord stab; AMP = ATK/SUB/STEREO/DRIVE, vel>=115 accent) */
                         {VMODE_CHORD1,      0, 0, 11, 1, {100,  0, 50, FLT_LP2}, { 4,  48, 36, 38}, 82},
    /* M12: FM-4BOB   (16-preset 4-op Digitone x TX81Z; 1v mono / 3v poly / 4-note DUB FM STB) */
                         {VMODE_POLY,        0, 0, 10, 0, {100,  0, 50, FLT_LP2}, { 0,  52, 22, 30}, 82},
};
_Static_assert(sizeof(mach_meta) / sizeof(mach_meta[0]) == MACH_COUNT, "mach_meta size mismatch");

/* ---- 64 factory sounds: 8 banks of 8 ---------------------------------------------------
 *  0 KICKS  1 SNARE  2 HATS  3 PERC  4 BASS  5 LEADS  6 CHORD  7 PADS
 * 255: the drum's or the Juno patch's own setting (sound_preset_src). */
const SoundPreset sound_pool[SOUND_POOL_COUNT] = {
    /* 01..08 KICKS */
    {"909 KICK",    MACH_KICK,       0, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 KICK",    MACH_KICK,       1, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"ANALOG BD",   MACH_KICK,       2, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"SYNTH BD",    MACH_KICK,       3, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"PUNCH BD",    MACH_KICK,       5, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"BOOM BD",     MACH_KICK,       6, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"FM KICK",     MACH_KICK,       4, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"606 KICK",    MACH_KICK,       7, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},

    /* 09..16 SNARES AND CLAPS */
    {"909 SNARE",   MACH_SNARE,      0, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 SNARE",   MACH_SNARE,      1, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"606 SNARE",   MACH_SNARE,      2, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"ANALOG SD",   MACH_SNARE,      3, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"SIMMONS SD",  MACH_SNARE,      8, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"909 CLAP",    MACH_CLAP,       0, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"808 CLAP",    MACH_CLAP,       1, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"909 RIM",     MACH_CLAP,       4, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},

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
    {"FM PERC",     MACH_PERC,      10, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"GONG",        MACH_PERC,      11, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},
    {"NOISE ZAP",   MACH_PERC,      12, {255, 255, 255, 255}, {100,  0, 50, FLT_LP2}, 96, 255},

    /* 33..40 BASS (the 303: CUTOFF RESO ENVMOD DECAY, then ACCENT DECAY and DRIVE) */
    {"ACID 303",    MACH_BASS,   0, {38, 79, 67, 50}, {100,  0, 50, FLT_LP2},  6, 87},
    {"ACID SQUARE", MACH_BASS,   1, {38, 79, 67, 50}, {100,  0, 50, FLT_LP2},  6, 87},
    {"303 SCREAM",  MACH_BASS,   0, {56, 96, 82, 40}, {100,  0, 50, FLT_LP2},  6, 96},
    {"303 DEEP",    MACH_BASS,   0, {16, 60, 44, 30}, {100,  0, 50, FLT_LP2},  6, 70},
    {"303 SOFT",    MACH_BASS,   2, {38, 79, 67, 50}, {100,  0, 50, FLT_LP2},  6, 60},
    {"303 RUBBER",  MACH_BASS,   3, {26, 86, 74, 64}, {100,  0, 50, FLT_LP2},  6, 50},
    {"303 CLEAN",   MACH_BASS,   4, {38, 79, 67, 50}, {100,  0, 50, FLT_LP2},  6,  0},
    {"JUNO BASS 2", MACH_JUNO,     92, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},

    /* Bank 5 (41..48): LEADS, BASSES, FM & CHIP HIGHLIGHTS */
    {"SYNTH BASS",  MACH_JUNO,     91, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"MOOG BASS",   MACH_BASS,     21, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"ROUND 808",   MACH_BASS,     17, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"LATELY BASS", MACH_FM,        0, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"ACID LEAD",   MACH_FM,       12, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"JUNO LEAD",   MACH_JUNO,     29, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},
    {"CHIP MAJ",    MACH_SYNTH,    12, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"SCW SUPER",   MACH_DT_SMP,    0, { 50,  28,  45,   0}, { 78,  16,  65, FLT_LP4},  56,  12},

    /* Bank 6 (49..56): CHORD STABS, MACRO & PLUCKS */
    {"DUBWISE HLF", MACH_STAB,      0, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"DUB-1 SAWS",  MACH_STAB,      1, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"WAVEFLD DUB", MACH_STAB,      3, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"RAVE93 STAB", MACH_STAB,      9, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"M1 ORGAN",    MACH_STAB,     15, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"DUB FM STAB", MACH_FM,       14, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"MAC CHORD",   MACH_SYNTH,     6, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"BRIGHT PLCK", MACH_JUNO,     11, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255},

    /* Bank 7 (57..64): E-PIANOS, ORGANS, BELLS & PADS */
    {"RHODES EP",   MACH_SYNTH,     0, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"WURLI EP",    MACH_SYNTH,     2, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"HOUSE ORGN",  MACH_SYNTH,     3, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"GLASS BELL",  MACH_FM,        9, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"DX GLASS",    MACH_FM,        5, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"MAC SWARM",   MACH_SYNTH,     8, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"CHEBY PAD",   MACH_STAB,      5, {255, 255, 255, 255}, {100,   0,  50, FLT_LP2}, 255, 255},
    {"SYNTH PAD",   MACH_JUNO,      0, {255, 255, 255, 255}, {255, 255, 255, 255}, 255, 255}
};

const InstDef *const insts[NINST] = {
    &mach_dt_smp, &mach_kick, &mach_snare, &mach_clap, &mach_hats, &mach_cymbal, &mach_tom, &mach_perc,
    &mach_bass, &mach_synth, &mach_juno, &mach_stab, &mach_fm
};
_Static_assert(sizeof(insts) / sizeof(insts[0]) == MACH_COUNT, "insts size mismatch");

SMALL void sound_preset_src(const SoundPreset *sp, uint8_t src[4], uint8_t *drv)
{
    TrackStrip own;
    int k, drum = DR_IS(sp->inst) || sp->inst == MACH_JUNO || sp->inst == MACH_SYNTH || sp->inst == MACH_STAB || sp->inst == MACH_FM || (sp->inst == MACH_BASS && sp->algo >= BASS_N303);
    if (drum) strip_algo(&own, sp->inst, sp->algo, -1);
    for (k = 0; k < 4; k++) src[k] = sp->src[k] <= 100u || !drum ? sp->src[k] : own.src[k];
    *drv = sp->amp_drv <= 100u || !drum ? sp->amp_drv : own.amp[3];
}
#if defined(__clang__) && defined(H1_DEVICE) && !defined(PLAT_HOST) && __clang_major__ >= 5
#pragma clang attribute pop
#endif
