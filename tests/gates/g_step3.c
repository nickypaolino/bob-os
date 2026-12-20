/* Gate: MASTER_PLAN step 3 in the engine and the sequencer's screens: a voice's own track (level, pan, sends),
 * the sound of a track and of a drum lane, p-locks, slides, trig conditions, swing and microtiming, FILL,
 * sidechain, tap tempo, undo, copy and paste. Each check fails on the tree before its feature. */
#include "gate_common.h"
#include "../../core/gfx.h"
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
    h1_control_set(H1_ENC_PRESET, 6);             /* (a player on T1's instrument: entering picks the track that holds it) */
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
/* (into the sequencer and grid REC on: it opens with REC off, and these write steps) */
/* (a player who starts on T1's instrument: entering picks the track holding the instrument in hand) */
static void enter_seq(void) { if (h1_instrument() == 0 && !ui_seq_mode()) h1_control_set(H1_ENC_PRESET, 6); tap_b(H1_BTN_SEQ); tap_b(H1_BTN_REC); }
static const int WK[8] = {0, 2, 4, 6, 7, 9, 11, 12};
static void pick(int t) { tap_b(H1_BTN_SEL); key_tap(WK[t]); tap_b(H1_BTN_HOME); }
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
    gate_result(ui_seq_mode() == UISQ_GRID, "step3", "grid_edits_the_lane_sound_directly", "mode", ui_seq_mode());
    h1_encoder(H1_ENC_K1, 15);                    /* TUNE */
    p = seq_live_pat(0);
    gate_result(seq_sound_get(p, 0, 0) != NULL && KNOBS(p->trk[0].inst, 0)[0] == before, "step3",
                "the_sound_is_the_lanes_not_the_instruments", "tune", seq_sound_get(p, 0, 0) ? seq_sound_get(p, 0, 0)[0] : -1);
    tap_b(H1_BTN_EDIT);                           /* TRIG (1st EDIT tap) */
    gate_result(ui_seq_mode() == UISQ_TRIG, "step3", "edit_tap_opens_trig", "mode", ui_seq_mode());
    tap_b(H1_BTN_EDIT);                           /* COND (2nd EDIT tap; the SOUND page is gone) */
    gate_result(ui_seq_mode() == UISQ_TRIG, "step3", "edit_tap_cycles_trig_cond", "mode", ui_seq_mode());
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
    gate_result(differs(L, ref, 0, N / 4) > 700, "step3", "a_synth_tracks_sound_is_heard", "diff_x1000", differs(L, ref, 0, N / 4));

    fresh();                                      /* the pool says when it is full */
    {
        SeqPat *w = seq_edit_pat(0);
        uint8_t k[4] = {1, 2, 3, 4};
        for (i = 0; i < SQ_NSOUND; i++)
            seq_sound_mut(w, (uint8_t)(i / 12), (uint8_t)(i % 12), k);
        gate_result(seq_sound_mut(w, 7, 5, k) == NULL, "step3", "sounds_full_is_said", "used", SQ_NSOUND);
        seq_track_set_inst(w, 0, w->trk[0].inst, 1);
        gate_result(seq_sound_get(w, 0, 0) != NULL, "step3", "another_algorithm_keeps_the_tracks_sounds", "has", seq_sound_get(w, 0, 0) != 0);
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
    h1_encoder(H1_ENC_K1, 10);                    /* fast turn (ad>=3 -> 4x accel: +40) */
    h1_key(0, 0); go(3);
    p = seq_live_pat(0);
    gate_result(seq_lock_get(p, 0, 0, 0, &v) && v == KNOBS(p->trk[0].inst, 0)[0] + 40 && p->trk[0].len == 16 &&
                seq_step_get(p, 0, 0) && (seq_step_get(p, 0, 0)->flags & SQF_NOTE), "step3", "hold_step_turn_knob_locks_it", "val", v);
    go(20);                                       /* >90 ms later: slow single click moves by 1 unit (not 2) */
    h1_key(0, 1); go(3);
    h1_encoder(H1_ENC_K1, 1);
    h1_key(0, 0); go(3);
    p = seq_live_pat(0);
    gate_result(seq_lock_get(p, 0, 0, 0, &v) && v == KNOBS(p->trk[0].inst, 0)[0] + 41,
                "step3", "slow_knob_click_moves_by_one", "val", v);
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

/* The sequencer's screens draw their words through here (run_gates.sh builds ui_seq.c so) */
static int text_bad, text_n;
static char text_first[80], text_all[2048];
f32 gate_text(f32 x, f32 y, const char *s, f32 size, f32 w, f32 a, int align);
f32 gate_text(f32 x, f32 y, const char *s, f32 size, f32 w, f32 a, int align)
{
    f32 tw = g_text_w(s, size), x0 = align == 1 ? x - tw * 0.5f : align == 2 ? x - tw : x;
    const char *q;
    int bad = x0 < 1.0f || x0 + tw > 239.0f || (align == 0 && y >= 24.0f && y <= 36.0f && x0 + tw > 189.0f);
    for (q = s; *q; q++)                          /* what the stroke font has */
        if (!((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') ||
              strchr(" -+./:%!?<>_=#", *q)))
            bad = 1;
    if (bad && !text_bad++)
        snprintf(text_first, sizeof text_first, "%s (%d..%d)", s, (int)x0, (int)(x0 + tw));
    text_n++;
    if (strlen(text_all) + strlen(s) + 2 < sizeof text_all) {
        strcat(text_all, s);
        strcat(text_all, "|");
    }
    return g_text(x, y, s, size, w, a, align);
}
static int shown(const char *s)
{
    text_all[0] = 0;
    go(2);
    return strstr(text_all, s) != NULL;
}

/* ---- the second review: one transport, hold REC, the echo and reverb, HOME, the words ------ */
static void transport(void)
{
    int i, n = 0;
    fresh();
    enter_seq();
    key_tap(0);
    tap_b(H1_BTN_PLAY);
    tap_b(H1_BTN_HOME);                           /* out, and it plays on */
    tap_b(H1_BTN_REC);
    gate_result(h1_toast_now()[0] == 0 && seq_playing(), "step3", "rec_at_home_is_silent_noop", "on", seq_playing());
    key_tap(12);
    go(300);
    {
        SeqInfo si;
        eng_seq_info(&si);
        gate_result(si.loop_state == LOOP_EMPTY && h1_loop_quiet(), "step3", "and_the_old_loop_does_not_record", "state", si.loop_state);
    }
    gate_result(seq_playing() && (h1_button_leds() >> H1_BTN_PLAY & 1u), "step3", "play_is_lit_at_home_while_it_plays", "leds", h1_button_leds());
    tap_b(H1_BTN_PLAY);
    go(5);
    gate_result(!seq_playing() && h1_loop_quiet(), "step3", "play_at_home_stops_the_sequencer", "playing", seq_playing());

    fresh();                                      /* the lights: what REC means */
    enter_seq();
    tap_b(H1_BTN_REC);                            /* (the helper had it on: off again) */
    for (i = 0; i < 60; i++) { go(1); n += h1_button_leds() >> H1_BTN_REC & 1u; }
    gate_result(n == 0, "step3", "keys_only_rec_is_dark", "frames_lit", n);
    tap_b(H1_BTN_REC);
    for (i = 0, n = 0; i < 60; i++) { go(1); n += h1_button_leds() >> H1_BTN_REC & 1u; }
    gate_result(n == 60, "step3", "grid_rec_is_solid", "frames_lit", n);
    press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC);
    for (i = 0, n = 0; i < 120; i++) { go(1); n += h1_button_leds() >> H1_BTN_REC & 1u; }
    gate_result(n > 30 && n < 90, "step3", "armed_and_live_blink", "frames_lit", n);
}

static void hold_rec(void)
{
    const SeqPat *p;
    int i, before;
    fresh();
    tap_b(H1_BTN_SEQ);          /* as it comes: REC off */
    gate_result(ui_seq_rec() == 0, "step3", "it_opens_with_rec_off", "rec", ui_seq_rec());
    tap_b(H1_BTN_SEL); key_tap(6); tap_b(H1_BTN_HOME);     /* T4, a synth: a drum track writes steps without REC */
    key_tap(0); key_tap(4); key_tap(9);
    gate_result(seq_live_pat(0)->step_used == 0, "step3", "keys_play_and_write_nothing", "steps", seq_live_pat(0)->step_used);
    tap_b(H1_BTN_SEL); key_tap(0); tap_b(H1_BTN_HOME);      /* back to T1 */
    tap_b(H1_BTN_REC);
    for (i = 0; i < 4; i++)
        key_tap(i * 2 < 3 ? i * 2 : i * 2);
    before = seq_live_pat(0)->step_used;
    /* Single REC hold NEVER clears and NEVER shows CLEAR BD bar (zero conflict with REC+PLAY live record) */
    press(H1_BTN_REC);
    go(160);
    gate_result(seq_live_pat(0)->step_used == before && !shown("CLEAR BD"), "step3", "single_rec_hold_never_clears", "steps", seq_live_pat(0)->step_used);
    tap_b(H1_BTN_PLAY);
    rel(H1_BTN_REC);
    gate_result(before == 4 && seq_live_pat(0)->step_used == before && ui_seq_rec() >= 2, "step3", "play_during_the_hold_keeps_the_notes", "steps", seq_live_pat(0)->step_used);
    tap_b(H1_BTN_REC);                            /* LIVE off again */
    go(80);                                       /* expire double-tap window */
    /* Double-tap & hold REC for 2.0 s shows CLEAR BD bar and clears at 2.0 s */
    tap_b(H1_BTN_REC);
    press(H1_BTN_REC); go(60);                    /* ~360 ms: bar shown, not yet cleared */
    gate_result(seq_live_pat(0)->step_used == before && shown("CLEAR BD"), "step3", "double_tap_hold_shows_clear_bar", "steps", seq_live_pat(0)->step_used);
    go(300); rel(H1_BTN_REC);                     /* past 2.0 s (360*6 = 2160 ms): cleared */
    gate_result(seq_live_pat(0)->step_used == 0, "step3", "double_tap_hold_2s_clears", "steps", seq_live_pat(0)->step_used);
    (void)p;
}

static void master_fx(void)
{
    static float a[N], b[N];
    uint8_t *m;
    int i, pass;
    double e[2];
    for (pass = 0; pass < 2; pass++) {            /* a COZY chord, stopped with T1 or T4 picked: the same tail */
        fresh();
        hit(3, 0, 60);
        {
            SeqPat *w = seq_edit_pat(0);
            seq_step_get_mut(w, 3, 0)->len = 8;
            seq_commit_pat(0);
        }
        st.ip[seq_live_pat(0)->trk[3].inst].fx[2] = 80;
        tap_b(H1_BTN_SEQ);
        pick(pass ? 3 : 0);
        st.ip[seq_live_pat(0)->trk[0].inst].fx[2] = 0;    /* (T1's own is dry, T4's is wet) */
        m = eng_master_fx();
        if (m)
            m[2] = 80;
        seq_play(1);
        gate_render(L, R, SRATE / 2);
        seq_play(0);
        go(2);
        gate_render(L, R, SRATE);
        e[pass] = energy(L, SRATE / 2, SRATE);
    }
    (void)a; (void)b; (void)i;
    gate_result(e[0] > 1e-9 && e[0] > e[1] * 0.8 && e[0] < e[1] * 1.25, "step3", "the_tail_after_stop_does_not_depend_on_the_track", "ratio_x1000", e[0] / (e[1] + 1e-30) * 1000);

    fresh();
    enter_seq();
    go(3);
    m = eng_master_fx();
    gate_result(m != NULL, "step3", "the_sequencer_has_its_own_echo_and_reverb", "on", m != NULL);
    tap_b(H1_BTN_FX);
    h1_encoder(H1_ENC_K3, 7);
    i = m ? m[2] : -1;
    gate_result(m && i != st.ip[st.inst].fx[2], "step3", "the_fx_page_turns_that_set_not_the_instruments", "space", i);
    tap_b(H1_BTN_SEQ);
    pick(4);
    go(3);
    gate_result(eng_master_fx() && eng_master_fx()[2] == i, "step3", "another_track_leaves_it", "space", eng_master_fx() ? eng_master_fx()[2] : -1);
}

static void home_and_words(void)
{
    static const char *const SCR[] = {"grid", "tracks", "sound", "trig", "euclid", "patterns"};
    int i, was, t;
    fresh();
    for (t = 0; t < 2; t++) {                     /* a drum track, then a synth track */
        fresh();
        enter_seq();
        if (t)
            pick(3);
        for (i = 1; i < 6; i++) {
            if (i == 1) tap_b(H1_BTN_SEL);
            else if (i == 2) tap_b(H1_BTN_EDIT);
            else if (i == 3) { press(H1_BTN_EDIT); key_tap(0); rel(H1_BTN_EDIT); }
            else if (i == 4) { press(H1_BTN_SEQ); tap_b(H1_BTN_ARP); rel(H1_BTN_SEQ); }
            else { tap_b(H1_BTN_SEQ); go(80); }
            go(3);
            was = ui_seq_mode();
            tap_b(H1_BTN_HOME);
            gate_result(was != UISQ_GRID && ui_seq_mode() == UISQ_GRID, "step3", "home_goes_back_to_the_grid", SCR[i], ui_seq_mode());
            if (i == 3) {                         /* B11 (4E / L14): on TRIG/COND a step key toggles and stays; EDIT returns to GRID */
                press(H1_BTN_EDIT); key_tap(0); rel(H1_BTN_EDIT);
                tap_b(H1_BTN_EDIT);               /* COND */
                go(3);
                key_tap(2);
                gate_result(ui_seq_mode() == UISQ_TRIG, "step3", "a_step_key_stays_on_the_trig_screen", "mode", ui_seq_mode());
                tap_b(H1_BTN_EDIT);               /* back to GRID */
            }
        }
        go(3);
        h1_key(0, 1); go(3); h1_key(0, 0); go(3);
        tap_b(H1_BTN_HOME);
        gate_result(ui_seq_mode() == UISQ_NONE, "step3", "home_on_the_grid_leaves", "mode", ui_seq_mode());
    }
    gate_result(text_n > 100 && !text_bad, "step3", "every_word_fits_and_has_its_letters", "bad", text_bad);
    if (text_bad)
        printf("INFO step3:first_bad_text %s\n", text_first);
}

/* ---- 3.2 again: two tracks on one instrument, each its own sound, at once ------------------ */
static void two_sounds(int trk_a, int note, const char *name)
{
    static float a[N], ar[N], b[N], br[N], plain[N];
    int pass;
    for (pass = 0; pass < 4; pass++) {            /* A alone with its sound, B alone plain, both, A alone plain */
        SeqPat *w;
        uint8_t k[4] = {90, 70, 40, 20};
        fresh();
        w = seq_edit_pat(0);
        seq_track_set_inst(w, (uint8_t)(trk_a + 1), w->trk[trk_a].inst, w->trk[trk_a].algo);
        seq_commit_pat(0);
        if (pass != 1) hit(trk_a, 0, note);
        if (pass != 0 && pass != 3) hit(trk_a + 1, 0, note);
        w = seq_edit_pat(0);
        w->trk[trk_a].pan = -50;
        w->trk[trk_a + 1].pan = 50;
        if (pass != 1) seq_step_get_mut(w, (uint8_t)trk_a, 0)->len = 12;
        if (pass != 0 && pass != 3) seq_step_get_mut(w, (uint8_t)(trk_a + 1), 0)->len = 12;
        if (pass != 3)
            seq_sound_mut(w, (uint8_t)trk_a, trk_a < 3 ? 0 : SQ_SOUND_TRACK, k);
        seq_commit_pat(0);
        render_play();
        if (pass == 0) memcpy(a, L, sizeof L);
        if (pass == 1) memcpy(b, R, sizeof R);
        if (pass == 3) memcpy(plain, L, sizeof L);
        if (pass == 2) { memcpy(ar, L, sizeof L); memcpy(br, R, sizeof R); }
    }
    pass = crossings(ar, N / 100, N / 4) - crossings(a, N / 100, N / 4);
    gate_result(abs(pass) <= 2 + crossings(a, N / 100, N / 4) / 20 && energy(ar, 0, N / 4) > energy(a, 0, N / 4) * 0.7 &&
                energy(ar, 0, N / 4) < energy(a, 0, N / 4) * 1.4, "step3", name, "first_track_off", pass);
    pass = crossings(br, N / 100, N / 4) - crossings(b, N / 100, N / 4);
    gate_result(abs(pass) <= 2 + crossings(b, N / 100, N / 4) / 20 && energy(br, 0, N / 4) > energy(b, 0, N / 4) * 0.7 &&
                energy(br, 0, N / 4) < energy(b, 0, N / 4) * 1.4 &&
                differs(a, b, 0, N / 4) > 50, "step3", name, "second_track_off", pass);
    gate_result(differs(a, plain, 0, N / 4) > 500, "step3", name, "its_sound_does_nothing_x1000", differs(a, plain, 0, N / 4));
}

static void same_instrument_two_sounds(void)
{
    two_sounds(0, 0, "two_drum_tracks_one_kit_each_its_own_kick");
    two_sounds(3, 48, "two_synth_tracks_one_instrument_each_its_own_sound");
}

/* ---- 3.5: FILL --------------------------------------------------------------------------- */
static int snare_sounds(void)                     /* a bar from the top: is step 13 (1.5 s) there */
{
    double e;
    seq_play(1);
    gate_render(L, R, SRATE * 7 / 4);
    e = energy(L, SRATE * 3 / 2, SRATE * 7 / 4);
    seq_play(0);
    go(10);
    gate_render(L, R, SRATE * 2);                 /* (the tails out) */
    return e > 10.0;                              /* (the kick's tail there is under 1) */
}
static void fill(void)
{
    int plain, held, i;
    fresh();
    hit(0, 0, 0);
    hit(0, 12, 2);
    {
        SeqPat *w = seq_edit_pat(0);
        seq_step_get_mut(w, 0, 12)->cond = SQC_FILL;
        seq_commit_pat(0);
    }
    tap_b(H1_BTN_SEQ);
    plain = snare_sounds();
    press(H1_BTN_ARP);                           /* quick tap (< 180 ms) must NOT fire FILL */
    gate_result(!shown("FILL"), "step3", "arp_quick_tap_never_triggers_fill", "shown", shown("FILL"));
    go(35);                                      /* hold >= 180 ms engages FILL */
    gate_result(shown("FILL"), "step3", "the_screen_says_fill", "shown", 0);
    held = snare_sounds();
    go(100);
    rel(H1_BTN_ARP);
    gate_result(!plain && held, "step3", "arp_held_plays_the_fill_steps", "hits", held * 10 + plain);
    gate_result(ui_page() != PG_ARP && ui_seq_active(), "step3", "a_held_arp_does_not_open_its_page", "page", ui_page());
    i = snare_sounds();
    gate_result(!i, "step3", "let_go_and_the_fill_is_over", "hits", i);
    tap_b(H1_BTN_ARP);
    gate_result(ui_page() == PG_ARP && ui_seq_away(), "step3", "a_tap_of_arp_still_opens_its_page", "page", ui_page());
}

/* ---- 3.6: undo, copy and paste ------------------------------------------------------------ */
static void rec_edit(void) { press(H1_BTN_REC); tap_b(H1_BTN_EDIT); rel(H1_BTN_REC); }
static const SeqStep *stp_at(int t, int s) { return seq_step_get(seq_live_pat(0), (uint8_t)t, (uint8_t)s); }

static void undo_and_copy(void)
{
    const SeqPat *p;
    uint8_t v = 0;
    int i;
    fresh();
    enter_seq();
    key_tap(0);
    key_tap(4);
    rec_edit();
    gate_result(stp_at(0, 0) && !stp_at(0, 2) && ui_seq_rec() == 1 && ui_seq_mode() == UISQ_GRID, "step3", "undo_takes_the_last_step_back", "rec", ui_seq_rec());
    rec_edit();
    gate_result(stp_at(0, 2) != NULL, "step3", "undo_again_puts_it_back", "there", stp_at(0, 2) != NULL);

    h1_key(0, 1); go(3);                          /* a held step's locks are one undo, however many turns */
    h1_encoder(H1_ENC_K1, 3);
    h1_encoder(H1_ENC_K2, 3);
    h1_encoder(H1_ENC_K1, 3);
    h1_key(0, 0); go(3);
    rec_edit();
    gate_result(!seq_lock_get(seq_live_pat(0), 0, 0, 0, &v) && !seq_lock_get(seq_live_pat(0), 0, 0, 1, &v) && stp_at(0, 0),
                "step3", "a_holds_locks_are_one_undo", "used", seq_live_pat(0)->lock_used);
    rec_edit();

    h1_key(0, 1); go(3);                          /* copy step 1 (its locks with it), paste on step 9 */
    tap_b(H1_BTN_OCTDN);
    h1_key(0, 0); go(3);
    h1_key(14, 1); go(3);
    tap_b(H1_BTN_OCTUP);
    h1_key(14, 0); go(3);
    p = seq_live_pat(0);
    gate_result(stp_at(0, 0) && stp_at(0, 8) && stp_at(0, 8)->d.lane_mask == stp_at(0, 0)->d.lane_mask &&
                seq_lock_get(p, 0, 8, 0, &v) && seq_lock_get(p, 0, 8, 1, &v), "step3", "a_step_copies_with_its_locks", "locks", p->lock_used);
    rec_edit();
    gate_result(!stp_at(0, 8), "step3", "a_paste_can_be_undone", "there", stp_at(0, 8) != NULL);

    tap_b(H1_BTN_SEL);                            /* T1's track onto T7: two BONK tracks */
    tap_b(H1_BTN_OCTDN);
    key_tap(WK[6]);
    tap_b(H1_BTN_OCTUP);
    p = seq_live_pat(0);
    gate_result(p->trk[6].inst == p->trk[0].inst && p->trk[6].is_drum && stp_at(6, 0) && stp_at(6, 2) && seq_lock_get(p, 6, 0, 0, &v),
                "step3", "a_track_copies_to_another", "inst", p->trk[6].inst);
    rec_edit();
    gate_result(!stp_at(6, 0), "step3", "a_track_paste_can_be_undone", "there", stp_at(6, 0) != NULL);
    tap_b(H1_BTN_HOME);

    key_tap(WK[0]);                               /* a run of turns on LEN is one undo (track back to T1 first) */
    tap_b(H1_BTN_SEL); key_tap(0); tap_b(H1_BTN_HOME);
    i = seq_live_pat(0)->trk[0].len;
    for (v = 0; v < 5; v++)
        h1_encoder(H1_ENC_K1, -1);
    rec_edit();
    gate_result(seq_live_pat(0)->trk[0].len == i, "step3", "a_run_of_turns_is_one_undo", "len", seq_live_pat(0)->trk[0].len);
}

/* ---- 3.7: the sidechain screen ------------------------------------------------------------ */
static double pad_after_kick(void)               /* T4's chord, right after T1's kick */
{
    render_play();
    return energy(L, N / 100 * 12, N / 100 * 22);
}
static void sidechain(void)
{
    double plain = 0, ducked;
    int pass;
    for (pass = 0; pass < 2; pass++) {
        SeqPat *w;
        fresh();
        hit(0, 0, 0);
        hit(3, 0, 60);
        w = seq_edit_pat(0);
        seq_step_get_mut(w, 3, 0)->len = 16;
        seq_commit_pat(0);
        tap_b(H1_BTN_SEQ);
        tap_b(H1_BTN_SEL);
        tap_b(H1_BTN_EDIT);
        if (pass) {
            gate_result(ui_seq_mode() == UISQ_SIDE, "step3", "edit_tap_on_tracks_opens_the_sidechain", "mode", ui_seq_mode());
            h1_encoder(H1_ENC_K1, -20);           /* -40 dB (from -20 dB default) */
            h1_encoder(H1_ENC_K2, 16);            /* 20:1 */
            h1_encoder(H1_ENC_K3, 30);            /* 420 ms */
            h1_encoder(H1_ENC_K4, 60);            /* 100 % */
            gate_result(shown("-40DB") && shown("100%") && shown("20:1"), "step3", "the_sidechain_screen_shows_its_numbers", "mix", seq_chain_work()->sc[3]);
        }
        tap_b(H1_BTN_EDIT);
        if (pass)
            gate_result(ui_seq_mode() == UISQ_TRACKS, "step3", "edit_tap_goes_back_to_tracks", "mode", ui_seq_mode());
        render_play();
        ducked = energy(L, N / 100 * 35, N / 100 * 55); /* 0.35..0.55 s: T1 kick tail settled while 420 ms release still ducks T4 */
        if (!pass)
            plain = ducked;
    }
    gate_result(ducked < plain * 0.6, "step3", "the_kick_ducks_the_mix", "ratio_x1000", ducked / (plain + 1e-30) * 1000);
}

/* ---- 3.8: tap tempo (B6 / L10: hold GLO + tap any key; hold GLO alone = nothing) ---------- */
static void taps(int n, int ms)                   /* hold GLO, n key taps ms apart */
{
    int i;
    press(H1_BTN_GLO);
    for (i = 0; i < n; i++) {
        h1_key(0, 1); go(1); h1_key(0, 0);
        if (i + 1 < n)
            go(ms / 6 - 1);
    }
    rel(H1_BTN_GLO);
}
static void tap_tempo(void)
{
    int in_seq;
    for (in_seq = 0; in_seq < 2; in_seq++) {
        uint8_t click_before;
        fresh();
        if (in_seq)
            tap_b(H1_BTN_SEQ);
        go(400);
        tap_b(H1_BTN_GLO); go(10); tap_b(H1_BTN_GLO);
        gate_result(st.glo[0] == 120 && ui_page() == PG_PLAY, "step3", "two_taps_of_glo_cycle_to_play", "page", ui_page());
        tap_b(H1_BTN_HOME);
        go(400);
        taps(4, 600);
        gate_result(abs((int)st.glo[0] - 100) <= 3 && ui_page() == PG_HOME, "step3", "tapping_glo_sets_the_tempo", "tempo", st.glo[0]);
        gate_result(!seq_step_get(seq_live_pat(0), 0, 0), "step3", "hold_glo_key_taps_write_no_step", "step0", seq_step_get(seq_live_pat(0), 0, 0) != NULL);
        go(400);
        st.glo[0] = 120;
        taps(1, 600); go(400); taps(1, 600); go(400); taps(1, 600);
        gate_result(st.glo[0] == 120, "step3", "slow_taps_leave_the_tempo", "tempo", st.glo[0]);
        /* hold GLO alone for 2 s: does not toggle CLICK and does not open GLO */
        click_before = st.seq[5];
        press(H1_BTN_GLO); go(340); rel(H1_BTN_GLO);
        gate_result(st.seq[5] == click_before && ui_page() == PG_HOME, "step3", "hold_glo_alone_does_nothing", "click", st.seq[5]);
    }
}

/* ---- 4: the SONGS screen ------------------------------------------------------------------ */
static uint8_t st_obj[SQ_STORE_OBJS][3840];
static int st_len[SQ_STORE_OBJS], st_writes;
static int st_rd(uint32_t o, void *dst, uint32_t max)
{
    int n = st_len[o] > (int)max ? (int)max : st_len[o];
    if (n <= 0)
        return -1;
    memcpy(dst, st_obj[o], (size_t)n);
    return n;
}
static int st_wr(uint32_t o, const void *src, uint32_t n)
{
    memcpy(st_obj[o], src, n);
    st_len[o] = (int)n;
    st_writes++;
    return 0;
}
static void songs(void)
{
    static uint32_t buf[960];
    int i;
    fresh();
    h1_song_io(st_rd, st_wr, (uint8_t *)buf);
    enter_seq();
    key_tap(0);
    tap_b(H1_BTN_SAVE);
    gate_result(ui_seq_mode() == UISQ_SONG && shown("EMPTY"), "step3", "save_opens_the_songs_screen", "mode", ui_seq_mode());
    tap_b(H1_BTN_SAVE);                           /* 1st tap: "HOLD SAVE 3S" */
    h1_button(H1_BTN_SAVE, 1);                    /* then hold 3 s */
    for (i = 0; i < 560; i++) { go(1); h1_song_poll(1); }
    h1_button(H1_BTN_SAVE, 0); go(3);
    for (i = 0; i < 200; i++) { go(1); h1_song_poll(1); }
    gate_result(st_writes == 2 && shown("SAVED"), "step3", "save_writes_the_slot", "writes", st_writes);
    tap_b(H1_BTN_SAVE);
    h1_song_poll(1);
    gate_result(st_writes == 2 && shown("HOLD SAVE 3S"), "step3", "a_quick_save_tap_on_a_full_slot_writes_nothing", "writes", st_writes);
    tap_b(H1_BTN_HOME);
    key_tap(0);                                   /* step 1 out again */
    gate_result(seq_live_pat(0)->step_used == 0, "step3", "the_step_is_out", "used", seq_live_pat(0)->step_used);
    st.glo[0] = 150;
    tap_b(H1_BTN_SAVE);
    key_tap(0);                                   /* short tap picks slot 1, never loads */
    gate_result(seq_live_pat(0)->step_used == 0 && st.glo[0] == 150, "step3", "a_short_slot_tap_never_loads", "used", seq_live_pat(0)->step_used);
    h1_key(0, 1); go(360); h1_key(0, 0); go(3);   /* hold slot 1 >= 2 s (>2000 ms at 6 ms/frame): the song has unsaved edits, so it asks */
    gate_result(seq_live_pat(0)->step_used == 0 && shown("UNSAVED"), "step3", "a_dirty_song_asks_before_loading", "used", seq_live_pat(0)->step_used);
    h1_key(0, 1); go(220); h1_key(0, 0); go(3);   /* hold again >= 1 s: loads */
    gate_result(seq_live_pat(0)->step_used == 1 && st.glo[0] == 120, "step3", "hold_slot_2s_loads_the_song_and_its_tempo", "used", seq_live_pat(0)->step_used);
    h1_key(2, 1); go(360); h1_key(2, 0); go(3);   /* hold empty slot 2 >= 2 s: EMPTY SLOT, loads nothing */
    gate_result(!strcmp(h1_toast_now(), "EMPTY SLOT"), "step3", "an_empty_slot_loads_nothing", "used", seq_live_pat(0)->step_used);
    tap_b(H1_BTN_PLAY);
    tap_b(H1_BTN_SAVE);
    h1_song_poll(1);
    gate_result(st_writes == 2 && !strcmp(h1_toast_now(), "STOP FIRST"), "step3", "nothing_is_written_while_playing", "writes", st_writes);
    tap_b(H1_BTN_PLAY);
    fresh();                                      /* a start: the newest song comes back */
    h1_song_boot();
    gate_result(seq_live_pat(0)->step_used == 1, "step3", "a_start_loads_the_newest_song", "used", seq_live_pat(0)->step_used);
}

/* While "SAVING..." waits for a tail, the slot it was asked for stays */
static void save_keeps_its_slot(void)
{
    static uint32_t buf[960];
    fresh();
    memset(st_len, 0, sizeof st_len);
    h1_song_io(st_rd, st_wr, (uint8_t *)buf);
    enter_seq();
    key_tap(0);
    tap_b(H1_BTN_SAVE);
    tap_b(H1_BTN_SAVE);                           /* "HOLD SAVE 3S" */
    h1_button(H1_BTN_SAVE, 1); go(560); h1_button(H1_BTN_SAVE, 0); go(3);   /* slot 1, not written yet */
    key_tap(2);                                   /* white 2: too late to change it */
    h1_song_poll(1);
    gate_result(!strcmp(h1_toast_now(), "SAVED SONG 1"), "step3", "the_save_keeps_its_slot", "slot", shown("SAVED"));
}

/* ---- the third review ------------------------------------------------------------------- */
static void words_ok(const char *name)
{
    gate_result(!text_bad, "step3", name, "bad", text_bad);
    if (text_bad)
        printf("INFO step3:first_bad %s\n", text_first);
}
static void rec_edit_late(int taps)               /* REC held well past the clear's 0.7 s, then EDIT */
{
    press(H1_BTN_REC); go(160);
    while (taps--)
        tap_b(H1_BTN_EDIT);
    rel(H1_BTN_REC); go(3);
}
static void undo_late(void)
{
    fresh();
    enter_seq();
    key_tap(0); key_tap(4);
    rec_edit_late(1);
    gate_result(seq_live_pat(0)->step_used == 1 && ui_seq_mode() == UISQ_GRID, "step3", "undo_works_after_a_long_hold", "used", seq_live_pat(0)->step_used);
    rec_edit_late(2);                             /* redo, undo: as it was */
    gate_result(seq_live_pat(0)->step_used == 1 && ui_seq_mode() == UISQ_GRID, "step3", "edit_again_redoes", "used", seq_live_pat(0)->step_used);
    rec_edit_late(3);
    gate_result(seq_live_pat(0)->step_used == 2 && ui_seq_rec() == 1, "step3", "letting_go_after_undo_clears_nothing", "used", seq_live_pat(0)->step_used);
}
static void held_key_left(void)
{
    int away_;
    for (away_ = 0; away_ < 2; away_++) {
        fresh();
        enter_seq();
        key_tap(0);
        h1_key(0, 1); go(3);
        tap_b(away_ ? H1_BTN_FX : H1_BTN_HOME);
        h1_key(0, 0); go(3);
        if (away_)
            tap_b(H1_BTN_HOME);
        else
            enter_seq();
        h1_button(H1_BTN_EDIT, 1); go(3);        /* HW #3: hold EDIT on GRID for LEN */
        h1_encoder(H1_ENC_K1, 3);
        h1_button(H1_BTN_EDIT, 0); go(3);
        gate_result(seq_live_pat(0)->lock_used == 0 && seq_live_pat(0)->trk[0].len == 19, "step3",
                    away_ ? "a_step_key_does_not_stay_held_past_a_page" : "a_step_key_does_not_stay_held_past_leaving", "locks", seq_live_pat(0)->lock_used);
    }
}
static void sidechain_leak(void)
{
    double e[2];
    int pass, playing;
    for (playing = 0; playing < 2; playing++) {
        for (pass = 0; pass < 2; pass++) {        /* T1's kit played by hand in there, then left: nothing ducks */
            SeqChain *ch;
            fresh();
            ch = seq_chain_work();
            ch->sc[0] = 0; ch->sc[1] = 20; ch->sc[2] = 100; ch->sc[3] = pass ? 100 : 0;
            seq_chain_commit();
            tap_b(H1_BTN_SEQ);
            if (playing)
                tap_b(H1_BTN_PLAY);
            h1_key(1, 1); go(2); h1_key(1, 0); go(2);     /* (a black key twice: the drum is heard) */
            h1_key(1, 1); go(10); h1_key(1, 0); go(10);
            tap_b(H1_BTN_HOME);
            go(2000);                                 /* (the compressor lets go over seconds) */
            h1_key(0, 1); go(2);
            gate_render(L, R, N / 4);
            e[pass] = energy(L, 0, N / 4);
            h1_key(0, 0);
        }
        gate_result(e[0] > 1e-6 && e[1] > e[0] * 0.8 && e[1] < e[0] * 1.25, "step3",
                    playing ? "the_hand_does_not_duck_while_it_plays" : "the_hand_does_not_duck_after_leaving", "ratio_x1000", e[1] / (e[0] + 1e-30) * 1000);
    }
}
static void live_strip(void)
{
    fresh();
    enter_seq();
    press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC);
    h1_encoder(H1_ENC_K1, -4);
    gate_result(ui_seq_rec() >= 2 && shown("TUNE") && !shown("LEN|"), "step3", "live_rec_shows_the_sound_knobs", "rec", ui_seq_rec());
    words_ok("the_live_words_fit");
}
static void stop_tail(void)
{
    double e[3];
    int pass;
    for (pass = 0; pass < 3; pass++) {            /* stopped in there; stopped at HOME; stopped and at once left */
        uint8_t *m;
        fresh();
        hit(3, 0, 60);
        {
            SeqPat *w = seq_edit_pat(0);
            seq_step_get_mut(w, 3, 0)->len = 8;
            seq_commit_pat(0);
        }
        tap_b(H1_BTN_SEQ);
        m = eng_master_fx();
        if (m)
            m[0] = 0, m[2] = 80;
        {
            int i;
            for (i = 0; i < NINST; i++)
                st.ip[i].fx[0] = st.ip[i].fx[2] = 0;   /* (the hand's own set: dry) */
        }
        seq_play(1);
        gate_render(L, R, SRATE / 2);
        if (pass == 1)
            tap_b(H1_BTN_HOME);
        seq_play(0);
        go(2);
        if (pass == 2)
            tap_b(H1_BTN_HOME);
        go(2);
        gate_render(L, R, SRATE);
        e[pass] = energy(L, SRATE / 2, SRATE);
    }
    gate_result(e[0] > 1e-9 && e[1] > e[0] * 0.7 && e[1] < e[0] * 1.4, "step3", "the_tail_rings_on_after_a_stop_at_home", "ratio_x1000", e[1] / (e[0] + 1e-30) * 1000);
    gate_result(e[0] > 1e-9 && e[2] > e[0] * 0.7 && e[2] < e[0] * 1.4, "step3", "the_tail_rings_on_after_leaving", "ratio_x1000", e[2] / (e[0] + 1e-30) * 1000);
}
static void glo_is_not_a_tap(void)
{
    fresh();
    go(400);
    tap_b(H1_BTN_GLO); go(190); tap_b(H1_BTN_GLO); go(190); tap_b(H1_BTN_GLO);
    gate_result(st.glo[0] == 120, "step3", "three_looks_at_glo_leave_the_tempo", "tempo", st.glo[0]);
    fresh();
    go(400);
    tap_b(H1_BTN_GLO); go(60); tap_b(H1_BTN_GLO); go(170); tap_b(H1_BTN_GLO); go(60); tap_b(H1_BTN_GLO);
    gate_result(st.glo[0] == 120, "step3", "uneven_looks_at_glo_leave_the_tempo", "tempo", st.glo[0]);
}
static void back_from_a_page(void)
{
    fresh();
    enter_seq();
    tap_b(H1_BTN_FX); tap_b(H1_BTN_SEQ);
    go(120);
    gate_result(ui_seq_mode() == UISQ_GRID, "step3", "seq_comes_back_to_the_grid_not_the_patterns", "mode", ui_seq_mode());
}
static void algo_and_instrument(void)
{
    SeqPat *w;
    uint8_t k[4] = {11, 22, 33, 44}, v = 0;
    fresh();
    enter_seq();
    key_tap(0);
    w = seq_edit_pat(0);
    seq_sound_mut(w, 0, 0, k);
    seq_lock_set(w, 0, 0, 1, 77);
    seq_commit_pat(0);
    h1_encoder(H1_ENC_ALGO, 1); go(3); h1_encoder(H1_ENC_ALGO, -1); go(3);
    gate_result(seq_sound_get(seq_live_pat(0), 0, 0) != NULL && seq_lock_get(seq_live_pat(0), 0, 0, 1, &v) && v == 77,
                "step3", "an_algo_turn_keeps_sounds_and_locks", "val", v);
    w = seq_edit_pat(0);
    seq_track_set_inst(w, 0, 0, 0);
    gate_result(w->lock_used == 0 && seq_sound_get(w, 0, 0) == NULL && seq_step_get(w, 0, 0) != NULL,
                "step3", "another_instrument_drops_its_locks_not_its_notes", "locks", w->lock_used);
}
/* Proposal B (owner 2026-12-18): all unreadable micro-hints removed; verify clean screens & text bounds */
static void help_lines(void)
{
    fresh();
    tap_b(H1_BTN_SEQ);
    go(10);
    gate_result(!shown("EDIT: SOUND") && !shown("TAP REC: WRITE"), "step3", "proposal_b_grid_removes_micro_hints", "n", text_n);
    tap_b(H1_BTN_SEL);
    go(10);
    gate_result(!shown("KEY: PICK") && !shown("EDIT TAP: SIDECHAIN"), "step3", "proposal_b_tracks_removes_micro_hints", "n", text_n);
    tap_b(H1_BTN_HOME);
    tap_b(H1_BTN_EDIT);
    go(10);
    gate_result(!shown("HOLD REC: RESET"), "step3", "proposal_b_sound_removes_micro_hints", "n", text_n);
    tap_b(H1_BTN_EDIT);
    go(10);
    gate_result(shown("STEP 01") && !shown("MICROTIMING"), "step3", "proposal_b_trig_shows_clean_step_sliders", "n", text_n);
    words_ok("every_help_line_fits");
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

/* U5: the patterns screen shows every slot of a full chain (16), not the first 8 */
static void chain_sixteen(void)
{
    SeqChain *ch;
    const char *q;
    int i, n = 0;
    fresh();
    enter_seq();
    ch = seq_chain_work();
    seq_chain_clear(ch, 0);
    for (i = 0; i < SQ_NCHAIN; i++) seq_chain_push(ch, 3);
    seq_chain_commit();
    tap_b(H1_BTN_SEQ); tap_b(H1_BTN_SEQ);         /* GRID -> EUCLID -> PATTERNS */
    text_all[0] = 0;
    go(1);                                        /* one frame */
    for (q = text_all; (q = strstr(q, "D|")) != NULL; q += 2)
        if (q == text_all || q[-1] == '|') n++;
    gate_result(ui_seq_mode() == UISQ_CHAIN && n >= 17, "step3", "chain_screen_draws_all_sixteen_slots", "d_letters", n);
}

/* G12: per-voice p-locks keep a ringing drum voice (OHH) untouched when a later step locks KIK;
 * clearing a drum lane clears orphan locks when no other lane remains on that step (5A). */
static void per_voice_locks(void)
{
    double e0 = 0, e1 = 0;
    int run_i;
    for (run_i = 0; run_i < 2; run_i++) {
        SeqPat *w;
        SeqStep *s0, *s1;
        fresh();
        w = seq_edit_pat(0);
        w->trk[0].len = 16;
        s0 = seq_step_get_mut(w, 0, 0);
        s0->flags = SQF_NOTE; s0->d.lane_mask = (uint16_t)(1u << 10); s0->vel = 127; s0->len = 8;   /* OHH unlocked */
        s1 = seq_step_get_mut(w, 0, 1);
        s1->flags = SQF_NOTE; s1->d.lane_mask = (uint16_t)(1u << 1); s1->vel = 1; s1->len = 1;      /* quiet short RIM */
        if (run_i == 1) {
            seq_lock_set(w, 0, 1, 0, 100);       /* TUNE max */
            seq_lock_set(w, 0, 1, 1, 0);         /* DECAY min */
            seq_lock_set(w, 0, 1, 3, 100);       /* DIRT max */
        }
        seq_commit_pat(0);
        eng_rng = 0x2F6E2B1u;
        render_play();
        if (run_i == 0) e0 = energy(L, 12000, 22000);
        else            e1 = energy(L, 12000, 22000);
    }
    gate_result(e0 > 0.0 && fabs(e1 - e0) / (e0 + 1e-12) < 0.02,
                "step3", "per_voice_locks_do_not_bleed_into_ringing_voice", "ratio", e0 > 0 ? e1 / e0 : 0.0);

    /* Clearing a drum lane removes orphan locks when no other lane hits that step */
    {
        SeqPat *w;
        SeqStep *s0;
        fresh();
        tap_b(H1_BTN_SEQ);
        w = seq_edit_pat(0);
        s0 = seq_step_get_mut(w, 0, 0);
        s0->flags = SQF_NOTE; s0->d.lane_mask = 1u;
        seq_lock_set(w, 0, 0, 0, 80);
        seq_commit_pat(0);
        tap_b(H1_BTN_REC); press(H1_BTN_REC); go(360); rel(H1_BTN_REC); go(5);
        gate_result(seq_step_get(seq_live_pat(0), 0, 0) == NULL && seq_live_pat(0)->lock_used == 0,
                    "step3", "clearing_drum_lane_clears_orphan_locks", "locks", seq_live_pat(0)->lock_used);
    }

    /* 4C regression: T1 drum pattern + T5 synth LIVE REC with K1 knob sweep + stop/play/stop + undo:
     * T1 drums must remain audible afterward. */
    {
        double e_before, e_after;
        int i;
        fresh();
        tap_b(H1_BTN_SEQ);
        hit(0, 0, 0); hit(0, 4, 0); hit(0, 8, 0); hit(0, 12, 0);
        hit(0, 4, 2); hit(0, 12, 2);
        render_play();
        e_before = energy(L, 0, N);
        /* Switch to T5 COZY (4 clicks of PRESETS from T1) */
        for (i = 0; i < 4; i++) { h1_encoder(H1_ENC_PRESET, 1); go(2); }
        press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC); go(5);
        h1_key(12, 1); go(10); h1_key(12, 0); go(5);
        for (i = 0; i < 16; i++) { h1_encoder(H1_ENC_K1, (i < 8) ? 2 : -2); go(8); }
        tap_b(H1_BTN_PLAY); go(10);              /* stop */
        tap_b(H1_BTN_PLAY); go(30);              /* play back */
        tap_b(H1_BTN_PLAY); go(10);              /* stop */
        press(H1_BTN_REC); tap_b(H1_BTN_EDIT); rel(H1_BTN_REC); go(5);   /* undo take */
        for (i = 0; i < 4; i++) { h1_encoder(H1_ENC_PRESET, -1); go(2); }
        render_play();
        e_after = energy(L, 0, N);
        gate_result(e_before > 0.0 && e_after > e_before * 0.5,
                    "step3", "live_rec_knob_undo_keeps_drums_audible", "ratio", e_before > 0 ? e_after / e_before : 0.0);
    }
}

int main(void)
{
    run(mixer, "mixer");
    run(shared_instrument, "shared_instrument");
    run(sounds, "sounds");
    run(locks, "locks");
    run(slides_and_time, "slides_and_time");
    run(transport, "transport");
    run(hold_rec, "hold_rec");
    run(master_fx, "master_fx");
    run(home_and_words, "home_and_words");
    run(same_instrument_two_sounds, "same_instrument_two_sounds");
    run(fill, "fill");
    run(undo_and_copy, "undo_and_copy");
    run(sidechain, "sidechain");
    run(tap_tempo, "tap_tempo");
    run(songs, "songs");
    run(save_keeps_its_slot, "save_slot");
    run(undo_late, "undo_late");
    run(held_key_left, "held_key_left");
    run(sidechain_leak, "sidechain_leak");
    run(live_strip, "live_strip");
    run(stop_tail, "stop_tail");
    run(glo_is_not_a_tap, "glo_is_not_a_tap");
    run(back_from_a_page, "back_from_a_page");
    run(algo_and_instrument, "algo_and_instrument");
    run(help_lines, "help_lines");
    run(chain_sixteen, "chain_sixteen");
    run(per_voice_locks, "per_voice_locks");
    return 0;
}
