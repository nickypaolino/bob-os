/* Gate: Phase 3 Step 3.6b — end-to-end audio integration of core/seq.c into core/synth.c:
 *   1. Multi-track BONK (drum pool) + LAVA (synth pool) groove renders audible, finite audio.
 *   2. Live vs Phase-3 sequencer PCM parity: same note at vel 127 hashes identically.
 *   3. Audio-level Euclid isolation: editing Euclid on T1 lane 3 while T1 is muted leaves
 *      the rendered PCM of T4 LAVA + T5 COZY 100% bit-identical. */
#include <sys/wait.h>
#include <unistd.h>
#include "gate_common.h"
#include "../../core/seq.h"

#define N (SRATE)
static float L[N], R[N];

static uint64_t render_parity(int use_seq)
{
    int fd[2];
    uint64_t h = 0;
    pid_t pid;
    fflush(stdout);
    if (pipe(fd)) return 0;
    pid = fork();
    if (pid == 0) {
        int i, f = -1;
        h1_init(SRATE);
        h1_control_set(H1_ENC_PRESET, 9);        /* LAVA (T4 default) */
        h1_control_set(H1_ENC_ALGO, 0);
        eng_rng = 0x2F6E2B1u;
        if (use_seq) {
            SeqPat *p = seq_edit_pat(0);
            SeqStep *stp;
            p->mlen = 16; p->bpm = 120;
            p->trk[3].len = 16; p->trk[3].inst = 9; p->trk[3].algo = 0;
            stp = seq_step_get_mut(p, 3, 0);
            stp->flags = SQF_NOTE; stp->d.notes[0] = 61; stp->vel = 127; stp->len = 16;
            seq_commit_pat(0);
            seq_play(1);
        } else {
            eng_post_note(1, 60, 127, 0);
        }
        gate_render(L, R, 12000);
        for (i = 0; i < 12000; i++)
            if (fabsf(L[i]) > 1e-7f || fabsf(R[i]) > 1e-7f) { f = i; break; }
        if (f >= 0 && f + 4096 <= 12000) {
            uint64_t x = 14695981039346656037ull;
            x = fnv(L + f, 4096 * sizeof(float), x);
            x = fnv(R + f, 4096 * sizeof(float), x);
            h = x;
        }
        if (write(fd[1], &h, sizeof h) != (ssize_t)sizeof h) _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &h, sizeof h) != (ssize_t)sizeof h) h = 0;
    close(fd[0]);
    waitpid(pid, NULL, 0);
    return h;
}

static uint64_t render_iso_audio(int edit_t1)
{
    int fd[2];
    uint64_t h = 0;
    pid_t pid;
    fflush(stdout);
    if (pipe(fd)) return 0;
    pid = fork();
    if (pid == 0) {
        SeqPat *p;
        uint64_t x = 14695981039346656037ull;
        h1_init(SRATE);
        eng_rng = 0x2F6E2B1u;
        p = seq_edit_pat(0);
        p->mlen = 16; p->bpm = 120;
        p->trk[0].mute = 1;                      /* T1 muted: editing T1 must not change T4+T5 PCM */
        seq_euclid_apply(p, 0, 0, 0, 4, 16, 0, 100, 0);
        seq_euclid_apply(p, 0, 3, 0, 5, 16, 0, 100, 48);
        seq_euclid_apply(p, 0, 4, 0, 3, 16, 2, 100, 60);
        if (edit_t1)
            seq_euclid_apply(p, 0, 0, 3, 11, 16, 1, 100, 0);
        seq_commit_pat(0);
        seq_play(1);
        gate_render(L, R, N);
        x = fnv(L, N * sizeof(float), x);
        x = fnv(R, N * sizeof(float), x);
        h = x;
        if (write(fd[1], &h, sizeof h) != (ssize_t)sizeof h) _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &h, sizeof h) != (ssize_t)sizeof h) h = 0;
    close(fd[0]);
    waitpid(pid, NULL, 0);
    return h;
}

int main(void)
{
    /* 1. Multi-track BONK + LAVA groove renders finite, audible audio */
    {
        SeqPat *p;
        double pk = 0.0;
        int i, nan = 0;
        h1_init(SRATE);
        p = seq_edit_pat(0);
        p->mlen = 16; p->bpm = 124;
        seq_euclid_apply(p, 0, 0, 0, 4, 16, 0, 100, 0);   /* T1 BONK 4-on-the-floor */
        seq_euclid_apply(p, 0, 3, 0, 5, 16, 0, 100, 48);  /* T4 LAVA bass */
        seq_commit_pat(0);
        seq_play(1);
        gate_render(L, R, N);
        seq_play(0);
        for (i = 0; i < N; i++) {
            double a = fabs(L[i]), b = fabs(R[i]);
            if (!isfinite(a) || !isfinite(b)) { nan++; continue; }
            if (a > pk) pk = a;
            if (b > pk) pk = b;
        }
        gate_result(nan == 0 && pk > 0.05 && pk <= CEIL + 1e-5, "seq_audio", "multitrack_groove_renders", "peak_FS", pk);
    }

    /* 2. Live vs Phase-3 sequencer PCM parity */
    {
        uint64_t a = render_parity(0), b = render_parity(1);
        gate_result(a != 0 && a == b, "seq_audio", "live_vs_phase3_seq_parity", "mismatch", a == b ? 0 : 1);
    }

    /* 3. Audio-level Euclid isolation across tracks */
    {
        uint64_t a = render_iso_audio(0), b = render_iso_audio(1);
        gate_result(a != 0 && a == b, "seq_audio", "euclid_audio_track_isolation", "mismatch", a == b ? 0 : 1);
    }

    /* 4. Stop mid-note: a held sequencer note lets go when the sequencer stops (no stuck voice). Compared with the
     * same note played and released by hand at the same moment: LAVA's own release tail is long, a stuck note never
     * decays, so after 3 s the stopped sequencer note must be no louder than the hand-released one (plus a margin). */
    {
        double tail[2];
        int mode, i;
        for (mode = 0; mode < 2; mode++) {
            SeqPat *p;
            SeqStep *stp;
            double t = 0.0;
            h1_init(SRATE);
            h1_control_set(H1_ENC_PRESET, 9);
            h1_control_set(H1_ENC_ALGO, 0);
            eng_rng = 0x2F6E2B1u;
            if (mode == 0) {
                p = seq_edit_pat(0);
                p->mlen = 16; p->bpm = 120;
                p->trk[3].len = 16; p->trk[3].inst = 9; p->trk[3].algo = 0;
                stp = seq_step_get_mut(p, 3, 0);
                stp->flags = SQF_NOTE; stp->d.notes[0] = 49; stp->vel = 127; stp->len = 64;   /* a 2 s gate */
                seq_commit_pat(0);
                seq_play(1);
                gate_render(L, R, SRATE / 4);     /* 0.25 s in: the note is held */
                seq_play(0);                      /* stop mid-note */
            } else {
                eng_post_note(1, 48, 127, 0);
                gate_render(L, R, SRATE / 4);
                eng_post_note(0, 48, 0, 0);
            }
            gate_render(L, R, N);
            gate_render(L, R, N);
            gate_render(L, R, N);                 /* 3 s after the stop */
            for (i = N - SRATE / 4; i < N; i++) {
                double a = fabs(L[i]), b = fabs(R[i]);
                if (a > t) t = a;
                if (b > t) t = b;
            }
            tail[mode] = t;
        }
        gate_result(tail[0] <= tail[1] * 1.5 + 1e-4, "seq_audio", "stop_mid_note_releases", "tail_peak", tail[0]);
        printf("INFO seq_audio:stop_mid_note_control hand_released_tail=%g\n", tail[1]);
    }

    return 0;
}
