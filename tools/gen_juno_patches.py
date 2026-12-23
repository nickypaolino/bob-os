#!/usr/bin/env python3
"""core/juno_patches.h: the Juno-106's 128 factory patches from fm-106's firmware/src/fm106_presets.h, in bobOS's order.
   tools/gen_juno_patches.py fm106_presets.h > core/juno_patches.h"""
import re, sys
P = {}
for nm, body in re.findall(r'\{"([AB]\d\d) [^"]*", \{([^}]*)\}\}', open(sys.argv[1]).read()):
    P[nm] = [int(x) for x in body.split(',')] + [0] * 66
assert len(P) == 128
# group, then patch and name (the names in full: fm-106 cuts them at 14 letters)
ORDER = [
 ("the first eight", "A68 SYNTH PAD|A76 DARK SYNTH|A48 SYNTH BASS|B34 CHORUS FUNK|A46 DARK PLUCK|A75 PLUCK BELL|B43 DARK ENSEMBLE|A11 BRASS"),
 ("bass", "A55 SYNTH BASS 2|B38 BASS PLUCK|B73 MEOW BASS|B68 OW BASS|A47 FUNKY 1|A54 FUNKY 2|A56 FUNKY 3"),
 ("stabs and plucks", "A72 PLUCK SWEEP|B24 BRIGHT PLUCK|B17 PERC PLUCK|A25 DONALD PLUCK|A73 REPEATER|A82 RESO FUNK|B35 TOMITA|A45 KOTO|A44 GUITAR|B22 NYLON GUITAR|B33 LUTE|A37 PIZZICATO"),
 ("pads and strings", "A77 SUSTAINER|B81 LOW DARK STR|A15 MOVING STR|B47 PHASE ENSMBL|B56 ETHEREAL|A17 CHOIR|B23 ORCH PAD|A36 STRINGS 3|B11 STRINGS|A38 HIGH STRINGS|B84 HI STRINGS 2|B12 VIOLIN|B74 HIGH VIOLIN|B83 CELLO"),
 ("keys", "A27 E PIANO 1|A28 E PIANO 2|B61 TREMOLO EP|B66 TOY RHODES|A18 PIANO 1|A61 PIANO 2|A62 CLAV|B51 CLAV 2|B15 HARPSICHORD|B42 HARPSICHORD 2|B13 CHORUS VIBES|A26 CELESTE|A33 XYLOPHONE"),
 ("organs", "A21 ORGAN 1|A22 ORGAN 2|A23 COMBO ORGAN|A63 FRONTIER ORG|B14 ORGAN 3|B52 ORGAN 4|B64 REEDY ORGAN|B25 ORGAN BELL|B78 BRASSY ORGAN|B26 ACCORDION|B88 OWGAN"),
 ("leads", "A51 LEAD 1|A52 LEAD 2|A53 LEAD 3|B37 SHARP REED|B87 FROGGY"),
 ("brass", "B31 BRASS 2|A34 BRASS 3|A12 BRASS SWELL|A43 BRASS ENS|B55 BRASS ENS 2|A35 FANFARE|A16 BRASS+STRINGS|A13 TRUMPET|B82 PICCOLO TRPT"),
 ("winds", "A14 FLUTES|B65 FLUTE-HORN|B16 RECORDER|B71 PICCOLO|B62 CLARINET|A41 BASS CLARINET|A42 ENGLISH HORN|B53 BASSOON|A24 CALLIOPE"),
 ("bells", "B57 CHORUS BELL|B48 CHORUS BELL 2|B77 PING BELL|B75 HIGH BELLS|B21 SPACE CHIMES|A31 CLOCK CHIMES|A32 STEEL DRUMS|A81 GONG"),
 ("drums", "A64 SNARE DRUM|A65 TOM TOMS|A66 TIMPANI|A67 SHAKER|A86 HAND CLAPS|B72 MELODIC TAPS|A83 DRUM BOOMS"),
 ("effects", "A71 SWEEP 1|A74 SWEEP 2|A78 WAH RELEASE|A57 THUD WAH|B44 CONTACT WAH|B46 GLASSY WAH|B76 ROLLING WAH|B41 RESO RISE|A58 GOING UP|B27 FX RISE 1|B28 FX RISE 2|A87 FX SWEEP|B36 FX SWEEP 2|B18 NOISE SWEEP|B45 NOISE SWEEP 2|B54 AUTO NOISE|A84 DUST STORM|B58 BLIZZARD|B67 SURFS UP|B63 THUNDER|A88 CAVERNS|B32 HELICOPTER|A85 ROCKET MEN|B85 ROCKET MEN 2|B86 FORBIDDEN PL"),
]
seen, rows, names, i = set(), [], [], 0
for g, l in ORDER:
    rows.append(f"    /* {i}: {g} */")
    names.append(f"    /* {i}: {g} */")
    for n in l.split('|'):
        k = n[:3]; p = P[k]; assert k not in seen; seen.add(k); assert len(n) <= 19 and re.fullmatch(r"[A-Z0-9 +-]*", n)
        hpf = 1 if p[9] > 3 else p[9]; rng = 1 if p[29] > 2 else p[29]
        ch = 3 if p[27] and p[28] else 2 if p[28] else 1 if p[27] else 0
        s = p[3:9] + [hpf] + p[10:20]
        a = (p[23] & 1) | (p[24] & 1) << 1 | (p[25] & 1) << 2 | ch << 3 | rng << 5 | (p[35] & 1) << 7
        b = (p[33] & 1) | (p[34] & 1) << 1
        rows.append("    {{" + ", ".join(map(str, s)) + f"}}, 0x{a:02X}, {b}}},")
        names.append(f'    "{n}\\0"'); i += 1
assert seen == set(P)
print('''/* SPDX-License-Identifier: GPL-3.0-only */
/* The Juno-106's 128 factory patches, from fm-106's fm106_presets.h (PatttF, GPL-3.0-only) by tools/gen_juno_patches.py,
 * in bobOS's order. The number is what a song keeps: never reorder without a new song version. */
#pragma once
#include <stdint.h>
typedef struct {
    uint8_t s[17];               /* LFO rate, delay; DCO LFO, PWM, sub, noise; HPF; VCF cutoff, res, env, LFO, kbd;
                                  * VCA level; A D S R */
    uint8_t a, b;                /* a: pulse 1, saw 2, sub 4, chorus << 3, range << 5, gate VCA 128; b: manual PWM 1, inverted env 2 */
} JunoPatch;
#define JUNO_NPATCH 128
static const JunoPatch JUNO_PATCH[JUNO_NPATCH] = {''')
print("\n".join(rows)); print("};\nstatic const char JUNO_NAMES[] =")
print("\n".join(names) + ";")
