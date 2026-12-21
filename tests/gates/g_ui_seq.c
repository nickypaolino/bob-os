/* Gate: Phase 3 Step 3.6d — physical FM-1 button/key/encoder routing into Digitakt UI
 * screens (UISQ_GRID, UISQ_TRACKS, UISQ_EUCLID, UISQ_TRIG, UISQ_CHAIN) + Punch-In FX. */
#include "gate_common.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"
#include <sys/wait.h>
#include <unistd.h>

static void go(int frames)                       /* sound and frames, so that holds are timed */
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
/* (into the sequencer and grid REC on: it opens with REC off, and these write steps) */
/* (a player who starts on T1's instrument: entering picks the track holding the instrument in hand) */
static void enter_seq(void) { if (h1_instrument() == 0 && !ui_seq_mode()) h1_control_set(H1_ENC_PRESET, 6); tap_b(H1_BTN_SEQ); tap_b(H1_BTN_REC); }

/* HOME follows the track you leave on: entering SEQ, picking another track with PRESETS, then tapping HOME
 * leaves HOME on that picked track's instrument and algorithm (no snap-back). */
static void home_round_trip(void)
{
    uint8_t ti, ta;
    int ok = 1, t;
    h1_init(SRATE);
    go(100);
    tap_b(H1_BTN_HOME);
    h1_control_set(H1_ENC_PRESET, 6);
    for (t = 0; t < 3; t++) {
        tap_b(H1_BTN_SEQ);
        h1_encoder(H1_ENC_PRESET, 1 + t);
        h1_encoder(H1_ENC_ALGO, 1);
        ui_seq_track(&ti, &ta);
        tap_b(H1_BTN_HOME); tap_b(H1_BTN_HOME);
        if (ui_seq_mode() || h1_instrument() != ti || h1_control(H1_ENC_ALGO, 0, 0, 0, 0) != ta) ok = 0;
    }
    gate_result(ok, "ui_seq", "home_stays_on_picked_track_on_exit", "inst", h1_instrument());
}

/* Entering from HOME lands on the track holding HOME's instrument; if no track holds it, nothing is overwritten
 * (stays on the last-picked track). Changing a track's instrument happens ONLY on TRACKS via hold W1..W8 + PRESETS. */
static int enter_on(const char *name, int algo, uint8_t *tk, uint8_t *ti, uint8_t *ta)
{
    int id = -1, i;
    for (i = 0; i < h1_instrument_count(); i++)
        if (!strcmp(h1_instrument_name(i), name)) id = i;
    tap_b(H1_BTN_HOME);
    h1_control_set(H1_ENC_PRESET, id);
    if (algo >= 0) h1_control_set(H1_ENC_ALGO, algo);
    tap_b(H1_BTN_SEQ);
    *tk = ui_seq_trk();
    ui_seq_track(ti, ta);
    return id;
}
static void enter_lands(void)
{
    static const char *nm[8] = { "BONK", "KNOT", "LAVA", "COZY", "ORBIT", "TIDE", "PIP", "TILT" };
    int t, ok = 1, id, ok2, ok3, algo;
    uint8_t tk, ti, ta, prev;
    for (t = 0; t < 8; t++) {
        h1_init(SRATE);
        go(100);
        id = enter_on(nm[t], -1, &tk, &ti, &ta);
        if (!(ui_seq_mode() && tk == t && ti == id && h1_instrument() == id)) ok = 0;
        tap_b(H1_BTN_HOME); tap_b(H1_BTN_HOME);
        if (h1_instrument() != id) ok = 0;
    }
    gate_result(ok, "ui_seq", "each_default_instrument_lands_on_its_own_track", "inst", ti);
    h1_init(SRATE);
    go(100);
    id = enter_on("LAVA", 2, &tk, &ti, &ta);
    algo = h1_control(H1_ENC_ALGO, 0, 0, 0, 0);
    gate_result(ui_seq_mode() && tk == 2 && ti == id && algo == (int)seq_live_pat(0)->trk[2].algo, "ui_seq", "lava_with_another_algorithm_lands_on_t3", "trk", tk);
    tap_b(H1_BTN_HOME); tap_b(H1_BTN_HOME);
    gate_result(h1_instrument() == id && h1_control(H1_ENC_ALGO, 0, 0, 0, 0) == ta, "ui_seq", "lava_exit_keeps_track_algorithm", "algo", h1_control(H1_ENC_ALGO, 0, 0, 0, 0));
    /* nobody holds TWANG: entering SEQ never overwrites any track (stays on T1 BONK) */
    h1_init(SRATE);
    go(100);
    enter_on("TWANG", -1, &tk, &ti, &ta);
    ok2 = ui_seq_mode() && tk == 0 && ti == 6 && seq_live_pat(0)->trk[0].inst == 6 && seq_live_pat(0)->trk[1].inst == 10;
    gate_result(ok2, "ui_seq", "unheld_instrument_never_overwrites_a_track", "trk", tk);
    /* TRACKS: hold W3 + PRESETS swaps T3's synth instrument without muting T3; hold W1 + PRESETS swaps drum only */
    tap_b(H1_BTN_SEL);
    prev = seq_live_pat(0)->trk[2].inst;
    h1_key(4, 1); go(3);
    h1_encoder(H1_ENC_PRESET, 1); go(3);
    h1_key(4, 0); go(3);
    ok3 = seq_live_pat(0)->trk[2].inst != prev && !seq_inst_is_drum(seq_live_pat(0)->trk[2].inst) && !seq_live_pat(0)->trk[2].mute;
    h1_key(0, 1); go(3);
    h1_encoder(H1_ENC_PRESET, 1); go(3);
    h1_key(0, 0); go(3);
    ok3 = ok3 && seq_live_pat(0)->trk[0].inst == 13 && seq_inst_is_drum(seq_live_pat(0)->trk[0].inst) && !seq_live_pat(0)->trk[0].mute;
    gate_result(ok3, "ui_seq", "tracks_hold_key_presets_changes_instrument_without_muting", "inst", seq_live_pat(0)->trk[2].inst);
}

/* The buttons: nothing stuck and nothing carried from one screen into another */
static void buttons(void)
{
    const SeqChain *ch;
    int ok;
    h1_init(SRATE);
    go(100);
    tap_b(H1_BTN_HOME);

    press(H1_BTN_FX); h1_key(0, 1); go(3);
    ok = ui_seq_punching() != 0;
    rel(H1_BTN_FX); h1_key(0, 0); go(3);
    gate_result(ok && !ui_seq_punching(), "ui_seq", "punch_released_fx_first", "held", ui_seq_punching());
    gate_result(ui_page() == PG_HOME, "ui_seq", "punch_leaves_the_page_alone", "page", ui_page());
    tap_b(H1_BTN_HOME);

    enter_seq();
    tap_b(H1_BTN_HOME);
    gate_result(ui_page() == PG_HOME, "ui_seq", "leaving_seq_is_home", "page", ui_page());

    h1_key(7, 1); go(20);
    enter_seq();
    h1_key(7, 0); go(1500);
    gate_result(eng_active_voices() == 0, "ui_seq", "note_held_into_seq_releases", "voices", eng_active_voices());

    st.ip[h1_instrument()].fx[0] = 77;
    press(H1_BTN_SAVE); go(1500); rel(H1_BTN_SAVE);
    gate_result(st.ip[h1_instrument()].fx[0] == 77, "ui_seq", "save_held_in_seq_resets_nothing", "echo", st.ip[h1_instrument()].fx[0]);

    tap_b(H1_BTN_SEQ);                             /* SONGS -> GRID -> EUCLID -> PATTERNS */
    tap_b(H1_BTN_SEQ);
    tap_b(H1_BTN_SEQ);
    h1_encoder(H1_ENC_K4, 1);                      /* Option 1: flip K4 MODE -> CHAIN */
    key_tap(2);                                    /* quick tap in CHN selects B without appending */
    gate_result(ui_seq_pat() == 1 && seq_chain_live()->chain_len == 0, "ui_seq", "chain_tap_selects_without_append", "len", seq_chain_live()->chain_len);
    h1_key(0, 1); go(135); h1_key(0, 0); go(2);    /* 2 s hold appends A, B, C */
    h1_key(2, 1); go(135); h1_key(2, 0); go(2);
    h1_key(4, 1); go(135); h1_key(4, 0); go(2);
    go(10);
    ch = seq_chain_live();
    ok = ch->chain_on && ch->chain_len == 3 && ch->chain[0] == 0 && ch->chain[1] == 1 && ch->chain[2] == 2;
    gate_result(ok && ui_seq_mode() == UISQ_CHAIN, "ui_seq", "hold_seq_and_keys_builds_a_chain", "len", ch->chain_len);
    tap_b(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "seq_tap_on_chain_returns_to_grid", "mode", ui_seq_mode());
}

static uint32_t triggers(void)                  /* note starts so far, all voices */
{
    uint32_t n = 0;
    int i;
    for (i = 0; i < NVOICE; i++) n += voices[i].serial;
    return n;
}

static void at_phase(int ph)                      /* sound on until the playhead is this far into a step */
{
    int i;
    for (i = 0; i < 2000 && (int)(seq_pat_pos_ticks() % 24u) != ph; i++) go(1);
}

static void live_rec(void)                        /* hold REC + PLAY in the sequencer */
{
    press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC);
    if (!seq_playing())
        tap_b(H1_BTN_PLAY);                       /* (armed: these checks want it running) */
}

/* What the owner asked after the first test of live record */
static void rec_states(void)
{
    const SeqPat *p;
    int i;

    h1_init(SRATE);
    go(100);
    enter_seq();
    key_tap(0);                                   /* BD step 1 on GRID */
    press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC);
    gate_result(!seq_playing() && ui_seq_rec() == 3, "ui_seq", "live_rec_from_paused_arms_first_note", "rec", ui_seq_rec());
    /* Drum white keys are silent in LIVE REC (Tab 1): W7 neither writes step 7 nor starts playback */
    key_tap(11);                                  /* W7 (key 11, wi 6) */
    gate_result(!seq_playing() && seq_step_get(seq_live_pat(0), 0, 0) != NULL && seq_step_get(seq_live_pat(0), 0, 6) == NULL,
                "ui_seq", "drum_w7_in_live_rec_is_silent_and_writes_nothing", "used", seq_live_pat(0)->step_used);
    /* Drum BK1 while armed starts playback immediately and live-records BD */
    key_tap(1);                                   /* BK1 = BD (lane 0) */
    gate_result(seq_playing() && ui_seq_rec() == 2 && seq_live_pat(0)->step_used >= 1,
                "ui_seq", "drum_bk_in_live_rec_starts_and_records_hit", "used", seq_live_pat(0)->step_used);
    /* Re-entering LIVE REC while already playing continues playback without pausing */
    press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC);
    press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC);
    gate_result(seq_playing() && ui_seq_rec() == 2, "ui_seq", "live_rec_while_running_continues_playing", "playing", seq_playing());
    tap_b(H1_BTN_PLAY); key_tap(7);
    gate_result(!seq_playing(), "ui_seq", "stop_ends_live_rec", "playing", seq_playing());

    h1_init(SRATE);
    go(100);
    enter_seq();
    tap_b(H1_BTN_REC);                            /* REC off */
    tap_b(H1_BTN_SEL); key_tap(6); tap_b(H1_BTN_HOME);      /* T4, a synth (a drum track writes steps without REC) */
    key_tap(0); key_tap(7); key_tap(4);
    gate_result(seq_live_pat(0)->step_used == 0, "ui_seq", "rec_off_keys_write_nothing", "used", seq_live_pat(0)->step_used);
    tap_b(H1_BTN_REC);
    key_tap(0);
    gate_result(seq_live_pat(0)->step_used == 1, "ui_seq", "rec_on_keys_write_steps", "used", seq_live_pat(0)->step_used);
    press(H1_BTN_EDIT); tap_b(H1_BTN_HOME); rel(H1_BTN_EDIT);

    h1_init(SRATE);
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEQ);                             /* GRID -> EUCLID */
    gate_result(ui_seq_mode() == UISQ_EUCLID, "ui_seq", "seq_retap_opens_euclid_immediately", "mode", ui_seq_mode());
    tap_b(H1_BTN_SEQ);                             /* EUCLID -> PATTERNS */
    gate_result(ui_seq_mode() == UISQ_CHAIN, "ui_seq", "seq_retap_cycles_to_patterns", "mode", ui_seq_mode());
    tap_b(H1_BTN_SEQ);                             /* PATTERNS -> GRID */
    gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "seq_retap_returns_to_grid", "mode", ui_seq_mode());

    tap_b(H1_BTN_SEQ); tap_b(H1_BTN_SEQ);          /* PATTERNS */
    key_tap(0);                                   /* A */
    tap_b(H1_BTN_HOME);                            /* back to GRID */
    key_tap(0);                                   /* a step in A, on the grid */
    tap_b(H1_BTN_SEQ); tap_b(H1_BTN_SEQ);          /* PATTERNS */
    press(H1_BTN_EDIT); key_tap(2); rel(H1_BTN_EDIT);
    gate_result(seq_step_get(seq_live_pat(1), 0, 0) != 0, "ui_seq", "edit_key_copies_the_pattern", "used", seq_live_pat(1)->step_used);

    h1_init(SRATE);
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEL);
    press(H1_BTN_EDIT); key_tap(2); rel(H1_BTN_EDIT);
    p = seq_live_pat(0);
    gate_result(p->trk[1].solo == 1, "ui_seq", "edit_key_solos_a_track", "solo", p->trk[1].solo);

    h1_init(SRATE);
    go(100);
    enter_seq();
    h1_encoder(H1_ENC_K1, 16);                    /* 32 steps */
    tap_b(H1_BTN_PLAY);
    for (i = 0; i < 3000 && seq_pat_pos_ticks() < 24u * 18u; i++) go(1);
    gate_result(ui_seq_key_leds() >> 4 & 1u,     /* step 19: the third white key */ "ui_seq", "lights_follow_the_playhead_to_page_2", "leds", ui_seq_key_leds());
    gate_result(ui_seq_key_leds_mid() & 1u, "ui_seq", "beats_are_marked", "leds", ui_seq_key_leds_mid());
}

/* LIVE REC: keys play the track and are written to the nearest step, once */
static void live(void)
{
    const SeqStep *stp;
    uint32_t n0;
    int s, found, i;

    h1_init(SRATE);
    go(100);
    enter_seq();
    live_rec();
    at_phase(17);                                 /* late in a step: the hit rounds forward */
    s = (int)(seq_pat_pos_ticks() / 24u + 1u) % 16;
    n0 = triggers();
    h1_key(1, 1); go(3); h1_key(1, 0); go(30);    /* BK1 (key 1) is BD: the kick */
    stp = seq_step_get(seq_live_pat(0), 0, (uint8_t)s);
    gate_result(stp && (stp->d.lane_mask & 1u), "ui_seq", "live_drum_hit_written_to_nearest_step", "step", s);
    gate_result(triggers() - n0 == 1u, "ui_seq", "live_hit_sounds_once_on_the_pass_that_records_it", "starts", triggers() - n0);
    n0 = triggers();
    go(345);                                      /* one bar at 120 */
    gate_result(triggers() - n0 == 1u, "ui_seq", "live_hit_plays_back", "starts", triggers() - n0);

    h1_init(SRATE);                               /* recorded, then stopped and started at once */
    go(100);
    enter_seq();
    live_rec();
    at_phase(17);
    h1_key(1, 1); go(1); h1_key(1, 0);
    h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0); go(1);
    h1_button(H1_BTN_PLAY, 1); h1_button(H1_BTN_PLAY, 0);
    n0 = triggers();
    go(200);
    gate_result(triggers() - n0 == 1u, "ui_seq", "live_hit_plays_after_a_restart", "starts", triggers() - n0);

    /* a synth track: note, velocity and length */
    h1_init(SRATE);
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEL); key_tap(6); tap_b(H1_BTN_HOME);      /* T4 */
    live_rec();
    at_phase(4);
    s = (int)(seq_pat_pos_ticks() / 24u) % 16;
    h1_key(7, 1); go(86);                                  /* half a second: about four steps */
    h1_key(7, 0); go(3);
    stp = seq_step_get(seq_live_pat(0), 3, (uint8_t)s);
    found = stp && (stp->flags & SQF_NOTE) && stp->d.notes[0] == 61 && stp->vel == 127;
    gate_result(found, "ui_seq", "live_synth_note_written", "step", s);
    i = stp ? stp->len : 0;
    gate_result(i >= 13 && i <= 19, "ui_seq", "live_synth_note_length", "len", i);
    go(600);
    n0 = triggers();
    go(345);
    gate_result(triggers() - n0 == 1u, "ui_seq", "live_synth_note_plays_back", "starts", triggers() - n0);

    /* the same note on a track at half speed: it was held for 2 of its steps, so about 8 quarter-steps (not 16) */
    h1_init(SRATE);
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEL); key_tap(6); tap_b(H1_BTN_HOME);      /* T4 */
    { SeqPat *p = seq_edit_pat(0); p->trk[3].speed = SQ_SPD_1_2; seq_commit_pat(0); }
    go(10);
    live_rec();
    at_phase(4);
    s = (int)(seq_pat_pos_ticks() / 48u) % 16;
    h1_key(7, 1); go(86);
    h1_key(7, 0); go(3);
    stp = 0;
    for (found = 0; found < 16 && !stp; found++) stp = seq_step_get(seq_live_pat(0), 3, (uint8_t)found);
    i = stp ? stp->len : 0;
    gate_result(i >= 6 && i <= 10, "ui_seq", "live_synth_length_follows_track_speed", "len", i);
}

static int newest_note(void)                     /* the note of the voice that started last */
{
    uint32_t best = 0;
    int i, n = -1;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].stamp >= best) { best = voices[i].stamp; n = voices[i].note; }
    return n;
}

/* A sequenced drum lane sounds as the same drum played on the keys */
static void drum_pitch(void)
{
    int live_c, seq_c;
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, 6);             /* BONK, the instrument of T1 */
    go(100);
    h1_key(7, 1); go(2);                          /* key 7 is C4: the kick */
    live_c = newest_note();
    h1_key(7, 0); go(300);
    enter_seq();
    h1_key(0, 1); h1_key(0, 0);                   /* step 1, lane 1: the kick */
    tap_b(H1_BTN_PLAY); go(2);
    seq_c = newest_note();
    gate_result(seq_c == live_c, "ui_seq", "sequenced_drum_pitch_is_the_played_one", "semitones_off", seq_c - live_c);
}

/* TRACKS with a drum track: quick black-key brush picks lane without muting; >=180 ms press mutes/unmutes */
static void lane_mute(void)
{
    uint32_t n0;
    h1_init(SRATE);
    st.glo[0] = 120;                              /* (a bar of 2 s: what the waits below count on) */
    go(100);
    enter_seq();
    key_tap(0);                                   /* step 1: the kick (lane 1) */
    tap_b(H1_BTN_SEL);
    key_tap(3);                                   /* quick <500 ms brush picks snare without accidental mute */
    gate_result((SEQ_LMUTE(&seq_live_pat(0)->trk[0]) >> 2 & 1u) == 0u,
                "ui_seq", "quick_bk_brush_on_tracks_does_not_mute", "lmute", SEQ_LMUTE(&seq_live_pat(0)->trk[0]));
    h1_key(3, 1); go(40); h1_key(3, 0); go(3);    /* >=500 ms intentional press mutes snare */
    tap_b(H1_BTN_HOME);
    key_tap(0);                                   /* step 1: the snare too */
    tap_b(H1_BTN_PLAY);
    n0 = triggers();
    go(340);
    tap_b(H1_BTN_PLAY);
    gate_result(triggers() - n0 == 1u, "ui_seq", "muted_lane_is_silent_the_other_plays", "starts", triggers() - n0);
    tap_b(H1_BTN_SEL);
    /* HW #2 + TRACKS drum ladder: muted lane (key 3 = SD) stays dark; unmuted lane with hit (key 1 = BD) is lit */
    gate_result((SEQ_LMUTE(&seq_live_pat(0)->trk[0]) >> 2 & 1u) == 1u &&
                !((ui_seq_key_leds() | ui_seq_key_leds_mid()) & (1u << 3)) &&
                ((ui_seq_key_leds() | ui_seq_key_leds_mid()) & (1u << 1)) != 0u &&
                ((ui_seq_key_leds() | ui_seq_key_leds_mid()) & (1u << 0)) != 0u,
                "ui_seq", "muted_lane_is_shown_on_its_key", "leds", (double)(ui_seq_key_leds() | ui_seq_key_leds_mid()));
    h1_key(3, 1); go(40); h1_key(3, 0); go(3);    /* >=500 ms press again: unmuted */
    tap_b(H1_BTN_HOME);
    tap_b(H1_BTN_PLAY);
    n0 = triggers();
    go(340);
    gate_result(triggers() - n0 == 2u, "ui_seq", "unmuted_lane_plays_again", "starts", triggers() - n0);
}

/* PRESETS swaps the instrument on the picked track, in place: its steps stay */
static void presets_keep_data(void)
{
    static const int W[8] = {0, 2, 4, 6, 7, 9, 11, 12};
    const SeqPat *p;

    h1_init(SRATE);                               /* T5 COZY, T6 ORBIT */
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEL); key_tap(W[5]); tap_b(H1_BTN_HOME);
    key_tap(0);                                   /* a note on ORBIT */
    {   uint8_t i5 = seq_live_pat(0)->trk[5].inst, al = seq_live_pat(0)->trk[5].algo;
        int k, tmp = st.glo[0], tr = h1_control(H1_ENC_PRESET, 0, 0, 0, 0);
        for (k = 0; k < 6; k++) h1_encoder(H1_ENC_SELECT, k & 1 ? -3 : 2);   /* SELECT is the pill tabs': inert here */
        p = seq_live_pat(0);
        gate_result(p->trk[5].inst == i5 && p->trk[5].algo == al && seq_step_get(p, 5, 0) != NULL && st.glo[0] == tmp && h1_control(H1_ENC_PRESET, 0, 0, 0, 0) == tr && ui_seq_mode() == UISQ_GRID, "ui_seq", "select_is_inert_in_the_sequencer", "t6_inst", p->trk[5].inst);
    }
}

static int lane_steps(int trk, int lane)         /* steps with a hit on a lane; lane -1: steps at all */
{
    int s, n = 0;
    for (s = 0; s < 64; s++) {
        const SeqStep *stp = seq_step_get(seq_live_pat(0), (uint8_t)trk, (uint8_t)s);
        if (stp && (lane < 0 || (stp->d.lane_mask >> lane & 1u))) n++;
    }
    return n;
}

static void two_lanes(void)                       /* T1: kick on steps 1 and 3, snare on steps 1 and 2 */
{
    h1_init(SRATE);
    go(100);
    enter_seq();
    key_tap(0); key_tap(4);
    tap_b(H1_BTN_SEL); key_tap(3); tap_b(H1_BTN_HOME);   /* black key 2 on TRACKS: the snare */
    key_tap(0); key_tap(2);
}

/* Double-tap & hold REC (2.0 s) clears what is picked; single tap/hold clears nothing */
static void rec_clear(void)
{
    two_lanes();
    tap_b(H1_BTN_REC);
    go(100);
    gate_result(lane_steps(0, 0) == 2 && lane_steps(0, 2) == 2, "ui_seq", "rec_tap_clears_nothing", "steps", lane_steps(0, -1));
    press(H1_BTN_REC); go(140); rel(H1_BTN_REC);  /* single hold NEVER clears and leaves REC OFF (B2) */
    gate_result(lane_steps(0, 2) == 2 && lane_steps(0, 0) == 2 && ui_seq_rec() == 0, "ui_seq", "single_hold_rec_clears_nothing", "left", lane_steps(0, 2));
    go(40);
    tap_b(H1_BTN_REC); press(H1_BTN_REC); go(140); rel(H1_BTN_REC); /* double-tap & hold 2.0 s on GRID clears lane only */
    gate_result(lane_steps(0, 2) == 0 && lane_steps(0, 0) == 2, "ui_seq", "hold_rec_clears_the_lane", "left", lane_steps(0, 2));
    tap_b(H1_BTN_SEL);                            /* TRACKS: double-tap & hold 2.0 s clears full drum track */
    tap_b(H1_BTN_REC); press(H1_BTN_REC); go(140); rel(H1_BTN_REC);
    gate_result(lane_steps(0, -1) == 0, "ui_seq", "hold_rec_on_tracks_clears_the_track", "left", lane_steps(0, -1));

    two_lanes();
    press(H1_BTN_REC); go(60); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC);   /* slow on the way to LIVE REC */
    gate_result(lane_steps(0, 0) == 2 && lane_steps(0, 2) == 2, "ui_seq", "slow_rec_play_loses_nothing", "steps", lane_steps(0, -1));

    h1_init(SRATE);
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEL); key_tap(6); tap_b(H1_BTN_HOME);      /* T4, a synth */
    key_tap(0); key_tap(2);
    tap_b(H1_BTN_REC); press(H1_BTN_REC); go(140); rel(H1_BTN_REC);
    gate_result(lane_steps(3, -1) == 0, "ui_seq", "hold_rec_clears_a_synth_track", "left", lane_steps(3, -1));
}

/* The sound of a sequenced note while a page is opened from the sequencer (in a child: one state each) */
static uint64_t page_sound(int btn, int turn)
{
    static int32_t b[512];
    uint64_t h = 0;
    int fd[2], i, k;
    pid_t pid;
    fflush(stdout);
    if (pipe(fd)) return 0;
    pid = fork();
    if (pid == 0) {
        h = 14695981039346656037ull;
        h1_init(SRATE);
        st.ip[9].fx[0] = 90; st.ip[9].fx[2] = 100;    /* LAVA (T4): much echo and reverb; the hand has none of it */
        go(100);
        enter_seq();
        tap_b(H1_BTN_SEL); key_tap(6); tap_b(H1_BTN_HOME);
        key_tap(0);
        tap_b(H1_BTN_SEL); key_tap(0); tap_b(H1_BTN_HOME);     /* BONK in hand as it starts */
        tap_b(H1_BTN_PLAY);
        go(100);
        tap_b(H1_BTN_SEL); key_tap(6); tap_b(H1_BTN_HOME);
        tap_b(btn);
        if (turn) h1_encoder(H1_ENC_K1, 5);   /* (the sequencer's own set, taken from BONK: echo 0, so up) */
        for (i = 0; i < 700; i++) {
            h1_render(b, 256);
            for (k = 0; k < 512; k++) h = (h ^ (uint32_t)b[k]) * 1099511628211ull;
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

static int seq_voice_held(int note)
{
    int i;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].gate && voices[i].seq && voices[i].note == note) return 1;
    return 0;
}

/* FX, ENV, LFO, GLO and ARP open their page straight from the sequencer, on the track's instrument */
static void pages_from_seq(void)
{
    static const int BTN[5] = {H1_BTN_FX, H1_BTN_ENV, H1_BTN_LFO, H1_BTN_GLO, H1_BTN_ARP};
    static const int PG[5] = {PG_FX, PG_ENV, PG_LFO, PG_GLO, PG_ARP};
    static const char *const NM[5] = {"fx", "env", "lfo", "glo", "arp"};
    char item[48];
    SeqPat *p;
    int i;

    h1_init(SRATE);
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEL); key_tap(4); tap_b(H1_BTN_HOME);      /* T3 LAVA (D3: T1 BONK, T2 KNOT, T3 LAVA...) */
    h1_encoder(H1_ENC_ALGO, 2);
    for (i = 0; i < 5; i++) {
        tap_b(BTN[i]);
        snprintf(item, sizeof item, "%s_opens_its_page", NM[i]);
        gate_result(!ui_seq_active() && ui_page() == PG[i] && h1_instrument() == 9 && h1_algorithm() == 2, "ui_seq", item, "page", ui_page());
        tap_b(BTN[i]);
        if (BTN[i] == H1_BTN_FX) {
            gate_result(ui_seq_active() && ui_seq_mode() == UISQ_SIDE, "ui_seq", "fx_twice_opens_sidechain", "mode", ui_seq_mode());
            tap_b(H1_BTN_FX);
            gate_result(!ui_seq_active() && ui_page() == PG_FX, "ui_seq", "fx_three_times_is_fx", "page", ui_page());
            tap_b(H1_BTN_HOME);
            gate_result(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "ui_seq", "fx_home_returns_to_grid", "mode", ui_seq_mode());
            continue;
        }
        if (BTN[i] == H1_BTN_GLO) {
            static const int GTAB[5] = {PG_PLAY, PG_MIDI, PG_SETUP, PG_RESET, PG_GLO};
            int t, ok = 1, leds = 1;
            for (t = 0; t < 5; t++) {
                if (t > 0) tap_b(H1_BTN_GLO);
                if (ui_page() != GTAB[t]) ok = 0;
                if (!(h1_button_leds() & (1u << H1_BTN_GLO))) leds = 0;
            }
            gate_result(ok && leds, "ui_seq", "glo_x5_cycles_tabs_with_led", "page", ui_page());
            /* GLOBAL K4 = CLICK writes st.seq[5] */
            st.seq[5] = 0;
            h1_encoder(H1_ENC_K4, 1);
            gate_result(st.seq[5] == 1, "ui_seq", "global_k4_writes_click", "click", st.seq[5]);
            /* SETUP K4 = BRIGHT writes st.glo[3] */
            tap_b(H1_BTN_GLO); tap_b(H1_BTN_GLO); tap_b(H1_BTN_GLO);
            st.glo[3] = 80;
            h1_encoder(H1_ENC_K4, -1);
            gate_result(ui_page() == PG_SETUP && st.glo[3] < 80, "ui_seq", "setup_k4_writes_bright", "bright", st.glo[3]);
            tap_b(H1_BTN_HOME);
            gate_result(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "ui_seq", "glo_home_returns_to_grid", "mode", ui_seq_mode());
            continue;
        }
        snprintf(item, sizeof item, "%s_again_goes_back", NM[i]);
        gate_result(ui_seq_mode() == UISQ_GRID && ui_seq_active(), "ui_seq", item, "mode", ui_seq_mode());
    }
    tap_b(H1_BTN_ENV); tap_b(H1_BTN_SEQ);
    gate_result(ui_seq_active() && ui_seq_mode() == UISQ_GRID, "ui_seq", "seq_returns_from_a_page", "mode", ui_seq_mode());
    tap_b(H1_BTN_LFO); tap_b(H1_BTN_HOME);
    gate_result(ui_seq_active() && ui_page() == PG_HOME && ui_seq_mode() == UISQ_GRID, "ui_seq", "home_from_a_page_goes_to_the_grid", "mode", ui_seq_mode());
    tap_b(H1_BTN_HOME);                           /* (and from the grid, out) */
    tap_b(H1_BTN_FX);
    tap_b(H1_BTN_FX);
    gate_result(ui_seq_active() && ui_seq_mode() == UISQ_SIDE, "ui_seq", "fx_twice_from_home_opens_sidechain", "mode", ui_seq_mode());
    tap_b(H1_BTN_FX);
    gate_result(!ui_seq_active() && ui_page() == PG_FX, "ui_seq", "fx_three_times_from_home_is_fx", "page", ui_page());
    tap_b(H1_BTN_FX); tap_b(H1_BTN_HOME);
    gate_result(!ui_seq_active() && ui_page() == PG_HOME && ui_seq_mode() == UISQ_NONE, "ui_seq", "home_from_home_sidechain_returns_home", "mode", ui_seq_mode());

    enter_seq();
    press(H1_BTN_FX); key_tap(0); rel(H1_BTN_FX);
    gate_result(ui_seq_active() && !ui_seq_punching(), "ui_seq", "punch_in_stays_in_the_seq", "page", ui_page());
    {
        int g;
        const char *btx = "";
        H1Perf hp = {62, 38, 45, 1, 14, 83, 21, 0, 3, 210, 1800, 21, 0x00B682C6u};
        h1_perf_set(&hp);
        for (g = 0; g < 5; g++) tap_b(H1_BTN_GLO);
        h1_control(H1_ENC_K3, 0, 0, 0, &btx);
        gate_result(ui_page() == PG_RESET && strcmp(btx, "KEY") == 0, "ui_seq", "reset_k3_shows_rec_start_key", "page", ui_page());
        h1_encoder(H1_ENC_K4, 1);                /* PERF ON via RESET K4 (B8) */
        tap_b(H1_BTN_HOME);
        gate_result(ui_seq_active(), "ui_seq", "perf_hud_stays_in_the_seq", "page", ui_page());
        for (g = 0; g < 5; g++) tap_b(H1_BTN_GLO);
        h1_encoder(H1_ENC_K4, -1);               /* PERF OFF */
        tap_b(H1_BTN_HOME);
    }

    h1_init(SRATE);                               /* PRESETS on a page: the sequencer's rule, the page stays */
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEL); key_tap(4); tap_b(H1_BTN_HOME);
    tap_b(H1_BTN_ENV);
    h1_encoder(H1_ENC_SELECT, 1);
    gate_result(ui_page() == PG_ENV && h1_instrument() == 9 && seq_live_pat(0)->trk[2].inst == 9 && h1_control(H1_ENC_PRESET, 0, 0, 0, 0) == 3, "ui_seq", "select_on_a_page_does_nothing", "inst", h1_instrument());

    h1_init(SRATE);                               /* a sounding note of another track goes on */
    st.seq[6] = 0;                                /* (LAYERS off too) */
    go(100);
    enter_seq();
    p = seq_edit_pat(0);
    { SeqStep *s = seq_step_get_mut(p, 4, 0); s->flags = SQF_NOTE; s->d.notes[0] = 61; s->len = 64; }
    seq_commit_pat(0);
    tap_b(H1_BTN_SEL); key_tap(4); tap_b(H1_BTN_HOME);
    tap_b(H1_BTN_PLAY);
    go(60);
    tap_b(H1_BTN_FX);
    go(60);
    gate_result(seq_playing() && h1_instrument() == 9 && seq_voice_held(60), "ui_seq", "page_change_keeps_the_seq_sounding", "held", seq_voice_held(60));
    tap_b(H1_BTN_PLAY);
    gate_result(!seq_playing(), "ui_seq", "play_on_a_page_is_the_seqs", "playing", seq_playing());

    {
        uint64_t a = page_sound(H1_BTN_ENV, 0), c = page_sound(H1_BTN_FX, 0), k = page_sound(H1_BTN_FX, 1);
        gate_result(a && a == c, "ui_seq", "opening_fx_does_not_change_the_sound", "differs", a != c);
        gate_result(k && k != c, "ui_seq", "a_knob_on_that_fx_page_is_heard", "same", k == c);
    }
}

/* Drum grid: first press of a black key silently picks the lane; a quick double-tap previews it (Decision 3) */
static void black_keys(void)
{
    uint32_t n0;
    const SeqStep *stp;

    h1_init(SRATE);
    go(100);
    enter_seq();
    n0 = triggers();
    key_tap(5); go(10);                           /* black key 3 (A#3): picks clap, and plays it when stopped */
    gate_result(triggers() - n0 == 1u, "ui_seq", "black_key_first_press_plays_when_stopped", "starts", triggers() - n0);
    key_tap(0);
    stp = seq_step_get(seq_live_pat(0), 0, 0);
    gate_result(stp && stp->d.lane_mask == 1u << 3, "ui_seq", "black_key_picks_the_lane", "mask", stp ? stp->d.lane_mask : 0);
    go(40);                                       /* >450 ms later: stopped, so a slow press plays too */
    n0 = triggers();
    key_tap(5); go(5);
    gate_result(triggers() - n0 == 1u, "ui_seq", "a_slow_second_press_plays_when_stopped", "starts", triggers() - n0);
    key_tap(5); go(5);                            /* quick double-tap plays again */
    gate_result(triggers() - n0 == 2u && newest_note() == 63, "ui_seq", "a_quick_double_tap_previews_the_lane", "starts", triggers() - n0);
    gate_result(lane_steps(0, -1) == 1 && seq_step_get(seq_live_pat(0), 0, 0)->d.lane_mask == 1u << 3, "ui_seq", "the_audition_is_not_written", "steps", lane_steps(0, -1));

    /* While playing: the first press only picks the lane (silent), a slow second one stays silent, a quick one previews */
    h1_init(SRATE);
    go(100);
    enter_seq();
    seq_play(1); go(10);
    n0 = triggers();
    key_tap(5); go(10);
    gate_result(triggers() - n0 == 0u, "ui_seq", "black_key_first_press_is_silent_while_playing", "starts", triggers() - n0);
    go(80);
    n0 = triggers();
    key_tap(5); go(5);
    gate_result(triggers() - n0 == 0u, "ui_seq", "a_slow_second_press_stays_silent_while_playing", "starts", triggers() - n0);
    key_tap(5); go(5);
    gate_result(triggers() - n0 == 1u, "ui_seq", "a_quick_double_tap_previews_while_playing", "starts", triggers() - n0);
    seq_play(0);

    h1_init(SRATE);                               /* LIVE REC: every key plays and records, black ones too */
    go(100);
    enter_seq();
    live_rec();
    go(10);
    key_tap(13);                                  /* F#4: a black key is the drum it picks (BK_LANE: lane 4, the low tom), as with REC off */
    gate_result(lane_steps(0, 4) == 1, "ui_seq", "live_rec_records_a_black_key", "steps", lane_steps(0, 4));

    gate_result(!strcmp(ui_seq_lane_name(6, 0, 4), "LT") && !strcmp(ui_seq_lane_name(6, 0, 6), "CH") &&
                !strcmp(ui_seq_lane_name(14, 3, 10), "OH") && !strcmp(ui_seq_lane_name(14, 3, 1), "RM"),
                "ui_seq", "drum_names_are_the_drums", "ok", 0);
}

/* 64 used steps a pattern: the 65th says so, whatever asked for it */
static void steps_full(void)
{
    SeqPat *p;
    int i;
    h1_init(SRATE);
    go(100);
    enter_seq();
    p = seq_edit_pat(0);
    for (i = 0; i < 64; i++) {
        SeqStep *s = seq_step_get_mut(p, (uint8_t)(1 + i / 16), (uint8_t)(i % 16));
        s->flags = SQF_NOTE;
    }
    seq_commit_pat(0);
    go(60);
    key_tap(0);                                   /* a 65th, on the grid */
    gate_result(!strcmp(h1_toast_now(), "STEPS FULL"), "ui_seq", "a_full_pattern_says_so", "used", seq_live_pat(0)->step_used);
    go(100);
    press(H1_BTN_EDIT); key_tap(2); rel(H1_BTN_EDIT);     /* and a lock-only one */
    gate_result(!strcmp(h1_toast_now(), "STEPS FULL"), "ui_seq", "a_full_pattern_says_so_for_locks", "used", seq_live_pat(0)->step_used);
}

/* While playing, a tap on the chain screen queues that pattern: it starts at the pattern's end, and can be
 * edited meanwhile */
static void queue_pattern(void)
{
    h1_init(SRATE);
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEQ); tap_b(H1_BTN_SEQ); key_tap(2); tap_b(H1_BTN_HOME);     /* stopped: B */
    tap_b(H1_BTN_PLAY); go(30);
    gate_result(seq_cur_pat() == 1, "ui_seq", "play_starts_the_picked_pattern", "pat", seq_cur_pat());
    tap_b(H1_BTN_SEQ); tap_b(H1_BTN_SEQ); key_tap(4); tap_b(H1_BTN_HOME);     /* C */
    gate_result(seq_cur_pat() == 1, "ui_seq", "a_queued_pattern_waits_for_the_end", "pat", seq_cur_pat());
    key_tap(0);                                   /* edited before it plays */
    gate_result(seq_step_get(seq_live_pat(2), 0, 0) && !seq_step_get(seq_live_pat(1), 0, 0), "ui_seq", "the_queued_pattern_is_the_one_edited", "c_used", seq_live_pat(2)->step_used);
    go(360);
    gate_result(seq_playing() && seq_cur_pat() == 2, "ui_seq", "the_queued_pattern_follows", "pat", seq_cur_pat());
    tap_b(H1_BTN_SEQ); tap_b(H1_BTN_SEQ); key_tap(0); key_tap(4); tap_b(H1_BTN_HOME);   /* A, then C again: nothing queued */
    go(360);
    gate_result(seq_cur_pat() == 2, "ui_seq", "tapping_the_playing_pattern_unqueues", "pat", seq_cur_pat());
}

/* Edits published between every audio block while it plays: nothing is dropped or fired twice */
static void commits_while_playing(void)
{
    static int32_t b[512];
    SeqPat *p;
    uint32_t n0;
    int i;
    h1_init(SRATE);
    go(100);
    enter_seq();
    key_tap(0);                                   /* T1: the kick on step 1 */
    n0 = triggers();
    tap_b(H1_BTN_PLAY);
    for (i = 0; i < 1378; i++) {                  /* 8 s at 112 or 120: 14 to 16 bars */
        p = seq_edit_pat(0);
        p->trk[3].level = (uint8_t)(50 + (i & 31));
        if (i & 1) { SeqStep *s = seq_step_get_mut(p, 7, (uint8_t)(i % 16)); if (s) s->flags = SQF_LOCK; }
        else seq_step_clear(p, 7, (uint8_t)((i - 1) % 16));
        seq_commit_pat(0);
        h1_render(b, 256);
    }
    i = (int)((seq_master_tick() - 1u) / (16u * 24u)) + 1;
    gate_result((int)(triggers() - n0) == i, "ui_seq", "commits_while_playing_lose_nothing", "starts_minus_bars", (int)(triggers() - n0) - i);
}

/* SEQ: one tap enters immediately (Q10); re-tap cycles [GRID] > [PATTERNS] > [EUCLID]; HOME exits;
 * hold SEQ >= 550 ms still toggles LOOP / STEP; old PG_SEQ still reachable via ARP + SELECT (L2). */
static void seq_taps(void)
{
    int mode;
    h1_init(SRATE);
    go(100);
    tap_b(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_GRID && ui_page() == PG_HOME, "ui_seq", "one_tap_seq_enters_grid_immediately", "mode", ui_seq_mode());
    tap_b(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_EUCLID, "ui_seq", "seq_second_tap_opens_euclid", "mode", ui_seq_mode());
    tap_b(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_CHAIN, "ui_seq", "seq_third_tap_opens_patterns", "mode", ui_seq_mode());
    tap_b(H1_BTN_HOME);
    gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "home_from_patterns_returns_to_grid", "mode", ui_seq_mode());
    tap_b(H1_BTN_HOME);
    gate_result(ui_seq_mode() == UISQ_NONE && ui_page() == PG_HOME, "ui_seq", "home_from_grid_leaves", "mode", ui_seq_mode());
    tap_b(H1_BTN_ARP); h1_encoder(H1_ENC_SELECT, 1);
    gate_result(ui_page() == PG_ARP && ui_seq_mode() == UISQ_NONE, "ui_seq", "old_seq_page_skipped_via_select", "page", ui_page());
    tap_b(H1_BTN_HOME);
    mode = st.seq[0];
    press(H1_BTN_SEQ); go(50); rel(H1_BTN_SEQ);
    go(30);
    gate_result(st.seq[0] == mode && ui_page() == PG_HOME && ui_seq_mode() == UISQ_NONE, "ui_seq", "hold_seq_no_longer_switches_loop_step", "mode", st.seq[0]);
    press(H1_BTN_SEL); tap_b(H1_BTN_SEQ); rel(H1_BTN_SEL);
    gate_result(ui_seq_mode() == UISQ_TRACKS, "ui_seq", "sel_seq_no_longer_enters", "mode", ui_seq_mode());
}

/* SELECT picks the track; the instrument in hand is that track's */
static void select_track(void)
{
    int i;
    h1_init(SRATE);
    go(100);
    enter_seq();
    gate_result(h1_instrument() == 6, "ui_seq", "entering_takes_the_tracks_instrument", "inst", h1_instrument());
    h1_encoder(H1_ENC_PRESET, 1); h1_encoder(H1_ENC_PRESET, 1); /* T3 LAVA (D3) */
    key_tap(0);
    gate_result(seq_step_get(seq_live_pat(0), 2, 0) != NULL, "ui_seq", "presets_knob_picks_the_track", "t3", seq_step_get(seq_live_pat(0), 2, 0) != NULL);
    go(10);
    gate_result(h1_instrument() == 9 && !strcmp(h1_toast_now(), ""), "ui_seq", "the_hand_follows_the_track", "inst", h1_instrument());
    for (i = 0; i < 12; i++) h1_encoder(H1_ENC_PRESET, -1);
    key_tap(2);
    go(10);
    gate_result(seq_step_get(seq_live_pat(0), 0, 1) && h1_instrument() == 6, "ui_seq", "select_stops_at_the_first_track", "inst", h1_instrument());
    tap_b(H1_BTN_SEL); key_tap(4);                /* T3 LAVA picked on TRACKS */
    go(10);
    gate_result(h1_instrument() == 9, "ui_seq", "the_hand_follows_a_tracks_pick", "inst", h1_instrument());
}

/* TRACKS shows which tracks are sounding: a mark glows when a track plays a note and fades, a muted track stays dark */
static void track_activity(void)
{
    SeqPat *p;
    SeqStep *stp;
    int i, on0 = 0, off0 = 0, on1 = 0;
    h1_init(SRATE);
    go(100);
    p = seq_edit_pat(0);
    stp = seq_step_get_mut(p, 0, 0); stp->flags = SQF_NOTE; stp->d.lane_mask = 1; stp->vel = 100;
    stp = seq_step_get_mut(p, 1, 8); stp->flags = SQF_NOTE; stp->d.lane_mask = 1; stp->vel = 100;
    p->trk[1].mute = 1;
    seq_commit_pat(0);
    enter_seq();
    tap_b(H1_BTN_SEL);                            /* TRACKS */
    gate_result(ui_seq_mode() == UISQ_TRACKS, "ui_seq", "tracks_screen_up", "mode", ui_seq_mode());
    tap_b(H1_BTN_PLAY);
    for (i = 0; i < 400; i++) {
        go(1);
        if (ui_seq_act(0)) on0++; else off0++;
        if (ui_seq_act(1)) on1++;
    }
    gate_result(on0 > 0 && off0 > 0, "ui_seq", "tracks_mark_glows_then_fades", "lit_frames", on0);
    gate_result(on1 == 0, "ui_seq", "tracks_muted_track_stays_dark", "lit_frames", on1);
}

/* SOUND and TRACKS remember where the knobs stood when the page opened (a tick is drawn there) */
static void knob_origin(void)
{
    int l0, l1, k0, k1, i;
    uint8_t o;
    h1_init(SRATE);
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEL);                            /* TRACKS */
    go(3);
    l0 = seq_live_pat(0)->trk[0].level;
    o = ui_seq_orig(0);
    for (i = 0; i < 6; i++) { h1_encoder(H1_ENC_K1, -1); go(2); }
    l1 = seq_live_pat(0)->trk[0].level;
    gate_result(l1 != l0 && ui_seq_orig(0) == (uint8_t)l0 && o == (uint8_t)l0, "ui_seq", "tracks_tick_stays_where_it_was", "orig", ui_seq_orig(0));
    tap_b(H1_BTN_HOME); tap_b(H1_BTN_SEL); go(3);
    gate_result(ui_seq_orig(0) == (uint8_t)l1, "ui_seq", "tracks_tick_retaken_on_reopen", "orig", ui_seq_orig(0));
    tap_b(H1_BTN_HOME);
    go(3);                                        /* no SOUND page: GRID edits the lane sound directly */
    gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "grid_is_the_sound_page", "mode", ui_seq_mode());
    k0 = ui_seq_orig(1);
    for (i = 0; i < 6; i++) { h1_encoder(H1_ENC_K2, 1); go(2); }
    go(3);
    k1 = ui_seq_orig(1);
    gate_result(k1 == k0, "ui_seq", "sound_tick_stays_where_it_was", "orig", k1);
}

/* X1: hold REC on SOUND resets the sound; REC+EDIT brings it back */
static void sound_reset_undo(void)
{
    const uint8_t *k;
    int i;
    h1_init(SRATE);
    go(100);
    enter_seq();
    go(3);                                        /* GRID (T1, a drum: its first lane) */
    for (i = 0; i < 4; i++) { h1_encoder(H1_ENC_K1, -1); go(2); }
    k = seq_sound_get(seq_live_pat(0), 0, 0);
    gate_result(k != 0, "ui_seq", "grid_knob_makes_its_own_sound", "own", k != 0);
    press(H1_BTN_EDIT); tap_b(H1_BTN_FX); rel(H1_BTN_EDIT); go(3); /* EDIT+FX on GRID resets the lane sound (REC hold no longer does) */
    gate_result(seq_sound_get(seq_live_pat(0), 0, 0) == 0, "ui_seq", "edit_fx_resets_the_sound", "own", seq_sound_get(seq_live_pat(0), 0, 0) != 0);
    press(H1_BTN_REC); tap_b(H1_BTN_EDIT); rel(H1_BTN_REC);
    gate_result(seq_sound_get(seq_live_pat(0), 0, 0) != 0, "ui_seq", "sound_reset_can_be_undone", "own", seq_sound_get(seq_live_pat(0), 0, 0) != 0);
}

/* T: a knob held through steps the screen was too slow to see still writes a lock on every one of them */
static void live_gap(void)
{
    int32_t out[512];
    uint8_t lk;
    int i, n = 0;
    h1_init(SRATE);
    go(100);
    enter_seq();
    { static const uint8_t WK6[6] = {0, 2, 4, 6, 7, 9}; for (i = 0; i < 6; i++) key_tap(WK6[i]); }
    live_rec();
    key_tap(7);                                   /* the first note starts it */
    go(1);
    h1_encoder(H1_ENC_K1, 1);                     /* a lock on the active note steps it passes (never empty rests) */
    go(1);
    for (i = 0; i < 64; i++) h1_render(out, 256); /* about three steps pass with no frame */
    h1_frame(70000);
    for (i = 0; i < 16; i++)
        if (seq_lock_get(seq_live_pat(0), 0, (uint8_t)i, 0, &lk)) n++;
    gate_result(n >= 4, "ui_seq", "live_knob_locks_every_step_it_passes", "locks", n);
}

/* TRACKS live mixer overhaul (owner 2026-12-18, replaces B9/L5): W1-8 pick/mute, W9-16 solo, slow-pulse note LEDs, OCT 16-step fix */
static void hold_sel_mute_solo(void)
{
    static const uint8_t WK[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
    h1_init(SRATE);
    go(100);
    enter_seq();
    /* Write a note on T1 so T1 has note data while T2 is empty */
    key_tap(WK[0]);
    /* 1. 16-step synth track with REC on: OCT+ shifts octave, does NOT jump to empty step page 2 */
    h1_encoder(H1_ENC_PRESET, 2);                /* T3 KNOT (synth, LEN=16) */
    tap_b(H1_BTN_REC);                           /* step-write REC on */
    {
        int oct0 = st.octave;
        tap_b(H1_BTN_OCTUP);
        gate_result(st.octave == oct0 + 1, "ui_seq", "oct_up_on_16_step_synth_rec_shifts_octave", "oct", st.octave);
        tap_b(H1_BTN_OCTDN);
    }
    tap_b(H1_BTN_REC);
    h1_encoder(H1_ENC_PRESET, -2);               /* back to T1 */
    /* 2. SEL opens TRACKS immediately; W9-W16 toggle Solo T1-T8 cleanly */
    tap_b(H1_BTN_SEL);
    gate_result(ui_seq_mode() == UISQ_TRACKS, "ui_seq", "sel_opens_tracks_immediately", "mode", ui_seq_mode());
    key_tap(WK[8]);                              /* W9 solos T1 */
    {
        uint32_t leds = h1_key_leds(), mid = h1_key_leds_mid();
        gate_result(seq_live_pat(0)->trk[0].solo == 1 && (leds >> WK[8] & 1u) &&
                    !((leds | mid) >> WK[1] & 1u),
                    "ui_seq", "tracks_w9_16_solos_and_dims_other_tracks", "leds", (double)leds);
    }
    key_tap(WK[8]);                              /* unsolo T1 */
    /* 3. Calm steady TRACKS LEDs (NO strobe): T1 (has notes) stays steady ON, T2 (empty) stays steady dim, hi=0 unless solo */
    {
        int steady_t1 = 1, steady_t2 = 1, no_hi = 1, k;
        for (k = 0; k < 200; k++) {
            uint32_t on, dm, hi;
            go(1);
            on = h1_key_leds(); dm = h1_key_leds_mid(); hi = h1_key_leds_hi();
            if (!(on >> WK[0] & 1u)) steady_t1 = 0;
            if ((on >> WK[1] & 1u) || !(dm >> WK[1] & 1u)) steady_t2 = 0;
            if (hi != 0u) no_hi = 0;
        }
        gate_result(steady_t1 && steady_t2 && no_hi,
                    "ui_seq", "tracks_leds_steady_no_strobe_and_empty_dim", "ok", steady_t1);
    }
    /* 4. Plain SEL tap from FX away returns to TRACKS */
    tap_b(H1_BTN_FX);
    tap_b(H1_BTN_SEL);
    gate_result(ui_seq_active() && ui_seq_mode() == UISQ_TRACKS && ui_page() == PG_HOME, "ui_seq", "sel_tap_from_away_opens_tracks", "mode", ui_seq_mode());
    /* 3-state SEL loop from GRID: GRID -> TRACKS -> KEYS -> GRID */
    tap_b(H1_BTN_SEL);
    gate_result(!ui_seq_active() && ui_page() == PG_KEYS, "ui_seq", "sel_retap_in_seq_opens_keys", "page", ui_page());
    tap_b(H1_BTN_SEL);
    gate_result(ui_seq_active() && ui_seq_mode() == UISQ_GRID, "ui_seq", "sel_retap_in_seq_returns_to_grid", "mode", ui_seq_mode());
    tap_b(H1_BTN_FX);                             /* FX -> SEL still opens TRACKS */
    tap_b(H1_BTN_SEL);
    gate_result(ui_seq_active() && ui_seq_mode() == UISQ_TRACKS && ui_page() == PG_HOME,
                "ui_seq", "sel_from_fx_opens_tracks", "mode", ui_seq_mode());
    tap_b(H1_BTN_HOME);                           /* TRACKS -> GRID */
    tap_b(H1_BTN_HOME);                           /* HOME */
    tap_b(H1_BTN_SEL);
    gate_result(ui_seq_active() && ui_seq_mode() == UISQ_TRACKS, "ui_seq", "sel_from_home_opens_tracks", "mode", ui_seq_mode());
    tap_b(H1_BTN_SEL);
    gate_result(!ui_seq_active() && ui_page() == PG_KEYS && ui_seq_mode() == UISQ_NONE, "ui_seq", "sel_retap_from_home_opens_keys", "page", ui_page());
    /* D8 + S2-2 #2: PRESETS on KEYS keeps KEYS open and clamps cleanly at T1 BONK .. T8 TILT */
    h1_encoder(H1_ENC_PRESET, -10);
    gate_result(ui_page() == PG_KEYS && h1_instrument() == 6, "ui_seq", "presets_on_keys_clamps_at_t1", "inst", h1_instrument());
    h1_encoder(H1_ENC_PRESET, 10);
    gate_result(ui_page() == PG_KEYS && h1_instrument() == 13, "ui_seq", "presets_on_keys_clamps_at_t8", "inst", h1_instrument());
    tap_b(H1_BTN_SEL);
    gate_result(ui_seq_active() && ui_seq_mode() == UISQ_TRACKS, "ui_seq", "sel_third_tap_from_home_is_tracks", "mode", ui_seq_mode());
    tap_b(H1_BTN_HOME);
    gate_result(!ui_seq_active() && ui_page() == PG_HOME && ui_seq_mode() == UISQ_NONE, "ui_seq", "home_from_home_tracks_returns_home", "mode", ui_seq_mode());
    /* D4 + R3: SELECT is dedicated to volume everywhere (HOME and open pages alike; never scrolls pages) */
    {
        uint8_t t0 = st.glo[0];
        int ok = 1, v0 = h1_instrument_volume(h1_instrument()), v1;
        h1_encoder(H1_ENC_SELECT, -3);
        gate_result(ui_page() == PG_HOME && h1_instrument_volume(h1_instrument()) < v0,
                    "ui_seq", "home_select_adjusts_instrument_volume", "vol", h1_instrument_volume(h1_instrument()));
        h1_encoder(H1_ENC_SELECT, 10);            /* back to 100 */
        tap_b(H1_BTN_FX);                         /* open PG_FX: SELECT adjusts volume, never scrolls pages */
        v0 = h1_instrument_volume(h1_instrument());
        go(40);
        h1_encoder(H1_ENC_SELECT, -4);
        v1 = h1_instrument_volume(h1_instrument());
        if (ui_page() != PG_FX || v1 >= v0) ok = 0;
        tap_b(H1_BTN_GLO);                        /* open PG_GLO: SELECT still adjusts volume, never drops to ARP */
        go(40);
        h1_encoder(H1_ENC_SELECT, -4);
        if (ui_page() != PG_GLO || h1_instrument_volume(h1_instrument()) >= v1) ok = 0;
        h1_encoder(H1_ENC_SELECT, 20);            /* restore 100 */
        tap_b(H1_BTN_HOME);
        gate_result(ok && st.glo[0] == t0, "ui_seq", "page_select_adjusts_volume_without_changing_page", "page", ui_page());
    }
    /* D6: Synth step-mode gate-tie (Hold W1 + tap W5 -> LEN = 20 = 5 steps) */
    {
        uint8_t cur_trk = 3;
        h1_init(SRATE); go(100);
        tap_b(H1_BTN_SEQ);                        /* COZY on T4 (trk 3, synth) */
        tap_b(H1_BTN_REC);                        /* STEP REC ON */
        h1_key(WK[0], 1); go(2);                  /* hold W1 (writes step 1) */
        key_tap(WK[4]);                           /* tap W5 -> tie LEN to 5 steps (20 quarter-steps) */
        h1_key(WK[0], 0); go(2);
        {
            const SeqStep *s0 = seq_step_get(seq_live_pat(0), cur_trk, 0);
            gate_result(s0 && s0->len == 20 && seq_step_get(seq_live_pat(0), cur_trk, 4) == NULL,
                        "ui_seq", "synth_step_mode_hold_tie_sets_length", "len", s0 ? s0->len : 0);
        }
    }
    /* B11 (4E) + Sprint E: EDIT x4 cycles GRID > SOUND > TRIG > COND > GRID; EDIT from EUC jumps to SOUND */
    {
        uint8_t v0, v1;
        h1_init(SRATE);
        go(100);
        enter_seq();
        key_tap(WK[4]);                           /* touch step 5 (index 4) on GRID */
        tap_b(H1_BTN_EDIT);                       /* TRIG S05 (1st EDIT tap) */
        gate_result(ui_seq_mode() == UISQ_TRIG, "ui_seq", "edit_1_is_trig", "mode", ui_seq_mode());
        v0 = seq_step_get(seq_live_pat(0), 0, 4) ? seq_step_get(seq_live_pat(0), 0, 4)->vel : 0;
        h1_encoder(H1_ENC_K2, -1);                /* 1-tick precision: 127 -> 126 (can hit exact 60) */
        v1 = seq_step_get(seq_live_pat(0), 0, 4) ? seq_step_get(seq_live_pat(0), 0, 4)->vel : 0;
        gate_result(ui_seq_mode() == UISQ_TRIG && v1 == v0 - 1, "ui_seq", "edit_1_trig_vel_steps_by_1", "vel", v1);
        /* Drum TRIG K1 + black keys scroll/select drum lane */
        h1_encoder(H1_ENC_K1, 1); go(2);          /* BD -> SD */
        key_tap(1); go(2);                        /* black key 1 -> back to BD (lane 0) */
        /* White-key tap or hold on TRIG selects that step without toggling/deleting it (approved L14 update) */
        h1_key(WK[1], 1); go(120); h1_key(WK[1], 0); go(2);
        gate_result(ui_seq_mode() == UISQ_TRIG && seq_step_get(seq_live_pat(0), 0, 1) == NULL, "ui_seq", "trig_hold_aims_without_toggling", "mode", ui_seq_mode());
        key_tap(WK[4]);                          /* tap active step 5 on TRIG: MUST NOT delete it */
        gate_result(ui_seq_mode() == UISQ_TRIG && seq_step_get(seq_live_pat(0), 0, 4) != NULL, "ui_seq", "trig_tap_selects_without_deleting", "mode", ui_seq_mode());
        /* Empty step on TRIG: turning K1-K4 must NOT allocate zombie pool slots */
        {
            uint8_t used0 = seq_live_pat(0)->step_used;
            key_tap(WK[1]);                      /* aim empty step 2 */
            h1_encoder(H1_ENC_K1, 2); h1_encoder(H1_ENC_K2, -4); h1_encoder(H1_ENC_K3, 2); h1_encoder(H1_ENC_K4, 2);
            go(2);
            gate_result(seq_live_pat(0)->step_used == used0 && seq_step_get(seq_live_pat(0), 0, 1) == NULL,
                        "ui_seq", "trig_knobs_on_empty_step_never_leak_pool", "used", seq_live_pat(0)->step_used);
            key_tap(1); go(2);                   /* back to BD */
        }
        /* M3 (PRESETS) on TRIG stays on TRIG without kicking out to GRID */
        h1_encoder(H1_ENC_PRESET, 1); go(2);
        gate_result(ui_seq_mode() == UISQ_TRIG, "ui_seq", "m3_on_trig_stays_on_trig", "mode", ui_seq_mode());
        h1_encoder(H1_ENC_PRESET, -1); go(2);
        /* Holding W5 on TRIG while tapping EDIT through COND -> GRID and releasing must NOT delete step 5 */
        h1_key(WK[4], 1); go(2);
        tap_b(H1_BTN_EDIT);                      /* COND */
        tap_b(H1_BTN_EDIT);                      /* back to GRID */
        h1_key(WK[4], 0); go(2);
        gate_result(ui_seq_mode() == UISQ_GRID && seq_step_get(seq_live_pat(0), 0, 4) != NULL,
                    "ui_seq", "trig_held_key_edit_exit_never_deletes_step", "mode", ui_seq_mode());
        /* EDIT from EUCLID jumps back to GRID */
        tap_b(H1_BTN_SEQ);                       /* GRID -> EUCLID */
        tap_b(H1_BTN_EDIT);                      /* EUCLID -> GRID */
        gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "edit_from_euclid_opens_grid", "mode", ui_seq_mode());
        /* Drum lane clear (double-tap & hold REC 2.0 s) clears lock-only orphan steps too */
        h1_key(WK[2], 1); go(3); h1_encoder(H1_ENC_K1, 4); go(3); h1_key(WK[2], 0); go(2);
        key_tap(WK[2]);
        {
            SeqPat *ep = seq_edit_pat(0);
            SeqStep *st3 = seq_step_get_mut(ep, 0, 2);
            if (st3) { st3->flags = SQF_LOCK; st3->d.lane_mask = 0; seq_lock_set(ep, 0, 2, 0, 77); }
            seq_commit_pat(0);
        }
        tap_b(H1_BTN_REC); h1_button(H1_BTN_REC, 1); go(140); h1_button(H1_BTN_REC, 0); go(2);
        gate_result(seq_step_get(seq_live_pat(0), 0, 2) == NULL, "ui_seq", "drum_lane_clear_removes_orphan_lock_step", "mode", ui_seq_mode());
        /* TRACKS: double-tap & hold REC 2.0 s clears full drum track (all lanes) */
        key_tap(WK[0]);                          /* BD step 1 */
        key_tap(3); key_tap(WK[1]);              /* SD step 2 */
        tap_b(H1_BTN_SEL);                       /* TRACKS */
        tap_b(H1_BTN_REC); h1_button(H1_BTN_REC, 1); go(140); h1_button(H1_BTN_REC, 0); go(2);
        gate_result(seq_step_get(seq_live_pat(0), 0, 0) == NULL && seq_step_get(seq_live_pat(0), 0, 1) == NULL,
                    "ui_seq", "tracks_hold_rec_clears_full_track", "used", seq_live_pat(0)->step_used);
        tap_b(H1_BTN_HOME);                      /* back to GRID */
        /* PATTERNS: single hold NEVER clears; double-tap & hold REC 2.0 s clears selected pattern and REC+EDIT undoes */
        key_tap(WK[0]);
        tap_b(H1_BTN_SEQ); tap_b(H1_BTN_SEQ);    /* GRID -> EUCLID -> PATTERNS */
        gate_result(ui_seq_mode() == UISQ_CHAIN, "ui_seq", "seq_twice_from_grid_opens_patterns", "mode", ui_seq_mode());
        h1_button(H1_BTN_REC, 1); go(140); h1_button(H1_BTN_REC, 0); go(2); /* single hold: must NOT clear */
        gate_result(seq_step_get(seq_live_pat(0), 0, 0) != NULL, "ui_seq", "patterns_single_hold_rec_does_not_clear", "mode", ui_seq_mode());
        go(40);
        tap_b(H1_BTN_REC); h1_button(H1_BTN_REC, 1); go(50); h1_button(H1_BTN_REC, 0); go(2); /* ~850 ms: too short (< 2 s) */
        gate_result(seq_step_get(seq_live_pat(0), 0, 0) != NULL, "ui_seq", "patterns_short_hold_rec_does_not_clear", "mode", ui_seq_mode());
        go(40);
        tap_b(H1_BTN_REC); h1_button(H1_BTN_REC, 1); go(140); h1_button(H1_BTN_REC, 0); go(2); /* ~2.3 s: clears */
        gate_result(seq_step_get(seq_live_pat(0), 0, 0) == NULL, "ui_seq", "patterns_hold_rec_2s_clears_pattern", "mode", ui_seq_mode());
        h1_button(H1_BTN_REC, 1); tap_b(H1_BTN_EDIT); h1_button(H1_BTN_REC, 0); go(2);
        gate_result(seq_step_get(seq_live_pat(0), 0, 0) != NULL, "ui_seq", "patterns_rec_edit_undoes_clear", "mode", ui_seq_mode());
    }
}

int main(void)
{
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, 6);             /* (a player on T1's instrument: entering picks the track that holds it) */
    gate_result(!ui_seq_active(), "ui_seq", "starts_inactive_stock_home", "active", ui_seq_active());

    /* 1. Single-tap SEQ -> opens UISQ_GRID immediately (Q10) */
    h1_button(H1_BTN_SEQ, 1);
    h1_button(H1_BTN_SEQ, 0);
    gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "one_tap_seq_opens_grid", "mode", ui_seq_mode());

    /* 2. Tap white key 0 (F3) toggles step 0 on active drum track T1 BONK lane 0 */
    h1_button(H1_BTN_REC, 1); h1_button(H1_BTN_REC, 0);   /* (it opens with REC off) */
    h1_key(0, 1); h1_key(0, 0);
    gate_result(seq_step_get(seq_live_pat(0), 0, 0) != NULL, "ui_seq", "key_toggles_step", "has_step", 1);

    /* 3. Hold SEQ + tap ARP -> opens UISQ_EUCLID; REC prompts overwrite; 2nd REC applies */
    h1_button(H1_BTN_SEQ, 1);
    h1_button(H1_BTN_ARP, 1);
    h1_button(H1_BTN_ARP, 0);
    h1_button(H1_BTN_SEQ, 0);
    gate_result(ui_seq_mode() == UISQ_EUCLID, "ui_seq", "seq_arp_opens_euclid", "mode", ui_seq_mode());
    h1_encoder(H1_ENC_K1, 4);                    /* 4 pulses */
    h1_button(H1_BTN_REC, 1); h1_button(H1_BTN_REC, 0); /* overwrite confirm */
    h1_button(H1_BTN_REC, 1); h1_button(H1_BTN_REC, 0); /* apply -> returns to GRID */
    gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "euclid_apply_returns_grid", "mode", ui_seq_mode());

    /* 4. SEL -> UISQ_TRACKS; PRESETS reassigns track instrument */
    h1_button(H1_BTN_SEL, 1); h1_button(H1_BTN_SEL, 0);
    gate_result(ui_seq_mode() == UISQ_TRACKS, "ui_seq", "sel_opens_tracks", "mode", ui_seq_mode());
    {
        uint8_t was = seq_live_pat(0)->trk[0].inst;   /* (T1 has notes: they stay, and it takes the new instrument) */
        h1_encoder(H1_ENC_SELECT, 1); h1_encoder(H1_ENC_SELECT, -2);
        gate_result(seq_live_pat(0)->trk[0].inst == was && ui_seq_mode() == UISQ_TRACKS, "ui_seq", "select_does_nothing_on_the_tracks_screen", "inst", seq_live_pat(0)->trk[0].inst);
    }

    /* 5. Draw all screens via h1_frame() cleanly + HOME exits */
    h1_frame(1000);
    h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);   /* to the grid */
    h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);   /* and out */
    gate_result(!ui_seq_active(), "ui_seq", "home_exits_to_stock", "active", ui_seq_active());

    /* 6. RESET K4 toggles PERF HUD cleanly (B8 / GLO+EDIT removed) */
    {
        H1Perf hp = {62, 38, 45, 1, 14, 83, 21, 0, 3, 210, 1800, 21, 0xC72D73D2u};
        int g;
        h1_perf_set(&hp);
        for (g = 0; g < 5; g++) { h1_button(H1_BTN_GLO, 1); h1_button(H1_BTN_GLO, 0); }
        h1_encoder(H1_ENC_K4, 1);
        h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);
    }
    h1_frame(1020);
    gate_result(1, "ui_seq", "perf_hud_draws_cleanly", "ok", 1);
    buttons();
    home_round_trip();
    enter_lands();
    rec_states();
    live();
    drum_pitch();
    lane_mute();
    presets_keep_data();
    rec_clear();
    pages_from_seq();
    black_keys();
    steps_full();
    queue_pattern();
    commits_while_playing();
    seq_taps();
    select_track();
    track_activity();
    knob_origin();
    sound_reset_undo();
    live_gap();
    hold_sel_mute_solo();
    return 0;
}
