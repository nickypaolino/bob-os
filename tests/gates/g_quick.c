/* Gate: the small sequencer defects of docs/rebuild/REVIEW_OPUS.md section 1 (D2, D3, D5, D8, D10).
 * Each check starts from h1_init. */
#include <sys/wait.h>
#include <unistd.h>
#include "gate_common.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"

static void frames(uint32_t n)                   /* sound, no panel */
{
    gate_render(NULL, NULL, n);
}

static int gated(int note)
{
    int i, n = 0;
    for (i = 0; i < NVOICE; i++)
        n += voices[i].stage && voices[i].gate && voices[i].note == note;
    return n;
}

/* D2: the sequencer runs at the device TEMPO, gate lengths with it */
static void tempo(void)
{
    SeqPat *p;
    SeqStep *s;
    uint32_t tick;
    int held, gone;
    h1_init(SRATE);
    st.glo[0] = 60;
    p = seq_edit_pat(0);
    s = seq_step_get_mut(p, 3, 0);
    s->flags = SQF_NOTE; s->d.notes[0] = 61; s->len = 4;   /* one step: 250 ms at 60 BPM */
    seq_commit_pat(0);
    seq_play(1);
    frames(SRATE * 18 / 100);
    held = gated(60);
    frames(SRATE * 14 / 100);
    gone = !gated(60);
    frames(SRATE - SRATE * 32 / 100);
    tick = seq_master_tick();                              /* 96 a second at 60 BPM */
    seq_play(0);
    gate_result(tick >= 95 && tick <= 98, "quick", "clock_follows_tempo", "ticks_in_1s_at_60bpm", tick);
    gate_result(held && gone, "quick", "gate_follows_tempo", "wrong", !held + !gone);
}

/* D3: every track plays its own full length, and a chain moves on after the longest one */
static uint32_t fired[SQ_NPAT][SQ_NTRK], first_b;
static uint64_t fired_steps[SQ_NTRK];
static void on_fire(const SeqFire *ev, void *ctx)
{
    (void)ctx;
    fired[ev->pat][ev->trk]++;
    fired_steps[ev->trk] |= 1ull << ev->step;
    if (ev->pat == 1 && !first_b) first_b = ev->master_tick;
}

static void put(uint8_t pat, int trk, int len, int spd, int step)
{
    SeqPat *p = seq_edit_pat(pat);
    SeqStep *s = seq_step_get_mut(p, (uint8_t)trk, (uint8_t)step);
    p->trk[trk].len = (uint8_t)len;
    p->trk[trk].speed = (uint8_t)spd;
    s->flags = SQF_NOTE; s->d.lane_mask = 1;
    seq_commit_pat(pat);
}

static void lengths(void)
{
    SeqChain *ch;
    int i;
    h1_init(SRATE);
    put(0, 0, 32, SQ_SPD_1, 16);
    for (i = 0; i < 16; i += 4) put(0, 1, 16, SQ_SPD_1_2, i);
    seq_play(1);
    seq_step_ticks(32 * 24, on_fire, NULL);
    seq_play(0);
    gate_result(fired[0][0] == 1, "quick", "len_32_plays_page_2", "missed", fired[0][0] != 1);
    gate_result(fired_steps[1] == 0x1111u && fired[0][1] == 4, "quick", "half_speed_plays_all_16", "steps_missed", __builtin_popcountll(0x1111u & ~fired_steps[1]));

    h1_init(SRATE);                                  /* A (32 steps long) then B */
    ch = seq_chain_work();
    seq_chain_clear(ch, 0);
    seq_chain_push(ch, 0);
    seq_chain_push(ch, 1);
    seq_chain_commit();
    put(0, 0, 32, SQ_SPD_1, 0);
    put(1, 0, 16, SQ_SPD_1, 0);
    memset(fired, 0, sizeof fired);
    first_b = 0;
    seq_play(1);
    seq_step_ticks(32 * 24 + 16 * 24, on_fire, NULL);
    seq_play(0);
    gate_result(first_b == 32 * 24, "quick", "chain_waits_for_the_longest_track", "b_starts_at_tick", first_b);
}

/* D5: EDIT held + a step key keeps the note on the step; only an empty step becomes lock-only */
static void panel(int frames_n)                  /* sound and frames, so that the panel is read */
{
    static uint32_t ms = 5000;
    static int32_t out[512];
    int i;
    for (i = 0; i < frames_n; i++) {
        h1_render(out, 256);
        h1_frame(ms += 17);
    }
}
static void press(int b) { h1_button(b, 1); panel(3); }
static void rel(int b) { h1_button(b, 0); panel(3); }
static void tap_b(int b) { press(b); rel(b); }
static void key_tap(int k) { h1_key(k, 1); panel(3); h1_key(k, 0); panel(3); }
/* (into the sequencer and grid REC on: it opens with REC off, and these write steps) */
/* (a player who starts on T1's instrument: entering picks the track holding the instrument in hand) */
static void enter_seq(void) { if (h1_instrument() == 0 && !ui_seq_mode()) h1_control_set(H1_ENC_PRESET, 6); tap_b(H1_BTN_SEQ); tap_b(H1_BTN_REC); }

static void edit_hold(void)
{
    const SeqStep *a, *b;
    int kept, locked;
    h1_init(SRATE);
    panel(50);
    enter_seq();
    key_tap(0);                                   /* step 1: the kick */
    press(H1_BTN_EDIT);
    key_tap(0);
    rel(H1_BTN_EDIT);
    a = seq_step_get(seq_live_pat(0), 0, 0);
    kept = a && (a->flags & SQF_NOTE) && (a->d.lane_mask & 1u);
    tap_b(H1_BTN_HOME);                           /* (from the trig screen HOME goes back to the grid) */
    tap_b(H1_BTN_HOME);
    enter_seq();
    press(H1_BTN_EDIT);
    key_tap(2);                                   /* step 2, empty */
    rel(H1_BTN_EDIT);
    b = seq_step_get(seq_live_pat(0), 0, 1);
    locked = b && b->flags == SQF_LOCK;
    gate_result(kept, "quick", "edit_hold_keeps_the_note", "lost", !kept);
    gate_result(locked, "quick", "edit_hold_locks_an_empty_step", "wrong", !locked);
}

/* D8: stopped, the sequencer's track sends are off what the hand plays; the next start puts them back.
 * Each run is a fresh process (fx.c keeps its buffers in statics). */
enum { R_HAND, R_AGAIN, R_KNOB };
static double energy_of(uint32_t n)
{
    static float L[SRATE], R[SRATE];
    double e = 0;
    uint32_t i;
    gate_render(L, R, n);
    for (i = 0; i < n; i++) e += L[i] * L[i] + R[i] * R[i];
    return e;
}
static double hand_tail(void)                    /* a short note by hand, then what rings on after it */
{
    st.ip[0].fx[0] = st.ip[0].fx[2] = 0;
    eng_post_note(1, 60, 127, 0);
    frames(SRATE / 5);
    eng_post_note(0, 60, 0, 0);
    frames(SRATE / 2);
    return energy_of(SRATE);
}
static double sends_run(int what, int send)
{
    int fd[2], i;
    double e = -1.0;
    pid_t pid;
    fflush(stdout);
    if (pipe(fd)) return e;
    pid = fork();
    if (pid == 0) {
        gate_select(0, 0);                       /* COZY, the instrument of T5 */
        eng_rng = 0x2F6E2B1u;
        if (what == R_KNOB) {                    /* TRACKS, REV turned with the sequencer stopped (T1: the hand's bus) */
            panel(50);
            enter_seq();
            tap_b(H1_BTN_SEL);
            if (send) h1_encoder(H1_ENC_K3, 40);
            panel(10);
            tap_b(H1_BTN_HOME);
            panel(10);
            e = hand_tail();
        } else {
            SeqPat *p = seq_edit_pat(0);
            SeqStep *s = seq_step_get_mut(p, 4, 0);
            p->trk[4].rev_send = (uint8_t)send;
            s->flags = SQF_NOTE; s->d.notes[0] = 61; s->len = 4;
            seq_commit_pat(0);
            seq_play(1);
            frames(SRATE / 2);
            seq_play(0);
            for (i = 0; i < 12; i++) frames(SRATE);
            if (what == R_HAND)
                e = hand_tail();
            else {                               /* started again: the note carries its send */
                seq_play(1);
                frames(SRATE / 2);
                seq_play(0);
                e = energy_of(SRATE);
            }
        }
        if (write(fd[1], &e, sizeof e) != (ssize_t)sizeof e) _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &e, sizeof e) != (ssize_t)sizeof e) e = -1.0;
    close(fd[0]);
    waitpid(pid, NULL, 0);
    return e;
}

static void sends(void)
{
    double h0 = sends_run(R_HAND, 0), h8 = sends_run(R_HAND, 80);
    double a0 = sends_run(R_AGAIN, 0), a8 = sends_run(R_AGAIN, 80);
    double k0 = sends_run(R_KNOB, 0), k8 = sends_run(R_KNOB, 1);
    double hand = fabs(h8 - h0) / (h0 + 1e-9), knob = fabs(k8 - k0) / (k0 + 1e-9);
    gate_result(h0 >= 0 && h8 >= 0 && hand < 0.02, "quick", "stop_takes_sends_off_the_hand", "change_x1000", hand * 1000);
    gate_result(a0 >= 0 && a8 > a0 * 1.05 + 1e-6, "quick", "next_start_puts_sends_back", "missing", !(a8 > a0 * 1.05 + 1e-6));
    gate_result(k0 >= 0 && k8 >= 0 && knob < 0.02, "quick", "knob_while_stopped_leaves_the_hand_dry", "change_x1000", knob * 1000);
}

/* D1: old HOME LOOP/LAYERS retired — REC on HOME never starts a loop; PLAY on HOME toggles the new sequencer */
static void tap_rec(void) { h1_button(H1_BTN_REC, 1); panel(8); h1_button(H1_BTN_REC, 0); panel(8); }

static void loop_survives(void)
{
    SeqPat *p;
    SeqStep *s;
    int held, mine;
    h1_init(SRATE);
    panel(50);
    tap_rec();                                             /* must NOT arm/record old loop */
    h1_key(7, 1); panel(100); h1_key(7, 0); panel(8);
    tap_rec();
    panel(20);
    p = seq_edit_pat(0);
    s = seq_step_get_mut(p, 3, 0);
    s->flags = SQF_NOTE; s->d.notes[0] = 73; s->len = 64;  /* a long C5 of the sequencer's own */
    seq_commit_pat(0);
    h1_button(H1_BTN_PLAY, 1); panel(8); h1_button(H1_BTN_PLAY, 0); panel(20); /* PLAY on HOME starts new seq */
    held = gated(60);
    mine = gated(72);
    h1_button(H1_BTN_PLAY, 1); panel(8); h1_button(H1_BTN_PLAY, 0); panel(5);  /* PLAY on HOME stops new seq */
    gate_result(!held && !gated(60), "quick", "start_stops_the_old_loop", "held", held);
    gate_result(mine && !gated(72), "quick", "stop_releases_the_sequencer_note", "held", gated(72) + !mine);
}

int main(void)
{
    tempo();
    lengths();
    edit_hold();
    sends();
    loop_survives();
    return 0;
}
