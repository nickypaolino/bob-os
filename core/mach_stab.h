/* SPDX-License-Identifier: GPL-3.0-only
 * M11: BOB STAB — Signature Original bobOS 5-Mode Dub / Detroit / Rave / Organ / UKG Brass Chord Stab Engine.
 * 100% per-voice state inside Voice (0 B extra per-voice SRAM); Mid/Side stereo via eng_vside[4][CTRL];
 * internal envelope ownership (drum == 5u); pure C99 f32, zero libm, zero Core-2 XIP Flash reads. */
#pragma once
#include "internal.h"

enum {
    STAB_DUB_MIN7 = 0,
    STAB_DETROIT,
    STAB_RAVE,
    STAB_ORGAN,
    STAB_UKG_BRASS,
    STAB_NMODES
};
_Static_assert(STAB_NMODES == STAB_COUNT, "STAB_COUNT matches mode enum");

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
