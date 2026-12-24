/* MASTER's place, 0..4096, from the pot's raw readings (0..4092, one a frame): it stops when the knob does. The platform's
 * own (plat_master) is an average over eight frames, which creeps on for a second at 30 frames a second.
 * Here the knob pushes the place along when it is more than a little off it, and more than that once it rests: the pot's
 * own unrest is neither heard nor seen. One wild reading alone is not believed (the middle one of the place, the last
 * reading and this one counts). (tests/volume.c) */
#pragma once
#include <stdint.h>
#define POT_MOVES 8                              /* how far off, while it turns: 0.2 % */
#define POT_RESTS 24                             /* and once it rests: 0.6 % */
#define POT_LO (POT_RESTS + 4)                   /* the ends of the travel: reached from any side */
#define POT_HI (4088 - POT_RESTS)
typedef struct { int32_t at, was; uint8_t on, moves; } Pot;
static inline uint32_t pot_step(Pot *p, int32_t raw)
{
    int32_t a, b, m, h, d;
    if (!p->on) { p->on = 1; p->moves = 0; p->at = p->was = raw; }
    a = raw < p->was ? raw : p->was;
    b = raw < p->was ? p->was : raw;
    m = p->at < a ? a : p->at > b ? b : p->at;
    p->was = raw;
    h = p->moves ? POT_MOVES : POT_RESTS;
    d = m > p->at + h ? m - h - p->at : m < p->at - h ? m + h - p->at : 0;
    p->at += d;
    if (d > 8 || d < -8) p->moves = 5;
    else if (p->moves) p->moves--;
    m = p->at < POT_LO ? POT_LO : p->at > POT_HI ? POT_HI : p->at;
    return (uint32_t)((m - POT_LO) * 4096 / (POT_HI - POT_LO));
}
