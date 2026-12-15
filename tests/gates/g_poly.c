/* Gate: 8-voice poly headroom. An 8-note chord at velocity 127 on every instrument x algorithm, held 1.5 s.
 * Built twice by run_gates.sh:
 *   g_poly      the real engine: post-limiter output must stay <= 0.9 FS ceiling, no NaN, no wrap.
 *   g_poly_pre  a build-dir copy of core/synth.c with the limiter and soft clip patched out (source untouched),
 *               so the mix's PRE-limiter peak is visible: must be <= 0.99 FS. */
#include "gate_common.h"
#ifdef PRELIM
#define G "poly_pre"
#else
#define G "poly"
#endif
#define N (SRATE * 3 / 2)
static float L[N], R[N];
extern uint32_t h1_fuzz_nan;

int main(void)
{
    static const int chord[8] = {48, 52, 55, 59, 62, 65, 69, 72};
    int inst, algo, k;
    for (inst = 0; inst < NINST; inst++)
        for (algo = 0; algo < algos_of(inst); algo++) {
            char it[48];
            double pk = 0, wrap = 0;
            int i, nan = 0;
            if (!gate_select(inst, algo)) continue;
            item_name(it, sizeof it, inst, algo);
            h1_fuzz_nan = 0;
            for (k = 0; k < 8; k++) h1_midi(0x90, (uint8_t)chord[k], 127);
            gate_render(L, R, N);
            for (i = 0; i < N; i++) {
                double a = fabs(L[i]), b = fabs(R[i]);
                if (!isfinite(a) || !isfinite(b)) { nan++; continue; }
                if (a > pk) pk = a;
                if (b > pk) pk = b;
                if (i && (fabs(L[i] - L[i - 1]) > 1.0 || fabs(R[i] - R[i - 1]) > 1.0)) wrap++;   /* a jump of a whole full scale */
            }
            nan += (int)h1_fuzz_nan;
#ifdef PRELIM
            gate_result(pk <= 0.99, G, it, "peak_FS", pk);
#else
            gate_result(pk <= CEIL + 1e-6, G, it, "peak_FS", pk);
#endif
            gate_result(nan == 0, G "_nan", it, "nan", nan);
#ifndef PRELIM                                   /* (unbounded pre-limiter: a big step is just a big peak, counted there) */
            gate_result(wrap == 0, G "_wrap", it, "jumps", wrap);
#endif
        }
    return 0;
}
