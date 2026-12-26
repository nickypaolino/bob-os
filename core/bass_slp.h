/* SPDX-License-Identifier: GPL-3.0-only
 * One voice of SLOOP 3 for a track (bass_slp.c). s: 1024 bytes, the track's. */
#pragma once
#include "internal.h"
#define BSLP_N 14
extern const char *const bslp_name[BSLP_N];
int bslp_def(int preset, int knob);                              /* knobs 0..3 SRC K1..K4, 4..7 the AMP page's: 0..100 */
const char *bslp_knob_name(int preset, int knob);
int bslp_peak(int preset);
const char *bslp_text(int preset, int knob, int v);              /* a knob that goes both ways, as SLOOP shows it; "": a plain number */
int bslp_knob_of(int preset, int what);                         /* which knob is its DECAY (0) or SUSTAIN (1); -1: none */
void bslp_init(void);                                            /* the sine table, once */
void bslp_open(void *s, int preset);                             /* a new voice, silent */
int bslp_preset(const void *s);
void bslp_panel(void *s, const f32 k[4], const f32 a[4], f32 bend);   /* the knobs, each 0..1 */
void bslp_on(void *s, int note, f32 vel, int slide);             /* slide: into a note that sounds, its envelope goes on */
void bslp_off(void *s);
void bslp_render(void *s, f32 *out);                             /* CTRL samples */
int bslp_done(const void *s);
