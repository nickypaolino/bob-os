#!/usr/bin/env python3
"""Builds tests/banksave.c against the pattern bank's saver as it stands in app/app.c (the rest of the device
app needs the platform's build): the lines are copied out into build/banksave.inc."""
import os, re
os.chdir(os.path.join(os.path.dirname(__file__), '..'))
src = open('app/app.c').read()
out = []
for name in ('RING_SECT', 'RING_SLOTS', 'RING_SLOT_BYTES', 'RING_BASE', 'RING_BODY', 'RING_PAGE'):
    out.append(re.search(r'^#define %s .*$' % name, src, re.M).group(0))
a = src.index('static uint32_t ring_pages(')
a_end = src.index('\n/* ', src.index('static int ring_blank('))
out.append(src[a:a_end])
a = src.index('/* ---- the pattern bank (core/seq.c)')
out.append(src[a:src.index('void app_init(void)', a)].rsplit('\n/*', 0)[0])
os.makedirs('build', exist_ok=True)
open('build/banksave.inc', 'w').write('\n'.join(out) + '\n')
