/* The old SPACE in core/reverb.c against the file it was in until 2026-12-24 (core/fx.c at 628148b, out of git by
 * run.sh; its send in, the mix silent), with its knob from 75 up: there its two ways of being fed had one setting. */
#include <stdio.h>
#include <string.h>
#include "../../core/reverb.c"
void rf_init(void);
void rf_run(const float *in, int knob, float *l, float *r);
f32 sin_tab[SIN_N + 1];
static uint32_t rs = 1;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; return rs ^= rs << 5; }
int main(void)
{
    long n = 0, bad = 0;
    float top = 0.0f;
    int k, i;
    for (i = 0; i <= SIN_N; i++) sin_tab[i] = sin_turns((f32)i / (f32)SIN_N);
    rf_init();
    rvb_init();
    wet_s = room_s = 0.0f;
    for (k = 0; k < 200000; k++) {
        const int knob = 75 + (k / 700 * 7) % 26;
        const float x = (float)knob * 0.01f, e = (k % 2000) < 1000 ? 1.0f / (float)(1 + k % 200) : 0.0f;
        float in[CTRL], a[2][CTRL], b[2][CTRL];
        for (i = 0; i < CTRL; i++) in[i] = (float)(int32_t)rnd() * (1.0f / 2147483648.0f) * e;
        rf_run(in, knob, a[0], a[1]);
        old_space(in, b[0], b[1], x * (0.34f + 0.56f * x), 0.54f + 0.39f * x, 0.72f - 0.14f * x);
        for (i = 0; i < CTRL; i++) {
            bad += a[0][i] != b[0][i] || a[1][i] != b[1][i];
            if (b[0][i] > top) top = b[0][i];
            n++;
        }
    }
    printf("OLD    %ld samples, %ld differ (loudest %.2f)\n%s\n", n, bad, top, bad || top < 0.01f ? "FAIL" : "PASS");
    return bad != 0;
}
