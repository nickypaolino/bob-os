/* LOOM-8's tambourine and clang through bobOS's adapter against the whole drumline.c: every sample the same number. */
#include "../../core/dr_loom.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern void ref_init(int m, uint32_t seed), ref_set(const uint8_t *k, const uint8_t *k2), ref_hit(int vel, int semi);
extern int ref_render(float *o);
static uint32_t SV[256];
int main(void)
{
    static const uint8_t D1[2][4] = {{80, 34, 72, 56}, {45, 60, 64, 90}}, D2[4] = {0, 64, 40, 0};
    static DrumAlgo a;
    int u, y, b, i, k, bad = 0;
    srand(4);
    for (u = 0; u < 2; u++) {
        long diff = 0, sound = 0, n = 0;
        for (y = 0; y < 50; y++) {
            DrumHit h = {0};
            uint8_t q[8];
            int on = 0, second = u && (y & 1), semi = y ? rand() % 25 - 12 : 0;
            for (k = 0; k < 4; k++) { q[k] = y && !second ? (uint8_t)(rand() % 128) : D1[u][k]; q[k + 4] = second ? (uint8_t)(rand() % 128) : D2[k]; }
            if (second) q[4] &= 3;
            memset(SV, 0, sizeof SV);
            a.sub = (uint8_t)u; h.a = &a; h.fresh = 1; h.seed = 77u + (uint32_t)y; h.semi = (float)semi;
            for (k = 0; k < 4; k++) { a.k[k].id = (uint8_t)(k + (second ? 4 : 0)); h.p[k] = q[k + (second ? 4 : 0)]; }
            if (second) { a.k[0].id = 4; }
            ref_init(u, h.seed);
            if (second) { static const uint8_t z[4] = {0, 0, 0, 0}; ref_set(z, q + 4); } else ref_set(q, D2);
            for (b = 0; b < 2500; b++) {
                float x[32], z[32] = {0};
                if (b == 0 || b == 70 || b == 1500) {
                    h.vel = b == 70 ? 50.0f / 127.0f : 1.0f;
                    dr_loom.hit(SV, &h); ref_hit(b == 70 ? 50 : 127, semi); h.fresh = 0; on = 1;
                }
                ref_render(x);
                if (on) on = dr_loom.render(SV, &h, z, 32);
                for (i = 0; i < 32; i++) { diff += x[i] != z[i]; sound += x[i] > 0.01f || x[i] < -0.01f; n++; }
            }
        }
        printf("%-10s %ld samples, %ld different%s\n", u ? "clang" : "tambourine", n, diff, sound < 1000 ? " SILENT" : "");
        bad += diff != 0 || sound < 1000;
    }
    printf("%s (%zu B)\n", bad ? "FAIL" : "PASS", sizeof(dvoice_t));
    return bad != 0;
}
