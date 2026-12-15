/* Gate: silence / crackle. A note on every instrument x algorithm, held 1 s, released, then 10 s idle.
 * Over the last 2 s of the idle: DC < 1e-4, RMS < -90 dBFS, no sample step > 1e-3. */
#include "gate_common.h"

#define HOLD (SRATE)
#define IDLE (SRATE * 10)
static float L[HOLD + IDLE], R[HOLD + IDLE];

int main(void)
{
    int inst, algo;
    for (inst = 0; inst < NINST; inst++)
        for (algo = 0; algo < algos_of(inst); algo++) {
            char it[48];
            double dc = 0, ss = 0, step = 0;
            int i, n = 2 * SRATE, a = HOLD + IDLE - n;
            if (!gate_select(inst, algo)) { printf("SKIP silence:%s no such algorithm\n", item_name(it, sizeof it, inst, algo)); continue; }
            item_name(it, sizeof it, inst, algo);
            h1_midi(0x90, 60, 100);
            gate_render(L, R, HOLD);
            h1_midi(0x80, 60, 0);
            gate_render(L + HOLD, R + HOLD, IDLE);
            for (i = a; i < a + n; i++) {
                double x = L[i];
                dc += x; ss += x * x;
                if (i > a && fabs(x - L[i - 1]) > step) step = fabs(x - L[i - 1]);
                x = R[i]; dc += x; ss += x * x;
                if (i > a && fabs(x - R[i - 1]) > step) step = fabs(x - R[i - 1]);
            }
            dc /= 2.0 * n;
            {
                double rms_db = 10 * log10(ss / (2.0 * n) + 1e-30);
                char m[32];
                gate_result(fabs(dc) < 1e-4, "silence", it, "dc", fabs(dc));
                snprintf(m, sizeof m, "%s", it);
                gate_result(rms_db < -90, "silence_rms", m, "rms_dBFS", rms_db);
                gate_result(step <= 1e-3, "silence_step", m, "maxstep", step);
            }
        }
    return 0;
}
