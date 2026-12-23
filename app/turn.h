/* How long the sound's turn may take. On the average 90% of its time (490 of 544 ticks a frame), so the screen and the
 * buttons always get the rest. What the turns before left of their 90% may go to a long one (a chord's start), up to 0.7
 * of a block: the sound is made a block ahead (fm1.toml audio_ahead), so one that ends later than its own block still
 * plays whole. Asked before every 32 frames, which take about as long as the 32 before them did; the first are always
 * made. (tests/v08_guard.c runs it with a clock of its own.) */
#pragma once
#include <stdint.h>
#define TURN_SHARE 490u
#define TURN_SAVED 380u
typedef struct { uint32_t t0, prev, max, saved; uint8_t first, over; } Turn;
static inline void turn_begin(Turn *u, uint32_t t, uint32_t n)
{
    u->t0 = u->prev = t;
    u->max = n * TURN_SHARE + u->saved;
    u->first = 1;
    u->over = 0;
}
static inline int turn_late(Turn *u, uint32_t t)
{
    uint32_t last = t - u->prev;
    if (u->first) { u->first = 0; return 0; }
    u->prev = t;
    if (t - u->t0 + last > u->max) u->over = 1;
    return u->over;
}
static inline void turn_end(Turn *u, uint32_t t, uint32_t n)
{
    uint32_t used = t - u->t0;
    u->saved = used >= u->max ? 0u : u->max - used;
    if (u->saved > n * TURN_SAVED) u->saved = n * TURN_SAVED;
}
