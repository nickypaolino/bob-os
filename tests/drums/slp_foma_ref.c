/* SLOOP 3's 606 kit (and, with -DFOMA, FOMAJAM's Simmons and CR-78) through bobOS's adapters against the untouched whole of
 * their engines: every sample must be the same number. SLOOP is built with its own GB_BLOCK setting at bobOS's 32. */
#ifdef FOMA
#include "../../core/dr_foma.c"
extern void ref_init(int m), ref_set(int tune, int decay, int tone, int extra), ref_hit(int v, int vel), ref_render(int32_t *o, int n);
#else
#include "../../core/dr_slp.c"
extern void ref_init(void), ref_hit(int lane, int tune, int dec, int drv, float vel, uint32_t seed), ref_render(float *o, int n);
#endif
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static uint32_t SV[256];
int main(void)
{
    static DrumAlgo a;
    int u, y, b, i, k, bad = 0;
#ifdef FOMA
    static const char *nm[] = {"SDS snare", "SDS toms", "CR-78 bongos"};
    static const int nsz[] = {1, 3, 2};
    const DrumSrc *src = &dr_foma;
#else
    static const char *nm[] = {"kick", "snare", "clap", "hat", "open hat", "rim", "low tom", "high tom", "crash", "ride"};
    static const uint8_t lane[] = {0, 2, 3, 4, 5, 7, 9, 10, 11, 12};
    const DrumSrc *src = &dr_slp;
#endif
    int nu = (int)(sizeof nm / sizeof nm[0]);
    srand(5);
    for (u = 0; u < nu; u++) {
        long diff = 0, sound = 0, n = 0;
        for (y = 0; y < 25; y++) {
            DrumHit h = {0};
            int on = 0, q[4];
            memset(SV, 0, sizeof SV);
            h.a = &a; h.fresh = 1;
#ifdef FOMA
            a.sub = (uint8_t)u; ref_init(FM[u][0]);
            for (k = 0; k < 4; k++) { q[k] = y ? rand() % 128 : 64; h.p[k] = (float)q[k]; a.k[k].id = (uint8_t)k; }
            { int sz = y % nsz[u]; if (sz) { q[2] = 64; a.k[2].id = 4; h.p[2] = (float)sz; } ref_set(q[0], q[1], q[2], q[3]);
#else
            a.sub = lane[u] == 10 ? 9 : lane[u]; ref_init();
            q[0] = y ? rand() % 25 - 12 : 0; q[1] = y ? rand() % 8 - 4 : 0; q[2] = y ? rand() % 128 : 0; q[3] = lane[u] == 10;
            for (k = 0; k < 4; k++) { h.p[k] = (float)q[k]; a.k[k].id = (uint8_t)(k + 1); }
            {
#endif
            for (b = 0; b < 3000; b++) {
                float x[32], z[32] = {0};
                if (b == 0 || b == 60 || b == 1500) {
                    int vel = b == 60 ? 50 : 127;
                    h.vel = (float)vel / 127.0f; h.seed = 99u + (unsigned)b;
#ifdef FOMA
                    ref_hit(FM[u][1] + sz, vel);
#else
                    ref_hit(lane[u], q[0], q[1], q[2], h.vel, h.seed);
#endif
                    src->hit(SV, &h); h.fresh = 0; on = 1;
                }
#ifdef FOMA
                { int32_t w[32]; ref_render(w, 32); for (i = 0; i < 32; i++) x[i] = (float)w[i] * (1.0f / 32768.0f); }
#else
                ref_render(x, 32);
#endif
                if (on) on = src->render(SV, &h, z, 32);
                for (i = 0; i < 32; i++) { diff += x[i] != z[i]; sound += x[i] > 0.01f || x[i] < -0.01f; n++; }
            }
            }
        }
        printf("%-12s %ld samples, %ld different%s\n", nm[u], n, diff, sound < 100 ? " SILENT" : "");
        bad += diff != 0 || sound < 100;
    }
    printf("%s %d drums\n", bad ? "FAIL" : "PASS", nu);
    return bad != 0;
}
