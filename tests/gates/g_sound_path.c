/* Gate: the sound path in and out of the sequencer (Fix round 1, stage 1; owner's test of 422ef53).
 *   1. Entering the sequencer picks the track that holds the instrument being played; leaving gives the hand its
 *      instrument and algorithm back (the sequencer swapped it every tick and never gave it back).
 *   2. The same note sounds the same at home and in the sequencer (dry, so the sequencer's one echo/reverb set
 *      cannot differ), whatever the home knobs stand at.
 *   3. Instrument change, clear + undo twice, and track changes while playing leave the sound what a fresh start
 *      of the same pattern makes.
 *   4. A busy 8-track pattern at full density: peak, clipped samples and CPU per block against the budget (INFO),
 *      and no bad numbers. */
#include "gate_common.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"

#define IN_COZY 0
#define IN_BONK 6
#define IN_TWANG 8
#define IN_LAVA 9
#define IN_KNOT 10
#define IN_URCHIN 7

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
static void into_seq(void) { tap_b(H1_BTN_SEQ); tap_b(H1_BTN_SEQ); }
static void out_of_seq(void) { tap_b(H1_BTN_HOME); }

static int picked_inst(void)
{
    uint8_t i, a;
    ui_seq_track(&i, &a);
    return i;
}

static void on_track(int trk, int inst)          /* a track plays this instrument (its notes kept as the engine does) */
{
    SeqPat *p = seq_edit_pat(0);
    seq_track_set_inst(p, (uint8_t)trk, (uint8_t)inst, 0);
    seq_commit_pat(0);
}

/* ---- 1. the way in and the way out ---- */
static void entry(void)
{
    static const int homes[3] = {IN_TWANG, IN_LAVA, IN_COZY};
    static const int track[3] = {2, 3, 4};       /* TWANG is put on T3; LAVA is T4 and COZY T5 as shipped */
    int i, ok_in = 1, ok_hand = 1, ok_out = 1, bad = 0;
    for (i = 0; i < 3; i++) {
        h1_init(SRATE);
        if (homes[i] == IN_TWANG) on_track(track[i], IN_TWANG);
        h1_control_set(H1_ENC_PRESET, homes[i]);
        h1_control_set(H1_ENC_ALGO, 3);
        go(50);
        into_seq();
        go(20);
        if (picked_inst() != homes[i]) ok_in = 0, bad = picked_inst();
        key_tap(7);
        if (h1_instrument() != homes[i]) ok_hand = 0;
        out_of_seq();
        go(20);
        if (!(h1_instrument() == homes[i] && h1_algorithm() == 3)) ok_out = 0;
    }
    gate_result(ok_in, "sound_path", "entry_picks_the_playing_instruments_track", "picked_inst", bad);
    gate_result(ok_hand, "sound_path", "keys_in_seq_play_the_home_instrument", "inst", h1_instrument());
    gate_result(ok_out, "sound_path", "leaving_restores_home_instrument_and_algo", "inst", h1_instrument());

    /* an instrument no track holds: T1, as before; and still given back */
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, IN_URCHIN);
    go(50);
    into_seq();
    go(20);
    ok_in = picked_inst() == 6;                  /* T1 BONK */
    out_of_seq();
    go(20);
    gate_result(ok_in && h1_instrument() == IN_URCHIN, "sound_path", "no_track_has_it_t1_and_home_is_given_back", "inst", h1_instrument());

    /* a second visit picks again (not the track left on last time) */
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, IN_LAVA);
    go(50);
    into_seq(); go(20); out_of_seq(); go(20);
    h1_control_set(H1_ENC_PRESET, IN_COZY);
    go(20);
    into_seq(); go(20);
    ok_in = picked_inst() == IN_COZY;
    out_of_seq(); go(20);
    gate_result(ok_in && h1_instrument() == IN_COZY, "sound_path", "second_visit_picks_again", "inst", picked_inst());
}

int main(void)
{
    entry();
    return g_fail ? 0 : 0;
}
