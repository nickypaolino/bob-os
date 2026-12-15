#!/bin/sh
# h1's tests: the device app in fm1-base's host simulator (the platform simulated, the same app.c
# and core as the firmware), then each algorithm's own knobs, the resets and a
# step's eight notes (tests/knobs.c), each instrument's own volume and the volume ring (tests/volume.c),
# what 0.2.2 adds (tests/v022.c), ECHO after a long time on (tests/echo.c), two cores (tests/cores.c), what is hidden in the pictures (tests/eggs.c) and the line drawing (tests/lines.c) on the core alone. The release workflow
# runs this after the build; a failure stops it. (tests/stems.txt: the USB audio input's four stems, checked by tools/h1_stems.py)
set -eu
cd "$(dirname "$0")/.."
./build.sh --host
out=app/build/host
"$out/h1_host" tests/basic.txt "$out"
# USB host: OCT- and OCT+ held, a keyboard plugged in and played, unplugged, and back to the computer
"$out/h1_host" tests/usbhost.txt "$out"
# stems (USB audio's channels 3..10): each on its own pair, adding up to the master
"$out/h1_host" tests/stems.txt "$out"
python3 tools/h1_stems.py "$out/stems.wav" --check
# (that build has the second core, as the firmware does: the simulator runs its jobs at once, in order)
# and the build without it: the same script
FM1B_CPU2=0 ./build.sh --host
"$out/h1_host" tests/basic.txt "$out"
./build.sh --host
mkdir -p build
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    core/*.c tests/knobs.c -o build/h1knobs -lm
ASAN_OPTIONS=detect_leaks=0 build/h1knobs
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    core/*.c tests/volume.c -o build/h1volume -lm
ASAN_OPTIONS=detect_leaks=0 build/h1volume
# 0.2.2: the limiter, velocity, MIDI out (the sequencer's too), a 0.2.1 state
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    core/*.c tests/v022.c -o build/h1v022 -lm
ASAN_OPTIONS=detect_leaks=0 build/h1v022
# LAVA's ninth algorithm (HOOVER): parts counted, state version 9, and a 0.2.2 state read
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    core/*.c tests/ninth.c -o build/h1ninth -lm
ASAN_OPTIONS=detect_leaks=0 build/h1ninth
# ECHO the same after 25 minutes on as at start (issue #31: it went grainy the longer the unit was on)
"${CC:-cc}" -std=c99 -O2 -ffp-contract=off -w core/*.c tests/echo.c -o build/h1echo -lm
build/h1echo
# two cores sound the same as one, to the bit (tests/cores.c: the second core is a thread)
"${CC:-cc}" -std=c11 -O2 -ffp-contract=off -w core/*.c tests/cores.c -o build/h1cores -lm -lpthread
build/h1cores > build/cores1.txt
build/h1cores 2 > build/cores2.txt
if cmp -s build/cores1.txt build/cores2.txt; then
    echo "cores: $(wc -l < build/cores1.txt) sections, the same on one core and two"
else
    echo "FAIL cores: two cores sound different from one, in these sections:"
    diff build/cores1.txt build/cores2.txt | head -20
    exit 1
fi
# what is hidden in the pictures, and the noise each makes
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    core/*.c tests/eggs.c -o build/h1eggs -lm
ASAN_OPTIONS=detect_leaks=0 build/h1eggs
# the pattern sequencer: trigs, locks, conditions, micro timing, live recording, patterns, the bank saved
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    core/*.c tests/pattern.c -o build/h1pattern -lm
ASAN_OPTIONS=detect_leaks=0 build/h1pattern
# step 3 of the Digitakt-style workflow: same-track voice stealing, algorithm locks, trig audition, live
# recording from either button order, live erase, drum lanes on SELECT, the grid's header
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    core/*.c tests/step3.c -o build/h1step3 -lm
ASAN_OPTIONS=detect_leaks=0 build/h1step3
# the pattern bank's flash saver (app/app.c) on a pretend flash, the power cut in the middle of saves
python3 tests/banksave.py
"${CC:-cc}" -std=c99 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    -Ibuild tests/banksave.c -o build/h1banksave
ASAN_OPTIONS=detect_leaks=0 build/h1banksave
# 0.3.1: the stuck ARP note, HOLD ARP, the MIDI and SETUP pages saved, EDIT from any page, the CPU guard, silence
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    core/*.c tests/v031.c -o build/h1v031 -lm
ASAN_OPTIONS=detect_leaks=0 build/h1v031
# 0.4.0: the PLAY page; LEDS SCALE
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    core/*.c tests/v040.c -o build/h1v040 -lm
ASAN_OPTIONS=detect_leaks=0 build/h1v040
# g_line against a distance worked out in floats at every pixel: never more than one ink level off
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    core/gfx.c tests/lines.c -o build/h1lines -lm
ASAN_OPTIONS=detect_leaks=0 build/h1lines
# Settings Hub & 4-Slot Cartridge Bay + Flash Trash Undo
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -Icore -w \
    core/*.c tests/settings.c -o build/h1settings -lm
ASAN_OPTIONS=detect_leaks=0 build/h1settings
"${CC:-cc}" -std=c99 -O1 -g -ffp-contract=off -fsanitize=address,undefined -fno-sanitize-recover=all -Icore -w \
    core/*.c tests/slots.c -o build/h1slots -lm
ASAN_OPTIONS=detect_leaks=0 build/h1slots
