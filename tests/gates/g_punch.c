/* Gate: master punch-in FX (step 1.11). Tests each mode (LP, HP, REPEAT, CRUSH) and all 4 combined:
 *   - engaging alters the audio (hash != dry)
 *   - output stays finite and <= limiter ceiling
 *   - releasing punch + note returns to silence (RMS < -90 dBFS after 2 s idle) */
#include <sys/wait.h>
#include <unistd.h>
#include "gate_common.h"

#define HOLD (SRATE / 2)
#define IDLE (SRATE * 2)
static float L[HOLD + IDLE], R[HOLD + IDLE];

typedef struct PRes {
    uint64_t h;
    double pk, idle_db;
    int nan;
} PRes;

static PRes run_punch(uint8_t mask)
{
    int fd[2];
    PRes r;
    pid_t pid;
    memset(&r, 0, sizeof r);
    fflush(stdout);
    if (pipe(fd)) return r;
    pid = fork();
    if (pid == 0) {
        int i;
        double pk = 0.0, ss = 0.0;
        uint64_t h = 14695981039346656037ull;
        gate_select(5, 0);                       /* PIP: clean, silent after release */
        st.ip[5].fx[0] = 0; st.ip[5].fx[2] = 0;
        eng_punch_set(mask);
        h1_midi(0x90, 60, 110);
        gate_render(L, R, HOLD);
        eng_punch_set(0);
        h1_midi(0x80, 60, 0);
        gate_render(L + HOLD, R + HOLD, IDLE);
        h = fnv(L, HOLD * sizeof(float), h);
        h = fnv(R, HOLD * sizeof(float), h);
        for (i = 0; i < HOLD + IDLE; i++) {
            double a = fabs(L[i]), b = fabs(R[i]);
            if (!isfinite(a) || !isfinite(b)) { r.nan++; continue; }
            if (a > pk) pk = a;
            if (b > pk) pk = b;
            if (i >= HOLD + IDLE - SRATE / 2) ss += a * a + b * b;
        }
        r.h = h;
        r.pk = pk;
        r.idle_db = 10.0 * log10(ss / SRATE + 1e-30);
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
    static const uint8_t masks[5] = {PUNCH_LP, PUNCH_HP, PUNCH_REPEAT, PUNCH_CRUSH, 0x0F};
    static const char *names[5] = {"lp", "hp", "repeat", "crush", "all"};
    PRes dry = run_punch(0);
    int i;
    for (i = 0; i < 5; i++) {
        PRes p = run_punch(masks[i]);
        char it[32];
        snprintf(it, sizeof it, "%s_alters", names[i]);
        gate_result(p.h != dry.h, "punch", it, "unchanged", p.h == dry.h ? 1 : 0);
        snprintf(it, sizeof it, "%s_finite", names[i]);
        gate_result(p.nan == 0 && p.pk <= CEIL + 1e-5, "punch", it, "peak_FS", p.pk);
        snprintf(it, sizeof it, "%s_silence", names[i]);
        gate_result(p.idle_db < -90.0, "punch", it, "idle_dBFS", p.idle_db);
    }
    return 0;
}
