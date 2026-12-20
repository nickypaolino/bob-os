/* Gate: controls and gestures of the sequencer (stage 2 of fix round 1): black keys and white keys without REC,
 * SELECT on every screen, PRESETS and ALGO, the EDIT overlay, GLO taps, LEDs and REC state, undo of a take. */
#include "gate_common.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"

static void go(int frames)
{
    static uint32_t ms = 5000;
    static int32_t out[512];
    int i;
    for (i = 0; i < frames; i++) {
        h1_render(out, 256);
        h1_frame(ms += 17);
    }
}
static void press(int b) { h1_button(b, 1); go(3); }
static void rel(int b) { h1_button(b, 0); go(3); }
static void tap_b(int b) { press(b); rel(b); }
static void key_tap(int k) { h1_key(k, 1); go(3); h1_key(k, 0); go(3); }
/* (a player who starts on T1's instrument: entering picks the track holding the instrument in hand) */
static void enter_plain(void) { if (h1_instrument() == 0 && !ui_seq_mode()) h1_control_set(H1_ENC_PRESET, 6); tap_b(H1_BTN_SEQ); go(20); }   /* REC off */
static void to_track(int t)                         /* T1..T8 by SEL and a white key, back to the grid */
{
    static const int W[8] = {0, 2, 4, 6, 7, 9, 11, 12};
    tap_b(H1_BTN_SEL); key_tap(W[t]); tap_b(H1_BTN_HOME);
}
static uint32_t triggers(void)
{
    uint32_t n = 0;
    int i;
    for (i = 0; i < NVOICE; i++) n += voices[i].serial;
    return n;
}
static uint16_t lanes_at(int trk, int s)
{
    const SeqStep *stp = seq_step_get(seq_live_pat(0), (uint8_t)trk, (uint8_t)s);
    return stp && (stp->flags & SQF_NOTE) ? stp->d.lane_mask : 0;
}
static int pick_inst(void) { uint8_t i, a; ui_seq_track(&i, &a); return i; }

/* 1. black keys pick a lane and white keys write steps on a drum track, REC off; a synth track plays, and a held key locks */
static void keys_without_rec(void)
{
    uint32_t n0;
    const SeqStep *stp;

    h1_init(SRATE);
    go(100);
    enter_plain();
    n0 = triggers();
    key_tap(5);                                   /* black key 3: the clap (lane 3) */
    key_tap(0);                                   /* step 1 */
    gate_result(lanes_at(0, 0) == 1u << 3, "controls", "drum_black_key_picks_with_rec_off", "mask", lanes_at(0, 0));
    key_tap(3);                                   /* black key 2: the snare (lane 2) */
    key_tap(2);                                   /* step 2 */
    gate_result(lanes_at(0, 1) == 1u << 2, "controls", "drum_white_key_writes_with_rec_off", "mask", lanes_at(0, 1));

    h1_init(SRATE);                               /* and while it plays */
    go(100);
    enter_plain();
    tap_b(H1_BTN_PLAY);
    go(30);
    key_tap(8);                                   /* black key 4 (lane 6) */
    key_tap(4);                                   /* step 3 */
    gate_result(lanes_at(0, 2) == 1u << 6, "controls", "drum_black_key_picks_while_playing", "mask", lanes_at(0, 2));
    tap_b(H1_BTN_PLAY);

    h1_init(SRATE);                               /* a synth track: a tap plays the note, writes nothing */
    go(100);
    enter_plain();
    to_track(4);
    n0 = triggers();
    key_tap(0);
    gate_result(triggers() - n0 == 1u && seq_live_pat(0)->step_used == 0, "controls", "synth_tap_plays_and_writes_nothing", "used", seq_live_pat(0)->step_used);
    h1_key(0, 1); go(3);                          /* held, with a knob: a lock on that step */
    h1_encoder(H1_ENC_K3, 5); go(3);
    h1_key(0, 0); go(3);
    stp = seq_step_get(seq_live_pat(0), 4, 0);
    gate_result(stp && stp->lock_head != SQ_LOCK_NONE, "controls", "synth_held_key_and_knob_locks_with_rec_off", "step", stp != NULL);
    n0 = triggers();
    key_tap(2);
    key_tap(2);
    gate_result(triggers() - n0 == 2u && !seq_step_get(seq_live_pat(0), 4, 1), "controls", "synth_taps_after_a_hold_still_play_only", "starts", triggers() - n0);
}

/* 2. PRESETS (M3) changes the track on every screen, and on a page opened from the sequencer */
static void select_everywhere(void)
{
    static const int PGB[5] = {H1_BTN_FX, H1_BTN_ENV, H1_BTN_LFO, H1_BTN_GLO, H1_BTN_ARP};
    static const char *const SCR[8] = {"grid", "tracks", "sound", "side", "chain", "euclid", "trig", "song"};
    char item[48];
    int i, was;

    for (i = 0; i < 8; i++) {
        h1_init(SRATE);
        go(100);
        enter_plain();
        if (i == 1) tap_b(H1_BTN_SEL);
        if (i == 2) tap_b(H1_BTN_EDIT);
        if (i == 3) { tap_b(H1_BTN_SEL); tap_b(H1_BTN_EDIT); }
        if (i == 4) { tap_b(H1_BTN_SEQ); go(80); }
        if (i == 5) { press(H1_BTN_SEQ); tap_b(H1_BTN_ARP); rel(H1_BTN_SEQ); }
        if (i == 6) { press(H1_BTN_EDIT); key_tap(2); rel(H1_BTN_EDIT); }
        if (i == 7) tap_b(H1_BTN_SAVE);
        was = pick_inst();
        h1_encoder(H1_ENC_PRESET, 1); go(3);
        snprintf(item, sizeof item, "presets_picks_the_track_and_leaves_instruments_on_%s", SCR[i]);
        gate_result(pick_inst() != was, "controls", item, "inst", pick_inst());
    }
    for (i = 0; i < 5; i++) {
        h1_init(SRATE);
        go(100);
        enter_plain();
        tap_b(PGB[i]); go(3);
        was = pick_inst();
        h1_encoder(H1_ENC_PRESET, 1); go(3);
        snprintf(item, sizeof item, "presets_changes_the_track_on_page_%d", i);
        gate_result(pick_inst() != was && ui_seq_away(), "controls", item, "inst", pick_inst());
    }
}

/* 2b. M3 (PRESETS) picks the TRACK and M2 (SELECT) does nothing (the pill tabs' knob), on every sequencer screen and on a page
 * opened from it; HOME is unchanged: SELECT = tempo, PRESETS = instrument */
static void presets_track_select_inert(void)
{
    static const char *const SC[4] = {"grid", "tracks", "sound", "fx_page"};
    char item[64];
    int i, t0, t1, i0, i1, t2, tmp;
    for (i = 0; i < 4; i++) {
        h1_init(SRATE);
        go(100);
        enter_plain();
        if (i == 1) tap_b(H1_BTN_SEL);
        if (i == 2) tap_b(H1_BTN_EDIT);
        if (i == 3) tap_b(H1_BTN_FX);
        go(3);
        t0 = h1_control(H1_ENC_PRESET, 0, 0, 0, 0); i0 = pick_inst();
        h1_encoder(H1_ENC_PRESET, 1); go(3);
        t1 = h1_control(H1_ENC_PRESET, 0, 0, 0, 0);
        snprintf(item, sizeof item, "presets_picks_the_track_and_leaves_instruments_on_%s", SC[i]);
        gate_result(t1 == t0 + 1 && seq_live_pat(0)->trk[t0 - 1].inst == i0, "controls", item, "track", t1);
        i1 = pick_inst();
        tmp = st.glo[0];
        h1_encoder(H1_ENC_SELECT, 1); h1_encoder(H1_ENC_SELECT, -3); go(3);
        t2 = h1_control(H1_ENC_PRESET, 0, 0, 0, 0);
        snprintf(item, sizeof item, "select_does_nothing_in_the_sequencer_on_%s", SC[i]);
        gate_result(t2 == t1 && pick_inst() == i1 && seq_live_pat(0)->trk[t1 - 1].inst == i1 && st.glo[0] == tmp, "controls", item, "inst", pick_inst());
    }
    h1_init(SRATE);
    go(100);
    {   int tempo0 = st.glo[0], inst0 = h1_instrument();
        h1_encoder(H1_ENC_SELECT, 1); go(3);
        gate_result(h1_instrument() == inst0 && !ui_seq_mode(), "controls", "home_select_still_does_not_change_the_instrument", "inst", h1_instrument());
        h1_encoder(H1_ENC_PRESET, 1); go(3);
        gate_result(h1_instrument() == inst0 + 1 && st.glo[0] == tempo0, "controls", "home_presets_still_changes_the_instrument", "inst", h1_instrument());
    }
}

/* 3. ALGO changes only the algorithm of the picked track; SELECT (M2) is not a way to its instrument */
static void preset_and_algo(void)
{
    const SeqPat *p;
    uint8_t i0, a0, i1, a1;
    int inst;

    h1_init(SRATE);
    go(100);
    enter_plain();
    to_track(4);                                  /* T5 */
    h1_key(0, 1); go(3); h1_key(0, 0); go(3);
    tap_b(H1_BTN_REC);                            /* REC on: a note on step 1 */
    key_tap(0);
    ui_seq_track(&i0, &a0);
    h1_encoder(H1_ENC_SELECT, 3); go(3);
    p = seq_live_pat(0);
    ui_seq_track(&i1, &a1);
    inst = p->trk[4].inst;
    gate_result(inst == i0 && i1 == i0 && a1 == a0 && seq_step_get(p, 4, 0) != NULL, "controls", "select_leaves_a_track_with_notes_alone", "inst", inst);
    gate_result(p->trk[2].inst == 9 && p->trk[4].inst == 1, "controls", "select_leaves_the_other_tracks_alone", "t3", p->trk[2].inst);
    h1_encoder(H1_ENC_ALGO, 1); go(3);
    p = seq_live_pat(0);
    ui_seq_track(&i1, &a1);
    gate_result(p->trk[4].inst == inst && i1 == inst && seq_step_get(p, 4, 0) != NULL && p->trk[4].algo == (NALGOS(inst) > 1 ? 1 : 0), "controls", "algo_changes_only_the_algorithm", "algo", p->trk[4].algo);
}

/* 4. EDIT tapped or held in the sequencer does not bring up the volume ring; outside it, SELECT with EDIT held does */
static void edit_overlay(void)
{
    int i, worst = 0;
    h1_init(SRATE);
    go(100);
    enter_plain();
    for (i = 0; i < 3; i++) {
        if (i == 1) tap_b(H1_BTN_SEL);            /* TRACKS */
        if (i == 2) { tap_b(H1_BTN_HOME); press(H1_BTN_EDIT); key_tap(2); rel(H1_BTN_EDIT); }   /* the trig screen */
        press(H1_BTN_EDIT);
        go(120);                                  /* held about 2 s */
        if (h1_volume_ring() > worst) worst = h1_volume_ring();
        rel(H1_BTN_EDIT);
        go(5);
        if (h1_volume_ring() > worst) worst = h1_volume_ring();
        tap_b(H1_BTN_EDIT);                       /* a plain tap (flips SOUND / TRIG pages, TRACKS / SIDECHAIN) */
        go(5);
        if (h1_volume_ring() > worst) worst = h1_volume_ring();
    }
    gate_result(worst == 0, "controls", "edit_in_the_sequencer_shows_no_volume_ring", "ring", worst);

    h1_init(SRATE);
    go(100);
    press(H1_BTN_EDIT);
    h1_encoder(H1_ENC_SELECT, 2);
    go(5);
    gate_result(h1_volume_ring() == 2, "controls", "edit_and_select_outside_still_shows_the_instrument_volume", "ring", h1_volume_ring());
    rel(H1_BTN_EDIT);
}

/* 5. B6 (retort 4.6 / L10): hold GLO + tap a key 4 times sets tempo silently without flipping pages */
static void glo_taps(void)
{
    int i, changes = 0, last;
    h1_init(SRATE);
    go(100);
    enter_plain();
    st.glo[0] = 100;
    last = ui_page();
    press(H1_BTN_GLO);
    for (i = 0; i < 4; i++) {
        h1_key(0, 1); go(1); h1_key(0, 0);
        if (ui_page() != last) changes++;
        last = ui_page();
        go(12);
    }
    rel(H1_BTN_GLO);
    gate_result(changes == 0 && ui_seq_active(), "controls", "glo_taps_do_not_change_the_screen_each_press", "changes", changes);
    gate_result(st.glo[0] > 150 && st.glo[0] < 250, "controls", "glo_taps_set_the_tempo_in_the_seq", "bpm", st.glo[0]);
    go(100);
    tap_b(H1_BTN_GLO);
    gate_result(!ui_seq_active() && ui_page() == PG_GLO, "controls", "a_slow_glo_tap_opens_the_page", "page", ui_page());
    go(100);
    tap_b(H1_BTN_GLO);
    gate_result(!ui_seq_active() && ui_page() == PG_PLAY, "controls", "glo_retap_cycles_to_play", "page", ui_page());
    tap_b(H1_BTN_HOME);
    gate_result(ui_seq_active() && ui_page() == PG_HOME, "controls", "a_slow_glo_tap_closes_the_page", "page", ui_page());
}

static int steps_on(int trk)
{
    int s, n = 0;
    for (s = 0; s < 64; s++)
        if (seq_step_get(seq_live_pat(0), (uint8_t)trk, (uint8_t)s)) n++;
    return n;
}

/* 6. LEDs and REC */
static void leds_and_rec(void)
{
    uint32_t m, mid, w1 = 1u << 0, w2 = 1u << 2;
    int n;

    h1_init(SRATE);                               /* SONGS: the slot keys, nothing else */
    go(100);
    enter_plain();
    tap_b(H1_BTN_REC); key_tap(0); key_tap(2); key_tap(4); key_tap(6); key_tap(7); tap_b(H1_BTN_REC);
    tap_b(H1_BTN_SAVE); go(5);
    m = ui_seq_key_leds(); mid = ui_seq_key_leds_mid();
    gate_result(ui_seq_mode() == UISQ_SONG && (m | mid) != 0 && ((m | mid) & ~(w1 | w2)) == 0 && (m & w1), "controls", "songs_screen_lights_only_the_slot_keys", "leds", (double)(m | mid));
    key_tap(2); go(3);
    gate_result((ui_seq_key_leds() & w2) && !(ui_seq_key_leds() & w1), "controls", "songs_screen_lights_the_picked_slot", "leds", (double)ui_seq_key_leds());
    tap_b(H1_BTN_HOME);

    tap_b(H1_BTN_SEL); tap_b(H1_BTN_EDIT); go(5);   /* SIDECHAIN: W2 (DRUMS TO FX) default active, W1 (DRY) dim */
    gate_result(ui_seq_mode() == UISQ_SIDE && ui_seq_key_leds() == w2 && ui_seq_key_leds_mid() == w1, "controls", "sidechain_screen_lights_no_keys", "leds", (double)ui_seq_key_leds());
    tap_b(H1_BTN_HOME);

    h1_init(SRATE);                               /* a synth step with only a lock is half-lit, a note step is lit */
    go(100);
    enter_plain();
    to_track(4);
    h1_key(2, 1); go(3); h1_encoder(H1_ENC_K3, 5); go(3); h1_key(2, 0); go(3);   /* white 2: a lock */
    tap_b(H1_BTN_REC); key_tap(4); tap_b(H1_BTN_REC);                            /* white 3: a note */
    m = ui_seq_key_leds(); mid = ui_seq_key_leds_mid();
    gate_result(!(m & 1u << 2) && (mid & 1u << 2) && (m & 1u << 4), "controls", "a_lock_only_step_is_half_lit_a_note_is_lit", "leds", (double)m);

    h1_init(SRATE);                               /* HW #2: drum lane with hit shows dim on its black key; picked lane mid */
    go(100);
    enter_plain();
    key_tap(2);                                   /* white 2, lane 0 (BD = key 1) */
    key_tap(3);                                   /* black key 3 (SD): pick another lane silently */
    m = ui_seq_key_leds(); mid = ui_seq_key_leds_mid();
    gate_result(!(m & 1u << 2) && (m & 1u << 3) && (mid & 1u << 1), "controls", "a_drum_step_of_another_lane_is_half_lit", "leds", (double)m);

    h1_init(SRATE);                               /* a live take: stopping it leaves REC off, the steps lit */
    go(100);
    enter_plain();
    press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC);
    gate_result(!seq_playing() && ui_seq_rec() == 3, "controls", "live_rec_from_stopped_arms", "rec", ui_seq_rec());
    go(10);
    key_tap(1); go(30); key_tap(3); go(40);       /* drum LIVE REC: BK1 starts + records BD (step 0), BK2 records SD */
    tap_b(H1_BTN_PLAY); go(5);
    gate_result(!seq_playing() && ui_seq_rec() == 0 && !(h1_button_leds() >> H1_BTN_REC & 1u), "controls", "stopping_a_take_leaves_rec_off", "rec", ui_seq_rec());
    gate_result(steps_on(0) == 2 && (ui_seq_key_leds() | ui_seq_key_leds_mid()) != 0, "controls", "a_stopped_take_keeps_its_steps_shown", "steps", steps_on(0));
    press(H1_BTN_REC); tap_b(H1_BTN_EDIT); rel(H1_BTN_REC); go(5);
    gate_result(steps_on(0) == 0, "controls", "rec_edit_undoes_a_stopped_take", "steps", steps_on(0));

    h1_init(SRATE);                               /* REC + EDIT during a take, and again after more notes */
    go(100);
    enter_plain();
    press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC);
    go(10);
    key_tap(1); go(30); key_tap(3); go(40);       /* drum LIVE REC: BK1 (BD) + BK2 (SD) */
    press(H1_BTN_REC); tap_b(H1_BTN_EDIT); rel(H1_BTN_REC); go(5);
    gate_result(steps_on(0) == 0, "controls", "rec_edit_undoes_the_take_during_it", "steps", steps_on(0));
    key_tap(5); go(30); key_tap(1); go(40);       /* drum LIVE REC: BK3 (CP) + BK1 (BD) */
    n = steps_on(0);
    press(H1_BTN_REC); tap_b(H1_BTN_EDIT); rel(H1_BTN_REC); go(5);
    gate_result(n >= 1 && steps_on(0) == 0, "controls", "rec_edit_undoes_the_notes_after_an_undo_in_a_take", "steps", steps_on(0));
}

/* 7. the sequencer's knobs as numbers (the simulator's sliders, the screen reader): PRESETS is the track (SELECT reports nothing), K1-K4 what the
 * strip shows, and a set is a turn's (its undo mark) */
static int trk_len(int t) { return seq_live_pat(0)->trk[t].len; }
static void sequencer_controls_report(void)
{
    int lo, hi, v;
    const char *nm, *tx;
    h1_init(SRATE);
    go(100);
    enter_plain();
    v = h1_control(H1_ENC_PRESET, &lo, &hi, &nm, &tx);
    gate_result(nm && !strcmp(nm, "TRACK") && v == 1 && lo == 1 && hi == 8, "controls", "seq_presets_reports_the_track", "v", v);
    /* M2 (SELECT) in SEQ (D2): LANE VOL (0..15) on drum GRID/SOUND; STEP select on TRIG/COND.
     * K1-K4 on GRID always stay LEN/SPD/SWG/MLEN unless a physical step key is held. */
    v = h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
    gate_result(nm && !strcmp(nm, "LANE VOL") && v == 15 && lo == 0 && hi == 15, "controls", "seq_select_reports_drum_lane_vol_on_grid", "v", v);
    h1_encoder(H1_ENC_SELECT, -3); go(3);
    v = h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
    gate_result(v == 12, "controls", "seq_select_steps_drum_lane_vol_on_grid", "v", v);
    h1_encoder(H1_ENC_SELECT, 3); go(3);
    h1_control(H1_ENC_K1, &lo, &hi, &nm, 0);
    gate_result(nm && strcmp(nm, "LEN") != 0, "controls", "grid_k1_stays_len_after_m2_turn", "v", v);
    tap_b(H1_BTN_EDIT); go(3);                   /* SOUND (1st EDIT tap): M2 adjusts drum lane volume */
    v = h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
    gate_result(nm && !strcmp(nm, "LANE VOL") && lo == 0 && hi == 15 && v == 15, "controls", "seq_select_reports_drum_lane_vol_on_sound", "v", v);
    h1_encoder(H1_ENC_SELECT, -2); go(3);
    v = h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
    gate_result(v == 13, "controls", "seq_select_steps_drum_lane_vol_on_sound", "v", v);
    h1_encoder(H1_ENC_SELECT, 2); go(3);
    tap_b(H1_BTN_EDIT); go(3);                   /* TRIG (2nd EDIT tap): M2 selects step S01..S<len> */
    v = h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
    gate_result(nm && !strcmp(nm, "STEP") && lo == 1 && hi == trk_len(0), "controls", "seq_select_reports_step_on_trig", "v", v);
    h1_encoder(H1_ENC_SELECT, 4); go(3);
    v = h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
    gate_result(v == 5 && tx && !strcmp(tx, "S5"), "controls", "seq_select_moves_step_on_trig", "v", v);
    tap_b(H1_BTN_HOME); go(3);                   /* back to GRID: K1-K4 = sound first; hold EDIT = LEN/SPD/SWG/MLEN */
    press(H1_BTN_EDIT); go(3);
    v = h1_control(H1_ENC_K1, &lo, &hi, &nm, &tx);
    gate_result(nm && !strcmp(nm, "LEN") && v == trk_len(0) && lo == 1 && hi == 64, "controls", "seq_k1_reports_len_on_the_grid", "v", v);
    h1_control_set(H1_ENC_K1, 8);
    gate_result(trk_len(0) == 8 && h1_control(H1_ENC_K1, 0, 0, 0, 0) == 8, "controls", "seq_slider_sets_len", "len", trk_len(0));
    rel(H1_BTN_EDIT); go(3);
    press(H1_BTN_REC); tap_b(H1_BTN_EDIT); rel(H1_BTN_REC); go(5);
    gate_result(trk_len(0) != 8, "controls", "seq_slider_set_takes_the_undo_mark", "len", trk_len(0));
    h1_control_set(H1_ENC_PRESET, 3);
    v = h1_control(H1_ENC_PRESET, 0, 0, 0, &tx);
    gate_result(v == 3 && tx && !strcmp(tx, "T3"), "controls", "seq_slider_picks_the_track", "v", v);
    v = h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
    gate_result(nm && !strcmp(nm, "TRACK VOL") && lo == 0 && hi == 100, "controls", "seq_select_reports_track_vol_on_synth_grid", "v", v);
    h1_control(H1_ENC_K1, 0, 0, &nm, 0);
    tap_b(H1_BTN_SEL); go(5);                    /* the tracks screen: SELECT is standardized TRACK VOL on all 8 tracks */
    v = h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
    gate_result(nm && !strcmp(nm, "TRACK VOL") && lo == 0 && hi == 100, "controls", "seq_select_reports_track_vol_on_synth_tracks", "v", v);
    h1_control_set(H1_ENC_PRESET, 1);
    v = h1_control(H1_ENC_SELECT, &lo, &hi, &nm, &tx);
    gate_result(nm && !strcmp(nm, "TRACK VOL") && lo == 0 && hi == 100, "controls", "seq_select_reports_track_vol_on_drum_tracks", "v", v);
    h1_encoder(H1_ENC_SELECT, -5); go(3);
    gate_result(h1_control(H1_ENC_SELECT, 0, 0, 0, 0) < v, "controls", "seq_select_adjusts_track_vol_on_drum_tracks", "v", h1_control(H1_ENC_SELECT, 0, 0, 0, 0));
    h1_control_set(H1_ENC_PRESET, 3);
    h1_control(H1_ENC_K1, &lo, &hi, &nm, 0);
    gate_result(nm && !strcmp(nm, "LEVEL") && hi == 100, "controls", "seq_tracks_k1_reports_level", "hi", hi);
    h1_control_set(H1_ENC_K1, 40);
    gate_result(h1_control(H1_ENC_K1, 0, 0, 0, 0) == 40, "controls", "seq_slider_sets_level", "v", h1_control(H1_ENC_K1, 0, 0, 0, 0));
}

int main(void)
{
    keys_without_rec();
    select_everywhere();
    presets_track_select_inert();
    preset_and_algo();
    edit_overlay();
    glo_taps();
    leds_and_rec();
    sequencer_controls_report();
    return 0;
}
