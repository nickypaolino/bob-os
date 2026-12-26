/* SPDX-License-Identifier: GPL-3.0-only
 * The basses beside the 303: one voice for a track (bass_mini.c). s: DR_STATE_BYTES, the track's. */
#pragma once
#include "internal.h"
#define BV_N BASS_NVOX
extern const char *const bv_name[BV_N];
int bv_def(int preset, int knob);                                /* knobs 0..3 SRC K1..K4, 4..7 the AMP page's: 0..100 */
const char *bv_knob_name(int preset, int knob);
int bv_knob_of(int preset, int what);                           /* which knob is its DECAY (0) or SUSTAIN (1); -1: none */
void bv_open(void *s, int preset);                               /* a new voice, silent */
int bv_preset(const void *s);
void bv_panel(void *s, const f32 k[4], const f32 a[4], f32 bend);     /* the knobs, each 0..1 */
void bv_on(void *s, int note, int vel, int slide);               /* slide: into a note that sounds, its envelope goes on */
void bv_off(void *s);
void bv_render(void *s, f32 *out);                               /* CTRL samples */
int bv_done(const void *s);
