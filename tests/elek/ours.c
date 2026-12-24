#include <string.h>
#define EK_PRE_N 4937u                   /* (theirs: so that every PRE can be compared) */
#include "../../third_party/minitone/elek.h"
static ek_mem_t mem;
void our_reset(void) { ek_mem = &mem; memset(&mem, 0, sizeof mem); ek_clear(); ek.dec = 0; }
void our_set(const int *p) { int i; for (i = 0; i < RV_N; i++) rvx_p[i] = (int16_t)p[i]; }
void our_run(const int32_t *in, int32_t *m, int32_t *s) { memset(m, 0, 4 * EK_BLOCK); rev_elek(in, m, EK_BLOCK); memcpy(s, ek_side, 4 * EK_BLOCK); }
