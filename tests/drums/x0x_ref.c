/* X0X's 808 and 909 through bobOS's adapter against X0X's own kits: every sample must be the same number.
 * Each drum: a hit, a softer hit while it rings, a hit after it; clean, and with all seven distortion types. */
#include "../../core/dr_x0x.c"
#include <stdio.h>
#include <string.h>
extern void dr_x0x_init(void);
static drum808_t A; static drum909_t B; static uint32_t SV[256]; static float rv[64], dl[64];
int main(void)
{
    static const char *n8[] = {"BD", "SD", "CP", "RS", "CH", "OH", "CY", "LT", "LC", "CB", "CL", "MA"};
    static const char *n9[] = {"BD", "SD", "CP", "RS", "CH", "OH", "RD", "CR", "LT"};
    static const uint8_t DR9[] = {0, 36, 30, 24, 0, 0, 0, 0, 41};   /* 9W9's own drive pots */
    static DrumAlgo a;
    int t, y, b, i, k, bad = 0;
    for (k = 0; k < 4; k++) a.k[k].id = 255;
    for (t = 0; t < 21; t++) {
        int is9 = t >= 12, u = is9 ? t - 12 : t;
        long diff = 0, sound = 0, n = 0;
        if (is9 && u == 7) continue;             /* the crash: left out of bobOS */
        for (y = -1; y < 7; y++) {               /* -1: as it comes; 0..6: driven, each type */
            DrumHit h = {0};
            int on = 0;
            dr_x0x_init(); memset(SV, 0, sizeof SV);
            a.sub = (uint8_t)u; a.drv = is9 ? (uint8_t)(DR9[u] * 100 / 127.0f + 0.5f) : 0;
            h.a = &a; h.at_def = 15; h.fresh = 1;
            h.drive = y < 0 ? (float)a.drv * 0.01f : 90.0f / 127.0f; h.type = (uint8_t)(y < 0 ? 0 : y);
            if (is9) {
                drum909_init(&B);
                if (y >= 0) { drum909_set(&B, M9[u], pot9(M9[u], F_DRIVE), 90); drum909_set(&B, M9[u], pot9(M9[u], F_DIST), y); }
            } else {
                drum808_init(&A);
                A.sw[M8[u].track] = M8[u].sw;
                if (y >= 0) { set_pot(&A, M8[u].s, D8P_DRIVE, 90); set_pot(&A, M8[u].s, D8P_DIST, y); }
            }
            for (b = 0; b < 2500; b++) {
                float x[32] = {0}, z[32] = {0};
                if (b == 0 || b == 150 || b == 900) {
                    h.vel = b == 150 ? 0.5f : 1.0f;
                    if (is9) { drum909_trigger(&B, M9[u], h.vel); dr_x909.hit(SV, &h); }
                    else { drum808_trigger(&A, M8[u].track, h.vel); dr_x808.hit(SV, &h); }
                    h.fresh = 0; on = 1;
                }
                dr_x_noise(32);
                if (is9) drum909_render(&B, x, rv, dl, 32); else drum808_render(&A, x, rv, dl, 32);
                if (on) on = is9 ? dr_x909.render(SV, &h, z, 32) : dr_x808.render(SV, &h, z, 32);
                for (i = 0; i < 32; i++) { diff += x[i] != z[i]; sound += x[i] > 0.01f || x[i] < -0.01f; n++; }
            }
        }
        printf("%s %-3s %ld samples, %ld different%s\n", is9 ? "909" : "808", is9 ? n9[u] : n8[u], n, diff, sound < 100 ? " SILENT" : "");
        bad += diff != 0 || sound < 100;
    }
    printf("%s x0x: 20 drums, clean and with 7 distortions (state %zu / %zu B)\n", bad ? "FAIL" : "PASS", sizeof(st8_t), sizeof(st9_t));
    return bad != 0;
}
