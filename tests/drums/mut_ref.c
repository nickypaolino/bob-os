/* Mutable Instruments' drums: bobOS's C against the untouched C++, block by block at the modules' own rates: every sample
 * must be the same number. (The step to bobOS's rate comes after, rs48.h: checked at the end with plain sines.) */
#include "../../core/dr_mut.c"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
extern void ref_init(int e, float harm, uint32_t seed), ref_run(int e, int trig, float note, float h, float t, float m, float a, float *o, float *x, int n);
extern void ref_fmset(int f, int fm, int d, int n), ref_fm(int trig, int16_t *o, int n);
extern void refb_init(int s, uint32_t seed), refb_run(int s, int trig, float note, float h, float t, float m, float a, float *o, int n);
extern void ref_cyinit(void), ref_cyset(int p, int t, int c, int d), ref_cy(int trig, int16_t *o);
static uint32_t SV[256];
static float rnd(void) { return (float)(rand() % 1001); }
int main(void)
{
    static const char *nm[MU_N] = {"Plaits analog BD", "Plaits synth BD", "Plaits analog SD", "Plaits synth SD", "Plaits square HH",
                                   "Plaits ring HH", "Plaits modal", "Peaks FM drum", "Braids CYMB"};
    static DrumAlgo a;
    int u, y, b, i, k, bad = 0;
    mst_t *s = (mst_t *)SV;
    long sq = 0;
    for (i = 0; i <= 0x3f800000; i += 97) { union { uint32_t u; float f; } v; v.u = (uint32_t)i; if (v.u < 0x00800000u) continue; sq += mi_sqrt(v.f) != sqrtf(v.f); }
    printf("square root: %ld different from the FPU's\n", sq);
    bad += sq != 0;
    srand(3);
    for (k = 0; k < 4; k++) a.k[k].id = (uint8_t)(k + 1);
    for (u = 0; u < MU_N; u++) {
        long diff = 0, sound = 0, n = 0;
        float pk = 0;
        for (y = 0; y < 60; y++) {
            DrumHit h = {0};
            int gap = 40 + rand() % 3000;
            memset(SV, 0, sizeof SV);
            a.sub = (uint8_t)u; h.a = &a; h.fresh = 1; h.seed = 33u + (uint32_t)y;
            for (b = 0; b < 8000; b++) {
                float x[24], z[24], w[24];
                int16_t q[24];
                int trig = 0;
                if (b == 0 || b == gap || b == 5000) {
                    if (b != gap || (y & 1)) {   /* new settings on every hit, or the same ones again */
                        h.semi = y ? (float)(rand() % 49 - 24) : 0.0f;
                        if (u < MU_PFM) { h.p[0] = y ? rnd() : 250; h.p[1] = y ? rnd() : 500; h.p[2] = y ? rnd() : 500; }
                        else if (u == MU_PFM) for (k = 0; k < 4; k++) h.p[k] = (float)(rand() % 32768);
                        else { h.p[0] = (float)(rand() % 32768); h.p[1] = (float)(rand() % 32768); h.p[2] = (float)(rand() % 128); }
                    }
                    h.vel = b == gap ? 0.4f : 1.0f;
                    hitm(SV, &h);
                    trig = 1;
                    if (h.fresh) {
                        if (u == MU_ABD) ref_init(0, 0, h.seed);
                        else if (u == MU_MODAL) ref_init(3, h.p[0] * 0.001f, h.seed);
                        else if (u == MU_PFM) ref_init(4, 0, h.seed);
                        else if (u == MU_CYMB) ref_cyinit();
                        else refb_init(u, h.seed);
                    }
                    h.fresh = 0;
                    if (u == MU_PFM) { float f = h.p[0] * 2 + h.semi * (65536.0f / 72.0f); f = f < 0 ? 0 : f > 65535 ? 65535 : f;
                        ref_fmset((int)f, (int)h.p[1] * 2, (int)h.p[2] * 2, (int)h.p[3] * 2); }
                    if (u == MU_CYMB) ref_cyset((int)((60 + h.semi) * 128), (int)h.p[0], (int)h.p[1], (int)h.p[2]);
                }
                if (u < MU_PFM) {
                    float N = MU_NOTE[u] + h.semi, H = h.p[0] * 0.001f, T = h.p[1] * 0.001f, M = h.p[2] * 0.001f;
                    if (u == MU_ABD) ref_run(0, trig, N, H, T, M, h.vel, x, w, 12);
                    else if (u == MU_MODAL) ref_run(3, trig, N, H, T, M, h.vel, x, w, 12);
                    else refb_run(u, trig, N, H, T, M, h.vel, x, 12);
                    mu_block(s, u, z); k = 12;
                } else if (u == MU_PFM) { ref_fm(trig, q, 12); for (i = 0; i < 12; i++) x[i] = (float)q[i] * (1.0f / 32768.0f); mu_block(s, u, z); k = 12; }
                else { ref_cy(trig, q); mu_block(s, u, w); for (i = 0; i < 24; i++) { x[i] = q[i]; z[i] = s->u.cy.z[34 + i]; } k = 24; }
                for (i = 0; i < k; i++) { float v = fabsf(x[i]); diff += x[i] != z[i]; sound += v > 1e-3f; if (v > pk && !y) pk = v; n++; }
            }
            for (k = 0; k < 4; k++) a.k[k].id = (uint8_t)(k + 1);
        }
        printf("%-18s %ld samples, %ld different, peak as it comes %.3f, %zu B%s\n", nm[u], n, diff, (double)pk, sizeof(mst_t), sound < 1000 ? " SILENT" : "");
        bad += diff != 0 || sound < 1000;
    }
    puts(bad ? "FAIL" : "PASS");
    return bad != 0;
}
