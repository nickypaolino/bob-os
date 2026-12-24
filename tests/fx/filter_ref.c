/* The filter of third_party/drumtonic/fx_filter.h against Drumtonic's own lines (ref_filter.inc, cut out of its
 * fx.c by run.sh, with its glide set for 32 frames): no number may differ, while its knobs turn and it goes on, off
 * and from one mode to the other. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define FX_SR 44100.0f
static struct { float s1[2], s2[2], s3[2], s4[2]; int32_t fm; float foct, fk; } rx;
static struct { int32_t f_mode; float f_oct, f_k; } rp;
#define fx rx
#define fx_p rp
#define fx_filter ref_filter
#define fx_exp2 ref_exp2
#define fx_absf ref_absf
#include "ref_filter.inc"
#undef fx
#undef fx_p
#undef fx_filter
#undef fx_exp2
#undef fx_absf
#undef FX_SR
#undef FX_F_TOP
#undef FX_F_BOT
#undef FX_FCH
#undef FX_F_A
#undef FX_F_STEP
#include "../../third_party/drumtonic/fx_filter.h"
static uint32_t rs = 1;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; return rs ^= rs << 5; }
int main(void)
{
    static fx_filter_t f, f1;
    fx_filter_set_t p = {0, 10.0f, 0.7654f};
    long n = 0, bad = 0;
    float top = 0.0f;
    int k, i;
    for (k = 0; k < 400000; k++) {
        float a[2][32], b[2][32], m[32];
        if (!(rnd() % 97u)) p.f_mode = (int32_t)(rnd() % 3u);
        if (!(rnd() % 61u)) p.f_oct = FX_F_BOT + (float)(rnd() % 1001u) * 0.01f;
        if (!(rnd() % 83u)) p.f_k = 0.7654f - 0.6854f * (float)(rnd() % 101u) * 0.01f;
        rp.f_mode = p.f_mode; rp.f_oct = p.f_oct; rp.f_k = p.f_k;
        for (i = 0; i < 32; i++) {
            int on = k / 5000 % 3 < 2;
            a[0][i] = b[0][i] = m[i] = on ? (float)(int32_t)rnd() * (1.0f / 2147483648.0f) : 0.0f;
            a[1][i] = b[1][i] = on ? (float)(int32_t)rnd() * (1.0f / 2147483648.0f) : 0.0f;
        }
        ref_filter(a[0], a[1], 32);
        fx_filter(&f, &p, b[0], b[1], 32);
        fx_filter(&f1, &p, m, 0, 32);
        for (i = 0; i < 32; i++) {
            if (memcmp(&a[0][i], &b[0][i], 4) || memcmp(&a[1][i], &b[1][i], 4) || memcmp(&a[0][i], &m[i], 4)) bad++;
            if (b[0][i] > top) top = b[0][i];
            n += 3;
        }
    }
    printf("FILTER %ld samples, %ld differ (loudest %.1f)\n%s\n", n, bad, top, bad || top < 1.0f ? "FAIL" : "PASS");
    return bad != 0;
}
