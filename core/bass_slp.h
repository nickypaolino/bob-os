/* SPDX-License-Identifier: GPL-3.0-only
 * One voice of SLOOP 3 for a track (bass_slp.c). s: 1024 bytes, the track's. */
#pragma once
#include "internal.h"
#define BSLP_N 14
extern const char *const bslp_name[BSLP_N];
void bslp_init(void);                                            /* the sine table, once */
void bslp_open(void *s, int preset);                             /* a new voice, silent */
void bslp_knobs(void *s, int preset, int cut, int res, int env, int dec);   /* steps added to the preset's own, 0: as published */
void bslp_on(void *s, int note, f32 vel, int slide);             /* slide: into a note that sounds, its envelope goes on */
void bslp_off(void *s);
void bslp_render(void *s, f32 bend, f32 *out);                   /* CTRL samples */
int bslp_done(const void *s);
