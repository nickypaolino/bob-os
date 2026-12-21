/* Gate: V07 Wave 2 (Folded Wave 1 UX/LED/D3 + V07-4..V07-7).
 * Covers:
 *   - 1e23ff1: Drum BK-dark / white-key LED separation, HOME->SEL->SEL->KEYS vs GRID->SEL->SEL->GRID,
 *              D3 HOLD EDIT 200 ms truthful confirm.
 *   - V07-4 (fe3e373): Per-track + hand smooth envelope-weighted COZY headroom (cozy_ag[SQ_NTRK + 1]).
 *   - V07-5 (e7b926f): P1-3 EUCLID REC-on-release & chord cancel, P1-8 euc_pulses >= 1 clamp,
 *                      P1-4 HOME hold from sub-page, P1-9/D7 FX+W1 punch from HOME,
 *                      P1-13 SAVE from TRACKS preserves songs_from_home, P1-14 ui_seq_idle_tick.
 *   - V07-6 (7510abd): P1-15/D6 4-domain song_dirty + 1 s second-hold SONGS confirm,
 *                      P2-12/D9 cold-boot MAX VOL 10% clamp (audible on cold boot).
 *   - V07-7 (cbfe4cb): P1-2/D5 Post-FX sidechain Option B vs Option C hardware A/B on SIDECHAIN
 *                      (W1 DRY vs W2 DRUM FX, LEDs, DSP tap difference, Post-FX ducking invariant). */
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

static void key_hold(int k, uint32_t ms)
{
    h1_key(k, 1);
    step_ms(ms);
    h1_key(k, 0);
    step_ms(51);
}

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

static double render_rms_ms(int ms, double *peak_out, double *max_step_out)
{
    static int32_t buf[512];
    int total = (SRATE * ms) / 1000;
    int done = 0;
    double sum2 = 0.0, peak = 0.0, max_step = 0.0;
    double prev_l = 0.0;
    int first = 1;
    while (done < total) {
        int n = total - done > 256 ? 256 : total - done;
        int i;
        h1_render(buf, n);
        for (i = 0; i < n; i++) {
            double l = (double)buf[i * 2] / 8388608.0;
            double r = (double)buf[i * 2 + 1] / 8388608.0;
            double a = fabs(l) > fabs(r) ? fabs(l) : fabs(r);
            sum2 += 0.5 * (l * l + r * r);
            if (a > peak) peak = a;
            if (!first) {
                double d = fabs(l - prev_l);
                if (d > max_step) max_step = d;
            }
            prev_l = l;
            first = 0;
        }
        done += n;
    }
    if (peak_out) *peak_out = peak;
    if (max_step_out) *max_step_out = max_step;
    return total > 0 ? sqrt(sum2 / (double)total) : 0.0;
}

/* 1. Folded Wave 1 UX/LED + D3 HOLD EDIT fixes (1e23ff1) */
static void test_folded_w1_fixes(void)
{
    uint32_t leds, bk_mask = 0;
    int i;
    static const int bkeys[10] = { 1, 3, 6, 8, 10, 13, 15, 18, 20, 22 };
    for (i = 0; i < 10; i++) bk_mask |= (1u << bkeys[i]);

    h1_init(SRATE);
    step_ms(100);

    /* HOME -> SEL -> SEL -> HOME (UISQ_NONE) */
    gate_result(ui_seq_mode() == UISQ_NONE, "v07_w2", "f1_start_home", "mode", ui_seq_mode());
    btn_tap(H1_BTN_SEL);
    gate_result(ui_seq_mode() == UISQ_TRACKS, "v07_w2", "f1_home_sel_tracks", "mode", ui_seq_mode());
    btn_tap(H1_BTN_SEL);
    gate_result(ui_seq_mode() == UISQ_NONE, "v07_w2", "f1_home_sel_sel_keys", "mode", ui_seq_mode());

    /* GRID -> SEL -> TRACKS -> SEL -> KEYS -> SEL -> GRID (3-state loop) */
    h1_control_set(H1_ENC_PRESET, 6); /* BONK drum track on T1 */
    step_ms(51);
    btn_tap(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_GRID, "v07_w2", "f1_enter_grid", "mode", ui_seq_mode());
    btn_tap(H1_BTN_SEL);
    gate_result(ui_seq_mode() == UISQ_TRACKS, "v07_w2", "f1_grid_sel_tracks", "mode", ui_seq_mode());
    btn_tap(H1_BTN_SEL);
    gate_result(!ui_seq_active() && ui_page() == PG_KEYS, "v07_w2", "f1_grid_sel_sel_keys", "page", ui_page());
    btn_tap(H1_BTN_SEL);
    gate_result(ui_seq_active() && ui_seq_mode() == UISQ_GRID, "v07_w2", "f1_grid_sel_sel_sel_grid", "mode", ui_seq_mode());

    /* HW #2 Drum-track LED ladder: picked lane (BD = key 1) mid, empty lanes dark, W1/W2 steps lit */
    key_tap(0);
    key_tap(2);
    leds = ui_seq_key_leds();
    gate_result((leds & bk_mask) == (1u << 1), "v07_w2", "f1_drum_bk_picked_only", "bk_bits", (double)(leds & bk_mask));
    gate_result((leds & ((1u << 0) | (1u << 2))) == ((1u << 0) | (1u << 2)),
                "v07_w2", "f1_drum_white_steps_lit", "w_bits", (double)(leds & 0x5u));

    /* D3: Short EDIT tap (< 200 ms) opens UISQ_TRIG cleanly (SOUND page removed); HOME returns to GRID */
    btn_tap(H1_BTN_EDIT);
    gate_result(ui_seq_mode() == UISQ_TRIG, "v07_w2", "f1_edit_short_tap_sound", "mode", ui_seq_mode());
    btn_tap(H1_BTN_HOME);
    gate_result(ui_seq_mode() == UISQ_GRID, "v07_w2", "f1_edit_back_grid", "mode", ui_seq_mode());

    /* D3: Hold EDIT >= 200 ms + turn SELECT -> consumes EDIT, release stays on GRID */
    h1_button(H1_BTN_EDIT, 1);
    step_ms(260);
    h1_encoder(H1_ENC_SELECT, 1);
    step_ms(51);
    h1_button(H1_BTN_EDIT, 0);
    step_ms(51);
    gate_result(ui_seq_mode() == UISQ_GRID, "v07_w2", "f1_hold_edit_consumed_stays_grid",
                "mode", ui_seq_mode());
}

/* 2. V07-4: Per-track + hand smooth envelope-weighted COZY headroom (fe3e373) */
static void test_v07_4_cozy_per_track_headroom(void)
{
    double rms_solo, rms_chord, rms_t2_solo, rms_t2_with_t1_chord;
    double peak = 0.0, max_step = 0.0;

    /* Measure T1 single note vs T1 4-note chord */
    h1_init(SRATE);
    step_ms(60);
    eng_post_sq(1, 0, 0, 60, 110);
    rms_solo = render_rms_ms(120, &peak, &max_step);
    eng_post_sq(0, 0, 0, 60, 0);

    h1_init(SRATE);
    step_ms(60);
    eng_post_sq(1, 0, 0, 48, 110);
    eng_post_sq(1, 0, 0, 52, 110);
    eng_post_sq(1, 0, 0, 55, 110);
    eng_post_sq(1, 0, 0, 60, 110);
    rms_chord = render_rms_ms(120, &peak, &max_step);

    gate_result(rms_solo > 1e-4 && rms_chord > 1e-4, "v07_w2", "v07_4_audio_present", "rms", rms_chord);
    gate_result(isfinite(rms_chord) && peak <= 1.001, "v07_w2", "v07_4_no_clip_or_nan", "peak", peak);
    gate_result(rms_chord < rms_solo * 3.5, "v07_w2", "v07_4_chord_headroom_tamed",
                "ratio", rms_solo > 0 ? rms_chord / rms_solo : 0.0);

    /* Track isolation + hand smoothness: dense T1 chord + T2 note + hand note remain finite and smooth */
    h1_init(SRATE);
    step_ms(60);
    eng_post_sq(1, 1, 1, 72, 100);
    rms_t2_solo = render_rms_ms(100, &peak, &max_step);

    h1_init(SRATE);
    step_ms(60);
    eng_post_sq(1, 1, 1, 72, 100);
    (void)render_rms_ms(40, NULL, NULL);
    /* Inject 4-note chord on T1 + hand note while T2 is sustaining */
    eng_post_sq(1, 0, 0, 48, 110);
    eng_post_sq(1, 0, 0, 52, 110);
    eng_post_sq(1, 0, 0, 55, 110);
    eng_post_sq(1, 0, 0, 60, 110);
    h1_key(0, 1);
    rms_t2_with_t1_chord = render_rms_ms(120, &peak, &max_step);
    h1_key(0, 0);

    gate_result(rms_t2_solo > 1e-4 && rms_t2_with_t1_chord > rms_t2_solo * 0.8 &&
                isfinite(rms_t2_with_t1_chord) && peak <= 1.001,
                "v07_w2", "v07_4_per_track_hand_smooth", "peak", peak);
}

/* 3. V07-5: REC/EUCLID/HOME/FX+W1/SAVE/idle-tick state-machine fixes (e7b926f) */
static void test_v07_5_state_machine_fixes(void)
{
    h1_init(SRATE);
    step_ms(100);

    /* P1-9/D7: FX + W1 punch from HOME stays on HOME (not stuck on SIDECHAIN) */
    h1_button(H1_BTN_FX, 1);
    step_ms(51);
    h1_key(0, 1);
    step_ms(100);
    gate_result(ui_seq_punching() != 0, "v07_w2", "v07_5_fx_w1_punch_active", "mask", ui_seq_punching());
    h1_key(0, 0);
    step_ms(51);
    h1_button(H1_BTN_FX, 0);
    step_ms(51);
    gate_result(ui_seq_mode() == UISQ_NONE && ui_seq_punching() == 0,
                "v07_w2", "v07_5_fx_w1_punch_returns_home", "mode", ui_seq_mode());

    /* P1-13: SAVE from TRACKS opened from HOME preserves songs_from_home == 1; HOME exits back to HOME */
    btn_tap(H1_BTN_SEL);
    gate_result(ui_seq_mode() == UISQ_TRACKS, "v07_w2", "v07_5_tracks_from_home", "mode", ui_seq_mode());
    btn_tap(H1_BTN_SAVE);
    gate_result(ui_seq_mode() == UISQ_SONG && ui_seq_songs_from_home() == 1,
                "v07_w2", "v07_5_save_from_home_tracks_flag", "from_home", ui_seq_songs_from_home());
    btn_tap(H1_BTN_HOME);
    gate_result(ui_seq_mode() == UISQ_NONE, "v07_w2", "v07_5_songs_exit_back_home", "mode", ui_seq_mode());

    /* P1-3 & P1-8: EUCLID REC-on-release, chord cancel, and non-zero default pulses */
    h1_control_set(H1_ENC_PRESET, 6); /* BONK drum track on T1 */
    step_ms(51);
    btn_tap(H1_BTN_SEQ); /* GRID */
    btn_tap(H1_BTN_SEQ); /* EUCLID */
    gate_result(ui_seq_mode() == UISQ_EUCLID, "v07_w2", "v07_5_enter_euclid", "mode", ui_seq_mode());

    /* Hold REC + press SEL -> cancels EUCLID apply */
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    btn_tap(H1_BTN_SEL);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    gate_result(count_lane_steps(0, 0, 0) == 0, "v07_w2", "v07_5_euclid_rec_chord_cancels",
                "cnt", count_lane_steps(0, 0, 0));

    /* Return to EUCLID cleanly (SEL moved mode to TRACKS -> HOME returns to GRID -> 1 SEQ tap enters EUCLID) */
    if (ui_seq_mode() != UISQ_EUCLID) {
        btn_tap(H1_BTN_HOME);
        if (ui_seq_mode() == UISQ_NONE) btn_tap(H1_BTN_SEQ);
        if (ui_seq_mode() == UISQ_GRID) btn_tap(H1_BTN_SEQ);
    }
    btn_tap(H1_BTN_REC);
    gate_result(ui_seq_mode() == UISQ_GRID && count_lane_steps(0, 0, 0) >= 1 &&
                strcmp(h1_toast_now(), "EUCLID APPLIED") == 0,
                "v07_w2", "v07_5_euclid_rec_release_applies", "cnt", count_lane_steps(0, 0, 0));

    /* Re-enter EUCLID on non-empty lane: 1st REC tap arms confirm (stays in EUCLID), 2nd REC tap applies */
    btn_tap(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_EUCLID, "v07_w2", "v07_5_reenter_euclid", "mode", ui_seq_mode());
    btn_tap(H1_BTN_REC);
    gate_result(ui_seq_mode() == UISQ_EUCLID, "v07_w2", "v07_5_euclid_overwrite_confirm", "mode", ui_seq_mode());
    btn_tap(H1_BTN_REC);
    gate_result(ui_seq_mode() == UISQ_GRID, "v07_w2", "v07_5_euclid_overwrite_applied", "mode", ui_seq_mode());

    /* P1-4: Holding HOME > 800 ms from GRID exits cleanly and processes HOME hold without lockup */
    h1_button(H1_BTN_HOME, 1);
    step_ms(900);
    h1_button(H1_BTN_HOME, 0);
    step_ms(51);
    gate_result(ui_seq_mode() == UISQ_NONE, "v07_w2", "v07_5_home_hold_from_subpage", "mode", ui_seq_mode());

    /* P1-14: ui_seq_idle_tick advances clock & stops stale previews cleanly outside seq screen */
    ui_seq_idle_tick(g_ms + 200u);
    gate_result(ui_seq_mode() == UISQ_NONE, "v07_w2", "v07_5_idle_tick_safe", "mode", ui_seq_mode());
}

/* Minimal RAM song-store backend for V07-6 save/load tests */
static uint8_t g_ram_store[SQ_STORE_OBJS][SQ_PART_MAX];
static int     g_ram_len[SQ_STORE_OBJS];
static uint8_t g_ram_iobuf[SQ_PART_MAX];

static int ram_song_rd(uint32_t obj, void *dst, uint32_t max)
{
    int n;
    if (obj >= SQ_STORE_OBJS || g_ram_len[obj] <= 0) return -1;
    n = g_ram_len[obj];
    if ((uint32_t)n > max) n = (int)max;
    memcpy(dst, g_ram_store[obj], (size_t)n);
    return n;
}

static int ram_song_wr(uint32_t obj, const void *src, uint32_t len)
{
    if (obj >= SQ_STORE_OBJS || len > SQ_PART_MAX) return -1;
    memcpy(g_ram_store[obj], src, (size_t)len);
    g_ram_len[obj] = (int)len;
    return 0;
}

/* 4. V07-6: 4-domain song_dirty + 1 s second-hold confirm + cold-boot MAX VOL 10% clamp (7510abd) */
static void test_v07_6_song_dirty_and_max_vol(void)
{
    double cold_rms;
    SeqChain *ch;

    /* P2-12/D9: Cold boot must clamp MAX VOL OFF -> 10% so key play is immediately audible */
    memset(g_ram_len, 0, sizeof(g_ram_len));
    h1_init(SRATE);
    seq_store_io(ram_song_rd, ram_song_wr, g_ram_iobuf);
    step_ms(80);
    h1_key(0, 1);
    cold_rms = render_rms_ms(100, NULL, NULL);
    h1_key(0, 0);
    step_ms(51);
    gate_result(cold_rms > 1e-4, "v07_w2", "v07_6_cold_boot_max_vol_audible", "rms", cold_rms);

    /* Seed pattern 0 with 1 step on T1 (BONK) and save to slot 0 */
    h1_control_set(H1_ENC_PRESET, 6);
    step_ms(51);
    btn_tap(H1_BTN_SEQ);
    key_tap(0);
    gate_result(count_lane_steps(0, 0, 0) == 1, "v07_w2", "v07_6_seed_step", "cnt",
                count_lane_steps(0, 0, 0));
    gate_result(seq_song_save(0) == 0 && seq_song_dirty() == 0,
                "v07_w2", "v07_6_save_clears_dirty", "dirty", seq_song_dirty());

    /* Domain 1: Pattern edit marks dirty */
    key_tap(2);
    gate_result(seq_song_dirty() == 1 && count_lane_steps(0, 0, 0) == 2,
                "v07_w2", "v07_6_dirty_domain1_pat", "dirty", seq_song_dirty());

    /* Domain 2: Chain commit marks dirty */
    seq_song_save(1);
    gate_result(seq_song_dirty() == 0, "v07_w2", "v07_6_clean_before_chain", "dirty", seq_song_dirty());
    ch = seq_chain_work();
    seq_chain_clear(ch, 0);
    seq_chain_push(ch, 0);
    seq_chain_push(ch, 1);
    seq_chain_commit();
    gate_result(seq_song_dirty() == 1, "v07_w2", "v07_6_dirty_domain2_chain", "dirty", seq_song_dirty());

    /* Domain 3 & 4: Tempo / FX / Sound mark dirty */
    seq_song_save(1);
    gate_result(seq_song_dirty() == 0, "v07_w2", "v07_6_clean_before_fx", "dirty", seq_song_dirty());
    btn_tap(H1_BTN_FX);
    h1_encoder(H1_ENC_K1, 4);
    step_ms(51);
    gate_result(seq_song_dirty() == 1, "v07_w2", "v07_6_dirty_domain4_fx", "dirty", seq_song_dirty());

    /* SONGS 1 s load confirm when dirty: slot 0 has 1 step, current has 2 steps + dirty == 1 */
    btn_tap(H1_BTN_SAVE);
    gate_result(ui_seq_mode() == UISQ_SONG, "v07_w2", "v07_6_enter_songs", "mode", ui_seq_mode());

    /* First 2 s hold on W1 (slot 0) -> arms confirm toast, MUST NOT clobber 2 steps */
    h1_key(0, 1);
    step_ms(2150);
    h1_key(0, 0);
    step_ms(51);
    gate_result(count_lane_steps(0, 0, 0) == 2, "v07_w2", "v07_6_first_hold_preserves_unsaved",
                "cnt", count_lane_steps(0, 0, 0));
    gate_result(strstr(h1_toast_now(), "UNSAVED") != NULL,
                "v07_w2", "v07_6_first_hold_unsaved_toast", "ok",
                strstr(h1_toast_now(), "UNSAVED") != NULL ? 1 : 0);

    /* Second 1 s hold on W1 (slot 0) -> loads slot 0 (1 step) and clears dirty */
    h1_key(0, 1);
    step_ms(1150);
    h1_key(0, 0);
    step_ms(51);
    gate_result(count_lane_steps(0, 0, 0) == 1 && seq_song_dirty() == 0,
                "v07_w2", "v07_6_second_hold_loads_slot0", "cnt", count_lane_steps(0, 0, 0));
}

/* 5. V07-7: Post-FX Sidechain Option B vs Option C hardware A/B toggle (cbfe4cb) */
static void test_v07_7_post_fx_sidechain_ab(void)
{
    uint8_t *mfx;
    ScParams sc;
    double tail_dry, tail_c, tail_b, hit_peak_b = 0.0, hit_peak_c = 0.0;
    float gr_after_kick;

    h1_init(SRATE);
    step_ms(100);

    /* Default is W2 (DRUMS TO FX == 1, 180 Hz HPF'd feed) */
    gate_result(eng_sc_drum_fx() == 1, "v07_w2", "v07_7_default_opt_b", "mode", eng_sc_drum_fx());

    /* Open SIDECHAIN via FX twice from HOME -> W2 lit, unselected W1 dim (L3) */
    btn_tap(H1_BTN_FX);
    btn_tap(H1_BTN_FX);
    gate_result(ui_seq_mode() == UISQ_SIDE, "v07_w2", "v07_7_open_sidechain", "mode", ui_seq_mode());
    gate_result((ui_seq_key_leds() & ((1u << 0) | (1u << 2))) == (1u << 2) &&
                (ui_seq_key_leds_mid() & ((1u << 0) | (1u << 2))) == (1u << 0),
                "v07_w2", "v07_7_led_w2_opt_b_default", "leds", (double)(ui_seq_key_leds() & 0x5u));

    /* Tap W1 (key 0) -> Option C (DRUMS DRY), W1 lit + W2 dim */
    key_tap(0);
    gate_result(eng_sc_drum_fx() == 0 && strcmp(h1_toast_now(), "DRUMS DRY") == 0,
                "v07_w2", "v07_7_w1_enables_opt_c", "mode", eng_sc_drum_fx());
    gate_result((ui_seq_key_leds() & ((1u << 0) | (1u << 2))) == (1u << 0) &&
                (ui_seq_key_leds_mid() & ((1u << 0) | (1u << 2))) == (1u << 2),
                "v07_w2", "v07_7_led_w1_restored", "leds", (double)(ui_seq_key_leds() & 0x5u));

    /* Tap W2 (key 2) -> Option B (DRUMS -> FX, sanitized by h1_toast to "DRUMS - FX") */
    key_tap(2);
    gate_result(eng_sc_drum_fx() == 1 && strcmp(h1_toast_now(), "DRUMS - FX") == 0,
                "v07_w2", "v07_7_w2_enables_opt_b", "mode", eng_sc_drum_fx());
    gate_result((ui_seq_key_leds() & ((1u << 0) | (1u << 2))) == (1u << 2),
                "v07_w2", "v07_7_led_w2_opt_b", "leds", (double)(ui_seq_key_leds() & 0x5u));

    /* DSP test 0: Dry-only reference (sc_drum_fx=0, SPACE=0) isolates BONK's own post/voice tail */
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, 6); /* BONK drum track on T0 */
    step_ms(51);
    eng_master_open(1);
    mfx = eng_master_fx();
    mfx[0] = 0;   /* ECHO = 0 */
    mfx[2] = 1;   /* drain any stale rev_buf from earlier h1_init() tests (room~0.742) */
    eng_track_send(0, 0, 0.0f);
    eng_track_send(0, 1, 0.0f);
    memset(&sc, 0, sizeof(sc));
    sc.src = 0; /* T0 kick triggers SC */
    sc.thresh = 0.05f;
    sc.ratio = 10.0f;
    sc.attack_ms = 2.0f;
    sc.release_ms = 120.0f;
    sc.mix = 1.0f;
    eng_sc_set(&sc);
    eng_sc_drum_fx_set(0);
    (void)render_rms_ms(2000, NULL, NULL);
    mfx[2] = 0;   /* SPACE = 0% */
    (void)render_rms_ms(50, NULL, NULL);

    eng_post_sq(1, PART(6, 0), 0, 42, 127);
    (void)render_rms_ms(120, NULL, NULL);
    eng_post_sq(0, PART(6, 0), 0, 42, 0);
    (void)render_rms_ms(500, NULL, NULL);
    tail_dry = render_rms_ms(250, NULL, NULL);

    /* DSP test 1: Option C (0) keeps dry drums (BONK = inst 6 on T0) out of master SPACE reverb when T0 send == 0 */
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, 6); /* BONK drum track on T0 */
    step_ms(51);
    eng_master_open(1);
    mfx = eng_master_fx();
    mfx[0] = 0;   /* ECHO = 0 */
    mfx[2] = 1;   /* drain rev_buf */
    eng_track_send(0, 0, 0.0f);
    eng_track_send(0, 1, 0.0f);
    eng_sc_set(&sc);
    eng_sc_drum_fx_set(0);
    (void)render_rms_ms(2000, NULL, NULL);
    mfx[2] = 95;  /* SPACE = 95% */
    (void)render_rms_ms(50, NULL, NULL);

    /* Use short closed-hat (note 42) so dry voice finishes <150 ms while SPACE=95 rings >1 s */
    eng_post_sq(1, PART(6, 0), 0, 42, 127);
    (void)render_rms_ms(120, &hit_peak_c, NULL);
    eng_post_sq(0, PART(6, 0), 0, 42, 0);
    (void)render_rms_ms(500, NULL, NULL);
    tail_c = render_rms_ms(250, NULL, NULL);

    /* DSP test 2: Option B (1) feeds dry drums into master SPACE reverb -> audible wet tail */
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, 6);
    step_ms(51);
    eng_master_open(1);
    mfx = eng_master_fx();
    mfx[0] = 0;
    mfx[2] = 1;   /* drain rev_buf */
    eng_track_send(0, 0, 0.0f);
    eng_track_send(0, 1, 0.0f);
    eng_sc_set(&sc);
    eng_sc_drum_fx_set(1);
    (void)render_rms_ms(2000, NULL, NULL);
    mfx[2] = 95;
    (void)render_rms_ms(50, NULL, NULL);

    eng_post_sq(1, PART(6, 0), 0, 42, 127);
    (void)render_rms_ms(120, &hit_peak_b, NULL);
    eng_post_sq(0, PART(6, 0), 0, 42, 0);
    (void)render_rms_ms(500, NULL, NULL);
    tail_b = render_rms_ms(250, NULL, NULL);

    gate_result(hit_peak_c > 0.05 && hit_peak_b > 0.05,
                "v07_w2", "v07_7_dry_drum_hits_clean", "peak_b", hit_peak_b);
    gate_result(fabs(tail_c - tail_dry) < 1e-5,
                "v07_w2", "v07_7_opt_c_no_fx_leak", "delta", fabs(tail_c - tail_dry));
    gate_result(tail_b > 1e-4 && tail_b > tail_c * 2.0,
                "v07_w2", "v07_7_opt_b_feeds_master_fx", "ratio",
                tail_c > 1e-9 ? tail_b / tail_c : 999.0);

    /* DSP test 3: Post-FX sidechain GR invariant (kick actively ducks Post-FX bus: gr < 0.95) */
    eng_post_sq(1, PART(1, 0), 1, 60, 110);
    (void)render_rms_ms(50, NULL, NULL);
    eng_post_sq(1, PART(6, 0), 0, 36, 127);
    (void)render_rms_ms(25, NULL, NULL);
    gr_after_kick = eng_sc_gr();
    eng_post_sq(0, PART(6, 0), 0, 36, 0);
    eng_post_sq(0, PART(1, 0), 1, 60, 0);
    gate_result(gr_after_kick > 0.0f && gr_after_kick < 0.95f,
                "v07_w2", "v07_7_post_fx_sc_ducks", "gr", gr_after_kick);
}

/* 6. Wave 2 Hardware UX Overhaul: SONGS 350ms/3s, HOME LED bounce, TRACKS W+K1, SETUP LEDS, PATTERNS Opt 1, Elektron FX */
static void test_w2_ux_overhaul(void)
{
    uint8_t *mfx;
    uint32_t led_mid, led_dim, led_hi;
    int t2_inst0;

    /* A. HOME LED bounce fix: background VT_SEQ drum voice must NOT light HOME keybed LEDs */
    h1_init(SRATE);
    step_ms(60);
    eng_post_sq(1, PART(6, 0), 0, 60, 127);
    (void)render_rms_ms(20, NULL, NULL);
    gate_result(h1_key_leds() == 0u, "v07_w2", "ux_home_no_seq_led_bounce", "leds", (double)h1_key_leds());
    eng_post_sq(0, PART(6, 0), 0, 60, 0);
    h1_key(0, 1);
    (void)render_rms_ms(20, NULL, NULL);
    gate_result((h1_key_leds() & 1u) == 1u, "v07_w2", "ux_home_live_key_led_on", "leds", (double)(h1_key_leds() & 1u));
    h1_key(0, 0);

    /* B. SETUP -> LEDS expanded modes (NO BEAT, SCALE, ALL LO, ALL MED, ALL HI) */
    h1_init(SRATE);
    step_ms(60);
    btn_tap(H1_BTN_SEQ);
    opt[OPT_LEDS] = 0; /* PLAYED: 1/5/9/13 dim guides active on empty GRID */
    gate_result((h1_key_leds_mid() & 1u) != 0u, "v07_w2", "ux_leds_played_has_beats", "mid", (double)(h1_key_leds_mid() & 1u));
    opt[OPT_LEDS] = 3; /* NO BEAT: 1/5/9/13 dim guides OFF */
    gate_result(h1_key_leds_mid() == 0u, "v07_w2", "ux_leds_no_beat_clean", "mid", (double)h1_key_leds_mid());
    opt[OPT_LEDS] = 4; /* ALL LO */
    gate_result(h1_key_leds_mid() == ((1u << H1_NKEYS) - 1u), "v07_w2", "ux_leds_all_lo", "mid", (double)h1_key_leds_mid());
    opt[OPT_LEDS] = 5; /* L2: ALL MED stays off SEQ grids, lights all 27 keys on HOME */
    gate_result(h1_key_leds() != ((1u << H1_NKEYS) - 1u), "v07_w2", "ux_leds_all_med_seq_safe", "med", (double)h1_key_leds());
    opt[OPT_LEDS] = 6; /* L2: ALL HI stays off SEQ grids, lights all 27 keys on HOME */
    gate_result(h1_key_leds_hi() == 0u, "v07_w2", "ux_leds_all_hi_seq_safe", "hi", (double)h1_key_leds_hi());
    btn_tap(H1_BTN_HOME);
    opt[OPT_LEDS] = 5;
    gate_result(h1_key_leds() == ((1u << H1_NKEYS) - 1u), "v07_w2", "ux_leds_all_med", "med", (double)h1_key_leds());
    opt[OPT_LEDS] = 6;
    gate_result(h1_key_leds_hi() == ((1u << H1_NKEYS) - 1u), "v07_w2", "ux_leds_all_hi", "hi", (double)h1_key_leds_hi());
    opt[OPT_LEDS] = 2; /* SCALE on HOME (synth) -> calm medium */
    gate_result(h1_key_leds() != 0u && h1_key_leds_hi() == 0u, "v07_w2", "ux_leds_scale_med_only", "med", (double)h1_key_leds());
    opt[OPT_LEDS] = 0;

    /* C. TRACKS: hold W2 (key 2 = T2 KNOT) + turn K1 swaps preset, release does NOT mute */
    btn_tap(H1_BTN_SEQ);
    btn_tap(H1_BTN_SEL);
    t2_inst0 = seq_live_pat(0)->trk[1].inst;
    h1_key(2, 1);
    step_ms(60);
    h1_encoder(H1_ENC_K1, 1);
    step_ms(51);
    h1_key(2, 0);
    step_ms(51);
    gate_result(seq_live_pat(0)->trk[1].inst != (uint8_t)t2_inst0 && !seq_live_pat(0)->trk[1].mute,
                "v07_w2", "ux_tracks_hold_w_k1_swaps_preset", "inst", seq_live_pat(0)->trk[1].inst);

    /* D. SONGS: 350ms gate + Tap SAVE arm -> Hold SAVE 3.0s (early release cancels) */
    memset(g_ram_len, 0, sizeof(g_ram_len));
    h1_song_io(ram_song_rd, ram_song_wr, g_ram_iobuf);
    btn_tap(H1_BTN_SAVE);
    gate_result(ui_seq_mode() == UISQ_SONG, "v07_w2", "ux_songs_open", "mode", ui_seq_mode());
    btn_tap(H1_BTN_SAVE); /* 1st tap arms */
    gate_result(strcmp(h1_toast_now(), "HOLD SAVE 3S") == 0, "v07_w2", "ux_songs_save_arms", "ok",
                strcmp(h1_toast_now(), "HOLD SAVE 3S") == 0 ? 1 : 0);
    h1_button(H1_BTN_SAVE, 1);
    step_ms(1200); /* release early -> cancel */
    h1_button(H1_BTN_SAVE, 0);
    step_ms(51);
    h1_song_poll(1);
    gate_result(seq_song_gen(0) == 0u && strcmp(h1_toast_now(), "SAVE CANCELLED") == 0,
                "v07_w2", "ux_songs_save_early_cancels", "gen", (double)seq_song_gen(0));
    /* Now arm + hold full 3.1s -> saves cleanly */
    btn_tap(H1_BTN_SAVE);
    h1_button(H1_BTN_SAVE, 1);
    step_ms(3100);
    h1_button(H1_BTN_SAVE, 0);
    step_ms(51);
    h1_song_poll(1);
    h1_song_poll(1);
    h1_song_poll(1);
    h1_song_poll(1);
    gate_result(seq_song_gen(0) > 0u && !ui_seq_saving(), "v07_w2", "ux_songs_save_3s_writes", "gen", (double)seq_song_gen(0));

    /* E. PATTERNS Option 1: K4 MODE, W1-4 append, K1/K2/K3 REP=2X, W5 undo, W7 RND + revert, W6 x2 clear, dim->mid LEDs */
    h1_init(SRATE);
    memset(g_ram_len, 0, sizeof(g_ram_len));
    h1_song_io(ram_song_rd, ram_song_wr, g_ram_iobuf);
    step_ms(60);
    h1_control_set(H1_ENC_PRESET, 6); /* BONK drum track T1 so GRID key_tap(0) places a real step on Pat A */
    step_ms(51);
    btn_tap(H1_BTN_SEQ); /* GRID */
    key_tap(0); /* give Pat A a note so W7 RND sees non-empty */
    btn_tap(H1_BTN_SEQ); /* EUCLID */
    btn_tap(H1_BTN_SEQ); /* PATTERNS */
    gate_result(ui_seq_mode() == UISQ_CHAIN, "v07_w2", "ux_pat_enter", "mode", ui_seq_mode());
    h1_encoder(H1_ENC_K4, 1); /* MODE -> CHN */
    step_ms(51);
    key_tap(2); /* quick tap selects B without appending */
    gate_result(ui_seq_pat() == 1 && seq_chain_live()->chain_len == 0,
                "v07_w2", "ux_pat_tap_selects_no_append", "len", seq_chain_live()->chain_len);
    key_hold(0, 2100); /* 2 s hold +A */
    key_hold(2, 2100); /* 2 s hold +B */
    key_hold(4, 2100); /* 2 s hold +C */
    gate_result(seq_chain_live()->chain_on == 1 && seq_chain_live()->chain_len == 3 &&
                seq_chain_live()->chain[0] == 0 && seq_chain_live()->chain[1] == 1 && seq_chain_live()->chain[2] == 2,
                "v07_w2", "ux_pat_opt1_append", "len", seq_chain_live()->chain_len);
    /* Calm LED guide: W5(7)/W6(9)/W7(11) & W9-W11(14,16,18) dim; zero hi glare */
    led_mid = h1_key_leds();
    led_dim = h1_key_leds_mid();
    led_hi  = h1_key_leds_hi();
    gate_result(led_hi == 0u && ((led_dim | led_mid) & ((1u << 7) | (1u << 9) | (1u << 11) | (1u << 14))) ==
                ((1u << 7) | (1u << 9) | (1u << 11) | (1u << 14)),
                "v07_w2", "ux_pat_gentle_led_guide", "hi", (double)led_hi);
    /* Select slot 1 (B) via K1 -1, set REP = 2X via K3 +1 */
    h1_encoder(H1_ENC_K1, -1);
    h1_encoder(H1_ENC_K3, 1);
    gate_result(seq_chain_live()->chain_rep[1] == 2u, "v07_w2", "ux_pat_slot_rep_2x", "rep", seq_chain_live()->chain_rep[1]);
    /* Verify playback respects REP = 2X on slot 1 (A -> B -> B -> C) */
    seq_play(1);
    seq_step_ticks(16u * SQ_PPQ16, NULL, NULL); /* bar 1 (A) -> B rep 0 */
    gate_result(seq_cur_pat() == 1u && seq_cur_chain_idx() == 1u, "v07_w2", "ux_pat_rep_enter_b", "pat", seq_cur_pat());
    seq_step_ticks(16u * SQ_PPQ16, NULL, NULL); /* bar 2 (B rep 0) -> B rep 1 */
    gate_result(seq_cur_pat() == 1u && seq_cur_chain_rep() == 1u, "v07_w2", "ux_pat_rep_stays_b", "rep", seq_cur_chain_rep());
    seq_step_ticks(16u * SQ_PPQ16, NULL, NULL); /* bar 3 (B rep 1) -> C */
    gate_result(seq_cur_pat() == 2u && seq_cur_chain_idx() == 2u, "v07_w2", "ux_pat_rep_advances_c", "pat", seq_cur_pat());
    seq_play(0);

    /* W5 backspace removes C -> len 2; W7 RND -> len 8; W5 reverts -> len 2; W6 x2 clears -> len 0 */
    key_tap(7);
    gate_result(seq_chain_live()->chain_len == 2, "v07_w2", "ux_pat_w5_undo", "len", seq_chain_live()->chain_len);
    key_tap(11);
    gate_result(seq_chain_live()->chain_len == 8 && strcmp(h1_toast_now(), "RANDOM CHAIN") == 0,
                "v07_w2", "ux_pat_w7_rnd", "len", seq_chain_live()->chain_len);
    key_tap(7);
    gate_result(seq_chain_live()->chain_len == 2 && strcmp(h1_toast_now(), "CHAIN REVERTED") == 0,
                "v07_w2", "ux_pat_w5_reverts_rnd", "len", seq_chain_live()->chain_len);
    key_tap(9); /* 1st W6 arm */
    gate_result(seq_chain_live()->chain_len == 2, "v07_w2", "ux_pat_w6_first_tap_safe", "len", seq_chain_live()->chain_len);
    key_tap(9); /* 2nd W6 clear */
    gate_result(seq_chain_live()->chain_len == 0, "v07_w2", "ux_pat_w6_second_tap_clears", "len", seq_chain_live()->chain_len);
    /* 1-tap SEQ from PATTERNS returns directly to GRID */
    btn_tap(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_GRID, "v07_w2", "ux_pat_seq_back_to_grid", "mode", ui_seq_mode());

    /* F. Elektron-style Per-Pattern Master FX + Hold SAVE 2s + REC+EDIT Reload/Redo + v11 Song Save/Load */
    btn_tap(H1_BTN_FX); /* open PG_FX from GRID */
    mfx = eng_master_fx();
    mfx[0] = 88; mfx[2] = 91; mfx[3] = 12;
    h1_button(H1_BTN_SAVE, 1); step_ms(2050); h1_button(H1_BTN_SAVE, 0); step_ms(51); /* Hold SAVE 2 s saves Pat A FX */
    gate_result((seq_chain_live()->pat_mfx_set & 1u) != 0u && seq_chain_live()->pat_mfx[0][0] == 88u,
                "v07_w2", "ux_elektron_pat_fx_save", "echo", seq_chain_live()->pat_mfx[0][0]);
    /* Destroy FX live, then REC+EDIT snaps back -> FX RELOADED, second REC+EDIT -> FX REDONE */
    mfx[0] = 10; mfx[2] = 5;
    gate_result(ui_seq_pat_fx_dirty() == 1, "v07_w2", "ux_elektron_fx_dirty", "dirty", ui_seq_pat_fx_dirty());
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    btn_tap(H1_BTN_EDIT);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    gate_result(mfx[0] == 88u && mfx[2] == 91u && strcmp(h1_toast_now(), "FX RELOADED") == 0,
                "v07_w2", "ux_elektron_rec_edit_reloads", "echo", mfx[0]);
    h1_button(H1_BTN_REC, 1);
    step_ms(51);
    btn_tap(H1_BTN_EDIT);
    h1_button(H1_BTN_REC, 0);
    step_ms(51);
    gate_result(mfx[0] == 10u && mfx[2] == 5u && strcmp(h1_toast_now(), "FX REDONE") == 0,
                "v07_w2", "ux_elektron_rec_edit_redoes", "echo", mfx[0]);
    /* v11 song save/load round-trip preserves pat_mfx & chain_rep */
    seq_chain_push(seq_chain_work(), 0);
    seq_chain_work()->chain_rep[0] = 4u;
    seq_chain_commit();
    gate_result(seq_song_save(0) == 0, "v07_w2", "ux_v10_song_save", "ok", 1);
    seq_init();
    gate_result(seq_song_load(0) == 0 && seq_chain_live()->chain_rep[0] == 4u &&
                (seq_chain_live()->pat_mfx_set & 1u) != 0u && seq_chain_live()->pat_mfx[0][2] == 91u,
                "v07_w2", "ux_v10_song_load_roundtrip", "rep", seq_chain_live()->chain_rep[0]);
}

/* BARD removal migration: NINST=14, v9(15-inst) state, v10(15-inst) song, v2 loop all remap cleanly */
static uint8_t mig_obj[SQ_STORE_OBJS][SQ_PART_MAX];
static int mig_len[SQ_STORE_OBJS];
static int mig_rd(uint32_t id, void *buf, uint32_t max)
{
    if (id >= SQ_STORE_OBJS || mig_len[id] <= 0 || (uint32_t)mig_len[id] > max) return -1;
    memcpy(buf, mig_obj[id], (size_t)mig_len[id]);
    return mig_len[id];
}
static int mig_wr(uint32_t id, const void *buf, uint32_t len)
{
    if (id >= SQ_STORE_OBJS || len > SQ_PART_MAX) return -1;
    memcpy(mig_obj[id], buf, len);
    mig_len[id] = (int)len;
    return 0;
}
static uint32_t mig_crc32(uint32_t crc, const uint8_t *p, uint32_t n)
{
    uint32_t i;
    int b;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1u));
    }
    return crc;
}
static void mig_reseal(uint32_t id)
{
    uint32_t n = (uint32_t)mig_len[id] - 16u;
    uint32_t c = ~mig_crc32(mig_crc32(~0u, mig_obj[id], 12u), mig_obj[id] + 16u, n);
    mig_obj[id][12] = (uint8_t)c;
    mig_obj[id][13] = (uint8_t)(c >> 8);
    mig_obj[id][14] = (uint8_t)(c >> 16);
    mig_obj[id][15] = (uint8_t)(c >> 24);
}

static void test_bard_removal_migration(void)
{
    static H1State s9;
    int i, has_bard = 0;
    h1_init(SRATE);
    for (i = 0; i < NINST; i++)
        if (strcmp(inst_name(i), "BARD") == 0) has_bard = 1;
    gate_result(NINST == 14 && !has_bard && strcmp(inst_name(12), "TURBO") == 0 && strcmp(inst_name(13), "TILT") == 0,
                "v07_w2", "bard_removed_14_insts", "ninst", NINST);

    /* 1. Pre-v10 (version 9, ninst=15) saved state migration */
    memcpy(&s9, &st, sizeof s9);
    s9.version = 9u;
    s9.ninst = 15u;
    s9.inst = 12u;                               /* BARD -> TWANG (8) */
    s9.ip[13].algo = 3u;                         /* old TURBO -> 12 */
    s9.knob[13][3][0] = 77u;
    s9.ip[14].algo = 4u;                         /* old TILT -> 13 */
    s9.knob[14][4][1] = 88u;
    s9.steps[0][0] = 61u; s9.step_part[0][0] = (uint8_t)(1u + 12u * NALGO + 2u); /* BARD -> TWANG,0 */
    s9.steps[0][1] = 65u; s9.step_part[0][1] = (uint8_t)(1u + 13u * NALGO + 3u); /* TURBO -> 12,3 */
    s9.steps[0][2] = 68u; s9.step_part[0][2] = (uint8_t)(1u + 14u * NALGO + 4u); /* TILT -> 13,4 */
    s9.layer[0].part = (uint8_t)(1u + 12u * NALGO + 5u);
    s9.layer[1].part = (uint8_t)(1u + 14u * NALGO + 2u);
    h1_init(SRATE);
    gate_result(h1_state_load(&s9, (uint32_t)sizeof s9) == 0 && st.version == H1_VERSION && st.ninst == 14u &&
                st.inst == 8u && st.ip[12].algo == 3u && st.knob[12][3][0] == 77u &&
                st.ip[13].algo == 4u && st.knob[13][4][1] == 88u,
                "v07_w2", "bard_v9_state_slots_migrate", "inst", st.inst);
    gate_result(st.step_part[0][0] == PART(8, 0) && st.step_part[0][1] == PART(12, 3) &&
                st.step_part[0][2] == PART(13, 4) && st.layer[0].part == PART(8, 0) &&
                st.layer[1].part == PART(13, 2),
                "v07_w2", "bard_v9_parts_migrate", "p0", st.step_part[0][0]);

    /* 2. Pre-v11 (version 10, 15-inst) saved song migration */
    memset(mig_len, 0, sizeof mig_len);
    seq_store_io(mig_rd, mig_wr, g_ram_iobuf);
    seq_init();
    gate_result(seq_song_save(0) == 0, "v07_w2", "bard_v10_song_seed_save", "ok", 1);
    /* Downgrade slot 0 bank 0 parts 0 & 1 to ver 10 and inject old IDs on Pat A T2(12), T3(13), T8(14) */
    {
        uint32_t pat_a_trk = 16u + 28u + 34u + 2u; /* SONG_HDR + SONG_TOP + v10_extra + pat_hdr */
        mig_obj[0][4] = 10u;
        mig_obj[0][pat_a_trk + 1u * 19u + 0u] = 12u; mig_obj[0][pat_a_trk + 1u * 19u + 1u] = 3u;
        mig_obj[0][pat_a_trk + 2u * 19u + 0u] = 13u; mig_obj[0][pat_a_trk + 2u * 19u + 1u] = 2u;
        mig_obj[0][pat_a_trk + 7u * 19u + 0u] = 14u; mig_obj[0][pat_a_trk + 7u * 19u + 1u] = 1u;
        mig_reseal(0u);
        mig_obj[1][4] = 10u;
        mig_reseal(1u);
    }
    seq_init();
    {
        int rc = seq_song_load(0);
        const SeqPat *pa = seq_live_pat(0);
        gate_result(rc == 0 && pa->trk[1].inst == 8u && pa->trk[1].algo == 0u &&
                    pa->trk[2].inst == 12u && pa->trk[2].algo == 2u &&
                    pa->trk[7].inst == 13u && pa->trk[7].algo == 1u,
                    "v07_w2", "bard_v10_song_insts_migrate", "t2", pa->trk[1].inst);
    }

    /* 3. Pre-v3 (version 2) loop load migration — verify remapped parts via h1_loop_export() */
    {
        uint8_t lp[12 + 3 * 8];
        uint8_t meta[H1_META_N];
        const uint8_t *exp;
        uint32_t exp_n = 0;
        memset(lp, 0, sizeof lp);
        memset(meta, 0, sizeof meta);
        lp[0] = 'H'; lp[1] = '1'; lp[2] = 'L'; lp[3] = 'P';
        lp[4] = 2u;                              /* v2 pre-BARD loop */
        lp[6] = 3u;                              /* 3 events */
        lp[8] = 0xE0u; lp[9] = 0x01u;            /* len = 480 */
        /* ev 0: BARD (12,2) -> TWANG (8,0); ev 1: TURBO (13,1) -> (12,1); ev 2: TILT (14,0) -> (13,0) */
        lp[12 + 0 * 8 + 2] = 60u; lp[12 + 0 * 8 + 3] = 1u; lp[12 + 0 * 8 + 4] = (uint8_t)(1u + 12u * NALGO + 2u);
        lp[12 + 1 * 8 + 2] = 64u; lp[12 + 1 * 8 + 3] = 1u; lp[12 + 1 * 8 + 4] = (uint8_t)(1u + 13u * NALGO + 1u);
        lp[12 + 2 * 8 + 2] = 67u; lp[12 + 2 * 8 + 3] = 1u; lp[12 + 2 * 8 + 4] = (uint8_t)(1u + 14u * NALGO + 0u);
        gate_result(h1_loop_load(lp, (uint32_t)sizeof lp) == 0, "v07_w2", "bard_v2_loop_migrates", "ok", 1);
        exp = (const uint8_t *)h1_loop_export(&exp_n, meta);
        gate_result(exp != NULL && exp_n == (uint32_t)sizeof lp && exp[4] == 3u &&
                    exp[12 + 0 * 8 + 4] == PART(8, 0) &&
                    exp[12 + 1 * 8 + 4] == PART(12, 1) &&
                    exp[12 + 2 * 8 + 4] == PART(13, 0),
                    "v07_w2", "bard_v2_loop_parts_remapped", "p0", exp ? exp[12 + 0 * 8 + 4] : -1);
    }
}

/* 7. Five Hardware Fixes + Opus Triage Regression Suite */
static void test_hw_fixes_and_opus_triage(void)
{
    uint8_t *mfx;
    const char *nm = NULL;
    int lo, hi, v0;
    double step_up = 0.0, step_dn = 0.0;
    ScParams sc;

    /* HW #1 + HW #2 + Tab 1 refinements:
     * - Stopped: 1st BK tap picks & plays immediately; Playing: 1st BK tap picks silently, quick 2nd previews
     * - PG_FX over drum track: white keys silent, BK plays/picks with lane toast + ladder
     * - EDIT+FX = SOUND RESET, EDIT+BK = Elektron Quick Mute on GRID, OPT_RECSTART ON PLAY practice */
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, 6); /* BONK drum track T1 */
    step_ms(60);
    btn_tap(H1_BTN_SEQ);              /* GRID */
    key_tap(0);                       /* BD (lane 0 = key 1) hit at step 0 */
    /* Stopped: 1st tap on SD (key 3) picks SD (key 3 mid, BD key 1 dim) AND plays audibly */
    h1_key(3, 1);
    (void)render_rms_ms(15, NULL, NULL);
    gate_result(eng_active_voices() > 0, "v07_w2", "hw1_stopped_tap1_plays", "voices", eng_active_voices());
    gate_result((ui_seq_key_leds() & (1u << 3)) != 0u && (ui_seq_key_leds_mid() & (1u << 1)) != 0u,
                "v07_w2", "hw2_grid_lane_leds", "leds", (double)ui_seq_key_leds());
    h1_key(3, 0);
    (void)render_rms_ms(1500, NULL, NULL);
    /* Playing: 1st tap on CP (key 5) picks silently, quick 2nd tap previews audibly */
    seq_play(1);
    (void)render_rms_ms(260, NULL, NULL);
    step_ms(51);
    v0 = eng_active_voices();
    h1_key(5, 1);
    (void)render_rms_ms(15, NULL, NULL);
    gate_result(eng_active_voices() == v0, "v07_w2", "hw1_playing_tap1_silent", "voices", eng_active_voices() - v0);
    h1_key(5, 0);
    step_ms(51);
    v0 = eng_active_voices();
    h1_key(5, 1);
    (void)render_rms_ms(15, NULL, NULL);
    gate_result(eng_active_voices() > v0, "v07_w2", "hw1_playing_tap2_previews", "voices", eng_active_voices() - v0);
    h1_key(5, 0);
    seq_play(0);
    (void)render_rms_ms(1500, NULL, NULL);
    /* EDIT + BK2 (SD) on GRID: Elektron Quick Mute toggles lane mute immediately & stays on GRID */
    h1_button(H1_BTN_EDIT, 1); step_ms(51); key_tap(3); h1_button(H1_BTN_EDIT, 0); step_ms(51);
    gate_result(ui_seq_mode() == UISQ_GRID && (SEQ_LMUTE(&seq_live_pat(0)->trk[0]) >> 2 & 1u) == 1u,
                "v07_w2", "t1_grid_edit_bk_quick_mute", "lmute", SEQ_LMUTE(&seq_live_pat(0)->trk[0]));
    h1_button(H1_BTN_EDIT, 1); step_ms(51); key_tap(3); h1_button(H1_BTN_EDIT, 0); step_ms(51);
    /* EDIT + FX on GRID: SOUND RESET clears track/lane sound override & stays on GRID; 2nd EDIT+FX restores it */
    h1_encoder(H1_ENC_K1, 10); step_ms(51);
    h1_button(H1_BTN_EDIT, 1); step_ms(51); btn_tap(H1_BTN_FX); h1_button(H1_BTN_EDIT, 0); step_ms(51);
    gate_result(ui_seq_mode() == UISQ_GRID && strstr(h1_toast_now(), "SOUND RESET") != NULL,
                "v07_w2", "t1_grid_edit_fx_sound_reset", "mode", ui_seq_mode());
    h1_button(H1_BTN_EDIT, 1); step_ms(51); btn_tap(H1_BTN_FX); h1_button(H1_BTN_EDIT, 0); step_ms(51);
    gate_result(ui_seq_mode() == UISQ_GRID && strstr(h1_toast_now(), "RESTORED") != NULL,
                "v07_w2", "t1_grid_edit_fx_undo_toggle", "mode", ui_seq_mode());
    /* OPT_RECSTART = 1 (ON PLAY): armed LIVE REC lets user practice BK without starting playback, PLAY starts take */
    opt[OPT_RECSTART] = 1;
    h1_button(H1_BTN_REC, 1); step_ms(51); btn_tap(H1_BTN_PLAY); h1_button(H1_BTN_REC, 0); step_ms(51);
    key_tap(1); /* practice BD while armed -> must NOT start playback */
    gate_result(!seq_playing() && ui_seq_rec() == 3, "v07_w2", "t1_recstart_play_allows_practice", "rec", ui_seq_rec());
    btn_tap(H1_BTN_PLAY); /* PLAY launches LIVE REC take */
    gate_result(seq_playing() && ui_seq_rec() == 2, "v07_w2", "t1_recstart_play_launches_rec", "rec", ui_seq_rec());
    btn_tap(H1_BTN_PLAY); /* stop */
    opt[OPT_RECSTART] = 0;
    /* Open PG_FX (away over drum SEQ): white key W2 (key 2) is silent; playing BK3 (key 5) picks silently + toast + ladder */
    (void)render_rms_ms(1500, NULL, NULL);
    btn_tap(H1_BTN_FX);
    gate_result(ui_seq_away() && ui_page() == PG_FX, "v07_w2", "hw1_enter_fx_away", "page", ui_page());
    v0 = eng_active_voices();
    h1_key(2, 1); (void)render_rms_ms(15, NULL, NULL); h1_key(2, 0);
    gate_result(eng_active_voices() == v0, "v07_w2", "t1_fx_away_white_key_silent", "voices", eng_active_voices() - v0);
    seq_play(1); step_ms(51);
    v0 = eng_active_voices();
    h1_key(5, 1);
    (void)render_rms_ms(15, NULL, NULL);
    gate_result(eng_active_voices() == v0 && ui_seq_lane() == 3 && h1_key_leds_hi() != 0u,
                "v07_w2", "hw1_fx_away_tap1_silent_toast", "voices", eng_active_voices() - v0);
    gate_result((h1_key_leds() & (1u << 5)) != 0u && (h1_key_leds_mid() & (1u << 1)) != 0u,
                "v07_w2", "hw2_fx_away_lane_leds", "leds", (double)h1_key_leds());
    h1_key(5, 0);
    seq_play(0);
    step_ms(51);
    /* S3: quick-tap REC while away on PG_FX must NOT toggle rec_mode */
    btn_tap(H1_BTN_REC);
    gate_result(ui_seq_rec() == 0, "v07_w2", "s3_rec_tap_ignored_when_away", "rec", ui_seq_rec());

    /* HW #3: GRID K1-K4 = sound knobs by default; hold EDIT = LEN/SPEED/SWING/MLEN */
    btn_tap(H1_BTN_HOME); /* back to GRID */
    h1_control(H1_ENC_K1, &lo, &hi, &nm, NULL);
    gate_result(nm && strcmp(nm, "LEN") != 0, "v07_w2", "hw3_grid_default_sound", "ok",
                nm && strcmp(nm, "LEN") != 0 ? 1 : 0);
    h1_button(H1_BTN_EDIT, 1);
    step_ms(260);
    h1_control(H1_ENC_K1, &lo, &hi, &nm, NULL);
    gate_result(nm && strcmp(nm, "LEN") == 0, "v07_w2", "hw3_grid_hold_edit_len", "ok",
                nm && strcmp(nm, "LEN") == 0 ? 1 : 0);
    h1_button(H1_BTN_EDIT, 0);
    step_ms(51);

    /* HW #4 + M2 + S4: Per-pass FX ticks + unsaved pattern memory + undoable OCT+ overwrite */
    btn_tap(H1_BTN_FX);
    mfx = eng_master_fx();
    mfx[0] = 20;
    step_ms(1300); /* idle > 1200 ms -> settle first pass */
    mfx[0] = 55;
    step_ms(51);   /* first turn marks tick at 20 */
    gate_result(ui_seq_pat_fx_base(0) == 20, "v07_w2", "hw4_fx_tick_pass1", "base", ui_seq_pat_fx_base(0));
    step_ms(1300); /* idle > 1200 ms -> start second pass */
    mfx[0] = 80;
    step_ms(51);   /* second turn moves tick to 55 */
    gate_result(ui_seq_pat_fx_base(0) == 55, "v07_w2", "hw4_fx_tick_pass2", "base", ui_seq_pat_fx_base(0));
    /* First save Pat A = 80 via Hold SAVE 2s -> REC+EDIT truly undoes first save (clears pat_mfx_set + FX SAVE UNDONE) */
    h1_button(H1_BTN_SAVE, 1); step_ms(2050); h1_button(H1_BTN_SAVE, 0); step_ms(51);
    gate_result((seq_chain_live()->pat_mfx_set & 1u) != 0u, "v07_w2", "s4_fx_first_save_sets_bit",
                "set", seq_chain_live()->pat_mfx_set);
    h1_button(H1_BTN_REC, 1); step_ms(51); btn_tap(H1_BTN_EDIT); h1_button(H1_BTN_REC, 0); step_ms(51);
    gate_result((seq_chain_live()->pat_mfx_set & 1u) == 0u && strcmp(h1_toast_now(), "FX SAVE UNDONE") == 0,
                "v07_w2", "s4_fx_first_save_undoable", "set", seq_chain_live()->pat_mfx_set);
    /* Save Pat A = 80, overwrite with 40 via Hold SAVE 2s -> REC+EDIT truly reverts pat_mfx[0][0] back to 80 (S4) */
    mfx[0] = 80; step_ms(51);
    h1_button(H1_BTN_SAVE, 1); step_ms(2050); h1_button(H1_BTN_SAVE, 0); step_ms(51);
    mfx[0] = 40; step_ms(51);
    h1_button(H1_BTN_SAVE, 1); step_ms(2050); h1_button(H1_BTN_SAVE, 0); step_ms(51);
    h1_button(H1_BTN_REC, 1); step_ms(51); btn_tap(H1_BTN_EDIT); h1_button(H1_BTN_REC, 0); step_ms(51);
    gate_result(mfx[0] == 80u && seq_chain_live()->pat_mfx[0][0] == 80u &&
                strcmp(h1_toast_now(), "FX SAVE UNDONE") == 0,
                "v07_w2", "s4_fx_overwrite_undoable", "echo", seq_chain_live()->pat_mfx[0][0]);
    /* M2: Switch to unsaved Pat B (set 33), jump to saved Pat A (loads 80), return to Pat B -> restores 33 */
    btn_tap(H1_BTN_HOME); /* GRID */
    btn_tap(H1_BTN_SEQ);  /* EUCLID */
    btn_tap(H1_BTN_SEQ);  /* PATTERNS */
    key_tap(2);           /* pick Pat B (unsaved) */
    btn_tap(H1_BTN_FX);
    mfx[0] = 33;
    step_ms(51);
    btn_tap(H1_BTN_HOME); /* exit PG_FX -> GRID */
    btn_tap(H1_BTN_SEQ);  /* EUCLID */
    btn_tap(H1_BTN_SEQ);  /* PATTERNS */
    key_tap(0);           /* pick Pat A (saved = 80) */
    step_ms(51);
    v0 = mfx[0];
    key_tap(2);           /* return to Pat B (unsaved) -> restores 33 */
    step_ms(51);
    gate_result(v0 == 80 && mfx[0] == 33u, "v07_w2", "m2_unsaved_pat_fx_restored", "echo", mfx[0]);

    /* M4 + S5 + S6 + S7 + L1: Chain mid-play entry, K4->SNGL start_pat, K2 queue, W7 RND guards, playing slot hi */
    h1_init(SRATE);
    step_ms(60);
    btn_tap(H1_BTN_SEQ); btn_tap(H1_BTN_SEQ); btn_tap(H1_BTN_SEQ); /* PATTERNS on empty song */
    h1_encoder(H1_ENC_K4, 1); /* CHAIN mode */
    step_ms(51);
    key_tap(11); /* W7 RND on all-empty song -> refuses cleanly */
    gate_result(seq_chain_live()->chain_len == 0 && strcmp(h1_toast_now(), "EMPTY PATTERNS") == 0,
                "v07_w2", "s7_w7_rnd_refuses_empty", "len", seq_chain_live()->chain_len);
    /* Seed Pat A + Pat B, anchor active Pat B on W7 RND, re-roll keeps original backup */
    {
        SeqStep *sa = seq_step_get_mut(seq_edit_pat(0), 0, 0);
        SeqStep *sb = seq_step_get_mut(seq_edit_pat(1), 0, 0);
        if (sa) { sa->flags = SQF_NOTE; sa->d.lane_mask = 1u; }
        if (sb) { sb->flags = SQF_NOTE; sb->d.lane_mask = 1u; }
        seq_commit_pat(0);
        seq_commit_pat(1);
    }
    key_hold(0, 2100); /* 2 s hold push A */
    key_hold(2, 2100); /* 2 s hold push B (uisq.pat = 1) */
    key_tap(11); /* 1st W7 RND -> anchors Pat B at slot 0 */
    gate_result(seq_chain_live()->chain_len == 8 && seq_chain_live()->chain[0] == 1u,
                "v07_w2", "s7_w7_rnd_anchors_active", "slot0", seq_chain_live()->chain[0]);
    key_tap(11); /* 2nd W7 RND re-roll -> W5 still reverts to original len=2 */
    key_tap(7);
    gate_result(seq_chain_live()->chain_len == 2, "v07_w2", "s7_w7_rnd_reroll_preserves_backup",
                "len", seq_chain_live()->chain_len);
    /* S5 + S6: K4 -> SNGL updates start_pat, K2 queues while playing; M4: K4 -> CHN mid-play enters slot 0 */
    h1_encoder(H1_ENC_K4, -1); /* SNGL */
    step_ms(51);
    gate_result(seq_chain_live()->start_pat == ui_seq_pat(), "v07_w2", "s5_k4_sngl_updates_start_pat",
                "start", seq_chain_live()->start_pat);
    seq_play(1);
    h1_encoder(H1_ENC_K2, 1); /* queue next pat in SINGLE while playing */
    step_ms(51);
    gate_result(seq_queued() < SQ_NPAT, "v07_w2", "s6_k2_single_queues_playing", "q", seq_queued());
    h1_encoder(H1_ENC_K4, 1); /* enable CHAIN mid-play -> enters slot 0 on bar wrap (M4) */
    step_ms(51);
    seq_step_ticks(16u * SQ_PPQ16, NULL, NULL);
    gate_result(seq_cur_chain_idx() == 0u && seq_cur_pat() == seq_chain_live()->chain[0],
                "v07_w2", "m4_chain_midplay_enters_slot0", "idx", seq_cur_chain_idx());
    /* L1: Playing chain slot 0 (W9 = key 14) lights hi */
    gate_result((ui_seq_key_leds_hi() & (1u << 14)) != 0u, "v07_w2", "l1_pat_playing_slot_hi",
                "hi", (double)ui_seq_key_leds_hi());
    seq_play(0);

    /* HW #5: Sidechain MIX 0 <-> 1 transition pop test (active synth + kick + TONE=80 -> no pop spike) */
    h1_init(SRATE);
    step_ms(60);
    eng_master_open(1);
    mfx = eng_master_fx();
    mfx[0] = 35; mfx[2] = 60; mfx[3] = 80; /* active ECHO, SPACE, TONE=80 */
    memset(&sc, 0, sizeof(sc));
    sc.src = 0; sc.thresh = 0.08f; sc.ratio = 6.0f; sc.attack_ms = 1.0f; sc.release_ms = 110.0f; sc.mix = 0.0f;
    eng_sc_set(&sc);
    eng_post_sq(1, PART(1, 0), 1, 60, 110);
    eng_post_sq(1, PART(6, 0), 0, 36, 127);
    (void)render_rms_ms(60, NULL, NULL);
    sc.mix = 0.01f; eng_sc_set(&sc);
    (void)render_rms_ms(20, NULL, &step_up);
    sc.mix = 0.0f; eng_sc_set(&sc);
    (void)render_rms_ms(20, NULL, &step_dn);
    eng_post_sq(0, PART(6, 0), 0, 36, 0);
    eng_post_sq(0, PART(1, 0), 1, 60, 0);
    gate_result(step_up < 0.25 && step_dn < 0.25, "v07_w2", "hw5_sc_mix_0_1_no_pop",
                "max_step", step_up > step_dn ? step_up : step_dn);

    /* L-2: TRACKS drum lane ladder lights unmuted hit lanes & hides muted lane without stealing lane on 0.5 s hold */
    h1_init(SRATE);
    h1_control_set(H1_ENC_PRESET, 6); /* T1 BONK */
    step_ms(60);
    btn_tap(H1_BTN_SEQ);
    key_tap(0); /* BD (BK1 = key 1) hit */
    key_tap(3); /* pick SD (BK2 = key 3) */
    key_tap(4); /* SD hit */
    key_tap(1); /* pick BD back */
    btn_tap(H1_BTN_SEL); /* open TRACKS */
    gate_result((ui_seq_key_leds() & ((1u << 1) | (1u << 3))) == ((1u << 1) | (1u << 3)),
                "v07_w2", "l2_tracks_both_unmuted_lanes_lit", "leds", (double)ui_seq_key_leds());
    key_hold(3, 550); /* hold BK2 >= 500 ms -> mutes SD without switching lane or lighting SD */
    gate_result((SEQ_LMUTE(&seq_live_pat(0)->trk[0]) >> 2 & 1u) == 1u &&
                ((ui_seq_key_leds() | ui_seq_key_leds_mid()) & (1u << 3)) == 0u &&
                (ui_seq_key_leds() & (1u << 1)) != 0u,
                "v07_w2", "l2_tracks_muted_sd_dark_bd_lit", "leds", (double)(ui_seq_key_leds() | ui_seq_key_leds_mid()));
}

int main(void)
{
    test_folded_w1_fixes();
    test_v07_4_cozy_per_track_headroom();
    test_v07_5_state_machine_fixes();
    test_v07_6_song_dirty_and_max_vol();
    test_v07_7_post_fx_sidechain_ab();
    test_w2_ux_overhaul();
    test_bard_removal_migration();
    test_hw_fixes_and_opus_triage();
    return g_fail ? 1 : 0;
}
