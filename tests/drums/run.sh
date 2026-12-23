#!/bin/bash
# Every ported drum against its author's own untouched code: no sample may differ.
#   tests/drums/run.sh DIR     DIR holds the originals, checked out at the commits in THIRD_PARTY_NOTICES.md:
#   DIR/fm1/{DeadActive_hortator,FLEXOR-R_loaf-breaker,De-Pattern_Ravel_FM1,sloop3-fm1,fomajam,charlesvestal_fm1-loom,
#            dmajka_elixir (with its build/gen made)}  DIR/upstream/{eurorack,stmlib,braids-x/eurorack}
#   DIR/fm1base/include: fm1-base's headers (LOOM-8's submodule)
# X0X is compared with third_party/x0x itself, which is his files as published.
set -u
cd "$(dirname "$0")/../.."; W=$PWD; T=$W/tests/drums; REF=$T/ref
SRC=$(cd "${1:?usage: tests/drums/run.sh DIR}" && pwd); FM=$SRC/fm1; U=$SRC/upstream; B=$U/braids-x/eurorack
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
F="-O2 -ffp-contract=off -w"; C="clang -std=c99 $F -Icore"
hide() { ld -r "${@:2}" -o "$1" -exported_symbol '_ref_*' 2>/dev/null; }     # only ref_*: the two sides share names
x0x()  { $C $T/x0x_ref.c -o $O/x0x -lm && $O/x0x; }
hort() { local H=$FM/DeadActive_hortator
         (cd $H/tests && clang $F -I. -I../build/gen -I../firmware/src -c $REF/hort_a.c -o $O/h.o) &&
         $C $T/hort_ref.c $O/h.o -o $O/hort -lm && $O/hort; }
loaf() { local L=$FM/FLEXOR-R_loaf-breaker/app/dsp f
         for f in kick perc brk_math adpcm; do clang -std=c99 $F -c $L/$f.c -o $O/l_$f.o || return 1; done
         clang -std=c99 $F -I$L -c $REF/loaf_a.c -o $O/l_a.o && hide $O/loaf.o $O/l_*.o &&
         $C -DK $T/loaf_ref.c $O/loaf.o -o $O/lk -lm && $C -c core/dr_loafk.c -o $O/k.o &&
         $C -DPERC $T/loaf_ref.c $O/k.o $O/loaf.o -o $O/lp -lm && $O/lk && $O/lp; }
rav()  { local V=$FM/De-Pattern_Ravel_FM1 I
         I=$(cd $V && find . -name 'rv_font.h' -not -path './.git/*' -exec dirname {} \; | sort -u | sed "s#^#-I$V/#")
         clang -std=c99 $F -I$V -I$V/firmware/app -I$V/host $I -c $REF/rav_a.c -o $O/r.o && hide $O/rav.o $O/r.o &&
         $C $T/rav_ref.c $O/rav.o -o $O/rav -lm && $O/rav; }
slp()  { local Q=$FM/sloop3-fm1 f; mkdir $O/s
         for f in $Q/engine/*.c $REF/slp_a.c; do clang -std=gnu11 $F -DGB_BLOCK=32 -I$Q -c $f -o $O/s/$(basename $f .c).o || return 1; done
         hide $O/slp.o $O/s/*.o && $C $T/slp_foma_ref.c $O/slp.o -o $O/slp && $O/slp; }
foma() { local M=$FM/fomajam
         clang -std=gnu99 $F -I$REF/stub -I$M/src -I$M/platform -c $REF/foma_a.c -o $O/f.o && hide $O/foma.o $O/f.o &&
         $C -DFOMA $T/slp_foma_ref.c $O/foma.o -o $O/foma && $O/foma; }
loom() { local L=$FM/charlesvestal_fm1-loom/app/dsp
         clang -std=gnu99 $F -I$L -I$SRC/fm1base/include -c $REF/loom_a.c -o $O/lm_a.o &&
         clang -std=gnu99 $F -I$L -I$SRC/fm1base/include -c $L/digisophie.c -o $O/lm_d.o &&
         clang $F -c $REF/loom_stub.c -o $O/lm_s.o && hide $O/loom.o $O/lm_a.o $O/lm_d.o $O/lm_s.o &&
         $C $T/loom_ref.c $O/loom.o -o $O/loom -lm && $O/loom; }
elx()  { (cd $FM/dmajka_elixir && clang -std=gnu99 $F -I tests -I firmware/src -I firmware/hal -I build/gen -c $REF/elx_a.c -o $O/e.o) &&
         hide $O/elx.o $O/e.o && $C $T/elx_ref.c $O/elx.o -o $O/elx -lm && $O/elx; }
mut()  { local X="clang++ $F -std=gnu++11 -DTEST" P="-I$U -I$U/eurorack" Z="-I$U -I$B" f m=$O/m; mkdir $m
         for f in mut_a mut_b; do $X $P -c $REF/$f.cc -o $m/$f.o || return 1; done
         for f in engine/modal_engine engine/bass_drum_engine engine/snare_drum_engine engine/hi_hat_engine \
                  physical_modelling/modal_voice physical_modelling/resonator; do
             $X $P -c $U/eurorack/plaits/dsp/$f.cc -o $m/$(basename $f).o || return 1; done
         $X $P -c $U/eurorack/plaits/resources.cc -o $m/pres.o && $X $P -c $U/eurorack/peaks/resources.cc -o $m/kres.o &&
         $X $P -c $U/eurorack/peaks/drums/fm_drum.cc -o $m/fm.o && $X $Z -c $REF/mut_c.cc -o $m/mut_c.o &&
         $X $Z -c $B/braids/resources.cc -o $m/bres.o && $X $Z -c $B/braids/digital_oscillator.cc -o $m/bosc.o &&
         $X -I$U -c $U/stmlib/utils/random.cc -o $m/rnd.o && $X -I$U -c $U/stmlib/dsp/units.cc -o $m/units.o &&
         $C -c $T/mut_ref.c -o $m/t.o && clang++ $m/*.o -o $O/mut && $O/mut; }
ALL="x0x hort loaf rav slp foma loom elx mut"; bad=0
for s in ${ONLY:-$ALL}; do ( $s > $O/$s.log 2>&1; echo $? > $O/$s.rc ) & done; wait
for s in ${ONLY:-$ALL}; do
    n=$(grep -c 'PASS' $O/$s.log); if [ "$(cat $O/$s.rc)" = 0 ] && [ $n -gt 0 ] && ! grep -q FAIL $O/$s.log; then
        printf '%-5s PASS  %s\n' $s "$(grep PASS $O/$s.log | tail -1)"; else printf '%-5s FAIL\n' $s; tail -8 $O/$s.log; bad=1; fi; done
exit $bad
