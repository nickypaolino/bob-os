/* SPDX-License-Identifier: GPL-3.0-only */
/* The factory patches at one loudness: K-weighted, the loudest 400 ms of a four-note chord, to -26 LUFS at LEVEL 80, no more
 * than 9 dB up. Level only, after everything the JUNO does. Steps of 0.5 dB, in JUNO_PATCH's order. */
#pragma once
#include <stdint.h>
static const int8_t JUNO_TRIM[JUNO_NPATCH] = {
    3, -19, 3, -1, -8, 5, -3, 2, 0, -11, -1, -19, -8, 6, -18, 1,
    7, 11, -7, 6, -1, -9, 4, -6, 8, 18, 18, 0, -1, 9, -9, -5,
    -11, 6, -4, -4, 3, -4, -6, 2, -12, 11, 0, 3, -3, -2, -3, 2,
    5, -5, -5, -5, 1, 1, -9, -3, -7, -14, -5, -9, -2, -5, 4, 8,
    -14, -11, 0, -6, -3, -15, 1, -13, -2, 0, 4, -2, -3, -1, -5, 11,
    3, 6, 3, 11, 2, 1, 9, 3, -4, -19, -5, -12, 0, -16, 0, -7,
    9, 2, -4, 0, 14, -5, -5, 1, -8, -10, -29, -11, -1, 5, -7, -6,
    11, 18, 7, 6, -2, -4, 18, -8, -13, 5, 0, 2, 7, -12, 8, 9,
};
