#!/bin/bash
# The effects taken from other FM-1 firmware against their authors' own untouched files: no sample may differ.
#   tests/fx/run.sh ELIXIR DRUMTONIC [RUNS]     the repositories, checked out at the commits in THIRD_PARTY_NOTICES.md
set -eu
cd "$(dirname "$0")/../.."; U="usage: tests/fx/run.sh ELIXIR DRUMTONIC"; E=$(cd "${1:?$U}" && pwd); D=$(cd "${2:?$U}" && pwd)
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT; F="-O2 -ffp-contract=off -w"
sed -n '/^static const int16_t RG_SINE_raw\[4097\] = {/,/^};/p' $E/firmware/src/rings_tables.h | sed 's/RG_SINE_raw/RG_SINE/' > $O/ref_sine.inc
{ sed -n '/^static inline int32_t clamp32(/p;/^static inline int32_t iabs(/p;/^static inline int32_t mulq16(/p' $E/firmware/src/dsp.c
  sed -n '/^static inline int32_t sine_at(/,/^}/p;/^#define SC_MAX/p;/^#define FLT_DRIVE_MAX/p;/^static inline int32_t softclip_in(/,/^}/p' $E/firmware/src/dsp.c; } > $O/ref_dsp.inc
{ sed -n '/^    def tanhxdx/,/^    sc = /p' $E/tools/gen_tables.py | sed 's/^    //'
  echo 'print("static const int32_t SOFTCLIP[1025] = {" + ",".join(map(str, sc)) + "};")'; } > $O/clip.py
python3 -I $O/clip.py > $O/ref_clip.inc
{ sed -n '/^#define FX_F_TOP/p;/^#define FX_F_BOT/p;/^static .*float fx_absf(/p' $D/firmware/src/fx.c
  sed -n '/^static float fx_exp2(/,/^}/p;/^#define FX_FCH/,/^static void fx_render/p' $D/firmware/src/fx.c |
    sed 's/^#define FX_FCH 64u/#define FX_FCH 32u/;s/^#define FX_F_A 0.092f/#define FX_F_A 0.0471f/;/^static void fx_render/d'; } > $O/ref_filter.inc
X=$E/firmware/src/fxbus.c
{ sed -n '/^enum { DELAY_TAPE = 2/p;/^enum { DP_OFF/p;/^enum { GL_NONE/,/^#define PS_LEN/p;/^static int16_t ps_buf/s/ NOINITBUF//p' $X
  sed -n '/^    uint32_t w;                                      \/\* the write head (half-rate/,/^} tp;/p' $X | sed '1s/^/static struct {\n/'
  sed -n '/^static uint32_t tp_rand/,/^}/p;/^static uint32_t tape_max/p;/^static inline int32_t div27/,/^\/\* -* GRAIN --- \*\//p' $X; } > $O/ref_tape.inc
clang -std=gnu11 $F -I$O tests/fx/tape_ref.c -o $O/tp1 &
clang -std=gnu11 $F -I$O -DELX_TAPE_LEN=0x4000u tests/fx/tape_ref.c -o $O/tp2 &
clang -std=gnu11 $F -I$O -I$E/firmware/src -c tests/fx/ref.c -o $O/r.o &
clang -std=gnu11 $F -c tests/fx/reverb_ref.c -o $O/t.o &
clang -std=gnu11 $F -I$O tests/fx/filter_ref.c -o $O/f &
{ mkdir $O/old; git archive 628148b core | tar -xf - -C $O/old; cp tests/fx/old_wrap.c $O/old/core/
  clang -std=gnu11 $F -c $O/old/core/old_wrap.c -o $O/ow.o; clang -std=gnu11 $F -Icore -c tests/fx/old_ref.c -o $O/or.o
  nm $O/ow.o | sed -n 's/.* [TDSC] //p' | grep -v '_rf_' > $O/hide; ld -r -unexported_symbols_list $O/hide $O/ow.o -o $O/ow2.o; } &
wait
clang $O/ow2.o $O/or.o -o $O/o
clang $O/r.o $O/t.o -o $O/t
$O/t ${3:-48}; $O/f; $O/o
$O/tp1 ${3:-32}; $O/tp2 ${3:-32}
