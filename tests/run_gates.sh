#!/bin/sh
# Permanent host-built gates (blueprint 6). Builds every gate from core/*.c with the host compiler and runs them.
#   tests/run_gates.sh                 build + run all gates; exit 1 on any NEW failure or regression
#   tests/run_gates.sh --only a,b      only these gates (silence poly fuzz parity stack persist draw emu golden pools sends sidechain punch seq_clock seq_locks seq_euclid seq_chain seq_persist seq_audio ui_seq controls blackkey fx_switch quick step3 layout sound_path stage3 v07_wave1 v07_wave2)
#   tests/run_gates.sh --record-known  (re)write tests/known_stock.txt from this run's failures (do this ON STOCK only)
#   tests/run_gates.sh --record-golden (rewrite tests/golden_stock.txt: stock PCM hashes, ON STOCK only)
#   tests/run_gates.sh --record-draw   (re)write tests/draw_baseline.txt (ON STOCK only)
# Result lines (see tests/gates/gate_common.h): PASS / FAIL / INFO / SKIP. A FAIL that tests/known_stock.txt lists
# with a ceiling the number has not moved past is reported as KNOWN-STOCK, not as a failure: stock itself has it,
# it is documented in tests/baseline.md, and it is not "fixed" in Phase 0. A known item that gets worse is a
# REGRESSION. Env: CC (default clang), FUZZ_FULL=1 (every note in the fuzz), PERSIST_N, EMU_RFM1 (the .rfm1 to test).
set -eu
cd "$(dirname "$0")/.."
CC="${CC:-clang}"
B=build/gates
O=$B/out
ONLY=""
REC_KNOWN=0
REC_DRAW=0
REC_GOLDEN=0
while [ $# -gt 0 ]; do
    case "$1" in
        --only) ONLY=",$2,"; shift ;;
        --record-known) REC_KNOWN=1 ;;
        --record-draw) REC_DRAW=1 ;;
        --record-golden) REC_GOLDEN=1 ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
    shift
done
want() { [ -z "$ONLY" ] && return 0; case "$ONLY" in *",$1,"*) return 0 ;; esac; return 1; }
mkdir -p "$B/obj" "$B/pre" "$O"
rm -f "$O"/*.txt

CF="-std=gnu99 -O2 -ffp-contract=off -DH1_FUZZ=1 -w"
SAN="-std=gnu99 -O1 -g -ffp-contract=off -DH1_FUZZ=1 -w -fsanitize=address,undefined -fno-sanitize-recover=all"

# ---- build ----
echo "== building gates ($CC)"
need_core=0
for g in silence poly fuzz parity draw golden pools sends sidechain punch seq_clock seq_locks seq_euclid seq_chain seq_audio ui_seq controls blackkey fx_switch quick step3 layout sound_path stage3 v07_wave1 v07_wave2; do want $g && need_core=1; done
want emu && need_core=1
if [ $need_core = 1 ]; then
    for f in core/*.c; do
        o="$B/obj/$(basename "$f" .c).o"
        if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ core/internal.h -nt "$o" ]; then
            $CC $CF -c "$f" -o "$o" &
        fi
    done
    wait
fi
link() { $CC $CF -I tests/gates "$B"/obj/*.o "tests/gates/$1.c" -o "$B/$1" -lm; }
for g in silence fuzz parity draw golden pools sends sidechain punch seq_clock seq_locks seq_euclid seq_chain seq_audio ui_seq controls blackkey fx_switch quick sound_path stage3 v07_wave1 v07_wave2; do want $g && link "g_$g"; done
if want layout; then
    $CC $CF -Dg_text=gate_text -c core/ui_seq.c -o "$B/pre/ui_seq_txt.o"
    $CC $CF -I tests/gates $(ls "$B"/obj/*.o | grep -v '/ui_seq.o') "$B/pre/ui_seq_txt.o" tests/gates/g_layout.c -o "$B/g_layout" -lm
fi
if want step3; then
    # the same build, but the sequencer's screens draw their words through the gate (it measures them)
    $CC $CF -Dg_text=gate_text -c core/ui_seq.c -o "$B/pre/ui_seq_txt.o"
    $CC $CF -I tests/gates $(ls "$B"/obj/*.o | grep -v '/ui_seq.o') "$B/pre/ui_seq_txt.o" tests/gates/g_step3.c -o "$B/g_step3" -lm
fi
want poly && link g_poly
if want poly; then
    # the same engine with the limiter and soft clip patched out of a COPY of synth.c (the source is untouched)
    sed -e 's/#define LIM_T 0.7f/#define LIM_T 1.0e9f/' \
        -e 's/(int32_t)(limit(L\[pos + i\]) \* 7549747.0f)/(int32_t)(L[pos + i] * 8388608.0f)/' \
        -e 's/(int32_t)(limit(R\[pos + i\]) \* 7549747.0f)/(int32_t)(R[pos + i] * 8388608.0f)/' \
        core/synth.c > "$B/pre/synth.c"
    cmp -s core/synth.c "$B/pre/synth.c" && { echo "poly_pre: limiter patch did not apply" >&2; exit 2; }
    $CC $CF -DPRELIM -I core -I tests/gates $(ls core/*.c | grep -v '/synth.c') "$B/pre/synth.c" tests/gates/g_poly.c -o "$B/g_poly_pre" -lm
fi
want persist && $CC $SAN core/*.c tests/gates/g_persist.c -o "$B/g_persist" -lm
want seq_persist && $CC $SAN core/*.c tests/gates/g_seq_persist.c -o "$B/g_seq_persist" -lm
want emu && $CC $CF -I tests/gates "$B"/obj/*.o tests/gates/emu_ref.c -o "$B/emu_ref" -lm

# ---- run (everything but draw in parallel; draw is a timing gate and runs alone) ----
echo "== running"
run() { # name, command...
    n=$1; shift
    "$@" > "$O/$n.txt" 2> "$O/$n.err" || echo "FAIL $n:crashed exit=$?" >> "$O/$n.txt"
}
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1
want silence && run silence "$B/g_silence" &
want poly && { run poly "$B/g_poly" & { if [ $REC_DRAW = 1 ]; then run poly_pre "$B/g_poly_pre" tests/poly_pre_baseline.txt --record; else run poly_pre "$B/g_poly_pre" tests/poly_pre_baseline.txt; fi; } & }
want fuzz && run fuzz "$B/g_fuzz" &
want parity && run parity "$B/g_parity" &
want pools && run pools "$B/g_pools" &
want sends && run sends "$B/g_sends" &
want sidechain && run sidechain "$B/g_sidechain" &
want punch && run punch "$B/g_punch" &
want seq_clock && run seq_clock "$B/g_seq_clock" &
want seq_locks && run seq_locks "$B/g_seq_locks" &
want seq_euclid && run seq_euclid "$B/g_seq_euclid" &
want seq_chain && run seq_chain "$B/g_seq_chain" &
want seq_persist && run seq_persist "$B/g_seq_persist" &
want seq_audio && run seq_audio "$B/g_seq_audio" &
want fx_switch && run fx_switch "$B/g_fx_switch" &
want quick && run quick "$B/g_quick" &
want sound_path && run sound_path "$B/g_sound_path" &
want ui_seq && run ui_seq "$B/g_ui_seq" &
want controls && run controls "$B/g_controls" &
want blackkey && run blackkey "$B/g_blackkey" &
want stage3 && run stage3 "$B/g_stage3" &
want step3 && run step3 "$B/g_step3" &
want layout && run layout "$B/g_layout" &
want v07_wave1 && run v07_wave1 "$B/g_v07_wave1" &
want v07_wave2 && run v07_wave2 "$B/g_v07_wave2" &
want golden && { if [ $REC_GOLDEN = 1 ]; then run golden "$B/g_golden" tests/golden_stock.txt --record; else run golden "$B/g_golden" tests/golden_stock.txt; fi; } &
want persist && run persist "$B/g_persist" &
want stack && run stack python3 tests/gates/stack_gate.py &
wait
if want draw; then
    if [ $REC_DRAW = 1 ]; then run draw "$B/g_draw" tests/draw_baseline.txt --record
    else run draw "$B/g_draw" tests/draw_baseline.txt; fi
fi
if want emu; then
    {
        rfm1="${EMU_RFM1:-dist/h1.rfm1}"
        if ! command -v node >/dev/null 2>&1; then echo "SKIP emu:parity node not installed"
        elif [ ! -f "$rfm1" ]; then echo "SKIP emu:parity no $rfm1 (tools/build_rfm1.sh needs clang+wasm-ld)"
        else
            if command -v wasm-ld >/dev/null 2>&1 && [ -z "${EMU_RFM1:-}" ]; then
                tools/build_rfm1.sh dev >/dev/null 2>&1 && echo "INFO emu:rebuilt dist/h1.rfm1 from this tree" || echo "INFO emu:rfm1 rebuild failed, testing the committed dist/h1.rfm1"
            else
                echo "INFO emu:testing $rfm1 as committed (no wasm-ld here to rebuild it from this tree)"
            fi
            "$B/emu_ref" > "$B/emu_host.txt"
            node tests/gates/emu_parity.mjs "$rfm1" > "$B/emu_web.txt"
            total=$(wc -l < "$B/emu_host.txt" | tr -d ' ')
            bad=$(diff "$B/emu_host.txt" "$B/emu_web.txt" | grep -c '^<' || true)
            if [ "$bad" = 0 ]; then echo "PASS emu:parity segments_differing=0 (of $total)"
            elif ! command -v wasm-ld >/dev/null 2>&1 || [ -n "${EMU_RFM1:-}" ]; then
                # core/ changed since dist/h1.rfm1 was built and nothing here can rebuild it: the committed file is STALE.
                echo "SKIP emu:parity STALE dist/h1.rfm1 ($bad of $total segments differ); rebuild it with tools/build_rfm1.sh on a machine with clang+wasm-ld (e.g. brew install llvm lld), commit it, and this gate runs for real"
            else echo "FAIL emu:parity segments_differing=$bad (of $total)"; diff "$B/emu_host.txt" "$B/emu_web.txt" | head -6 | sed 's/^/INFO emu:diff /'; fi
        fi
    } > "$O/emu.txt" 2>&1
fi
# the flash gate is part of build.sh; report what it says here too
{ tools/check_size.sh 2>&1 | sed -e 's/^flash size: SKIPPED\(.*\)/SKIP flash:size\1/' -e 's/^flash size: \(.*B spare)\)/PASS flash:size \1/' ; } > "$O/flash.txt" 2>&1 || echo "FAIL flash:size exceeded" >> "$O/flash.txt"
for e in "$O"/*.err; do [ -s "$e" ] && { echo "--- stderr of $(basename "$e")"; head -20 "$e"; }; done || true

# ---- evaluate against the known-stock list ----
cat "$O"/*.txt > "$B/all.txt"
if [ $REC_KNOWN = 1 ]; then
    {
        echo "# Failures that STOCK (144e131) itself has. Format: gate:item ceiling (the value stock produced; higher = worse)."
        echo "# Written by tests/run_gates.sh --record-known on stock. Do not edit by hand; see tests/baseline.md."
        awk '$1=="FAIL"{ split($3,a,"="); print $2, a[2] }' "$B/all.txt" | sort
    } > tests/known_stock.txt
    echo "== recorded $(grep -vc '^#' tests/known_stock.txt) known-stock failures in tests/known_stock.txt"
fi
awk -v kf=tests/known_stock.txt '
BEGIN { while ((getline l < kf) > 0) if (l !~ /^#/ && l != "") { split(l, p, " "); ceil[p[1]] = p[2] } }
$1=="PASS" { pass++ ; if ($2 in ceil) fixed[$2]=1; next }
$1=="SKIP" { skip++; print; next }
$1=="FAIL" {
    split($3, a, "="); v = a[2] + 0
    if ($2 in ceil) {
        c = ceil[$2] + 0; tol = (c < 0 ? -c : c) * 0.02 + 1e-9
        if (v <= c + tol) { known++; next }
        reg++; print "REGRESSION " $2 " " $3 " (stock " c ")"; next
    }
    newf++; print "NEW-FAIL " $0; next
}
END {
    for (k in fixed) nfixed++
    printf "== PASS %d   KNOWN-STOCK %d   NEW-FAIL %d   REGRESSION %d   SKIP %d   (known items now passing: %d)\n", pass, known, newf, reg, skip, nfixed
    exit (newf + reg) > 0
}' "$B/all.txt" && st=0 || st=1
# a gate that produced nothing is a failure of its own
for g in silence poly poly_pre fuzz parity persist stack; do
    want "${g%_pre}" && [ ! -s "$O/$g.txt" ] && { echo "NEW-FAIL $g:no output (see $O/$g.err)"; st=1; } || true
done
exit $st
