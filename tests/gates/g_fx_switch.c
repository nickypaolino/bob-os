/* Gate: the shared effects stay the player's own while a loop or the sequencer plays.
 *   1. The echo/reverb set on the instrument is still there once the first loop note is recorded.
 *   2. Turning PRESETS while the loop plays leaves the sound bit-identical.
 *   3. The same while the sequencer plays.
 *   4. A track's reverb send does not get quieter because the hand instrument has a little reverb of its own.
 * Each run is a fresh process (fx.c keeps its buffers in statics). */
#include <sys/wait.h>
#include <unistd.h>
#include "gate_common.h"
#include "../../core/seq.h"

enum { PIP = 5, HAUNT = 3 };
#define N (SRATE * 12)
static float L[N], R[N];
typedef struct { double energy; uint64_t hash; } Res;

static void go(uint32_t frames)                  /* sound and frames together: the buttons are read by h1_frame */
{
    static uint32_t ms;
    static int32_t out[512];
    uint32_t i;
    for (i = 0; i < frames; i += 256) {
        h1_render(out, 256);
        h1_frame(ms += 6);
    }
}
static void tap_rec(void) { h1_button(H1_BTN_REC, 1); go(2000); h1_button(H1_BTN_REC, 0); go(2000); }

/* seq: the sequencer plays the note (else it is recorded into the loop); sw: PRESETS is turned while it plays */
static Res run(int seq, int space, int send, int sw)
{
    Res res = {-1.0, 0};
    int fd[2], i;
    pid_t pid;
    fflush(stdout);
    if (pipe(fd)) return res;
    pid = fork();
    if (pid == 0) {
        gate_select(PIP, 0);
        eng_rng = 0x2F6E2B1u;
        st.ip[PIP].fx[0] = 0; st.ip[PIP].fx[2] = (uint8_t)space;
        if (seq) {
            SeqPat *p = seq_edit_pat(0);
            SeqStep *s;
            p->mlen = 64; p->bpm = 60;
            p->trk[0].len = 64; p->trk[0].inst = PIP; p->trk[0].algo = 0; p->trk[0].rev_send = (uint8_t)send;
            s = seq_step_get_mut(p, 0, 0);
            s->flags = SQF_NOTE; s->d.notes[0] = 61; s->vel = 110; s->len = 4;
            seq_commit_pat(0);
            seq_play(1);
        } else {
            go(30000);
            tap_rec();
            h1_key(7, 1); go(4410); h1_key(7, 0); go(8820);
            tap_rec();
        }
        gate_render(L, R, SRATE / 2);
        if (sw) h1_control_set(H1_ENC_PRESET, HAUNT);
        gate_render(L, R, N);
        res.energy = 0.0;
        for (i = 0; i < N; i++) res.energy += L[i] * L[i] + R[i] * R[i];
        res.hash = fnv(R, sizeof R, fnv(L, sizeof L, 14695981039346656037ull));
        if (write(fd[1], &res, sizeof res) != (ssize_t)sizeof res) _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &res, sizeof res) != (ssize_t)sizeof res) res.energy = -1.0;
    close(fd[0]);
    waitpid(pid, NULL, 0);
    return res;
}

int main(void)
{
    Res dry = run(0, 0, 0, 0), wet = run(0, 80, 0, 0), wet_sw = run(0, 80, 0, 1);
    Res sq = run(1, 80, 0, 0), sq_sw = run(1, 80, 0, 1);
    Res s0 = run(1, 0, 80, 0), s5 = run(1, 5, 80, 0), d0 = run(1, 0, 0, 0), d5 = run(1, 5, 0, 0);
    double kept = dry.energy > 0 ? fabs(wet.energy - dry.energy) / dry.energy : 0;
    double ratio = s0.energy > d0.energy ? (s5.energy - d5.energy) / (s0.energy - d0.energy) : 0;     /* what the send adds */
    gate_result(dry.energy > 0 && kept > 0.05, "fx_switch", "loop_keeps_my_reverb", "change_x1000", kept * 1000);
    gate_result(wet.energy > 0 && wet.hash == wet_sw.hash, "fx_switch", "loop_preset_switch_unchanged", "differs", wet.hash != wet_sw.hash);
    gate_result(sq.energy > 0 && sq.hash == sq_sw.hash, "fx_switch", "seq_preset_switch_unchanged", "differs", sq.hash != sq_sw.hash);
    gate_result(ratio > 0.9, "fx_switch", "send_not_cut_by_hand_knob", "ratio_x1000", ratio * 1000);
    return 0;
}
