/* JUNO: fm-106's Juno-106 (mach_juno.c). A voice is one of bobOS's; its fm-106 state sits beside it, by slot, and is
 * never cleared, so a stolen or repeated note goes on from where the voice is, as on the machine. LFO, high-pass, VCA
 * level and chorus are the track's: every JUNO track is a whole Juno. */
#pragma once
#include "internal.h"

#define JUNO_TRK_VOICES 4        /* notes at once on a track */
#define JUNO_ALL_VOICES 4        /* and on all tracks together: one Juno */
#define JUNO_VSLOTS JUNO_ALL_VOICES
#define JUNO_BUS_SLOTS 4u
#ifndef JUNO_OSC_B
#define JUNO_OSC_B 0             /* 1: KR-106's oscillator is on board too, to compare (HOME: EDIT + CHORUS) */
#endif

/* What a voice's panel is set from: SRC K1..K4, then CUTOFF RESO ENV HPF, then A D S R; each 0..100 as on the page
 * (HPF 0..3), fractions allowed. A patch's own settings are exact at its defaults. */
typedef struct JunoKnobs { f32 v[12]; } JunoKnobs;

void juno_init(f32 sr);
void juno_strip(TrackStrip *ts, int patch);                   /* the patch's own settings on SRC, FLTR and AMP */
void juno_knobs(JunoKnobs *k, const TrackStrip *ts);
const char *juno_name(int patch);
int juno_chorus_of(int knob);                                 /* K4 0..100: 0 off, 1 I, 2 II */
int juno_chorus_knob(int mode);
f32 juno_trim(int patch);        /* level match: the patches are up to 14 dB apart as they come */
extern const char *const juno_chorus_name[3], *const juno_hpf_name[4];

/* core 0, before the voices */
void juno_panel(int slot, int t, int patch, const JunoKnobs *k, int lead);   /* lead: the track's newest voice sets its LFO, HPF, level, chorus */
void juno_pitch(int slot, int note, f32 semis);               /* semis: bend and glide off the note */
void juno_on(int slot, int t, int note, int vel, int accent, int ringing);
void juno_slide(int slot, int t, int note, int vel, int accent);
void juno_off(int slot);
void juno_free(int slot);
int juno_vslot(int slot);
void juno_keys(int t, int down);                              /* a key is down on the track */
void juno_lfo(int t);                                         /* once a block for a track with voices */
void juno_osc(int kr);                                        /* 0: fm-106's oscillator, 1: KR-106's */

void juno_render(Voice *v, const Blk *b, f32 *out, int n);    /* either core */

/* core 0, after the voices */
int juno_done(int slot);                                      /* silent, the voice may go */
f32 juno_level(int slot);                                     /* 0..1, its VCA now */
void juno_cut(int t, f32 last);                               /* a voice taken away: its last sample fades in the bus */
int juno_ringing(int t);                                      /* its chorus still sounds; 0: only its LFOs run on */
void juno_sum(int t, uint32_t vmask, const f32 (*made)[CTRL], int ref_patch);   /* a track's voices of this block, kept for juno_job */
void juno_job(uint32_t tracks);                               /* either core, in the next block: high-pass, level and chorus of each */
int juno_bus_cost(int t);                                     /* percent of one core that takes */
const f32 *juno_bus_out(int t, int ch);
extern f32 juno_out[JUNO_BUS_SLOTS][2][CTRL];
