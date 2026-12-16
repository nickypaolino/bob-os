/* Gate: per-track sends. A note on track 0 with sends at 0 is the stock sound; with the reverb send up the tail after
 * release carries more energy and never NaN; the delay send likewise; sends on an empty track add nothing.
 * Each measurement runs in a fresh process so fx.c static delay/reverb buffers start clean. */
#include <sys/wait.h>
#include <unistd.h>
#include "gate_common.h"

static float L[SRATE], R[SRATE];

static double tail(int rev, int del, int trk)
{
    int fd[2];
    double s = -1.0;
    pid_t pid;
    fflush(stdout);
    if (pipe(fd)) return -1.0;
    pid = fork();
    if (pid == 0) {
        double acc = 0.0;
        int i;
        gate_select(5, 0);
        st.ip[5].fx[0] = 0; st.ip[5].fx[2] = 0;   /* instrument's own echo/space off: only sends feed the FX */
        eng_track_send(trk, 0, rev / 100.0f);
        eng_track_send(trk, 1, del / 100.0f);
        h1_midi(0x90, 60, 100); gate_render(L, R, 4410); h1_midi(0x80, 60, 0);
        gate_render(L, R, SRATE);
        for (i = 8000; i < SRATE; i++) {
            if (!isfinite(L[i]) || !isfinite(R[i])) { acc = -1.0; break; }
            acc += L[i] * L[i] + R[i] * R[i];
        }
        if (write(fd[1], &acc, sizeof acc) != (ssize_t)sizeof acc) _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &s, sizeof s) != (ssize_t)sizeof s) s = -1.0;
    close(fd[0]);
    waitpid(pid, NULL, 0);
    return s;
}

int main(void)
{
    double base = tail(0, 0, 0), rev = tail(80, 0, 0), del = tail(0, 80, 0), empty = tail(100, 100, 3);
    gate_result(rev > base * 2, "sends", "reverb_send_adds_tail", "ratio_x1000", base > 0 ? rev / base * 1000 : 0);
    gate_result(del > base * 2, "sends", "delay_send_adds_tail", "ratio_x1000", base > 0 ? del / base * 1000 : 0);
    gate_result(rev >= 0 && del >= 0, "sends", "finite", "nan", (rev < 0) + (del < 0));
    gate_result(fabs(empty - base) <= base * 1e-6 + 1e-20, "sends", "send_on_empty_track_adds_nothing", "abs_diff", fabs(empty - base));
    return 0;
}
