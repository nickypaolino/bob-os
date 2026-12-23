/* Elixir's ten MICRO kinds and its LXR cymbal through bobOS's adapter against the whole of Elixir: every sample the same. */
#include "../../core/dr_elx.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern void ref_micro(int type, const int *k, uint32_t seed), ref_mhit(int vel, uint32_t inc), ref_mblock(int16_t *b);
extern void ref_cym(const int *k), ref_chit(int vel, int note), ref_cblock(int16_t *b);
static uint32_t SV[256];
int main(void)
{
    static const char *nm[11] = {"click", "train", "crunch", "bits", "burst", "snap", "grain", "dust", "pop", "chirp", "LXR cymbal"};
    static DrumAlgo a;
    int u, y, b, i, k, bad = 0;
    srand(6);
    for (u = 0; u < 11; u++) {
        long diff = 0, sound = 0, n = 0;
        for (y = 0; y < 40; y++) {
            DrumHit h = {0};
            int q[5] = {64, 64, 32, 0, 0}, on = 0, semi = y ? rand() % 25 - 12 : 0, half = y & 1;
            if (u == 10) { q[0] = 74; q[1] = 94; q[2] = 88; q[3] = 93; }
            if (y > 1) for (k = 0; k < 5; k++) q[k] = rand() % (u == 10 && k == 0 ? 100 : 128);
            if (u < 10) { if (half) q[0] = 0; else q[4] = 0; }
            memset(SV, 0, sizeof SV);
            a.sub = (uint8_t)u; h.a = &a; h.fresh = 1; h.seed = 99u + (uint32_t)y; h.semi = (float)semi;
            for (k = 0; k < 4; k++) { int j = u < 10 && half ? k + 1 : k; a.k[k].id = (uint8_t)(j + 1); h.p[k] = (float)q[j]; }
            if (u < 10) ref_micro(u, q, h.seed); else ref_cym(y ? q : 0);
            for (b = 0; b < 1500; b++) {
                int16_t x[64];
                float z[64] = {0};
                if (b == 0 || b == 9 || b == 800) {
                    int vel = b == 9 ? 60 : 127;
                    h.vel = (float)vel / 127.0f;
                    dr_elx.hit(SV, &h); h.fresh = 0; on = 1;
                    if (u < 10) ref_mhit(vel, (uint32_t)(((uint64_t)MI_C4 * (uint32_t)exp2_q16((int32_t)((float)semi * (65536.0f / 12.0f)))) >> 16));
                    else ref_chit(vel, 60 + semi);
                }
                if (u < 10) ref_mblock(x); else ref_cblock(x);
                if (on) { dr_elx.render(SV, &h, z, 32); on = dr_elx.render(SV, &h, z + 32, 32); }
                for (i = 0; i < 64; i++) { diff += (float)x[i] * (1.0f / 32768.0f) != z[i]; sound += x[i] > 300 || x[i] < -300; n++; }
            }
        }
        printf("%-10s %ld samples, %ld different, %ld loud%s\n", nm[u], n, diff, sound, sound < 100 ? " SILENT" : "");
        bad += diff != 0 || sound < 100;
    }
    printf("%s (%zu B)\n", bad ? "FAIL" : "PASS", sizeof(est_t));
    return bad != 0;
}
