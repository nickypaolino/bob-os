/* SPDX-License-Identifier: GPL-3.0-only
 * M9: SYNTH — SLOOP 3 TRIO/FM/WHEEL (c49c4b9), Clipper MACRO (7bc15a9), Mini-Tone SY CHIP (6803c6c).
 * 20 presets: 4 one-key chord stabs (1v), 3 e-pianos (3v poly + tremolo), 3 organs (3v poly + rotary),
 * 6 MACRO models (CHORD/PAD/SWARM/ADDTV/BELL/SPEAK, 1v), 4 SY CHIP chord-arp voices (1v). */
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
    SYN_MAC_CHORD,
    SYN_MAC_PAD,
    SYN_MAC_SWARM,
    SYN_MAC_ADDTV,
    SYN_MAC_BELL,
    SYN_MAC_SPEAK,
    SYN_CHIP_MAJ,
    SYN_CHIP_MIN,
    SYN_CHIP_RING,
    SYN_CHIP_RESO,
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
int syn_poly_cap(int algo);
int syn_core0(int algo);
int syn_is_stepped(int algo, int k);
uint8_t syn_cost(int algo);
void syn_strip(TrackStrip *ts, int algo);
void syn_panel(int t, const f32 k[4], const f32 a[4], int algo, f32 bend);
void syn_on(int slot, int t, int algo, int note, int vel, int others);
void syn_off(int slot);
void syn_leave(int slot);
f32 syn_level(int slot);
void syn_block(uint8_t active_trk_mask, f32 bpm);
