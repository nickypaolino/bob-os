#!/bin/sh
# Flash size gate (blueprint 6/7): the firmware image must stay under FLASH_SLOT - HEADROOM bytes,
# 581,564 - 24,576 = 556,988. Called by build.sh after a device build. Usage: tools/check_size.sh [IMAGE]
#   IMAGE defaults to $FLASH_IMAGE, else app/build/h1*.bin, else app/build/h1*.fwsc (newest).
# Skips (exit 0, says so) when the AC79 toolchain is not configured or there is no image to measure, so a
# host-only checkout is never blocked. FLASH_GATE=strict makes a missing image an error once a toolchain is set.
set -eu
cd "$(dirname "$0")/.."
APP_END=$(awk -F= '/^[[:space:]]*app_end[[:space:]]*=/ {gsub(/[^0-9a-fA-FxX]/, "", $2); print $2; exit}' app/fm1.toml)
SLOT=$(( ${APP_END:-0x93000} - 0x5044 ))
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

# Wave 0/1 Hardening #8: ELF checks (64-bit int divide/modulo prohibition + .c1_text/.pool SRAM telemetry)
elf="app/build/h1.elf"
objdump="$JIELI_TOOLCHAIN/common/bin/objdump"
if [ -f "$elf" ] && [ -x "$objdump" ]; then
    div64=$("$objdump" -t "$elf" | awk '$NF ~ /^__(u?div|u?mod)di3/ {print $NF}' | sort -u | tr '\n' ' ')
    if [ -n "$div64" ]; then
        echo "div64 gate: FAIL, 64-bit integer divide/modulo linked: $div64" >&2
        exit 1
    fi
    echo "div64 gate: PASS (zero __udivdi3/__umoddi3/__divdi3/__moddi3)"
    secs=$("$objdump" -h "$elf" | awk '$2 == ".text" || $2 == ".ram_text" || $2 == ".c1_text" || $2 == ".data" || $2 == ".bss" || $2 == ".pool" {print $2, $3}' | while read -r nm hx; do printf "%s=%dB " "$nm" "0x$hx"; done)
    sram_line=$("$objdump" -t "$elf" | awk '$NF == "_sram_start" || $NF == "_sram_end" || $NF == "_pool_end" || $NF == "_c1_start" || $NF == "_c1_end" {print $NF, $1}' | {
        ss=0; se=0; pe=0; c1s=0; c1e=0
        while read -r nm hx; do
            val=$(printf "%d" "0x$hx")
            if [ "$nm" = "_sram_start" ]; then ss=$val
            elif [ "$nm" = "_sram_end" ]; then se=$val
            elif [ "$nm" = "_pool_end" ]; then pe=$val
            elif [ "$nm" = "_c1_start" ]; then c1s=$val
            elif [ "$nm" = "_c1_end" ]; then c1e=$val
            fi
        done
        out=""
        if [ "$c1s" -gt 0 ] && [ "$c1e" -ge "$c1s" ]; then
            out="${out}c1_text=$((c1e - c1s))B "
        fi
        if [ "$ss" -gt 0 ] && [ "$se" -gt "$ss" ] && [ "$pe" -ge "$ss" ]; then
            used=$((pe - ss))
            free=$((se - pe))
            out="${out}sram_used=${used}B sram_free=${free}B above_8k=$((free - 8192))B"
        elif [ "$se" -gt 0 ] && [ "$pe" -gt 0 ] && [ "$se" -ge "$pe" ]; then
            free=$((se - pe))
            out="${out}sram_free=${free}B above_8k=$((free - 8192))B"
        fi
        printf "%s" "$out"
    })
    echo "elf sections: div64=PASS ${secs}${sram_line}"
    [ -n "${GITHUB_ACTIONS:-}" ] && echo "::notice title=elf sections::div64=PASS ${secs}${sram_line}"
fi
