#!/bin/bash
# The effects taken from other FM-1 firmware against their authors' own untouched files: no sample may differ.
#   tests/fx/run.sh ELIXIR [RUNS]     the repository, checked out at the commit in THIRD_PARTY_NOTICES.md
set -eu
cd "$(dirname "$0")/../.."; U="usage: tests/fx/run.sh ELIXIR"; E=$(cd "${1:?$U}" && pwd)
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT; F="-O2 -ffp-contract=off -w"
sed -n '/^static const int16_t RG_SINE_raw\[4097\] = {/,/^};/p' $E/firmware/src/rings_tables.h | sed 's/RG_SINE_raw/RG_SINE/' > $O/ref_sine.inc
{ sed -n '/^static inline int32_t clamp32(/p;/^static inline int32_t iabs(/p;/^static inline int32_t mulq16(/p' $E/firmware/src/dsp.c
  sed -n '/^static inline int32_t sine_at(/,/^}/p;/^#define SC_MAX/p;/^#define FLT_DRIVE_MAX/p;/^static inline int32_t softclip_in(/,/^}/p' $E/firmware/src/dsp.c; } > $O/ref_dsp.inc
{ sed -n '/^    def tanhxdx/,/^    sc = /p' $E/tools/gen_tables.py | sed 's/^    //'
  echo 'print("static const int32_t SOFTCLIP[1025] = {" + ",".join(map(str, sc)) + "};")'; } > $O/clip.py
python3 -I $O/clip.py > $O/ref_clip.inc
clang -std=gnu11 $F -I$O -I$E/firmware/src -c tests/fx/ref.c -o $O/r.o &
clang -std=gnu11 $F -c tests/fx/reverb_ref.c -o $O/t.o &
wait
clang $O/r.o $O/t.o -o $O/t
$O/t ${2:-48}
