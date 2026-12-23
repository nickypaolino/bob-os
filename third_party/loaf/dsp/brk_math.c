/* SPDX-License-Identifier: MPL-2.0 */
/* CHOPPAH: one copy of the maths for the block-rate code of every unit (settings mapped, envelopes' rates, filters'
 * coefficients): brk_math.h's inline versions stay for the per-sample code. */
#include "brk_math.h"
#include "brk.h"

BRK_COLD float brk_exp2f_c(float x) { return brk_exp2f(x); }
BRK_COLD float brk_log2f_c(float x) { return brk_log2f(x); }
BRK_COLD float brk_tan_pi_c(float f_over_sr) { return brk_tan_pi(f_over_sr); }
/* (16 Dec 2026, for room: kick.c and perc.c had a copy each) the factor a sample that falls 40 dB (where a sound is heard
 * as gone) in ms milliseconds */
BRK_COLD float brk_decay_c(float ms) { return brk_exp2f_c(-6.644f / (ms * 0.001f * (float)BRK_SR)); }
