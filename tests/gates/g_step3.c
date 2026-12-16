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
    go(20);                                       /* (frames: a tap is timed by them) */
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

static void press(int b) { h1_button(b, 1); go(3); }
static void rel(int b) { h1_button(b, 0); go(3); }
static void tap_b(int b) { press(b); rel(b); }
static void key_tap(int k) { h1_key(k, 1); go(3); h1_key(k, 0); go(3); }
static void enter_seq(void) { tap_b(H1_BTN_SEQ); tap_b(H1_BTN_SEQ); }
static const int WK[8] = {0, 2, 4, 6, 7, 9, 11, 12};
static void pick(int t) { tap_b(H1_BTN_SEL); key_tap(WK[t]); tap_b(H1_BTN_SEL); }
static int differs(const float *a, const float *b, int from, int to)   /* a's difference from b, in thousandths of b */
{
    double d = 0.0, e = 0.0;
    int i;
    for (i = from; i < to; i++) {
        d += (double)(a[i] - b[i]) * (a[i] - b[i]);
        e += (double)b[i] * b[i];
    }
    return (int)(d / (e + 1e-30) * 1000.0);
}

static int crossings(const float *x, int from, int to)   /* a low note's pitch: how often it changes sign */
{
    float lp = 0.0f, was = 0.0f;
    int i, n = 0;
    for (i = 0; i < to; i++) {
        lp += (x[i] - lp) * 0.04f;
        if (i >= from && ((lp > 0.0f) != (was > 0.0f)))
            n++;
        was = lp;
    }
    return n;
}

/* ---- 3.2: a track's sound, a drum lane's sound ------------------------------------------- */
static void sounds(void)
{
    static float ref[N], kick_ref[N];
    const SeqPat *p;
    uint8_t before;
    int i;

    fresh();
    hit(0, 0, 0);                                 /* T1 kick, step 1 */
    hit(0, 7, 2);                                 /* T1 snare, step 8: 0.875 s */
    render_play();
    memcpy(ref, L, sizeof L);

    fresh();                                      /* the kick's tone, from the SOUND page */
    hit(0, 0, 0);
    hit(0, 7, 2);
    enter_seq();
    before = KNOBS(seq_live_pat(0)->trk[0].inst, 0)[0];
    tap_b(H1_BTN_EDIT);
    gate_result(ui_seq_mode() == UISQ_SOUND, "step3", "edit_tap_opens_the_sound_page", "mode", ui_seq_mode());
    h1_encoder(H1_ENC_K1, 15);                    /* TUNE */
    p = seq_live_pat(0);
    gate_result(seq_sound_get(p, 0, 0) != NULL && KNOBS(p->trk[0].inst, 0)[0] == before, "step3",
                "the_sound_is_the_lanes_not_the_instruments", "tune", seq_sound_get(p, 0, 0) ? seq_sound_get(p, 0, 0)[0] : -1);
    tap_b(H1_BTN_EDIT);
    gate_result(ui_seq_mode() == UISQ_GRID, "step3", "edit_tap_goes_back_to_the_grid", "mode", ui_seq_mode());
    tap_b(H1_BTN_HOME);
    go(400);
    render_play();
    memcpy(kick_ref, L, sizeof L);
    gate_result(crossings(kick_ref, N / 50, N / 4) > crossings(ref, N / 50, N / 4) * 6 / 5, "step3", "the_kicks_tone_changes",
                "crossings", crossings(kick_ref, N / 50, N / 4));
    {                                             /* (noise: compared by level, not sample by sample) */
        double r_ = energy(kick_ref, N * 7 / 8, N) / (energy(ref, N * 7 / 8, N) + 1e-30);
        gate_result(r_ > 0.8 && r_ < 1.25, "step3", "the_snare_keeps_its_tone", "ratio_x1000", r_ * 1000);
    }

    fresh();                                      /* a synth track: its own knobs, the hand's untouched */
    hit(3, 0, 48);
    render_play();
    memcpy(ref, L, sizeof L);
    fresh();
    hit(3, 0, 48);
    {
        SeqPat *w = seq_edit_pat(0);
        uint8_t k[4] = {100, 100, 0, 100}, i2;
        for (i2 = 0; i2 < 4; i2++) k[i2] = (uint8_t)(100 - KNOBS(w->trk[3].inst, 0)[i2]);
        seq_sound_mut(w, 3, SQ_SOUND_TRACK, k);
        seq_commit_pat(0);
    }
    render_play();
    gate_result(differs(L, ref, 0, N / 4) > 100, "step3", "a_synth_tracks_sound_is_heard", "diff_x1000", differs(L, ref, 0, N / 4));

    fresh();                                      /* the pool says when it is full */
    {
        SeqPat *w = seq_edit_pat(0);
        uint8_t k[4] = {1, 2, 3, 4};
        for (i = 0; i < SQ_NSOUND; i++)
            seq_sound_mut(w, (uint8_t)(i / 12), (uint8_t)(i % 12), k);
        gate_result(seq_sound_mut(w, 7, 5, k) == NULL, "step3", "sounds_full_is_said", "used", SQ_NSOUND);
        seq_track_set_inst(w, 0, w->trk[0].inst, 1);
        gate_result(seq_sound_get(w, 0, 0) == NULL, "step3", "another_algorithm_drops_the_tracks_sounds", "has", seq_sound_get(w, 0, 0) != 0);
    }
}

/* ---- 3.3: locks -------------------------------------------------------------------------- */
static void locks(void)
{
    static float ref[N];
    const SeqPat *p;
    uint8_t v = 0;
    int i, n;

    fresh();                                      /* two kicks; the second locked in pitch */
    hit(0, 0, 0);
    hit(0, 4, 0);
    render_play();
    memcpy(ref, L, sizeof L);
    fresh();
    hit(0, 0, 0);
    hit(0, 4, 0);
    {
        SeqPat *w = seq_edit_pat(0);
        seq_lock_set(w, 0, 4, 0, 100);
        seq_commit_pat(0);
    }
    render_play();
    gate_result(crossings(L, N / 2 + N / 50, N * 3 / 4) > crossings(ref, N / 2 + N / 50, N * 3 / 4) * 6 / 5, "step3",
                "a_lock_changes_its_step", "crossings", crossings(L, N / 2 + N / 50, N * 3 / 4));
    {
        int was = crossings(ref, N / 50, N / 4), is = crossings(L, N / 50, N / 4);
        gate_result(is >= was - 2 && is <= was + 2, "step3", "and_not_the_step_before", "crossings_off", is - was);
    }

    fresh();                                      /* hold a step, turn a knob */
    enter_seq();
    key_tap(0);                                   /* step 1: the kick */
    h1_key(0, 1); go(3);
    h1_encoder(H1_ENC_K1, 10);
    h1_key(0, 0); go(3);
    p = seq_live_pat(0);
    gate_result(seq_lock_get(p, 0, 0, 0, &v) && v == KNOBS(p->trk[0].inst, 0)[0] + 20 && p->trk[0].len == 16 &&
                seq_step_get(p, 0, 0) && (seq_step_get(p, 0, 0)->flags & SQF_NOTE), "step3", "hold_step_turn_knob_locks_it", "val", v);
    key_tap(4);                                   /* step 3 put in, and tapped out again */
    key_tap(4);
    gate_result(seq_step_get(seq_live_pat(0), 0, 2) == NULL, "step3", "a_tap_still_takes_a_step_out", "used", seq_live_pat(0)->step_used);
    h1_key(0, 1); go(150); h1_key(0, 0); go(3);   /* held a second and let go: a look */
    gate_result(seq_step_get(seq_live_pat(0), 0, 0) != NULL, "step3", "a_held_step_is_not_taken_out", "used", seq_live_pat(0)->step_used);
    h1_key(0, 1); go(3);
    tap_b(H1_BTN_EDIT);
    h1_key(0, 0); go(3);
    p = seq_live_pat(0);
    gate_result(!seq_lock_get(p, 0, 0, 0, &v) && seq_step_get(p, 0, 0) && p->lock_used == 0 && ui_seq_mode() == UISQ_GRID,
                "step3", "edit_on_a_held_step_clears_its_locks", "used", p->lock_used);

    h1_key(0, 1); go(3);                          /* the pool runs out: said */
    for (i = 0; i < SQ_NLOCKS; i++) {
        SeqPat *w = seq_edit_pat(0);
        seq_lock_set(w, 3, (uint8_t)(i / 4), (uint8_t)(i % 4), 1);
        seq_commit_pat(0);
    }
    h1_encoder(H1_ENC_K2, 1);
    h1_key(0, 0); go(3);
    gate_result(!strcmp(h1_toast_now(), "LOCKS FULL"), "step3", "locks_full_is_said", "used", seq_live_pat(0)->lock_used);

    fresh();                                      /* LIVE REC: the knob is written as the steps pass */
    enter_seq();
    tap_b(H1_BTN_PLAY);
    press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC);
    go(40);
    h1_encoder(H1_ENC_K3, 5);
    for (i = 0; i < 30; i++)
        go(1);
    go(100);
    p = seq_live_pat(0);
    for (i = 0, n = 0; i < 16; i++)
        n += seq_lock_get(p, 0, (uint8_t)i, 2, &v);
    gate_result(n >= 1 && n <= 4 && p->trk[0].len == 16 && seq_sound_get(p, 0, 0) == NULL, "step3", "live_rec_captures_a_knob", "steps", n);
}

/* ---- 3.4: slides, conditions, swing and microtiming ---------------------------------------- */
static int onset(int swing, int micro, int step)
{
    SeqPat *w;
    int i;
    fresh();
    hit(0, (uint8_t)step, 6);
    w = seq_edit_pat(0);
    w->swing = (uint8_t)swing;
    seq_step_get_mut(w, 0, (uint8_t)step)->micro = (int8_t)micro;
    seq_commit_pat(0);
    seq_play(1);
    for (i = 0; i < N; i += 32) {                 /* the block the note starts in */
        int v;
        gate_render(L, R, 32);
        for (v = 0; v < NVOICE; v++)
            if (voices[v].serial) {
                seq_play(0);
                return i;
            }
    }
    return -1;
}

static void slides_and_time(void)
{
    f32 first = 0.0f, later = 0.0f;
    int i, t, on, swung, early, late, tick = SRATE * 60 / 120 / 96;

    for (on = 0; on < 2; on++) {
        SeqPat *w;
        fresh();
        hit(3, 0, 36);
        hit(3, 1, 60);
        w = seq_edit_pat(0);
        if (on)
            seq_step_get_mut(w, 3, 1)->flags |= SQF_SLIDE;
        seq_commit_pat(0);
        st.keys[2] = 0;                           /* GLIDE off, as it comes */
        seq_play(1);
        gate_render(L, R, SRATE / 8 + SRATE / 100);   /* 10 ms into step 2 */
        for (t = -1, i = 0; i < NVOICE; i++)
            if (voices[i].stage && voices[i].note == 60)
                t = i;
        if (on) {
            first = t >= 0 ? voices[t].pitch : 0.0f;
            gate_render(L, R, SRATE / 8);
            later = t >= 0 ? voices[t].pitch : 0.0f;
        } else
            gate_result(t >= 0 && voices[t].pitch == 60.0f, "step3", "no_slide_starts_on_its_note", "pitch", t >= 0 ? voices[t].pitch : -1);
        seq_play(0);
    }
    gate_result(first > 36.0f && first < 55.0f, "step3", "a_slide_is_still_on_its_way_10ms_in", "pitch", first);
    gate_result(later > 58.0f, "step3", "and_there_by_the_end_of_the_step", "pitch", later);

    on = onset(50, 0, 1);
    swung = onset(66, 0, 1);
    early = onset(50, -12, 1);
    late = onset(50, 12, 1);
    printf("INFO step3:onsets plain=%d swung=%d early=%d late=%d\n", on, swung, early, late);
    gate_result(abs(swung - on - 8 * tick) < tick, "step3", "swing_66_delays_the_off_step_a_third", "frames", swung - on);
    gate_result(abs(on - early - 12 * tick) < tick, "step3", "microtiming_minus_12_is_half_a_step_early", "frames", on - early);
    gate_result(abs(late - on - 12 * tick) < tick, "step3", "microtiming_plus_12_is_half_a_step_late", "frames", late - on);

    fresh();                                      /* conditions, from the trig screen */
    enter_seq();
    key_tap(0);
    press(H1_BTN_EDIT); key_tap(0); rel(H1_BTN_EDIT);
    tap_b(H1_BTN_EDIT);                           /* its second page */
    h1_encoder(H1_ENC_K1, 1);
    gate_result(seq_step_get(seq_live_pat(0), 0, 0)->cond == SQC_FILL, "step3", "k1_sets_the_condition", "cond",
                seq_step_get(seq_live_pat(0), 0, 0)->cond);
    h1_encoder(H1_ENC_K1, 40);
    gate_result(seq_step_get(seq_live_pat(0), 0, 0)->cond == SQC_RATIO(8, 8), "step3", "the_list_ends_at_8_of_8", "cond",
                seq_step_get(seq_live_pat(0), 0, 0)->cond);
    h1_encoder(H1_ENC_K2, 1);
    gate_result(seq_step_get(seq_live_pat(0), 0, 0)->flags & SQF_SLIDE, "step3", "k2_sets_slide", "flags",
                seq_step_get(seq_live_pat(0), 0, 0)->flags);
    tap_b(H1_BTN_HOME);
    gate_result(ui_seq_mode() == UISQ_GRID, "step3", "home_leaves_the_trig_screen", "mode", ui_seq_mode());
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
    run(mixer, "mixer");
    run(shared_instrument, "shared_instrument");
    run(sounds, "sounds");
    run(locks, "locks");
    run(slides_and_time, "slides_and_time");
    return 0;
}
