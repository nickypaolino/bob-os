/* VERB: three reverbs behind one switch (core/reverb.c) */
#pragma once
#include "internal.h"
enum { RVB_OFF, RVB_HALL, RVB_SPRING, RVB_ELEK, RVB_NTYPE };
enum { RVB_DECAY, RVB_DAMP, RVB_LOWCUT, RVB_NKNOB };     /* (the third is SPRING's RATE, 0..100: its low cut is fixed) */
#define RVB_RATE0 38                             /* RATE where the spring has its own 0.35 Hz */
#define RVB_SAVE_N 10u                           /* what a song keeps of it: rvb_put, rvb_get */
extern uint8_t rvb_type;                         /* the page's TYPE; OFF at switch-on, then the song's */
extern uint8_t rvb_knob[RVB_NTYPE][RVB_NKNOB];   /* each has its own knobs */
void rvb_put(uint8_t *d);
void rvb_get(const uint8_t *d);                  /* 0: as at switch-on */
extern const char *const rvb_cut_name[10];
extern f32 rvb_in[CTRL];                         /* what the tracks send, one side */
extern uint8_t rvb_fed;                          /* something was sent this block */
void rvb_init(void);
void rvb_defaults(void);                         /* OFF, and every knob as at switch-on, FILTER's too */
int rvb_ready(void);                             /* before a block, on core 0: what rvb_job will take (mach_meta's cost), 0: no work */
void rvb_job(void);                              /* the last block's sends to the return, on either core */
void rvb_mix(f32 *L, f32 *R);                    /* the return onto the mix */
/* the master's FILTER (Drumtonic's): one knob, 50 is off, below it closes, above it thins out; RESO. Not saved yet */
extern uint8_t mflt_knob[2];
void mflt_block(f32 *L, f32 *R);
int rvb_rings(void);                             /* it still sounds: not asleep */
int rvb_open(void);                              /* the tracks may send; rvb_in is empty again */
