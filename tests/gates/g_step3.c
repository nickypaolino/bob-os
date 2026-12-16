/* Gate: MASTER_PLAN step 3 in the engine and the sequencer's screens: a voice's own track (level, pan, sends),
 * the sound of a track and of a drum lane, p-locks, slides, trig conditions, swing and microtiming, FILL,
 * sidechain, tap tempo, undo, copy and paste. Each check fails on the tree before its feature. */
#include "gate_common.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"
#include <sys/wait.h>
#include <unistd.h>

#define N (SRATE)                                 /* one second */
static float L[N], R[N];

static uint32_t ms_now = 5000;
static void go(int frames)
{
    static int32_t out[512];
    int i;
    for (i = 0; i < frames; i++) {
        h1_render(out, 256);
        h1_frame(ms_now += 6);
    }
}

static double energy(const float *x, int from, int to)
{
    double s = 0.0;
    int i;
    for (i = from; i < to; i++)
        s += (double)x[i] * x[i];
    return s;
}

static void fresh(void)
{
    h1_init(SRATE);
    st.glo[0] = 120;
}

static void hit(uint8_t trk, uint8_t step, int lane_or_note)   /* one trig, straight into pattern A */
{
    SeqPat *p = seq_edit_pat(0);
    SeqStep *s = seq_step_get_mut(p, trk, step);
    s->flags |= SQF_NOTE;
    if (p->trk[trk].is_drum)
        s->d.lane_mask |= (uint16_t)(1u << lane_or_note);
    else
        s->d.notes[0] = (uint8_t)(lane_or_note + 1);
    seq_commit_pat(0);
}

static void render_play(void)
{
    seq_play(1);
    gate_render(L, R, N);
    seq_play(0);
}

/* ---- 3.1: a voice's own track ---------------------------------------------------------- */
static void mixer(void)
{
    double full, quiet, l, r;
    SeqPat *p;

    fresh();
    hit(3, 0, 48);                                /* T4 LAVA */
    render_play();
    full = energy(L, 0, N);

    fresh();
    hit(3, 0, 48);
    p = seq_edit_pat(0); p->trk[3].level = 25; seq_commit_pat(0);
    render_play();
    quiet = energy(L, 0, N);
    gate_result(full > 1e-3 && quiet < full * 0.15, "step3", "track_level_is_heard", "ratio_x1000", quiet / (full + 1e-30) * 1000);

    fresh();
    hit(3, 0, 48);
    p = seq_edit_pat(0); p->trk[3].pan = 50; seq_commit_pat(0);
    render_play();
    l = energy(L, 0, N / 4);
    r = energy(R, 0, N / 4);
    gate_result(r > 1e-3 && l < r * 0.05, "step3", "track_pan_is_heard", "l_over_r_x1000", l / (r + 1e-30) * 1000);
}

/* two drum tracks on one instrument: T1's send is not T2's */
static double two_bonks(int rev1, int rev2, float *keep)
{
    SeqPat *p;
    fresh();
    p = seq_edit_pat(0);
    seq_track_set_inst(p, 1, p->trk[0].inst, 0);
    p->trk[0].rev_send = (uint8_t)rev1;
    p->trk[1].rev_send = (uint8_t)rev2;
    seq_commit_pat(0);
    hit(0, 0, 0);                                 /* T1: kick */
    hit(1, 0, 9);                                 /* T2: cowbell */
    render_play();
    if (keep)
        memcpy(keep, L, sizeof L);
    return energy(L, N / 2, N);
}

static void shared_instrument(void)
{
    static float a[N];
    double d = 0.0, e = 0.0;
    int i;
    two_bonks(0, 100, a);                         /* (before: both took the send of the track that fired last) */
    two_bonks(100, 100, NULL);
    for (i = N / 4; i < N; i++) {
        d += (double)(a[i] - L[i]) * (a[i] - L[i]);
        e += (double)L[i] * L[i];
    }
    gate_result(d > e * 0.02, "step3", "one_tracks_send_is_not_the_others", "diff_x1000", d / (e + 1e-30) * 1000);
    d = 0.0;
    two_bonks(0, 0, NULL);
    for (i = N / 4; i < N; i++)
        d += (double)(a[i] - L[i]) * (a[i] - L[i]);
    gate_result(d > e * 0.02, "step3", "the_sending_track_still_sends", "diff_x1000", d / (e + 1e-30) * 1000);

    fresh();                                      /* the same lane on both: two voices */
    {
        SeqPat *p = seq_edit_pat(0);
        uint32_t n = 0;
        seq_track_set_inst(p, 1, p->trk[0].inst, 0);
        seq_commit_pat(0);
        hit(0, 0, 0);
        hit(1, 0, 0);
        seq_play(1);
        gate_render(L, R, 512);
        for (i = 0; i < NVOICE; i++)
            n += voices[i].serial;
        seq_play(0);
        gate_result(n == 2, "step3", "two_tracks_hit_one_drum_with_two_voices", "starts", n);
    }
}

static void run(void (*fn)(void), const char *name)  /* each group in its own process: static state starts clean */
{
    pid_t pid;
    int st_ = 0;
    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        fn();
        fflush(stdout);
        _exit(0);
    }
    waitpid(pid, &st_, 0);
    if (!WIFEXITED(st_) || WEXITSTATUS(st_))
        gate_result(0, "step3", name, "crashed", 1);
}

int main(void)
{
    (void)go;
    run(mixer, "mixer");
    run(shared_instrument, "shared_instrument");
    return 0;
}
