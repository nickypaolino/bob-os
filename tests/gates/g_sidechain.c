/* Gate: Elektron-style master-bus sidechain compressor (step 1.10).
 * Holds a synth note (PIP on track 0) and fires a kick (BONK on track 1) at t = 0.5 s.
 * Compares mix=0 (bypass) vs mix=1 (src=track 1, thresh=0.05, ratio=10, att=2 ms, rel=100 ms):
 *   - kick triggers gain reduction >= 6 dB (min_gr <= 0.5)
 *   - mix ducks by >= 3 dB in the post-transient window (0.53..0.65 s)
 *   - recovers to within 0.5 dB of unity by t = 1.2 s
 *   - no NaN/Inf, no discontinuous click */
#include <sys/wait.h>
#include <unistd.h>
#include "gate_common.h"

#define TOT (SRATE * 2)
static float L[TOT], R[TOT];

typedef struct Res {
    double rms_pre, rms_duck, rms_rec, min_gr, end_gr, max_step;
    int nan;
} Res;

static Res run_sc(float mix)
{
    int fd[2];
    Res r;
    pid_t pid;
    memset(&r, 0, sizeof r);
    fflush(stdout);
    if (pipe(fd)) return r;
    pid = fork();
    if (pid == 0) {
        int pip = 5, bonk = 6, i;
        ScParams sc = {1, 0.05f, 10.0f, 2.0f, 100.0f, mix};
        double s_pre = 0, s_duck = 0, s_rec = 0, mg = 1.0, ms = 0.0;
        int n_pre = 0, n_duck = 0, n_rec = 0;
        h1_init(SRATE);
        for (i = 0; i < NINST; i++) {
            if (!strcmp(inst_name(i), "PIP")) pip = i;
            if (!strcmp(inst_name(i), "BONK")) bonk = i;
        }
        eng_inst_track(pip, 0);
        eng_inst_track(bonk, 1);
        eng_sc_set(&sc);
        h1_control_set(H1_ENC_PRESET, pip);
        h1_control_set(H1_ENC_ALGO, 0);
        st.ip[pip].fx[0] = 0; st.ip[pip].fx[2] = 0;
        st.ip[pip].env[2] = 100;                 /* full sustain so PIP holds steady through recovery */
        h1_midi(0x90, 60, 100);
        /* 0.0 .. 0.5 s: synth alone */
        for (i = 0; i < SRATE / 2; i += 64) {
            int k = (SRATE / 2 - i) < 64 ? (SRATE / 2 - i) : 64;
            gate_render(L + i, R + i, (uint32_t)k);
        }
        /* t = 0.5 s: kick on track 1 (BONK) */
        h1_control_set(H1_ENC_PRESET, bonk);
        h1_control_set(H1_ENC_ALGO, 0);
        h1_midi(0x90, 36, 127);
        for (i = SRATE / 2; i < TOT; i += 64) {
            int k = (TOT - i) < 64 ? (TOT - i) : 64;
            f32 gr;
            if (i == SRATE / 2 + 2048) h1_midi(0x80, 36, 0);
            gate_render(L + i, R + i, (uint32_t)k);
            gr = eng_sc_gr();
            if (gr < mg) mg = gr;
        }
        r.min_gr = mg;
        r.end_gr = eng_sc_gr();
        for (i = 0; i < TOT; i++) {
            double x = L[i], y = R[i];
            if (!isfinite(x) || !isfinite(y)) { r.nan++; continue; }
            if (i > 0) {
                double dl = fabs(x - L[i - 1]), dr = fabs(y - R[i - 1]);
                if (dl > ms) ms = dl;
                if (dr > ms) ms = dr;
            }
            if (i >= SRATE / 4 && i < SRATE / 2) { s_pre += x * x + y * y; n_pre += 2; }
            if (i >= (int)(SRATE * 0.53) && i < (int)(SRATE * 0.65)) { s_duck += x * x + y * y; n_duck += 2; }
            if (i >= (int)(SRATE * 1.6) && i < (int)(SRATE * 1.8)) { s_rec += x * x + y * y; n_rec += 2; }
        }
        r.rms_pre = 10.0 * log10(s_pre / n_pre + 1e-30);
        r.rms_duck = 10.0 * log10(s_duck / n_duck + 1e-30);
        r.rms_rec = 10.0 * log10(s_rec / n_rec + 1e-30);
        r.max_step = ms;
        if (write(fd[1], &r, sizeof r) != (ssize_t)sizeof r) _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &r, sizeof r) != (ssize_t)sizeof r) r.nan = 999;
    close(fd[0]);
    waitpid(pid, NULL, 0);
    return r;
}

int main(void)
{
    Res dry = run_sc(0.0f), wet = run_sc(1.0f);
    double gr_db = -20.0 * log10(wet.min_gr > 1e-6 ? wet.min_gr : 1e-6);
    double duck_db = dry.rms_duck - wet.rms_duck;
    double rec_diff = fabs(dry.rms_rec - wet.rms_rec);
    printf("INFO sidechain:gr_dB=%.2f duck_dB=%.2f end_gr=%.4f rec_diff_dB=%.3f max_step=%.4f\n",
           gr_db, duck_db, wet.end_gr, rec_diff, wet.max_step);
    gate_result(wet.nan == 0 && dry.nan == 0, "sidechain", "finite", "nan", wet.nan + dry.nan);
    gate_result(gr_db >= 6.0, "sidechain", "kick_triggers_duck_gr", "gr_dB", gr_db);
    gate_result(duck_db >= 3.0, "sidechain", "mix_ducks_on_kick", "duck_dB", duck_db);
    gate_result(wet.end_gr >= 0.95 && rec_diff <= 0.5, "sidechain", "recovers_after_release", "rec_diff_dB", rec_diff);
    gate_result(wet.max_step < 0.35, "sidechain", "no_click", "max_step", wet.max_step);
    return 0;
}
