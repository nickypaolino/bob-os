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

    /* GRID -> SEL -> SEL -> GRID */
    h1_control_set(H1_ENC_PRESET, 6); /* BONK drum track on T1 */
    step_ms(51);
    btn_tap(H1_BTN_SEQ);
    gate_result(ui_seq_mode() == UISQ_GRID, "v07_w2", "f1_enter_grid", "mode", ui_seq_mode());
    btn_tap(H1_BTN_SEL);
    gate_result(ui_seq_mode() == UISQ_TRACKS, "v07_w2", "f1_grid_sel_tracks", "mode", ui_seq_mode());
    btn_tap(H1_BTN_SEL);
    gate_result(ui_seq_mode() == UISQ_GRID, "v07_w2", "f1_grid_sel_sel_grid", "mode", ui_seq_mode());

    /* Drum-track LED separation: place steps on W1 (key 0) & W2 (key 2) -> BK dark, W1/W2 lit */
    key_tap(0);
    key_tap(2);
    leds = ui_seq_key_leds();
    gate_result((leds & bk_mask) == 0u, "v07_w2", "f1_drum_bk_dark", "bk_bits", (double)(leds & bk_mask));
    gate_result((leds & ((1u << 0) | (1u << 2))) == ((1u << 0) | (1u << 2)),
                "v07_w2", "f1_drum_white_steps_lit", "w_bits", (double)(leds & 0x5u));

    /* D3: Short EDIT tap (< 200 ms) opens UISQ_SOUND cleanly; HOME returns to GRID */
    btn_tap(H1_BTN_EDIT);
    gate_result(ui_seq_mode() == UISQ_SOUND, "v07_w2", "f1_edit_short_tap_sound", "mode", ui_seq_mode());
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

    /* Default is Option C (DRUMS DRY == 0) */
    gate_result(eng_sc_drum_fx() == 0, "v07_w2", "v07_7_default_opt_c", "mode", eng_sc_drum_fx());

    /* Open SIDECHAIN via FX twice from HOME -> W1 lit, W2 dark */
    btn_tap(H1_BTN_FX);
    btn_tap(H1_BTN_FX);
    gate_result(ui_seq_mode() == UISQ_SIDE, "v07_w2", "v07_7_open_sidechain", "mode", ui_seq_mode());
    gate_result((ui_seq_key_leds() & ((1u << 0) | (1u << 2))) == (1u << 0),
                "v07_w2", "v07_7_led_w1_opt_c", "leds", (double)(ui_seq_key_leds() & 0x5u));

    /* Tap W2 (key 2) -> Option B (DRUMS -> FX, sanitized by h1_toast to "DRUMS - FX") */
    key_tap(2);
    gate_result(eng_sc_drum_fx() == 1 && strcmp(h1_toast_now(), "DRUMS - FX") == 0,
                "v07_w2", "v07_7_w2_enables_opt_b", "mode", eng_sc_drum_fx());
    gate_result((ui_seq_key_leds() & ((1u << 0) | (1u << 2))) == (1u << 2),
                "v07_w2", "v07_7_led_w2_opt_b", "leds", (double)(ui_seq_key_leds() & 0x5u));

    /* Tap W1 (key 0) -> Option C (DRUMS DRY) */
    key_tap(0);
    gate_result(eng_sc_drum_fx() == 0 && strcmp(h1_toast_now(), "DRUMS DRY") == 0,
                "v07_w2", "v07_7_w1_enables_opt_c", "mode", eng_sc_drum_fx());
    gate_result((ui_seq_key_leds() & ((1u << 0) | (1u << 2))) == (1u << 0),
                "v07_w2", "v07_7_led_w1_restored", "leds", (double)(ui_seq_key_leds() & 0x5u));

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

int main(void)
{
    test_folded_w1_fixes();
    test_v07_4_cozy_per_track_headroom();
    test_v07_5_state_machine_fixes();
    test_v07_6_song_dirty_and_max_vol();
    test_v07_7_post_fx_sidechain_ab();
    return g_fail ? 1 : 0;
}
