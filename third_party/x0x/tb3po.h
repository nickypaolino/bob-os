/* SPDX-License-Identifier: GPL-3.0-only */
/* TB-3PO: generative 303 lines. A port of schwung-tb3po's generator (itself a port
 * of the Phazerville Hemisphere Suite TB_3PO applet, (c) djphazer and contributors,
 * GPL-3.0), from Charles Vestal's fm1-x0x (ce13c53c5c, GPL-3.0-only).
 * The random draws happen in the same order as schwung-tb3po's generate_pattern /
 * mutate_pattern, so a seed and settings give the same line on both. */
#pragma once
#include <stdint.h>

#ifndef TB3PO_ATTR
#define TB3PO_ATTR
#endif

#define TB3PO_NSTEPS  64
#define TB3PO_NSCALES 6

#define TB3PO_REST    0u
#define TB3PO_NOTE    1u
#define TB3PO_ACCENT  0x04u
#define TB3PO_SLIDE   0x08u /* slide INTO the next step (303 semantics) */

typedef struct {
    uint8_t note;
    uint8_t flags;
} tb3po_step_t;

typedef struct {
    uint8_t density, accent, slide; /* probabilities 0..100 % */
    uint8_t oct_range;              /* 1..3 */
    uint8_t root;                   /* 0 = C .. 11 = B */
    uint8_t scale;                  /* 0..TB3PO_NSCALES-1 */
    uint8_t base_oct;               /* octave of root: note = 12 * (base_oct + 1) + root */
    uint8_t mutate_bars;            /* auto-mutate every N bars, 0 = off */
    uint32_t seed;
} tb3po_cfg_t;

typedef struct {
    tb3po_step_t step[TB3PO_NSTEPS];
    uint8_t len;
    tb3po_cfg_t gen;
} tb3po_part_t;

static inline uint8_t tb3po_gate(const tb3po_step_t *s) { return (uint8_t)(s->flags & 3u); }

extern const char *const TB3PO_SCALE_NAMES[TB3PO_NSCALES];

TB3PO_ATTR void tb3po_defaults(tb3po_cfg_t *g, uint32_t seed);
TB3PO_ATTR void tb3po_generate(tb3po_part_t *b);
TB3PO_ATTR void tb3po_mutate(tb3po_part_t *b, uint32_t *rng);
TB3PO_ATTR uint32_t tb3po_new_seed(uint32_t entropy);
