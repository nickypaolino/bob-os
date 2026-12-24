#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
void ref_reset(void); void ref_set(const int *); void ref_run(const int32_t *, int32_t *, int32_t *);
void our_reset(void); void our_set(const int *); void our_run(const int32_t *, int32_t *, int32_t *);
static uint32_t s; static uint32_t rn(uint32_t n) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s % n; }
int main(int c, char **v)
{
    int runs = c > 1 ? atoi(v[1]) : 200, r, b, i, loud, bad = 0;
    for (loud = 0; loud < 2; loud++) {
        long n = 0, diff = 0, other = 0, sounding = 0; int32_t pk = 0;
        for (r = 0; r < runs; r++) {
            int p[7], lv = 1 << (loud ? 16 + rn(3) : 6 + rn(9));
            s = 2463534242u + 7919u * (uint32_t)r; for (i = 0; i < 9; i++) rn(2);
            ref_reset(); our_reset();
            for (b = 0; b < 2800; b++) {                 /* 2 s, new settings now and then */
                int32_t in[32], m[2][32], sd[2][32];
                if (b % 700 == 0) {
                    p[0] = (int)rn(191); p[1] = (int)rn(loud ? 128 : 127); p[2] = (int)rn(128); p[3] = (int)rn(128); p[4] = (int)rn(128); p[5] = 40 + (int)rn(88); p[6] = 1 + (int)rn(127);
                    ref_set(p); our_set(p);
                }
                for (i = 0; i < 32; i++) in[i] = b / 100 & 1 ? 0 : (int32_t)rn(2u * (uint32_t)lv + 1u) - lv;
                ref_run(in, m[0], sd[0]); our_run(in, m[1], sd[1]);
                for (i = 0; i < 32; i++) {
                    int32_t d1 = m[1][i] - m[0][i], d2 = sd[1][i] - sd[0][i];
                    n += 2; sounding += (m[1][i] != 0) + (sd[1][i] != 0);
                    if (abs(m[1][i]) > pk) pk = abs(m[1][i]);
                    if (d1) { diff++; other += d1 % 65536 != 0; }         /* 2^32 >> 15, halved between samples */
                    if (d2) { diff++; other += d2 % 65536 != 0; }
                }
            }
        }
        printf("%s: %ld samples, %ld%% sounding, loudest %.2f of full scale, %ld differ, %ld of them by anything but their 32-bit product turning over\n",
               loud ? "loud" : "to half of full scale in", n, 100 * sounding / n, pk / 32768.0, diff, other);
        bad |= other != 0 || (!loud && diff) || !sounding;
    }
    printf(bad ? "FAIL\n" : "PASS elek\n");
    return bad;
}
