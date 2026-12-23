#!/bin/bash
# JUNO against its authors' own untouched code: no sample may differ.
#   tests/juno/run.sh FM106 KR106     the two repositories, checked out at the commits in THIRD_PARTY_NOTICES.md
set -eu
cd "$(dirname "$0")/../.."; A=$(cd "${1:?usage: tests/juno/run.sh FM106 KR106}" && pwd); K=$(cd "${2:?}" && pwd)
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT; F="-O2 -ffp-contract=off -w"
sed 's#^ *//pulse -= (1.f - 2.f \* effPW);.*#pulse -= (1.f - 2.f * effPW);#' $K/Source/DSP/KR106Oscillators.h > $O/KR106Osc_dc.h
grep -q '^pulse -= (1.f' $O/KR106Osc_dc.h
{ sed -n '/uint32_t seed = static_cast<uint32_t>(voiceIndex)/,/^    };/p' $K/Source/DSP/KR106Voice.h
  echo 'float mVcfFreqOffset, mVcfFrqTrim, mVcfWidthTrim, mVcaGainScale, mPwMinOffset, mPwMaxOffset;'
  sed -n '/^    mVcfFreqOffset   = rng/,/^    mPwMaxOffset     = rng/p' $K/Source/DSP/KR106Voice.h
  echo 'q[0] = mVcfFrqTrim; q[1] = mVcfWidthTrim; q[2] = mVcaGainScale; q[3] = mPwMinOffset; q[4] = mPwMaxOffset;'; } > $O/KR106Var.inc
clang -std=gnu11 $F -I$A/firmware/src -c tests/juno/ref_a.c -o $O/a.o
clang++ -std=c++17 $F -I$O -c tests/juno/ref_kr.cpp -o $O/k.o
clang -std=c99 $F -Icore -c tests/juno/juno_ref.c -o $O/t.o
clang++ $O/a.o $O/k.o $O/t.o -o $O/t && $O/t
