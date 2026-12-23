#!/usr/bin/env python3
"""core/juno_g1.h: fm-106's 8 KB filter table (third_party/fm106/fm106_tables.h, FM106_VCF_G1) as its second differences,
2 bits each: 0, +1, -1, or 3 = the next one of a short list. juno_init unpacks it; tests/juno compares every entry.
    python3 -I tools/gen_juno_g1.py > core/juno_g1.h"""
import os, re
here = os.path.dirname(os.path.abspath(__file__))
s = open(os.path.join(here, '../third_party/fm106/fm106_tables.h')).read()
v = [int(x) for x in re.findall(r'\d+', re.search(r'FM106_VCF_G1\[4096\] FM106_HOT_DATA = \{([^}]*)\}', s)[1])]
assert len(v) == 4096
codes, odd, a, d = [], [], v[0], 0
for x in v:
    dd = (x - a) - d
    codes.append({0: 0, 1: 1, -1: 2}.get(dd, 3))
    if codes[-1] == 3: odd.append(dd)
    d += dd
    a = x
assert all(-128 <= o < 128 for o in odd)
words = [sum(c << 2 * i for i, c in enumerate(codes[k:k + 16])) for k in range(0, 4096, 16)]
print('/* Made by tools/gen_juno_g1.py from third_party/fm106/fm106_tables.h (PatttF, GPL-3.0-only) */')
print(f'#define JUNO_G1_FIRST {v[0]}')
print('static const int8_t JUNO_G1_ODD[] = {' + ', '.join(map(str, odd)) + '};')
print('static const uint32_t JUNO_G1_DD[256] = {')
for k in range(0, 256, 8): print('    ' + ', '.join(f'0x{w:08X}u' for w in words[k:k + 8]) + ',')
print('};')
