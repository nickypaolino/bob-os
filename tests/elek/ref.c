/* theirs, untouched (elek.inc: run.sh), with ROOM's buffers and HALL's side as fx.c has them */
#include <stdint.h>
#include <string.h>
#define CTL 32
static int16_t rev_comb[1116 + 1188 + 1277 + 1356];
static union { int16_t ap[556 + 441]; int32_t sp[(556 + 441) / 2]; } rev_u;
#define rev_ap (rev_u.ap)
static struct { uint8_t side; } hl;
static int32_t rev_side[CTL];
#include "elek.inc"
void ref_reset(void) { memset(&ek, 0, sizeof ek); memset(ek_line, 0, sizeof ek_line); memset(rev_comb, 0, sizeof rev_comb); memset(&rev_u, 0, sizeof rev_u); }
void ref_set(const int *p) { int i; for (i = 0; i < RV_N; i++) rvx_p[i] = (int16_t)p[i]; }
void ref_run(const int32_t *in, int32_t *m, int32_t *s) { memset(m, 0, 4 * CTL); rev_elek(in, m, CTL); memcpy(s, rev_side, 4 * CTL); }
