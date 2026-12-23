/* Hortator's drums through bobOS's adapter against Hortator's own firmware code (its untouched source and host harness):
 * every sample must be the same number. Factory settings, then 24 random settings, three hits each, notes and velocities.
 * tests/drums/run.sh builds it when the upstream checkout is there. */
#include "../../core/dr_hort.c"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
extern int ref_find(const char *n); extern void ref_init(int m); extern void ref_set(int i, int v); extern int ref_get(int i);
extern void ref_min(int i, int *lo, int *hi); extern void ref_hit(int vel, int nt); extern void ref_render(int32_t *b, int n);
extern void dr_hort_block(void); extern void dr_hort_init(void);
static uint32_t SV[256];
int main(void)
{
    static DrumAlgo a;
    unsigned u; int bad = 0;
    srand(1);
    for (u = 0; u < sizeof HM / sizeof HM[0]; u++) {
        int m = ref_find(HM[u].name), y, i, b, k, defs = 0;
        long diff = 0, sound = 0, n = 0;
        if (m < 0) { printf("%s: not in Hortator\n", HM[u].name); bad++; continue; }
        for (y = 0; y < 25; y++) {
            DrumHit h = {0};
            int on = 0, s0 = (y * 2) % 8;
            ref_init(m); dr_hort_init(); memset(SV, 0, sizeof SV);
            for (i = 0; i < 8; i++) { if (u >= HM_NFIRST) ref_set(i, HM[u].p[i]); defs += ref_get(i) != HM[u].p[i]; }
            a.sub = (uint8_t)u; h.a = &a; h.fresh = 1;
            for (k = 0; k < 4; k++) {
                int lo, hi, id = (s0 + k) % 8;
                ref_min(id, &lo, &hi);
                a.k[k].id = (uint8_t)id;
                h.p[k] = (float)(y ? lo + rand() % (hi - lo + 1) : HM[u].p[id]);
                ref_set(id, (int)h.p[k]);
            }
            for (b = 0; b < 2500; b++) {
                int32_t x[32] = {0}; float z[32] = {0};
                if (b == 0 || b == 60 || b == 1200) {
                    int vel = b == 60 ? 60 : 127, nt = y & 1 ? (b == 60 ? 7 : -5) : 0;
                    ref_hit(vel, nt);
                    h.vel = (float)vel / 127.0f; h.semi = (float)nt;
                    dr_hort.hit(SV, &h); h.fresh = 0; on = 1;
                }
                ref_render(x, 32);
                dr_hort_block();
                if (on) on = dr_hort.render(SV, &h, z, 32);
                for (i = 0; i < 32; i++) { float r = (float)x[i] * (1.0f / 32768.0f); diff += r != z[i]; sound += r > 0.01f || r < -0.01f; n++; }
            }
        }
        printf("%s %ld samples, %ld different, %d factory settings different%s\n", HM[u].name, n, diff, defs, sound < 100 ? " SILENT" : "");
        bad += diff != 0 || defs != 0 || sound < 100;
    }
    printf("%s hortator: %u drums\n", bad ? "FAIL" : "PASS", u);
    return bad != 0;
}
