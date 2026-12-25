/* SPACE, being chosen: reverbs behind one switch, to be compared by ear on the FM-1 (core/reverb.c) */
#pragma once
#include "internal.h"
#define RVB_NTYPE 6                              /* OFF, then 1..5 */
enum { RVB_DECAY, RVB_DAMP, RVB_LOWCUT, RVB_NKNOB };
extern uint8_t rvb_type;                         /* the page's TYPE; OFF at switch-on, never saved */
extern uint8_t rvb_knob[RVB_NTYPE][RVB_NKNOB];   /* each number has its own knobs */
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
