/* SPDX-License-Identifier: GPL-3.0-only
 * M9: SYNTH (Wave A) — SLOOP 3's TRIO (stabs), DIGITAL/FM (e-pianos), and WHEEL (tonewheel organ)
 * (isod89, GPL-3.0-only, github.com/isod89/sloop3-fm1 c49c4b9).
 * 10 presets: 4 one-key chord stabs (1-voice), 3 e-pianos (3-voice poly + tremolo), 3 organs (3-voice poly + rotary). */
#pragma once
#include "internal.h"

#define SYNTH_POLY_CAP 3u

enum {
    SYN_MIN_STAB = 0,
    SYN_MIN7_STAB,
    SYN_RAVE_STAB,
    SYN_DUB_CHORD,
    SYN_RHODES,
    SYN_DX_RHODES,
    SYN_WURLI,
    SYN_HOUSE_ORGN,
    SYN_GOSPEL,
    SYN_REGGAE_ORG,
    SYNTH_NPRE
};
_Static_assert(SYNTH_NPRE == SYNTH_COUNT, "SYNTH_COUNT matches preset enum");

extern const InstDef mach_synth;

void syn_init(void);
const char *syn_name(int algo);
const char *syn_knob_name(int algo, int k);
const char *syn_src_text(int algo, int k, int v);
int syn_src_turn(int algo, int k, int v, int d);
int syn_is_poly(int algo);
int syn_is_wheel(int algo);
uint8_t syn_cost(int algo);
void syn_strip(TrackStrip *ts, int algo);
void syn_panel(int t, const f32 k[4], const f32 a[4], int algo, f32 bend);
void syn_on(int slot, int t, int algo, int note, int vel, int others);
void syn_off(int slot);
void syn_leave(int slot);
f32 syn_level(int slot);
void syn_block(uint8_t active_trk_mask);
