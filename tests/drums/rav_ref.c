/* Ravel's P-I machines and STRIKE through bobOS's adapter against Ravel's own engine (untouched source, its host build):
 * every sample must be the same number. Factory settings, then 24 random ones, hits on a ringing drum, notes, velocities. */
#include "../../core/dr_rav.c"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
extern void ref_p(int m), ref_s(int exc), ref_set(int i, float v), ref_semi(float s), ref_hit(float vel, uint32_t seed, int fresh), ref_render(float *o, int n);
extern int ref_get(int i);
static uint32_t SV[256];
int main(void)
{
    static const char *nm[] = {"PI-SD", "PI-HH", "PI-RC", "PI-CC", "PI-MT", "PI-MA", "STRIKE"};
    static DrumAlgo a;
    int u, y, b, i, k, bad = 0;
    srand(3);
    for (u = 0; u < 7; u++) {
        const DrumSrc *src = u < 6 ? &dr_rav : &dr_strike;
        long diff = 0, sound = 0, n = 0, defs = 0;
        for (y = 0; y < 25; y++) {
            DrumHit h = {0};
            int on = 0, s0 = (y * 4) % (u < 6 ? 8 : 12);
            memset(SV, 0, sizeof SV);
            if (u < 6) ref_p(RM[u].m); else ref_s(EXC_METAL);
            for (i = 0; i < (u < 6 ? 8 : 16); i++) defs += ref_get(u < 6 ? i + 1 : i) != (u < 6 ? RM[u].p[i] : KP[i]);
            a.sub = (uint8_t)(u % 6); h.a = &a; h.fresh = 1; h.at_def = y ? 0 : 15;
            for (k = 0; k < 4; k++) {
                int id = u < 6 ? (s0 + k) & 7 : 2 + s0 + k;
                a.k[k].id = (uint8_t)id;
                h.p[k] = (float)(u == 6 && id == 7 ? 2 + rand() % 7 : rand() % 128);
                if (y) ref_set(u < 6 ? id + 1 : id, h.p[k]);
            }
            for (b = 0; b < 4000; b++) {
                float x[32], z[32] = {0};
                if (b == 0 || b == 60 || b == 1500) {
                    h.vel = b == 60 ? 0.4f : 1.0f; h.semi = b == 60 ? 5.0f : 0.0f; h.seed = 1234567u * (unsigned)(b + 1);
                    ref_semi(h.semi); ref_hit(h.vel, h.seed | 1u, h.fresh);
                    src->hit(SV, &h); h.fresh = 0; on = 1;
                }
                ref_render(x, 32);
                if (on) on = src->render(SV, &h, z, 32);
                for (i = 0; i < 32; i++) { diff += x[i] != z[i]; sound += x[i] > 0.01f || x[i] < -0.01f; n++; }
            }
        }
        printf("%-6s %ld samples, %ld different, %ld factory settings different%s\n", nm[u], n, diff, defs, sound < 100 ? " SILENT" : "");
        bad += diff != 0 || defs != 0 || sound < 100;
    }
    printf("%s ravel: 7 drums\n", bad ? "FAIL" : "PASS");
    return bad != 0;
}
