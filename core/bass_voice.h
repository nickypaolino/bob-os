/* SPDX-License-Identifier: GPL-3.0-only
 * The basses beside the 303: FMini-1 (0..12), Bigorna (13..16), Mini-Tone (17..20).
 * One voice per track (bass_voice.c dispatches to bass_mini.c, bass_bg.c, bass_mt.c).
 * s: DR_STATE_BYTES, the track's; its first byte is always the preset index (0..BV_N-1). */
#pragma once
#include "internal.h"
#define BV_N BASS_NVOX
extern const char *const bv_name[BV_N];
/* Shared exact tables (zero duplication across FMini-1, Bigorna, Mini-Tone, Hortator, SYNTH) */
extern int16_t bv_sine[1025];
extern const int16_t *const bv_tanh_p;
extern const uint32_t *const bv_poct_p;
extern const uint32_t bv_env_lin[128];
extern const uint16_t bv_env_exp[128];
extern const uint16_t bv_svf_g[128];
extern const uint32_t bv_rsvf_g[129];
extern const int16_t bv_res_k[128];
extern const uint16_t bv_decay_k[128];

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

/* Per-source backends (called by bass_voice.c) */
int fm_bv_def(int p, int k);
const char *fm_bv_knob_name(int p, int k);
int fm_bv_knob_of(int p, int what);
void fm_bv_open(void *s, int p);
void fm_bv_panel(void *s, const f32 k[4], const f32 a[4], f32 bend);
void fm_bv_on(void *s, int note, int vel, int slide);
void fm_bv_off(void *s);
void fm_bv_render(void *s, f32 *out);
int  fm_bv_render_v(void *s, int gate, f32 *out);
int  bv_render_cold(void *s, int gate, f32 *out);
int fm_bv_done(const void *s);

int bg_bv_def(int p, int k);
const char *bg_bv_knob_name(int p, int k);
int bg_bv_knob_of(int p, int what);
void bg_bv_open(void *s, int p);
void bg_bv_panel(void *s, const f32 k[4], const f32 a[4], f32 bend);
void bg_bv_on(void *s, int note, int vel, int slide);
void bg_bv_off(void *s);
void bg_bv_render(void *s, f32 *out);
int bg_bv_done(const void *s);

int mt_bv_def(int p, int k);
const char *mt_bv_knob_name(int p, int k);
int mt_bv_knob_of(int p, int what);
void mt_bv_open(void *s, int p);
void mt_bv_panel(void *s, const f32 k[4], const f32 a[4], f32 bend);
void mt_bv_on(void *s, int note, int vel, int slide);
void mt_bv_off(void *s);
void mt_bv_render(void *s, f32 *out);
int  mt_a4_render_v(void *s, int gate, f32 *out);
int  mt_a4_core0(const void *s);
int mt_bv_done(const void *s);
