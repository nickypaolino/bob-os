#!/bin/bash
# ELEK (third_party/minitone) against Mini-Tone's own untouched code: no sample may differ, except where theirs turns over.
#   tests/elek/run.sh MINITONE [RUNS]     the repository, checked out at the commit in THIRD_PARTY_NOTICES.md
set -eu
cd "$(dirname "$0")/../.."; M=$(cd "${1:?usage: tests/elek/run.sh MINITONE}" && pwd)
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
python3 -I $M/tools/gen_tables.py $O/tables.h
{ sed -n '/^static inline int32_t mulq15(/p;/^static inline int32_t clamp(/p' $M/firmware/src/dsp.c
  sed -n '/^static const uint32_t TIME_MS_X10/,/^};/p;/^static const uint16_t CUTOFF_HZ/,/^};/p' $O/tables.h
  sed -n '/^enum { RV_PRE/p' $M/firmware/src/*.h $M/firmware/src/*.c | head -1
  sed -n '/^static int16_t rvx_p\[/p' $M/firmware/src/params.c
  sed -n '/^\/\* ELEK (G_RTYPE 3)/,/^\/\* the reverb.s buffers and states/p' $M/firmware/src/fx.c | sed '$d;s/ __attribute__((section(".pool")))//'; } > $O/elek.inc
grep -q rev_elek $O/elek.inc && grep -q RV_VOL $O/elek.inc
clang -std=gnu11 -O2 -w -fwrapv -I$O -c tests/elek/ref.c -o $O/r.o &
clang -std=gnu11 -O2 -w -c tests/elek/ours.c -o $O/o.o &
clang -std=gnu11 -O2 -w -c tests/elek/cmp.c -o $O/c.o & wait
clang $O/r.o $O/o.o $O/c.o -o $O/t -lm; $O/t ${2:-200}
