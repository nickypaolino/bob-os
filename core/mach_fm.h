/* SPDX-License-Identifier: GPL-3.0-only
 * M12: FM-4BOB — Signature Original 4-Operator Digitone x TX81Z FM Synthesizer.
 * 16 presets (Bass / Keys / Bells / Leads / 4-note Dub FM Chord / 2-STEP SUB),
 * exact TX81Z W0..W3 waveforms (incl. rising quarter-sine W3), locked Mode B raw TX81Z grit,
 * 8 algorithms via single unified SRAM routing loop, 0 B extra per-voice SRAM (256 B FmChordState
 * for 2-slot 4-note DUB FM STB overlap), Mid/Side autopan via eng_vside[4][CTRL]. */
#pragma once
#include "internal.h"

#define FM_CHORD_SLOTS 2

extern const InstDef mach_fm;

const char *fm_name(int algo);
const char *fm_src_text(int algo, int k, int v);
int fm_src_turn(int algo, int k, int v, int d);
void fm_strip(TrackStrip *ts, int algo);
int fm_is_poly(int algo);
int fm_is_chord(int algo);
int fm_alg_of(int algo);
const char *fm_alg_name(int alg);
uint8_t fm_cost(int algo);
f32 fm_level(const Voice *v);
void fm_leave(int vi);
void fm_panic(void);
