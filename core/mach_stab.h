/* SPDX-License-Identifier: GPL-3.0-only
 * M11: STAB — 20-Preset Lightweight Dub / Detroit / Rave / Organ / UKG Chord Stab Engine (core/mach_stab.h).
 * Replaces heavy 4-pole ZDF + Side SVF engine with 20 measured Cost 2..5 stabs (DUBWISE Q15, DUB-1, Chordism,
 * DUBPLATE, dubengine FM_ALG2, M1 Organ WT, and Core-0 prefetched 4-bit IMA-ADPCM 1-shots) matching
 * BOBOS_STAB_MASTER_AUDITION_V08.html 1:1 while reclaiming ~2 KB of .c1_text SRAM. */
#pragma once
#include "internal.h"

enum {
    /* Slot 0: Dub Min7 */
    STAB_DUBWISE_HALF = 0,
    STAB_DUB1_SAWS,
    STAB_DUB1_NOISE,
    STAB_WAVEFOLD_DUB,
    /* Slot 1: Detroit Chord */
    STAB_DUB1_FM_KEYS,
    STAB_CHEBYSHEV_PAD,
    STAB_DUBPLATE_DARK,
    STAB_DUBWISE_WIDE,
    STAB_DUB1_PAD,
    /* Slot 2: Rave Stab */
    STAB_RAVE93_ADPCM,
    STAB_DUBWISE_RAVE,
    STAB_FM_RAVE,
    STAB_DUB1_RAVE,
    /* Slot 3: Dub Organ */
    STAB_DUB1_WHEEL,
    STAB_DUB1_ORGAN,
    STAB_M1_ORGAN_WT,
    /* Slot 4: UKG Brass */
    STAB_FM_HORN,
    STAB_WAVEFOLD_BRS,
    STAB_UKG_ADPCM,
    STAB_DUB1_UKG,
    STAB_NMODES
};
_Static_assert(STAB_NMODES == STAB_COUNT, "STAB_COUNT matches mode enum");

/* Legacy aliases for existing tests & showcase references */
#define STAB_DUB_MIN7   STAB_DUB1_SAWS
#define STAB_DETROIT    STAB_DUB1_PAD
#define STAB_RAVE       STAB_DUB1_RAVE
#define STAB_ORGAN      STAB_DUB1_WHEEL
#define STAB_UKG_BRASS  STAB_DUB1_UKG

extern const InstDef mach_stab;

int stab_chord_of(int v);
int stab_chord_knob(int c);
const char *stab_name(int algo);
const char *stab_chord_name(int c);
const int8_t *stab_chord_notes(int c);
const char *stab_src_text(int algo, int k, int v);
int stab_src_turn(int algo, int k, int v, int d);
void stab_strip(TrackStrip *ts, int algo);
uint8_t stab_cost(int algo);
f32 stab_level(const Voice *v);
int stab_is_pcm(int algo);
void stab_begin_block(void);
void stab_pcm_prefetch(Voice *v, const Blk *b);
