/* Elixir's reverb, its own untouched file (firmware/src/reverb.c), and what that file takes from elsewhere: out of
 * dsp.c, rings_tables.h and tools/gen_tables.py as run.sh cut them (ref_dsp.inc, ref_sine.inc, ref_clip.inc).
 * One thing is ours: a block is 32 samples, as here. */
#include <stdint.h>
#include <string.h>
#define BLOCK 32u
#define FS 44100
#define POOL
#define RAMBUF
#define FM1_OPAQUE(x) ((void)0)
#include "ref_sine.inc"
#include "ref_clip.inc"
#include "ref_dsp.inc"
static int space_on;
static struct { int32_t rev_fx; } fx;
static int16_t fx_l[BLOCK], fx_r[BLOCK];
static int32_t mix_l[BLOCK], mix_r[BLOCK], rev_ib[2][BLOCK], *rev_in = rev_ib[0];
static uint32_t rev_fed_r;
static inline int32_t sat16(int32_t v) { return clamp32(v, -32768, 32767); }
/* (its one assertion on BLOCK is about reverb_process, the bus around the models: not compared here) */
#define _Static_assert(a, b) extern int ref_no_assert
#include "reverb.c"
#undef _Static_assert

void ref_set(int type, int size, int damp) { rv.type = rv.rtype = (uint8_t)type; rv.size = (uint8_t)size; rv.damp = (uint8_t)damp; }
void ref_clear(void) { rev_clear(); }
int ref_run(const int32_t *in, int32_t *mid, int32_t *side)      /* 1: it has a side */
{
    memset(mid, 0, BLOCK * sizeof *mid);
    hl.side = 0;
    rev_model(in, mid, BLOCK);
    memcpy(side, rev_side, BLOCK * sizeof *side);
    return hl.side;
}
