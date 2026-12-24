/* The reverbs of third_party/elixir/reverb.h against Elixir's own untouched file: no number may differ, in the middle
 * or on the sides, at any setting, while the knobs turn, through loud sound, silence and the end of the tail. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../third_party/elixir/reverb.h"
void ref_set(int type, int size, int damp);
void ref_clear(void);
int ref_run(const int32_t *in, int32_t *mid, int32_t *side);

static uint32_t rs = 1;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; return rs ^= rs << 5; }
static elx_mem_t mem;

int main(int argc, char **argv)
{
    static const char *const N[4] = {"", "SPRING", "HALL", "PLATE"};
    static const char *const WHAT[4] = {"hits", "noise", "full scale", "a low tone"};
    long total = 0, bad = 0;
    int t, k, runs = argc > 1 ? atoi(argv[1]) : 48;
    elx_mem = &mem;
    for (t = 1; t < 4; t++) {
        long n = 0, b = 0, loud = 0;
        for (k = 0; k < runs; k++) {
            int size = (int)(rnd() % 128u), damp = (int)(rnd() % 128u), kind = k & 3, blk, env = 0;
            uint32_t ph = 0;
            if (k < 8) { size = k & 4 ? 127 : 0; damp = k & 2 ? 127 : 0; }
            memset(&mem, 0, sizeof mem);
            rev_clear(); ref_clear();
            for (blk = 0; blk < 8192; blk++) {   /* 5.9 s: three of sound, the rest its tail */
                int32_t in[32], a[32], as[32], c[32], cs[32];
                int i, side, on = blk < 4096;
                if (k >= 8 && !(blk & 255)) { size = (int)(rnd() % 128u); damp = (int)(rnd() % 128u); }
                rv.size = (uint8_t)size; rv.damp = (uint8_t)damp;
                ref_set(t, size, damp);
                if (on && !(blk % 341)) env = 32767;
                for (i = 0; i < 32; i++) {
                    int32_t r = (int32_t)(rnd() >> 16) - 32768;
                    ph += 5000000u;
                    in[i] = !on ? 0 : kind == 0 ? (r * env) >> 15 : kind == 1 ? r >> 2 : kind == 2 ? (r < 0 ? -32768 : 32767) :
                            (int32_t)(ph >> 16) - 32768;
                }
                env -= env >> 4;
                memset(a, 0, sizeof a);
                hl.side = 0;
                if (t == 1) rev_spring(in, a, 32); else if (t == 2) rev_hall(in, a, 32); else rev_plate(in, a, 32);
                memcpy(as, hl.sd, sizeof as);
                side = ref_run(in, c, cs);
                if (side != hl.side) b++;
                for (i = 0; i < 32; i++) {
                    if (a[i] != c[i] || (side && as[i] != cs[i])) b++;
                    if (labs((long)a[i]) > loud) loud = labs((long)a[i]);
                    n++;
                }
            }
            if (b && k < 8) printf("  %s %s SIZE %d DAMP %d: differs\n", N[t], WHAT[kind], size, damp);
        }
        printf("%-6s %ld samples, %ld differ (loudest %ld)\n", N[t], n, b, loud);
        total += n; bad += b + (loud < 1000);
    }
    printf("%s: %ld samples\n", bad ? "FAIL" : "PASS", total);
    return bad != 0;
}
