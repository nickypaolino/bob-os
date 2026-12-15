#!/bin/sh
# Build h1 with fm1-base (the submodule in base/, with felucca-bsp in base/bsp):
#   ./build.sh                    app/build/h1.fwsc, a development build (identity FM-1_48100)
#   ./build.sh --release 0.1.0    app/build/h1-0.1.0.fwsc (identity FM-1_481000100)
#   ./build.sh --host             the device app in fm1-base's host simulator (plain cc, no toolchain)
# The firmware needs JieLi's toolchain (JIELI_TOOLCHAIN) and the AC79 SDK (AC79_SDK): base/README.md.
# A device build is then checked against the flash budget (tools/check_size.sh: image < 581,564 - 24,576 B;
# skipped when the toolchain is absent). SKIP_SIZE_CHECK=1 turns the check off.
set -eu
cd "$(dirname "$0")"
[ -f base/tools/build.py ] || git submodule update --init --recursive
python3 base/tools/build.py app "$@"
host=0
for a in "$@"; do [ "$a" = "--host" ] && host=1; done
if [ "$host" = 0 ] && [ -z "${SKIP_SIZE_CHECK:-}" ]; then
    tools/check_size.sh
fi
