#!/usr/bin/env python3
"""Writes core/rs48.h: the 48 kHz -> 44117.647 Hz (125/136) and 96 -> 48 kHz filters for Mutable's drums."""
import math, os
def i0(x):
    s = t = 1.0; k = 1
    while t > 1e-14 * s: t *= (x / 2 / k) ** 2; s += t; k += 1
    return s
def kais(x, b): return i0(b * math.sqrt(max(0, 1 - x * x))) / i0(b) if abs(x) <= 1 else 0
def sinc(x): return 1.0 if abs(x) < 1e-12 else math.sin(math.pi * x) / (math.pi * x)
b = 0.1102 * (53 - 8.7)
o = '''/* 48 kHz to bobOS's 44117.647 Hz, 125 out for 136 in: a Kaiser-windowed sinc, 20 taps, flat to 20 kHz within 0.05 dB
 * (RS48[p]: the output p/125 of a sample after tap 9; 125 - p reads row p backwards), and the half-band before it for
 * Braids' 96 kHz (HB96: the taps 1, 3, .. 17 from the middle; the middle is 0.5). Written by tools/gen_rs48.py. */
#pragma once
static const float RS48[63][20] H1_HOT = {
'''
for p in range(63):
    h = [sinc(j - 9 - p / 125) * kais((j - 9 - p / 125) / 10, b) for j in range(20)]; s = sum(h)
    o += '    {' + ', '.join('%.9ef' % (x / s) for x in h) + '},\n'
hb = [sinc(k / 2) / 2 * kais(k / 18, 0.5842 * 29 ** .4 + 0.07886 * 29) for k in range(1, 18, 2)]; s = 2 * sum(hb)
o += '};\nstatic const float HB96[9] = {' + ', '.join('%.9ef' % (x * 0.5 / s) for x in hb) + '};\n'
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'core', 'rs48.h'), 'w').write(o)
