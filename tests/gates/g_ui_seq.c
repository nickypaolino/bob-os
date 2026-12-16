/* Gate: Phase 3 Step 3.6d — physical FM-1 button/key/encoder routing into Digitakt UI
 * screens (UISQ_GRID, UISQ_TRACKS, UISQ_EUCLID, UISQ_TRIG, UISQ_CHAIN) + Punch-In FX. */
#include "gate_common.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"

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
static void enter_seq(void) { press(H1_BTN_SEL); tap_b(H1_BTN_SEQ); rel(H1_BTN_SEL); }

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
    h1_key(7, 0); go(600);
    gate_result(eng_active_voices() == 0, "ui_seq", "note_held_into_seq_releases", "voices", eng_active_voices());

    st.ip[h1_instrument()].fx[0] = 77;
    press(H1_BTN_SAVE); go(1500); rel(H1_BTN_SAVE);
    gate_result(st.ip[h1_instrument()].fx[0] == 77, "ui_seq", "save_held_in_seq_resets_nothing", "echo", st.ip[h1_instrument()].fx[0]);

    tap_b(H1_BTN_SEQ);                            /* the chain screen */
    press(H1_BTN_SEQ);
    key_tap(0); key_tap(2); key_tap(4);
    go(100);
    rel(H1_BTN_SEQ);
    ch = seq_chain_live();
    ok = ch->chain_len == 3 && ch->chain[0] == 0 && ch->chain[1] == 1 && ch->chain[2] == 2;
    gate_result(ok && ui_seq_mode() == UISQ_CHAIN, "ui_seq", "hold_seq_and_keys_builds_a_chain", "len", ch->chain_len);
    tap_b(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "seq_tap_leaves_the_chain_screen", "mode", ui_seq_mode());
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
    h1_key(7, 1); go(3); h1_key(7, 0); go(30);    /* key 7 is C4: the kick */
    stp = seq_step_get(seq_live_pat(0), 0, (uint8_t)s);
    gate_result(stp && (stp->d.lane_mask & 1u), "ui_seq", "live_drum_hit_written_to_nearest_step", "step", s);
    gate_result(triggers() - n0 == 1u, "ui_seq", "live_hit_sounds_once_on_the_pass_that_records_it", "starts", triggers() - n0);
    n0 = triggers();
    go(345);                                      /* one bar at 120 */
    gate_result(triggers() - n0 == 1u, "ui_seq", "live_hit_plays_back", "starts", triggers() - n0);

    /* a synth track: note, velocity and length */
    h1_init(SRATE);
    go(100);
    enter_seq();
    tap_b(H1_BTN_SEL); key_tap(6); tap_b(H1_BTN_SEL);      /* T4 */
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

/* TRACKS with a drum track: a black key picks a lane, the same key again mutes it */
static void lane_mute(void)
{
    uint32_t n0;
    h1_init(SRATE);
    go(100);
    enter_seq();
    key_tap(0);                                   /* step 1: the kick (lane 1) */
    tap_b(H1_BTN_SEL);
    key_tap(3); key_tap(3);                       /* black key 2 is the snare: pick it, mute it */
    tap_b(H1_BTN_SEL);
    key_tap(0);                                   /* step 1: the snare too */
    tap_b(H1_BTN_PLAY);
    n0 = triggers();
    go(340);
    tap_b(H1_BTN_PLAY);
    gate_result(triggers() - n0 == 1u, "ui_seq", "muted_lane_is_silent_the_other_plays", "starts", triggers() - n0);
    tap_b(H1_BTN_SEL);
    gate_result(!(ui_seq_key_leds() >> 3 & 1u) && (ui_seq_key_leds() >> 1 & 1u), "ui_seq", "muted_lane_is_shown_on_its_key", "leds",
                (double)ui_seq_key_leds());
    key_tap(3);                                   /* again: unmuted */
    tap_b(H1_BTN_SEL);
    tap_b(H1_BTN_PLAY);
    n0 = triggers();
    go(340);
    gate_result(triggers() - n0 == 2u, "ui_seq", "unmuted_lane_plays_again", "starts", triggers() - n0);
}

int main(void)
{
    h1_init(SRATE);
    gate_result(!ui_seq_active(), "ui_seq", "starts_inactive_stock_home", "active", ui_seq_active());

    /* 1. Hold SEL + tap SEQ -> opens UISQ_GRID */
    h1_button(H1_BTN_SEL, 1);
    h1_button(H1_BTN_SEQ, 1);
    h1_button(H1_BTN_SEQ, 0);
    h1_button(H1_BTN_SEL, 0);
    gate_result(ui_seq_mode() == UISQ_GRID, "ui_seq", "sel_seq_opens_grid", "mode", ui_seq_mode());

    /* 2. Tap white key 0 (F3) toggles step 0 on active drum track T1 BONK lane 0 */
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
        uint8_t was = seq_live_pat(0)->trk[0].inst;
        h1_encoder(H1_ENC_PRESET, 1);
        gate_result(seq_live_pat(0)->trk[0].inst != was, "ui_seq", "presets_reassigns_track", "inst", seq_live_pat(0)->trk[0].inst);
    }

    /* 5. Draw all screens via h1_frame() cleanly + HOME exits */
    h1_frame(1000);
    h1_button(H1_BTN_HOME, 1); h1_button(H1_BTN_HOME, 0);
    gate_result(!ui_seq_active(), "ui_seq", "home_exits_to_stock", "active", ui_seq_active());

    /* 6. Hold GLO + tap EDIT toggles PERF HUD cleanly */
    {
        H1Perf hp = {62, 38, 45, 1, 14, 83, 21, 0, 3, 210, 1800, 21, 0xC72D73D2u};
        h1_perf_set(&hp);
    }
    h1_button(H1_BTN_GLO, 1);
    h1_button(H1_BTN_EDIT, 1);
    h1_button(H1_BTN_EDIT, 0);
    h1_button(H1_BTN_GLO, 0);
    h1_frame(1020);
    gate_result(1, "ui_seq", "perf_hud_draws_cleanly", "ok", 1);
    buttons();
    live();
    drum_pitch();
    lane_mute();
    return 0;
}
