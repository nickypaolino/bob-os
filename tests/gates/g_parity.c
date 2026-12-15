/* Gate: live vs sequencer PCM parity. The same note at the same velocity, once played live (the key path) and once
 * from the step sequencer (SEQ STEP, step 1 fired by PLAY), for every instrument x algorithm x velocity {1,64,127,100}.
 * Both runs start from an identical engine (h1_init, same RNG state); the first PARITY_N frames from the first
 * audible frame must hash identically. */
#include <unistd.h>
#include <sys/wait.h>
#include "gate_common.h"

#define PARITY_N 4096
#define LEAD 2048
static float L[LEAD + PARITY_N + 8192], R[LEAD + PARITY_N + 8192];
static const uint32_t RNG0 = 0x2F6E2B1u;

static uint64_t run_path_inner(int inst, int algo, int note, int vel, int seq, int *first)
{
    uint64_t h = 14695981039346656037ull;
    int i, f = -1, total = LEAD + PARITY_N + 8192;
    gate_select(inst, algo);
    eng_rng = RNG0;
    if (seq) {
        eng_post(EV_SEQ_MODE, 0);
        st.seq[0] = SEQ_STEP;
        eng_post(EV_SEQ_MODE, 0);
        memset(st.steps, 0, sizeof st.steps);
        memset(st.step_vel, 0, sizeof st.step_vel);
        st.steps[0][0] = (uint8_t)(note + 1);
        st.step_vel[0][0] = (uint8_t)vel;
        eng_post(EV_PLAY, 0);
    } else {
        eng_post_note(1, note, vel, 0);          /* the key path (not MIDI in: the sequencer's own route) */
    }
    gate_render(L, R, (uint32_t)total);
    for (i = 0; i < total; i++)
        if (fabsf(L[i]) > 1e-7f || fabsf(R[i]) > 1e-7f) { f = i; break; }
    *first = f;
    if (f < 0 || f + PARITY_N > total) return 0;
    h = fnv(L + f, PARITY_N * sizeof(float), h);
    h = fnv(R + f, PARITY_N * sizeof(float), h);
    return h;
}

/* each path runs in a fresh process: h1_init does not reset every static in the engine (oscillator/LFO/FX state
 * carries over), and parity is about the two paths, not about re-init hygiene */
static uint64_t run_path(int inst, int algo, int note, int vel, int seq, int *first)
{
    int fd[2];
    struct { uint64_t h; int f; } r = {0, -1};
    pid_t pid;
    fflush(stdout);
    if (pipe(fd)) return 0;
    pid = fork();
    if (pid == 0) {
        r.h = run_path_inner(inst, algo, note, vel, seq, &r.f);
        if (write(fd[1], &r, sizeof r) != (ssize_t)sizeof r) _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &r, sizeof r) != (ssize_t)sizeof r) r.f = -1;
    close(fd[0]);
    waitpid(pid, NULL, 0);
    *first = r.f;
    return r.h;
}

int main(void)
{
    static const int vels[4] = {1, 64, 100, 127};
    int inst, algo, vi;
    for (inst = 0; inst < NINST; inst++)
        for (algo = 0; algo < algos_of(inst); algo++)
            for (vi = 0; vi < 4; vi++) {
                char it[64];
                int fa, fb;
                uint64_t a, b;
                snprintf(it, sizeof it, "%s/%d/v%d", inst_name(inst), algo, vels[vi]);
                if (!gate_select(inst, algo)) continue;
                a = run_path(inst, algo, 60, vels[vi], 0, &fa);
                b = run_path(inst, algo, 60, vels[vi], 1, &fb);
                if (fa < 0 || fb < 0) { gate_result(0, "parity", it, "silent_path", fa < 0 ? 1 : 2); continue; }
                gate_result(a == b, "parity", it, "hash_mismatch", a == b ? 0 : 1);
                if (a != b) printf("INFO parity:%s first_audible live=%d seq=%d\n", it, fa, fb);
            }
    return 0;
}
