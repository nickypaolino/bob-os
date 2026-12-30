/* SPDX-License-Identifier: GPL-3.0-only
 * LOUDNESS, all of it (docs: reports/loudness.md):
 *   1 a sound    cal_tab.h, one gain a sound, after its last curve. Made by tools/loud.c, never typed
 *   2 a track    LEVEL, velocity, PAN
 *   3 the bus    a plain sum with room to spare; the returns; PUMP; GLUE (keeps the loudness)
 *   4 the mix    MIX_UP: how loud bobOS is. "Too quiet" is answered here and nowhere else
 *   5 the output the limiter, for peaks
 * The gains inside the engines set how hard a sound drives its own curves and the track's filter: tone, not loudness. */
#pragma once
#include "internal.h"
#include "cal_tab.h"
#ifdef H1_FUZZ
extern int8_t cal_tab[CAL_N];
extern f32 mix_up;
#define MIX_UP mix_up
#else
extern const int8_t cal_tab[CAL_N];
#define MIX_UP 1.4125f                           /* +3 dB */
#endif
#define cal_lin(q) exp2fx((f32)(q) * (0.25f / 6.0205999f))
f32 cal_of(int inst, int algo);                  /* core 0 */
