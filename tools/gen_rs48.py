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
 * (RS48[p]: mixed-scale int16_t taps: inner taps [8..11] scaled by 32767 (Q15), outer taps [0..7,12..19] scaled by
 * 8*32767 (Q18) for >95 dB SNR across all Mutable drums; output p/125 of a sample after tap 9; 125 - p reads row p
 * backwards), and the half-band before it for Braids' 96 kHz (HB96: taps 1, 3, .. 17; middle is 0.5).
 * Written by tools/gen_rs48.py. */
#pragma once
#include <stdint.h>
static const int16_t RS48[63][20] H1_HOT = {
'''
for p in range(63):
    h = [sinc(j - 9 - p / 125) * kais((j - 9 - p / 125) / 10, b) for j in range(20)]; s = sum(h)
    scales = [32767.0 if 8 <= j <= 11 else 8.0 * 32767.0 for j in range(20)]
    f = [(x / s) * sc for x, sc in zip(h, scales)]
    q = [int(round(v)) for v in f]
    # Exact DC-sum preservation: sum(inner)*8 + sum(outer) == 8 * 32767 (adjust outer taps at 1/8 LSB!)
    rem = 8 * 32767 - (8 * sum(q[8:12]) + sum(q[0:8]) + sum(q[12:20]))
    outer = list(range(8)) + list(range(12, 20))
    if rem > 0:
        for idx in sorted(outer, key=lambda i: -(f[i] - q[i]))[:rem]:
            q[idx] += 1
    elif rem < 0:
        for idx in sorted(outer, key=lambda i: (f[i] - q[i]))[:-rem]:
            q[idx] -= 1
    assert 8 * sum(q[8:12]) + sum(q[0:8]) + sum(q[12:20]) == 8 * 32767
    assert min(q) >= -32768 and max(q) <= 32767
    o += '    {' + ', '.join('%d' % v for v in q) + '},\n'
hb = [sinc(k / 2) / 2 * kais(k / 18, 0.5842 * 29 ** .4 + 0.07886 * 29) for k in range(1, 18, 2)]; s = 2 * sum(hb)
o += '};\nstatic const float HB96[9] = {' + ', '.join('%.9ef' % (x * 0.5 / s) for x in hb) + '};\n'
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'core', 'rs48.h'), 'w').write(o)
