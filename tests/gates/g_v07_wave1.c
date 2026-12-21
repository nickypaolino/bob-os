/* Gate: V07 Wave 1 P0 data-safety, multi-part hold isolation, EDIT release, and PATTERNS chain fixes.
 * Covers V07-1 (P0-1 seq_edit_gen guard), V07-2 (P0-2/P2-9 SONGS double-tap-hold NEW SONG + reset),
 * V07-3 (P0-3/P1-1 ui_seq_note_held part check, P0-4 EDIT release in UISQ_NONE, P0-5 PATTERNS chain). */
#include "gate_common.h"
#include "../../core/internal.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"

static uint32_t g_ms = 5000;

static void step_ms(uint32_t ms)
{
    static int32_t out[512];
    uint32_t end = g_ms + ms;
    while (g_ms < end) {
        uint32_t dt = end - g_ms > 17 ? 17 : end - g_ms;
        h1_render(out, 256);
        g_ms += dt;
        h1_frame(g_ms);
    }
}

static void btn_tap(int b)
{
    h1_button(b, 1);
    step_ms(51);
    h1_button(b, 0);
    step_ms(51);
}

static void key_tap(int k)
{
    h1_key(k, 1);
    step_ms(51);
    h1_key(k, 0);
    step_ms(51);
}

/* Helper: count active drum notes across all steps on a track/lane */
static int count_lane_steps(uint8_t pat_idx, uint8_t trk, uint8_t lane)
{
    const SeqPat *p = seq_live_pat(pat_idx);
    int c = 0, s;
    for (s = 0; s < 64; s++) {
        const SeqStep *st = seq_step_get(p, trk, (uint8_t)s);
        if (st && (st->d.lane_mask & (1u << lane))) c++;
    }
    return c;
}

/* P0-1: seq_edit_gen() blocks stale REC+BK and REC+W restore after intervening edit */
static void test_p0_1_stale_restore_guard(void)
{
    uint32_t g0, g1;
    h1_init(SRATE);
    step_ms(100);
    /* Enter SEQ GRID on T1 (BONK drum track, pat 0) */
    h1_control_set(H1_ENC_PRESET, 6);
    step_ms(51);
    btn_tap(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_GRID, "v07_w1", "p0_1_enter_grid", "mode", ui_seq_mode());

    /* Place drum step on lane 0, step 0 (white key 0 = C) and step 1 (white key 2 = D) */
    key_tap(0);
    key_tap(2);
    gate_result(count_lane_steps(0, 0, 0) == 2, "v07_w1", "p0_1_initial_steps", "cnt",
                count_lane_steps(0, 0, 0));

    /* Hold REC + tap BK0 (key 1 = C#) -> clears lane 0 */
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    key_tap(1);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    gate_result(count_lane_steps(0, 0, 0) == 0, "v07_w1", "p0_1_bk_clears_lane", "cnt",
                count_lane_steps(0, 0, 0));

    /* Immediate re-tap REC + BK0 (no intervening edit) -> restores lane 0! */
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    key_tap(1);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    gate_result(count_lane_steps(0, 0, 0) == 2, "v07_w1", "p0_1_bk_immediate_restore", "cnt",
                count_lane_steps(0, 0, 0));

    /* Clear lane 0 again via REC + BK0 */
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    key_tap(1);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    g0 = seq_edit_gen();

    /* Intervening edit: add a single step on step 2 (white key 4 = E) -> bumps seq_edit_gen() */
    key_tap(4);
    g1 = seq_edit_gen();
    gate_result(g1 > g0 && count_lane_steps(0, 0, 0) == 1, "v07_w1", "p0_1_edit_bumps_gen", "delta",
                (double)(g1 - g0));

    /* Now REC + BK0 must NOT resurrect the old 2-step snapshot; it must clear the current lane (0 steps) */
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    key_tap(1);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    gate_result(count_lane_steps(0, 0, 0) == 0, "v07_w1", "p0_1_bk_blocks_stale_restore", "cnt",
                count_lane_steps(0, 0, 0));

    /* Now test REC + White Key on TRACKS (track clear/restore) guard */
    key_tap(0); /* step 0 active on T1 */
    gate_result(count_lane_steps(0, 0, 0) == 1, "v07_w1", "p0_1_w_step_set", "cnt",
                count_lane_steps(0, 0, 0));
    btn_tap(H1_BTN_SEL); /* enter UISQ_TRACKS */
    gate_result(ui_seq_mode() == UISQ_TRACKS, "v07_w1", "p0_1_w_enter_tracks", "mode", ui_seq_mode());

    /* REC + W1 clears T1 */
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    key_tap(0);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    gate_result(count_lane_steps(0, 0, 0) == 0, "v07_w1", "p0_1_w_clears_trk", "cnt",
                count_lane_steps(0, 0, 0));

    /* Immediate REC + W1 restores T1 */
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    key_tap(0);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    gate_result(count_lane_steps(0, 0, 0) == 1, "v07_w1", "p0_1_w_immediate_restore", "cnt",
                count_lane_steps(0, 0, 0));

    /* Clear T1 again, do an intervening edit on GRID step 2 (key 4), then REC + W1 must NOT resurrect old step 0 */
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    key_tap(0);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    btn_tap(H1_BTN_SEL); /* back to GRID */
    key_tap(4);          /* intervening edit on step 2 -> bumps seq_edit_gen() */
    btn_tap(H1_BTN_SEL); /* back to TRACKS */
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    key_tap(0);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    gate_result(count_lane_steps(0, 0, 0) == 0 && seq_step_get(seq_live_pat(0), 0, 0) == NULL,
                "v07_w1", "p0_1_w_blocks_stale_restore", "cnt", count_lane_steps(0, 0, 0));
}

/* P0-2 + P2-9: SONGS requires double-tap-and-hold REC 2s; key cancels; clean reset of queued/skip_st + preserves songs_from_home */
static void test_p0_2_songs_double_tap_and_reset(void)
{
    h1_init(SRATE);
    step_ms(100);
    /* Populate pat 0 step 0 on T1 (BONK drum track) */
    h1_control_set(H1_ENC_PRESET, 6);
    step_ms(51);
    btn_tap(H1_BTN_SEQ);
    key_tap(0);
    gate_result(count_lane_steps(0, 0, 0) == 1, "v07_w1", "p0_2_seed_step", "cnt",
                count_lane_steps(0, 0, 0));

    /* Return to HOME, then open SONGS via SAVE so songs_from_home == 1 */
    btn_tap(H1_BTN_HOME);
    gate_result(ui_seq_mode() == UISQ_NONE, "v07_w1", "p0_2_at_home", "mode", ui_seq_mode());
    btn_tap(H1_BTN_SAVE);
    gate_result(ui_seq_mode() == UISQ_SONG, "v07_w1", "p0_2_enter_songs_from_home", "mode", ui_seq_mode());

    /* Arm queued pattern and skip_st to verify P2-9 clears both on NEW SONG */
    seq_play(1);
    seq_queue(2);
    seq_skip_set(0, 0, 1u, 1000u);
    gate_result(seq_queued() == 2 && seq_skip_get(0, 0, seq_master_tick()) == 1u,
                "v07_w1", "p2_9_pre_state_dirty", "queued", seq_queued());

    /* 1. Single hold of REC for 2500 ms -> MUST NOT clear song */
    h1_button(H1_BTN_REC, 1);
    step_ms(2500);
    h1_button(H1_BTN_REC, 0);
    step_ms(100);
    gate_result(count_lane_steps(0, 0, 0) == 1, "v07_w1", "p0_2_single_hold_safe", "cnt",
                count_lane_steps(0, 0, 0));

    /* Wait > REC_DTAP_MS so next tap is fresh */
    step_ms(700);

    /* 2. Double-tap-and-hold REC, interrupted by a key press -> MUST CANCEL clear */
    h1_button(H1_BTN_REC, 1);
    step_ms(60);
    h1_button(H1_BTN_REC, 0);
    step_ms(120);
    h1_button(H1_BTN_REC, 1);
    step_ms(300);
    key_tap(0); /* cancels hold */
    step_ms(2200);
    h1_button(H1_BTN_REC, 0);
    step_ms(100);
    gate_result(count_lane_steps(0, 0, 0) == 1, "v07_w1", "p0_2_key_cancels_clear", "cnt",
                count_lane_steps(0, 0, 0));

    step_ms(700);

    /* 3. Double-tap-and-hold REC for only 1000 ms (< 2000 ms) -> MUST NOT clear */
    h1_button(H1_BTN_REC, 1);
    step_ms(60);
    h1_button(H1_BTN_REC, 0);
    step_ms(120);
    h1_button(H1_BTN_REC, 1);
    step_ms(1000);
    h1_button(H1_BTN_REC, 0);
    step_ms(100);
    gate_result(count_lane_steps(0, 0, 0) == 1, "v07_w1", "p0_2_short_dtap_safe", "cnt",
                count_lane_steps(0, 0, 0));

    step_ms(700);

    /* 4. Double-tap-and-hold REC cleanly for 2100 ms -> FIRES NEW SONG! */
    h1_button(H1_BTN_REC, 1);
    step_ms(60);
    h1_button(H1_BTN_REC, 0);
    step_ms(120);
    h1_button(H1_BTN_REC, 1);
    step_ms(2150);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);

    gate_result(count_lane_steps(0, 0, 0) == 0, "v07_w1", "p0_2_dtap_2s_clears_song", "cnt",
                count_lane_steps(0, 0, 0));
    gate_result(strcmp(h1_toast_now(), "NEW SONG") == 0, "v07_w1", "p0_2_new_song_toast", "ok",
                strcmp(h1_toast_now(), "NEW SONG") == 0 ? 1 : 0);
    /* F-5 fix: NEW SONG zeroes master FX and drops straight to fresh T1 GRID */
    gate_result(ui_seq_mode() == UISQ_GRID && ui_seq_trk() == 0 && ui_seq_pat() == 0,
                "v07_w1", "p0_2_drops_to_t1_grid", "mode", ui_seq_mode());
    gate_result(!seq_playing() && seq_queued() >= SQ_NPAT && seq_skip_get(0, 0, seq_master_tick()) == 0u,
                "v07_w1", "p2_9_clears_play_queued_skip", "queued", seq_queued());

    /* Verify master FX zeroed cleanly on NEW SONG (ECHO=0, SPACE=0, TONE=50) */
    {
        uint8_t *mfx = eng_master_fx();
        gate_result(mfx != NULL && mfx[0] == 0 && mfx[2] == 0 && mfx[3] == 50,
                    "v07_w1", "p0_2_new_song_zeroes_mfx", "echo", mfx ? mfx[0] : -1);
    }
}

/* P0-3/P1-1: ui_seq_note_held(part, trk, note) checks part match */
static void test_p0_3_note_held_part_isolation(void)
{
    h1_init(SRATE);
    step_ms(100);
    /* Default boot instrument is synth; enter SEQ GRID with REC off (live synth play -> sq_held[]) */
    btn_tap(H1_BTN_SEQ);
    h1_key(0, 1);          /* hold C (key 0) */
    step_ms(51);

    /* Find which (part, trk, note) is held by probing parts 0..3 around base octave */
    int found_part = -1, found_note = -1, p, n;
    uint8_t cur_trk = ui_seq_trk();
    for (p = 0; p < 4 && found_part < 0; p++) {
        for (n = 0; n < 128; n++) {
            if (ui_seq_note_held(p, cur_trk, n)) {
                found_part = p;
                found_note = n;
                break;
            }
        }
    }
    gate_result(found_part >= 0, "v07_w1", "p0_3_held_found", "part", found_part);
    if (found_part >= 0) {
        int other_part = (found_part + 1) & 3;
        gate_result(ui_seq_note_held(found_part, cur_trk, found_note) == 1 &&
                    ui_seq_note_held(other_part, cur_trk, found_note) == 0,
                    "v07_w1", "p0_3_part_isolation", "other_held",
                    ui_seq_note_held(other_part, cur_trk, found_note));
    }
    h1_key(0, 0);
    step_ms(51);
    if (found_part >= 0) {
        gate_result(ui_seq_note_held(found_part, cur_trk, found_note) == 0,
                    "v07_w1", "p0_3_release_clears_held", "held",
                    ui_seq_note_held(found_part, cur_trk, found_note));
    }
}

/* P0-4: EDIT release while uisq.mode == UISQ_NONE clears edit_down */
static void test_p0_4_edit_release_in_none(void)
{
    h1_init(SRATE);
    step_ms(100);
    btn_tap(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_GRID, "v07_w1", "p0_4_enter_grid", "mode", ui_seq_mode());

    /* Hold EDIT while on GRID, press HOME to exit to UISQ_NONE, then release EDIT in UISQ_NONE */
    h1_button(H1_BTN_EDIT, 1);
    step_ms(51);
    btn_tap(H1_BTN_HOME);
    gate_result(ui_seq_mode() == UISQ_NONE, "v07_w1", "p0_4_exit_while_edit_held", "mode", ui_seq_mode());
    h1_button(H1_BTN_EDIT, 0);
    step_ms(51);

    /* Re-enter GRID: a fresh tap of EDIT must open UISQ_TRIG cleanly, not be swallowed by stuck edit_down */
    btn_tap(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_GRID, "v07_w1", "p0_4_reenter_grid", "mode", ui_seq_mode());
    btn_tap(H1_BTN_EDIT);
    gate_result(ui_seq_mode() == UISQ_TRIG, "v07_w1", "p0_4_edit_not_stuck", "mode", ui_seq_mode());
}

/* P0-5: PATTERNS white-key tap preserves chain_len; re-tap on uisq.pat clears chain with CHAIN OFF */
static void test_p0_5_patterns_chain_preserve_and_clear(void)
{
    SeqChain *ch;
    h1_init(SRATE);
    step_ms(100);
    /* SEQ 3x opens UISQ_CHAIN (HOME -> GRID -> EUCLID -> PATTERNS) */
    btn_tap(H1_BTN_SEQ);
    btn_tap(H1_BTN_SEQ);
    btn_tap(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_CHAIN, "v07_w1", "p0_5_enter_patterns", "mode", ui_seq_mode());

    /* Build a 2-pattern chain [0, 1] */
    ch = seq_chain_work();
    seq_chain_clear(ch, 0);
    seq_chain_push(ch, 0);
    seq_chain_push(ch, 1);
    seq_chain_commit();
    gate_result(seq_chain_live()->chain_len == 2, "v07_w1", "p0_5_seed_chain", "len",
                seq_chain_live()->chain_len);

    /* Flip K4 left to SINGLE (non-destructive pause): tapping pattern B switches pat to 1, PRESERVES chain_len! */
    h1_encoder(H1_ENC_K4, -1);
    step_ms(51);
    key_tap(2);
    gate_result(seq_chain_live()->chain_len == 2 && seq_chain_live()->chain_on == 0,
                "v07_w1", "p0_5_other_pat_preserves_chain", "len", seq_chain_live()->chain_len);

    /* Flip K4 right back to CHAIN -> safe 2-tap W6 (key 9) clears chain + CHAIN CLEARED! */
    h1_encoder(H1_ENC_K4, 1);
    step_ms(51);
    key_tap(9);
    key_tap(9);
    gate_result(seq_chain_live()->chain_len == 0,
                "v07_w1", "p0_5_retap_cur_clears_chain", "len", seq_chain_live()->chain_len);
    gate_result(strcmp(h1_toast_now(), "CHAIN CLEARED") == 0,
                "v07_w1", "p0_5_chain_off_toast", "ok",
                strcmp(h1_toast_now(), "CHAIN CLEARED") == 0 ? 1 : 0);
}

int main(void)
{
    test_p0_1_stale_restore_guard();
    test_p0_2_songs_double_tap_and_reset();
    test_p0_3_note_held_part_isolation();
    test_p0_4_edit_release_in_none();
    test_p0_5_patterns_chain_preserve_and_clear();
    return g_fail ? 1 : 0;
}
