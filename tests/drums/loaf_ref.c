/* LOAF BREAKER's kicks, snares and claps through bobOS's adapters against LOAF's own kick_render / perc_render (untouched
 * source): every sample must be the same number. Factory settings, then 24 random ones; hits on a ringing drum.
 * (LOAF's snare never counts itself as ended: it goes on giving about 4.6e-44, where the adapter stops; those samples are
 * counted apart.) Each case runs in a process of its own, as both keep statics. -DPERC builds the snares and claps. */
#ifdef PERC
#include "../../core/dr_loafp.c"
#else
#include "../../core/dr_loafk.c"
#endif
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
extern void ref_k(int pre, const int8_t *syn, float glide), ref_kp(int id, float p), ref_kr(float *o, int n, int hit, const float *pm);
extern void ref_p(int v, int pre, const uint8_t *x, const uint8_t *l), ref_pp(int id, float p), ref_pr(float *o, int n, int hit);
static uint32_t SV[256];
static int rnd(int lo, int hi) { return lo + rand() % (hi - lo + 1); }
int main(void)
{
#ifdef PERC
    static const char *nm[] = {"gabber", "snare+clap", "gated 80s", "big clap", "909 clap"};
    const DrumSrc *src = &dr_loafp;
#else
    static const char *nm[] = {"909", "techno", "rotterdam", "terror", "rumble", "slide"};
    const DrumSrc *src = &dr_loafk;
#endif
    int u, y, bad = 0, nu = (int)(sizeof nm / sizeof nm[0]);
    for (u = 0; u < nu; u++) {
        long tot[4] = {0};
        for (y = 0; y < 25; y++) {
            int fd[2]; long r[4] = {0};
            if (pipe(fd)) return 2;
            if (!fork()) {
                static DrumAlgo a;
                DrumHit h = {0};
                int i, b, k, on = 0;
                float pm[1];
                srand((unsigned)(u * 100 + y));
                a.sub = (uint8_t)u; h.a = &a; h.fresh = 1; h.vel = 1.0f;
#ifdef PERC
                dr_loafp_init(); ref_p(PM[u].v, PM[u].pre, PM[u].x, PM[u].l);
#else
                dr_loafk_init(); ref_k(KM[u].pre, KM[u].syn, KM[u].glide);
#endif
                for (k = 0; k < 4; k++) {
                    int id;
#ifdef PERC
                    id = k == 0 ? 1 + rnd(0, 1) : k == 1 ? 3 + rnd(0, 2) : k == 2 ? 10 + rnd(0, 4) : PM[u].v == PV_SNARE ? 20 + SNL_CLAP + rnd(0, 3) : 20 + CPL_RESO;
                    h.p[k] = (float)(id < 6 ? rnd(0, 1000) : id == 12 ? rnd(0, 3) : rnd(0, 100));
                    if (y) ref_pp(id, h.p[k]);
#else
                    id = k == 0 ? rnd(0, 7) : k == 1 ? rnd(8, 15) : k == 2 ? rnd(16, 17) : 20 + rnd(0, 4);
                    h.p[k] = (float)(id < 17 ? rnd(0, 1000) : id == 17 ? rnd(0, 100) : rnd(-50, 50));
                    if (y) ref_kp(id, h.p[k]);
#endif
                    a.k[k].id = (uint8_t)id;
                }
                h.at_def = y ? 0 : 15;
                for (b = 0; b < 2500; b++) {
                    float x[32] = {0}, z[32] = {0};
                    int hit = b == 0 || b == 90 || b == 700;
#ifdef PERC
                    if (hit) src->hit(SV, &h);
                    ref_pr(x, 32, hit); (void)pm;
#else
                    if (hit) { h.semi = b == 90 ? 7.0f : 0.0f; pm[0] = b == 90 ? brk_exp2f_c(7.0f * (1.0f / 12.0f)) : 1.0f; src->hit(SV, &h); }
                    ref_kr(x, 32, hit, pm);
#endif
                    if (hit) { on = 1; h.fresh = 0; }
                    if (on) on = src->render(SV, &h, z, 32);
                    for (i = 0; i < 32; i++) { r[0]++; if (x[i] < 1e-30f && x[i] > -1e-30f && z[i] < 1e-30f && z[i] > -1e-30f) r[3] += x[i] != z[i]; else r[1] += x[i] != z[i]; r[2] += x[i] > 0.01f || x[i] < -0.01f; }
                }
                if (write(fd[1], r, sizeof r) < 0) _exit(2);
                _exit(0);
            }
            close(fd[1]);
            if (read(fd[0], r, sizeof r) != (long)sizeof r) { printf("%s case %d crashed\n", nm[u], y); bad++; }
            close(fd[0]); wait(0);
            tot[0] += r[0]; tot[1] += r[1]; tot[2] += r[2]; tot[3] += r[3];
        }
        printf("%-11s %ld samples, %ld different (%ld residue under 1e-30)%s\n", nm[u], tot[0], tot[1], tot[3], tot[2] < 100 ? " SILENT" : "");
        bad += tot[1] != 0 || tot[2] < 100;
    }
    printf("%s loaf: %d drums\n", bad ? "FAIL" : "PASS", nu);
    return bad != 0;
}
