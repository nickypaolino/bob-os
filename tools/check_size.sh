#!/bin/sh
# Flash size gate (blueprint 6/7): the firmware image must stay under FLASH_SLOT - HEADROOM bytes,
# 581,564 - 24,576 = 556,988. Called by build.sh after a device build. Usage: tools/check_size.sh [IMAGE]
#   IMAGE defaults to $FLASH_IMAGE, else app/build/h1*.bin, else app/build/h1*.fwsc (newest).
# Skips (exit 0, says so) when the AC79 toolchain is not configured or there is no image to measure, so a
# host-only checkout is never blocked. FLASH_GATE=strict makes a missing image an error once a toolchain is set.
set -eu
cd "$(dirname "$0")/.."
SLOT=581564
HEADROOM=24576
LIMIT=$((SLOT - HEADROOM))
if [ -z "${JIELI_TOOLCHAIN:-}" ] || [ -z "${AC79_SDK:-}" ]; then
    echo "flash size: SKIPPED (AC79 toolchain not configured: set JIELI_TOOLCHAIN and AC79_SDK)"
    exit 0
fi
img="${1:-${FLASH_IMAGE:-}}"
if [ -z "$img" ]; then
    img=$(ls -t app/build/h1*.bin 2>/dev/null | head -1 || true)
    [ -n "$img" ] || img=$(ls -t app/build/h1*.fwsc 2>/dev/null | head -1 || true)
fi
if [ -z "$img" ] || [ ! -f "$img" ]; then
    echo "flash size: SKIPPED (no image under app/build; pass one or set FLASH_IMAGE)"
    [ "${FLASH_GATE:-}" = strict ] && exit 1
    exit 0
fi
size=$(wc -c < "$img" | tr -d ' ')
echo "flash size: $img = $size B (limit $LIMIT = $SLOT - $HEADROOM reserved; $((LIMIT - size)) B spare)"
# (on CI also as an annotation: readable through the public API, which the logs are not)
[ -n "${GITHUB_ACTIONS:-}" ] && echo "::notice title=flash size::$size B, $((LIMIT - size)) B spare under $LIMIT"
if [ "$size" -ge "$LIMIT" ]; then
    echo "flash size: FAIL, over the limit by $((size - LIMIT)) B" >&2
    exit 1
fi
