/* SPDX-License-Identifier: GPL-3.0-only */
#include "cal.h"
_Static_assert(CAL_MACHINES == MACH_COUNT, "a new machine: run tools/loud gen");
_Static_assert(CAL_NR_BASS == BASS_COUNT && CAL_NR_SYNTH == SYNTH_COUNT && CAL_NR_STAB == STAB_COUNT && CAL_NR_FM == FM_COUNT &&
               CAL_NR_JUNO == 128 && CAL_NR_SAMPLER == SCW_COUNT, "a new sound: run tools/loud gen");
/* (samples put before the 32 waves, as tests/v08_dtsmp.c does, have no line in the table: they play as they are) */
#ifdef H1_FUZZ
int8_t cal_tab[CAL_N] = CAL_TAB;
f32 mix_up = 1.4125f;
#else
const int8_t cal_tab[CAL_N] = CAL_TAB;
#endif
static const uint16_t CAL_AT[MACH_COUNT + 1] = CAL_OFF;
f32 cal_of(int inst, int algo)
{
    int k;
    if (inst == MACH_DT_SMP) algo -= (int)ADPCM_COUNT;
    if (algo < 0) return insts[inst]->gain;
    k = CAL_AT[inst] + algo;
    return insts[inst]->gain * (k < CAL_AT[inst + 1] ? cal_lin(cal_tab[k]) : 1.0f);
}
