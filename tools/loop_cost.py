#!/usr/bin/env python3
"""The loops of some functions in a JieLi listing (app/build/h1.dis): how many instructions a turn is, how many of them
jump, and how many divide. No timing: a way to compare two builds without an FM-1.

    tools/loop_cost.py h1.dis juno_render juno_bus fm106_
"""
import re
import sys

LINE = re.compile(r'^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} )+)\s*(.*)$')


def functions(path, names):
    out, name = {}, None
    for s in open(path, errors='replace'):
        m = re.match(r'^([A-Za-z_][\w.]*):\s*$', s)
        if m:
            name = m.group(1) if any(m.group(1).startswith(n) for n in names) else None
            continue
        m = LINE.match(s) if name else None
        if m:
            out.setdefault(name, []).append((int(m.group(1), 16), m.group(3)))
    return out


def report(name, ins):
    lo, hi = ins[0][0], ins[-1][0]
    loops = {}
    for a, t in ins:
        m = re.search(r'goto -?\d+ <[^:]*: ([0-9a-f]+) >', t)
        if m and lo <= int(m.group(1), 16) < a:
            to = int(m.group(1), 16)
            loops[to] = max(a, loops.get(to, 0))
        elif re.match(r'rep ', t):
            loops[a] = max(a, loops.get(a, 0))
    parts = []
    for to, a in sorted(loops.items()):
        body = [t for x, t in ins if to <= x <= a]
        parts.append('%d(%dj%s)' % (len(body), sum('goto' in t for t in body),
                                    ',%dd' % n if (n := sum(bool(re.search(r'= r\d+ / r\d+', t)) for t in body)) else ''))
    return '%s %d: %s' % (name, len(ins), ' '.join(parts) or '-')


if __name__ == '__main__':
    f = functions(sys.argv[1], sys.argv[2:])
    print('\n'.join(report(n, i) for n, i in sorted(f.items())))
