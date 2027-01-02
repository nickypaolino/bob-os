#!/bin/sh
# BOB-OS V08 Deterministic Gate Runner (Milestone 1+)
# Leaves legacy tests/known_stock.txt, golden_stock.txt, draw_baseline.txt, poly_pre_baseline.txt untouched.
set -eu
cd "$(dirname "$0")/.."

CC="${CC:-cc}"
B=build/v08_gates
PNG_DIR=build/v08_png
mkdir -p "$B" "$PNG_DIR"

CF="-std=c99 -O2 -ffp-contract=off -Wall -Wextra -Wdouble-promotion -Wshadow -Wno-unused-parameter -Wcast-align -Werror=cast-align"
SAN="-std=c99 -O1 -g -fno-omit-frame-pointer -ffp-contract=off -fsanitize=address,undefined,float-cast-overflow,float-divide-by-zero -fno-sanitize-recover=all -fno-sanitize=shift-base -DH1_FUZZ=1 -w"   # (vendored DSP shifts negative numbers left, as every compiler here does it)

echo "== [1/6] Silicon & Silkscreen Static Audits =="
if grep -rnE '#include\s*<math\.h>|\b(tanf|expf|powf|sinf|cosf|floorf|fabsf|sqrtf|logf|log2f)\s*\(' core/; then
    echo "FAIL: bare <math.h> or libm call detected in core/" >&2
    exit 1
fi
if grep -rnE '0x[fF][fF][cC][0-9a-fA-F]{5}\b' core/; then
    echo "FAIL: chip-ROM alias constant (0xFFC00000..0xFFCFFFFF) detected in core/" >&2
    exit 1
fi
if grep -rnE '"[^"]*[\[\]\*][^"]*"' core/ui.c core/ui_seq.c core/ui_oled.c core/mach_synth.c core/mach_stab.c core/mach_fm.c; then
    echo "FAIL: unsupported stroke-font glyph ([ ] *) detected in UI strings" >&2
    exit 1
fi
echo "PASS: zero bare <math.h>/libm calls, zero ROM-alias constants, zero unsupported UI glyphs"

echo "== [2/6] Strict Host Build (-Wall -Wextra -Wdouble-promotion -Wshadow -Werror=cast-align) =="
tools/build_host.sh

echo "== [3/6] V08 Unit Gates (ASan + UBSan): v08_dtsmp, v08_migrate, v08_ux, v08_flash1, v08_drums, v08_sheet, v08_juno, v08_guard, v08_fit, v08_bass, v08_synth, v08_tb3po, v08_space, v08_sound, v08_hands, v08_nick, v08_press =="
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1
# the core once, a job a file; then each test
rm -rf "$B/obj"; mkdir -p "$B/obj"
jobs="$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"
ls core/*.c | CC="$CC" SAN="$SAN" B="$B" xargs -P "$jobs" -n 1 sh -c '$CC $SAN -c "$0" -o "$B/obj/$(basename "$0" .c).o"'
for t in v08_migrate v08_ux v08_ux_b1 v08_ux_b2 v08_flash1 v08_drums v08_sheet v08_juno v08_guard v08_fit v08_bass v08_synth v08_stab_chorus v08_fm4 v08_echo v08_tb3po v08_space v08_sound v08_hands v08_nick v08_midi8 v08_oct v08_echo_tail v08_stab2 v08_c1 v08_c2 v08_c4 v08_c5 v08_c6 v08_c7 v08_c8 v08_press; do
    $CC $SAN "$B"/obj/*.o tests/$t.c -o "$B/$t" -lm &
done
# (the ADPCM player waits for Nick's samples: tested with the old hits, tests/smp_rom)
$CC $SAN -DSMP_TEST_ROM core/*.c tests/smp_rom/adpcm_rom.c tests/v08_dtsmp.c -o "$B/v08_dtsmp" -lm &
wait
"$B/v08_dtsmp"
"$B/v08_migrate"
"$B/v08_ux" "$PNG_DIR"
"$B/v08_ux_b1"
"$B/v08_ux_b2" "$PNG_DIR"
"$B/v08_flash1"
"$B/v08_drums"
"$B/v08_sheet"
"$B/v08_juno" "$PNG_DIR"
"$B/v08_guard"
"$B/v08_fit"
"$B/v08_space" "$PNG_DIR"
"$B/v08_sound"
"$B/v08_hands"
"$B/v08_nick"
"$B/v08_bass"
"$B/v08_synth"
"$B/v08_stab_chorus"
"$B/v08_fm4" "$PNG_DIR"
"$B/v08_echo" "$PNG_DIR"
"$B/v08_tb3po"
"$B/v08_midi8"
"$B/v08_stab2"
"$B/v08_echo_tail"
"$B/v08_oct"
"$B/v08_c1"
"$B/v08_c2"
"$B/v08_c4" "$PNG_DIR"
"$B/v08_c5"
"$B/v08_c6"
"$B/v08_c7"
"$B/v08_c8"
# every sound at its role (core/cal_tab.h), with and without joined multiply-adds: the table must not depend on them
for fl in off on; do
    mkdir -p "$B/loud_$fl"; ls core/*.c | CC="$CC" D="$B/loud_$fl" FL="$fl" xargs -P "$jobs" -n 1 sh -c '$CC -std=gnu99 -O2 -ffp-contract=$([ $FL = on ] && echo fast || echo off) -DH1_FUZZ=1 -w -c "$0" -o "$D/$(basename "$0" .c).o"'
    $CC -std=gnu99 -O2 -DH1_FUZZ=1 -w -Icore "$B/loud_$fl"/*.o tools/loud.c -o "$B/loud_$fl/loud" -lm
    "$B/loud_$fl/loud" check > "$B/loud_$fl.log" || { grep -E "^(OFF|NO|LOUD)" "$B/loud_$fl.log"; exit 1; }
    tail -n 1 "$B/loud_$fl.log"
done
"$B/v08_press" tests/v08_press.txt
"$B/v08_press" tests/v08_press_lowend.txt
"$B/v08_press" tests/v08_press_solo.txt
"$B/v08_press" tests/v08_press_bass.txt
"$B/v08_press" tests/v08_press_minimoog.txt
"$B/v08_press" tests/v08_press_wash.txt
"$B/v08_press" tests/v08_press_303.txt
"$B/v08_press" tests/v08_press_wave1.txt
"$B/v08_press" tests/v08_press_wave2.txt
"$B/v08_press" tests/v08_press_wave2b.txt
"$B/v08_press" tests/v08_press_sprint5.txt
"$B/v08_press" tests/v08_press_sprint6.txt
"$B/v08_press" tests/v08_press_sprint7.txt
"$B/v08_press" tests/v08_press_sprint8.txt
"$B/v08_press" tests/v08_press_sprint9.txt
"$B/v08_press" tests/v08_press_sprint10.txt
"$B/v08_press" tests/v08_press_sprint11.txt
"$B/v08_press" tests/v08_press_sprint12.txt
"$B/v08_press" tests/v08_press_sprint13.txt
"$B/v08_press" tests/v08_press_sprint14.txt
"$B/v08_press" tests/v08_press_c1.txt

echo "== [4/6] Convert 240x240 Monochrome OLED PPMs -> PNGs =="
python3 - "$PNG_DIR" <<'PY'
import glob, os, struct, sys, zlib
def ppm_to_png(ppm_path, png_path):
    with open(ppm_path, "rb") as f:
        hdr = f.readline().strip()
        assert hdr == b"P6"
        dims = f.readline().strip().split()
        w, h = int(dims[0]), int(dims[1])
        assert f.readline().strip() == b"255"
        raw = f.read(w * h * 3)
    rows = b"".join(b"\x00" + raw[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(rows, 6))
           + chunk(b"IEND", b""))
    with open(png_path, "wb") as f:
        f.write(png)
d = sys.argv[1]
for p in sorted(glob.glob(os.path.join(d, "*.ppm"))):
    out = p[:-4] + ".png"
    ppm_to_png(p, out)
    print("  PNG:", out)
PY

echo "== [5/6] 1-Core vs 2-Core Bit-Exactness (tests/cores.c) =="
$CC -std=c11 -O2 -ffp-contract=off -w core/*.c tests/cores.c -o "$B/h1cores" -lm -lpthread
"$B/h1cores"   > "$B/cores1.txt"
"$B/h1cores" 2 > "$B/cores2.txt"
if cmp -s "$B/cores1.txt" "$B/cores2.txt"; then
    echo "PASS cores: $(wc -l < "$B/cores1.txt" | tr -d ' ') sections, bit-identical on 1 core and 2 cores"
else
    echo "FAIL cores: 1-core vs 2-core mismatch!" >&2
    diff "$B/cores1.txt" "$B/cores2.txt" | head -n 20 >&2
    exit 1
fi

echo "== [6/6] ASan + UBSan Crash Hunt (tests/run_fuzz.sh ${V08_FUZZ_SEEDS:-4}) =="
sh tests/run_fuzz.sh "${V08_FUZZ_SEEDS:-4}"

echo "== ALL V08 GATES PASSED =="
