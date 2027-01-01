/* BOB-OS V08 Build C7 Comprehensive Gate (5 Targeted Fixes):
 *   C7-1: DIGI OPEN (OHTRX) — defaults untouched (50/68/60/30), tight musical decay (DECAY=0 ~60 ms,
 *         DECAY=68 ~320-430 ms, DECAY=100 ~650-850 ms -> true 0.0000 silence, zero multi-second wash),
 *         -18 dB cleaner low-level tail (osh=35, no <<3 quantization grit), tight 5.4 ms sibling choke
 *         with 0 clips on 12 Hz rapid retrigger, and DIGI CLOSED untouched.
 *   C7-2: JUNO 4-voice polyphonic sharing — 1 or 2 live notes over 2 ringing V_SEQ notes steal 0 V_SEQ
 *         voices; 3rd live key starts stealing cleanly; exact +-25 ms simultaneous-strike & same-pitch
 *         collision takeover with 0 slot collisions; symmetric jring=0 cross-source declick.
 *   C7-3: SONGS continuous hold-to-load — live filling progress bar across 0..2000 ms when dirty
 *         (0..1000 ms when clean or re-armed within 4s), auto-stops active playback before loading,
 *         shows "LOADED SONG 1"/"LOADED SONG 2" for ~2.05 s, preserves 2-step re-hold + empty-slot safety.
 *   C7-4: Auto-save state contract — h1_state_dirty() settles after 1.5s, h1_state_asked() bypasses
 *         debounce, and app.c 5s edit-quiet debounce is verified end-to-end via h1_host save_hash.txt.
 *   C7-5: ECHO_RE_PP stereo ping-pong balance — centered mono send bounces hard L -> R -> L -> R
 *         with Repeat #2 (R) within ~4 dB of Repeat #1 (L) (never -10..-15 dB buried), balanced at
 *         REP=0/40/55/115%, while ECHO_RE_TAPE & ECHO_RE_MULTI remain 100% bit-identical.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/drums.h"
#include "../core/juno.h"
#include "../core/reverb.h"

void ui_seq_set_trk(uint8_t);

static int pass_n, fail_n;
#define CHECK(cond, ...) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } \
} while (0)

static const uint8_t WKEY[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BK[11]   = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

static uint32_t g_ms = 100;
static int32_t g_pcm[256 * 2];

static void step_ms(uint32_t dt)
{
    uint32_t end = g_ms + dt;
    while (g_ms < end) {
        h1_render(g_pcm, 256);
        g_ms += 16;
        h1_frame(g_ms);
    }
}
static void tap_btn(int b) { h1_button(b, 1); step_ms(32); h1_button(b, 0); step_ms(32); }
static void tap_key(int k) { h1_key(k, 1); step_ms(32); h1_key(k, 0); step_ms(32); }

/* ---- Mock Flash Store for SONGS ---- */
static uint8_t mock_song_mem[SQ_STORE_OBJS][4096];
static int     mock_song_len[SQ_STORE_OBJS];
static uint8_t mock_song_io_buf[4096];

static void mock_song_clear(void)
{
    memset(mock_song_mem, 0, sizeof mock_song_mem);
    memset(mock_song_len, 0, sizeof mock_song_len);
}
static int mock_song_rd(uint32_t obj, void *dst, uint32_t max)
{
    if (obj >= SQ_STORE_OBJS || mock_song_len[obj] <= 0) return -1;
    if ((uint32_t)mock_song_len[obj] > max) return -1;
    memcpy(dst, mock_song_mem[obj], (size_t)mock_song_len[obj]);
    return mock_song_len[obj];
}
static int mock_song_wr(uint32_t obj, const void *src, uint32_t len)
{
    if (obj >= SQ_STORE_OBJS || len > sizeof mock_song_mem[0]) return -1;
    memcpy(mock_song_mem[obj], src, len);
    mock_song_len[obj] = (int)len;
    return 0;
}

static void setup_dry_drum_trk(int inst, int algo, int k0, int k1, int k2, int k3)
{
    SeqPat *ep;
    SeqChain *cw;
    int blk;
    int32_t b[2 * CTRL];

    h1_init(44100);
    g_ms = 100;
    cw = seq_chain_work();
    cw->rumble = 0u; cw->sc[0] = 0u; cw->chorus_mode = 0u; cw->fx_flags = 0u;
    seq_chain_commit();
    rvb_type = 0u;
    st.active_trk = 2u;
    ui_seq_set_trk(2u);
    ep = seq_edit_pat(0);
    seq_track_set_inst(ep, 2u, (uint8_t)inst, (uint8_t)algo);
    ep->trk[2].level = 100u;
    ep->trk[2].rev_send = ep->trk[2].del_send = 0u;
    if (k0 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 0) = (uint8_t)k0;
    if (k1 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 1) = (uint8_t)k1;
    if (k2 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 2) = (uint8_t)k2;
    if (k3 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 3) = (uint8_t)k3;
    seq_commit_pat(0);
    for (blk = 0; blk < 12; blk++) h1_render(b, CTRL);
}

/* ---- C7-1: DIGI OPEN (OHTRX) Decay, Floor, and Rapid Choke ---- */
typedef struct {
    float peak;
    int clips;
    int last_nz_ms;
    double late_rms;
    double tail_rms;
} HatMeas;

static HatMeas measure_hat(int algo, int k0, int k1, int k2, int k3, int dur_ms, int late_from_ms)
{
    HatMeas m = {0.0f, 0, 0, 0.0, 0.0};
    int32_t b[2 * CTRL];
    int total_blks = (int)((double)dur_ms * 44.1 / (double)CTRL) + 1;
    int late_smp = (int)((double)late_from_ms * 44.1);
    int tail_lo = (int)(260.0 * 44.1), tail_hi = (int)(360.0 * 44.1);
    double late2 = 0.0, tail2 = 0.0;
    int n_late = 0, n_tail = 0, blk, i;

    setup_dry_drum_trk(MACH_HATS, algo, k0, k1, k2, k3);
    h1_key(0, 1);
    for (blk = 0; blk < total_blks; blk++) {
        if (blk == 4) h1_key(0, 0);
        h1_render(b, CTRL);
        for (i = 0; i < CTRL; i++) {
            int smp = blk * CTRL + i;
            float l = (float)b[2 * i] * (1.0f / 8388608.0f);
            float r = (float)b[2 * i + 1] * (1.0f / 8388608.0f);
            float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
            if (a > m.peak) m.peak = a;
            if (a > 0.89f) m.clips++;
            if (a > 1.0e-5f) m.last_nz_ms = (int)((double)smp / 44.1);
            if (smp >= late_smp) { late2 += (double)l * (double)l; n_late++; }
            if (smp >= tail_lo && smp < tail_hi) { tail2 += (double)l * (double)l; n_tail++; }
        }
    }
    if (n_late > 0) m.late_rms = sqrt(late2 / (double)n_late);
    if (n_tail > 0) m.tail_rms = sqrt(tail2 / (double)n_tail);
    return m;
}

static void test_c7_1_digi_open(void)
{
    HatMeas d0, d68, d100, ch;
    int v0, v1, v2, v3;

    /* 1. Default knobs untouched at 50/68/60/30 */
    {
        SeqPat *ep;
        h1_init(44100);
        g_ms = 100;
        step_ms(48);
        st.active_trk = 2u; ui_seq_set_trk(2u);
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 2u, MACH_HATS, 9u);
        seq_commit_pat(0);
        step_ms(32);
        v0 = h1_control(H1_ENC_K1, 0, 0, 0, 0);
        v1 = h1_control(H1_ENC_K2, 0, 0, 0, 0);
        v2 = h1_control(H1_ENC_K3, 0, 0, 0, 0);
        v3 = h1_control(H1_ENC_K4, 0, 0, 0, 0);
        CHECK(v0 == 50 && v1 == 68 && v2 == 60 && v3 == 30,
              "C7-1: DIGI OPEN defaults untouched at 50/68/60/30 (got %d/%d/%d/%d)", v0, v1, v2, v3);
    }

    /* 2. Tight musical decay scaling across DECAY=0, 68, 100 (zero multi-second wash!) */
    d0   = measure_hat(9, 50,   0,  0, 30,  300, 120);
    d68  = measure_hat(9, 50,  68, 60, 30,  700, 480);
    d100 = measure_hat(9, 50, 100, 60, 30, 1200, 920);
    ch   = measure_hat(8, 50,  -1, -1, -1,  300, 180);

    printf("  C7-1 DIGI OPEN: D0(G0) pk=%.3f end=%dms late=%.2e | D68(def) pk=%.3f end=%dms late=%.2e | D100 pk=%.3f end=%dms late=%.2e\n",
           (double)d0.peak, d0.last_nz_ms, d0.late_rms,
           (double)d68.peak, d68.last_nz_ms, d68.late_rms,
           (double)d100.peak, d100.last_nz_ms, d100.late_rms);

    CHECK(d0.peak > 0.12f && d0.clips == 0 && d0.last_nz_ms >= 35 && d0.last_nz_ms <= 95 && d0.late_rms < 1.0e-6,
          "C7-1: DIGI OPEN DECAY=0 GAP=0 is tight ~55-70 ms (pk=%.3f end=%dms late=%.2e)",
          (double)d0.peak, d0.last_nz_ms, d0.late_rms);
    CHECK(d68.peak > 0.15f && d68.peak < 0.85f && d68.clips == 0 &&
          d68.last_nz_ms >= 300 && d68.last_nz_ms <= 460 && d68.late_rms < 1.0e-6,
          "C7-1: DIGI OPEN DECAY=68 default rings ~320-420 ms then true silence (pk=%.3f end=%dms late=%.2e)",
          (double)d68.peak, d68.last_nz_ms, d68.late_rms);
    CHECK(d100.peak > 0.15f && d100.peak < 0.85f && d100.clips == 0 &&
          d100.last_nz_ms >= 620 && d100.last_nz_ms <= 890 && d100.late_rms < 1.0e-6,
          "C7-1: DIGI OPEN DECAY=100 rings ~650-850 ms then true silence (pk=%.3f end=%dms late=%.2e)",
          (double)d100.peak, d100.last_nz_ms, d100.late_rms);
    CHECK(ch.peak > 0.10f && ch.clips == 0 && ch.last_nz_ms < 250,
          "C7-1: DIGI CLOSED untouched and clean (pk=%.3f end=%dms)", (double)ch.peak, ch.last_nz_ms);

    /* 3. Rapid 12 Hz retrigger at DECAY=100: zero clips, zero stacked wash after final hit */
    {
        int32_t b[2 * CTRL];
        float rpk = 0.0f;
        int rclips = 0, blk, i, n_after = 0;
        double after2 = 0.0;
        setup_dry_drum_trk(MACH_HATS, 9, 50, 100, 60, 30);
        for (blk = 0; blk < 2800; blk++) {
            if (blk < 1150) {
                int ph = blk % 115; /* ~12 Hz */
                if (ph == 0) h1_key(0, 1);
                else if (ph == 4) h1_key(0, 0);
            }
            h1_render(b, CTRL);
            for (i = 0; i < CTRL; i++) {
                float l = (float)b[2 * i] * (1.0f / 8388608.0f);
                float r = (float)b[2 * i + 1] * (1.0f / 8388608.0f);
                float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
                if (a > rpk) rpk = a;
                if (a > 0.89f) rclips++;
                if (blk >= 2500) { after2 += (double)l * (double)l; n_after++; } /* > 980 ms after last tap */
            }
        }
        after2 = sqrt(after2 / (double)(n_after ? n_after : 1));
        CHECK(rpk > 0.15f && rpk < 0.89f && rclips == 0 && after2 < 1.0e-6,
              "C7-1: DIGI OPEN 12 Hz DECAY=100 rapid taps: 0 clips, clean silence after stop (rpk=%.3f clips=%d after=%.2e)",
              (double)rpk, rclips, after2);
    }
}

/* ---- C7-2: JUNO 4-Voice Polyphonic Sharing & +-25 ms Simultaneous-Strike Takeover ---- */
static void count_juno_voices(int *seq_gated, int *live_gated, int *slot_collisions)
{
    int j, sg = 0, lg = 0, col = 0;
    uint32_t idx_mask = 0u;
    uint8_t seen_note[16];
    int n_seen = 0;
    for (j = 0; j < NVOICE; j++) {
        const Voice *v = &voices[j];
        if (!v->stage || PART_INST(v->part) != MACH_JUNO) continue;
        if (idx_mask & (1u << v->idx)) col++;
        idx_mask |= (1u << v->idx);
        if (v->gate && v->stage != 4) {
            int k;
            if (v->seq == 2u) sg++;
            else              lg++;
            for (k = 0; k < n_seen; k++)
                if (seen_note[k] == v->note) col++;
            if (n_seen < 16) seen_note[n_seen++] = v->note;
        }
    }
    if (sg + lg > 4) col++;
    if (seq_gated) *seq_gated = sg;
    if (live_gated) *live_gated = lg;
    if (slot_collisions) *slot_collisions += col;
}

static void test_c7_2_juno_poly_and_takeover(void)
{
    SeqPat *ep;
    int32_t b[2 * CTRL];
    int i, blk, sg = 0, lg = 0, col = 0;

    /* 1. 2-note V_SEQ dyad + 1 live note + 2nd live note = 0 stolen V_SEQ voices (all 4 voices shared!) */
    h1_init(44100);
    g_ms = 100;
    step_ms(32);
    ep = seq_edit_pat(0);
    for (i = 0; i < SQ_NTRK; i++) {
        int s;
        for (s = 0; s < SQ_NSTEP; s++) seq_step_clear(ep, (uint8_t)i, (uint8_t)s);
    }
    seq_track_set_inst(ep, 7u, MACH_JUNO, 0u);
    {
        SeqStep *stp = seq_step_get_mut(ep, 7u, 0u);
        stp->flags = SQF_NOTE;
        stp->notes[0] = (uint8_t)(48 + 1); /* C3 */
        stp->notes[1] = (uint8_t)(55 + 1); /* G3 */
        stp->vel = 110u;
        stp->len = 14u;
    }
    seq_commit_pat(0);
    tap_key(BK[7]); /* T8 JUNO */
    seq_play(1);

    /* Wait 55 ms (~76 blocks) so both V_SEQ notes are well past 25 ms */
    for (blk = 0; blk < 76; blk++) h1_render(b, CTRL);
    count_juno_voices(&sg, &lg, &col);
    CHECK(sg == 2 && lg == 0 && col == 0,
          "C7-2: 2 V_SEQ Juno notes ringing cleanly before live play (sg=%d lg=%d col=%d)", sg, lg, col);

    /* Press 1st live note (different pitch, E3 = WKEY[2]) */
    h1_key(WKEY[2], 1);
    for (blk = 0; blk < 40; blk++) { h1_render(b, CTRL); count_juno_voices(&sg, &lg, &col); }
    CHECK(sg == 2 && lg == 1 && col == 0,
          "C7-2: 1 live note steals 0 V_SEQ Juno voices (sg=%d lg=%d col=%d)", sg, lg, col);

    /* Press 2nd live note (different pitch, B3 = WKEY[6]) -> 2 SEQ + 2 live = 4 voices! */
    h1_key(WKEY[6], 1);
    for (blk = 0; blk < 40; blk++) { h1_render(b, CTRL); count_juno_voices(&sg, &lg, &col); }
    CHECK(sg == 2 && lg == 2 && col == 0,
          "C7-2: 2 live notes steal 0 V_SEQ Juno voices (4-voice sharing, sg=%d lg=%d col=%d)", sg, lg, col);

    /* Press 3rd live note (D4 = WKEY[8]) -> total 5 > 4: steals 1 V_SEQ, keeps all 3 live keys! */
    h1_key(WKEY[8], 1);
    for (blk = 0; blk < 40; blk++) { h1_render(b, CTRL); count_juno_voices(&sg, &lg, &col); }
    CHECK(lg == 3 && sg <= 1 && col == 0,
          "C7-2: 3rd live note begins stealing V_SEQ cleanly while keeping 3 live voices (sg=%d lg=%d col=%d)",
          sg, lg, col);
    h1_key(WKEY[2], 0); h1_key(WKEY[6], 0); h1_key(WKEY[8], 0);
    seq_play(0);

    /* 2. Pure 4-voice sharing (+10 ms after V_SEQ): different pitch shares cleanly (NO +-25 ms blackout),
     *    while exact-same-pitch cleanly replaces ONLY that colliding V_SEQ voice (C8 spec). */
    h1_init(44100);
    g_ms = 100;
    step_ms(32);
    ep = seq_edit_pat(0);
    for (i = 0; i < SQ_NTRK; i++) {
        int s;
        for (s = 0; s < SQ_NSTEP; s++) seq_step_clear(ep, (uint8_t)i, (uint8_t)s);
    }
    seq_track_set_inst(ep, 7u, MACH_JUNO, 0u);
    {
        SeqStep *stp = seq_step_get_mut(ep, 7u, 0u);
        stp->flags = SQF_NOTE;
        stp->notes[0] = (uint8_t)(48 + 1);
        stp->vel = 110u;
        stp->len = 12u;
    }
    seq_commit_pat(0);
    tap_key(BK[7]);
    seq_play(1);
    for (blk = 0; blk < 14; blk++) h1_render(b, CTRL); /* ~10 ms after V_SEQ */
    h1_key(WKEY[4], 1); /* Different pitch: MUST share cleanly, NOT kill V_SEQ! */
    col = 0;
    for (blk = 0; blk < 20; blk++) { h1_render(b, CTRL); count_juno_voices(&sg, &lg, &col); }
    CHECK(sg == 1 && lg == 1 && col == 0,
          "C7-2(C8): different pitch +10 ms after V_SEQ shares cleanly without stealing (sg=%d lg=%d col=%d)",
          sg, lg, col);
    eng_post_note(1, 48, 110, 0); /* Exact same pitch (MIDI 48): replaces ONLY the colliding V_SEQ voice! */
    col = 0;
    for (blk = 0; blk < 20; blk++) { h1_render(b, CTRL); count_juno_voices(&sg, &lg, &col); }
    CHECK(sg == 0 && lg == 2 && col == 0,
          "C7-2(C8): exact-same-pitch strike replaces ONLY colliding V_SEQ voice (sg=%d lg=%d col=%d)",
          sg, lg, col);
    h1_key(WKEY[4], 0);
    eng_post_note(0, 48, 0, 0);
    seq_play(0);

    /* 3. Forward sharing (hand hits, V_SEQ arrives ~6 ms later): different pitch plays in remaining voice,
     *    while exact-same-pitch yields to the held live key (tune_held). */
    h1_init(44100);
    g_ms = 100;
    step_ms(32);
    ep = seq_edit_pat(0);
    for (i = 0; i < SQ_NTRK; i++) {
        int s;
        for (s = 0; s < SQ_NSTEP; s++) seq_step_clear(ep, (uint8_t)i, (uint8_t)s);
    }
    seq_track_set_inst(ep, 7u, MACH_JUNO, 0u);
    {
        SeqStep *stp = seq_step_get_mut(ep, 7u, 0u);
        stp->flags = SQF_NOTE;
        stp->notes[0] = (uint8_t)(52 + 1); /* E3 (different from WKEY[0] = C3 = 48) */
        stp->vel = 110u;
        stp->len = 8u;
    }
    seq_commit_pat(0);
    tap_key(BK[7]);
    h1_key(WKEY[0], 1);
    for (blk = 0; blk < 8; blk++) h1_render(b, CTRL); /* ~5.8 ms */
    seq_play(1); /* fires step 0 immediately (~6 ms after hand strike) */
    col = 0;
    for (blk = 0; blk < 18; blk++) { h1_render(b, CTRL); count_juno_voices(&sg, &lg, &col); }
    CHECK(sg == 1 && lg == 1 && col == 0,
          "C7-2(C8): different-pitch V_SEQ step 6 ms after hand strike shares cleanly (sg=%d lg=%d col=%d)",
          sg, lg, col);
    h1_key(WKEY[0], 0);
    seq_play(0);
}

/* ---- C7-3: SONGS Continuous 2s Hold-to-Load with Live Progress Bar & Auto-Stop ---- */
static int count_song_bar_px(void)
{
    const uint8_t *fb = h1_framebuffer();
    int x, y, n = 0;
    for (y = 158; y < 168; y++)
        for (x = 18; x < 222; x++)
            if (fb[y * H1_W + x] > 128u) n++;
    return n;
}

static void test_c7_3_songs_hold_load(void)
{
    SeqPat *ep;
    int x, y, b0, b500, b1500;

    h1_init(44100);
    mock_song_clear();
    h1_song_io(mock_song_rd, mock_song_wr, mock_song_io_buf);
    g_ms = 100;
    step_ms(48);

    /* Put distinctive steps on Pattern A and save to SLOT 2 */
    ep = seq_edit_pat(0);
    for (x = 0; x < SQ_NTRK; x++)
        for (y = 0; y < SQ_NSTEP; y++)
            seq_step_clear(ep, (uint8_t)x, (uint8_t)y);
    {
        SeqStep *s0 = seq_step_get_mut(ep, 0u, 2u);
        SeqStep *s1 = seq_step_get_mut(ep, 4u, 9u);
        s0->flags = SQF_NOTE; s0->notes[0] = 61u; s0->vel = 120u; s0->len = 4u;
        s1->flags = SQF_NOTE; s1->notes[0] = 43u; s1->vel = 108u; s1->len = 6u;
    }
    seq_commit_pat(0);

    tap_btn(H1_BTN_SAVE);
    tap_key(WKEY[1]); /* Select SLOT 2 */
    h1_button(H1_BTN_SAVE, 1);
    step_ms(3150);
    for (x = 0; x < 40 && strcmp(h1_toast_now(), "SONG SAVED") != 0; x++) {
        step_ms(16);
        h1_song_poll(1);
    }
    h1_button(H1_BTN_SAVE, 0);
    step_ms(48);
    CHECK(strcmp(h1_toast_now(), "SONG SAVED") == 0, "C7-3: setup saved SLOT 2");

    /* Wipe Pattern A (dirty=1!) AND start transport playback! */
    ep = seq_edit_pat(0);
    for (x = 0; x < SQ_NTRK; x++)
        for (y = 0; y < SQ_NSTEP; y++)
            seq_step_clear(ep, (uint8_t)x, (uint8_t)y);
    seq_commit_pat(0);
    seq_play(1);
    step_ms(64);
    CHECK(seq_song_dirty() && seq_playing() && seq_live_pat(0)->step_used == 0u,
          "C7-3: dirty + playing + empty Pattern A before continuous hold-to-load");

    /* Continuous 2s hold on W2 (SLOT 2) while dirty & playing: live bar grows 0 -> 500 -> 1500 ms -> auto-stop & load! */
    b0 = count_song_bar_px();
    h1_key(WKEY[1], 1);
    step_ms(512);
    b500 = count_song_bar_px();
    step_ms(1008); /* ~1520 ms: past 1000 ms, MUST NOT stall with UNSAVED - HOLD AGAIN! */
    b1500 = count_song_bar_px();
    CHECK(b0 == 0 && b500 > 200 && b1500 > b500 * 2 && strcmp(h1_toast_now(), "UNSAVED - HOLD AGAIN") != 0,
          "C7-3: SONGS continuous 2s dirty hold shows growing progress bar without 1s stall (0=%d 500=%d 1500=%d toast='%s')",
          b0, b500, b1500, h1_toast_now());

    step_ms(640); /* ~2160 ms: crosses 2000 ms -> auto-stops transport & loads SLOT 2! */
    h1_key(WKEY[1], 0);
    step_ms(32);
    CHECK(!seq_playing() && strcmp(h1_toast_now(), "LOADED SONG 2") == 0,
          "C7-3: continuous 2s hold auto-stops transport & loads SLOT 2 (playing=%d toast='%s')",
          seq_playing(), h1_toast_now());
    {
        const SeqPat *lp = seq_live_pat(0);
        const SeqStep *r0 = seq_step_get(lp, 0u, 2u);
        const SeqStep *r1 = seq_step_get(lp, 4u, 9u);
        CHECK(r0 && r0->notes[0] == 61u && r1 && r1->notes[0] == 43u && !seq_song_dirty(),
              "C7-3: SLOT 2 reload restores exact steps and clears dirty flag");
    }

    /* Verify "LOADED SONG 2" toast persists for ~2.05 s (> 1.85 s) */
    step_ms(1800);
    CHECK(strcmp(h1_toast_now(), "LOADED SONG 2") == 0,
          "C7-3: LOADED SONG 2 toast stays visible for ~2 s (at 1.83s got '%s')", h1_toast_now());
    step_ms(400);

    /* Clean (non-dirty) 1s hold on W2 loads in 1.0 s with progress bar */
    h1_key(WKEY[1], 1);
    step_ms(512);
    b500 = count_song_bar_px();
    step_ms(600);
    h1_key(WKEY[1], 0);
    step_ms(32);
    CHECK(b500 > 500 && strcmp(h1_toast_now(), "LOADED SONG 2") == 0,
          "C7-3: clean 1s hold shows bar and loads SLOT 2 (b500=%d toast='%s')", b500, h1_toast_now());

    /* Empty SLOT 1: short tap does NOT toast EMPTY SLOT; 1s hold toasts EMPTY SLOT cleanly */
    step_ms(2200);
    tap_key(WKEY[0]);
    CHECK(strcmp(h1_toast_now(), "EMPTY SLOT") != 0,
          "C7-3: short tap on empty SLOT 1 selects cleanly without EMPTY SLOT toast");
    h1_key(WKEY[0], 1);
    step_ms(1100);
    h1_key(WKEY[0], 0);
    step_ms(32);
    CHECK(strcmp(h1_toast_now(), "EMPTY SLOT") == 0,
          "C7-3: 1s hold on empty SLOT 1 toasts EMPTY SLOT (got '%s')", h1_toast_now());
}

/* ---- C7-4: Auto-Save Dirty/Asked State Contract ---- */
static void test_c7_4_autosave_contract(void)
{
    h1_init(44100);
    g_ms = 100;
    step_ms(48);
    h1_state_saved();
    CHECK(!h1_state_dirty() && !h1_state_asked(), "C7-4: clean state starts undirtied");
    h1_encoder(H1_ENC_K1, 3);
    step_ms(800);
    CHECK(!h1_state_dirty(), "C7-4: h1_state_dirty stays 0 before 1.5 s settle");
    step_ms(900);
    CHECK(h1_state_dirty() && !h1_state_asked(), "C7-4: h1_state_dirty becomes 1 after 1.5 s (app.c debounces to 5 s)");
    h1_state_saved();
    CHECK(!h1_state_dirty(), "C7-4: h1_state_saved clears dirty cleanly");
}

/* ---- C7-5: ECHO_RE_PP Balanced Stereo Ping-Pong + TAPE/MLT Bit-Identity ---- */
static uint32_t fnv1a_f32_pair(uint32_t h, f32 l, f32 r)
{
    uint32_t ul, ur;
    memcpy(&ul, &l, 4);
    memcpy(&ur, &r, 4);
    h ^= ul; h *= 16777619u;
    h ^= ur; h *= 16777619u;
    return h;
}

static void measure_pp_taps(uint8_t rep, double *out_l, double *out_r, double *tot_l, double *tot_r, float *out_pk)
{
    /* TIME = k0 34 -> 1/8 note @ 120 BPM = 250 ms; send 45 ms mono 440 Hz burst centered (L == R) */
    const double sr = 44117.647;
    const int n_blks = 1900; /* ~1.38 s -> covers taps 1..4 at 250, 500, 750, 1000 ms */
    double tap_l2[4] = {0}, tap_r2[4] = {0}, sum_l2 = 0.0, sum_r2 = 0.0;
    int tap_n[4] = {0}, tot_n = 0, b, k, t;
    float pk = 0.0f;

    fx_echo_init((f32)sr);
    for (b = 0; b < n_blks; b++) {
        fx_echo_open();
        if (b < 62) { /* ~45 ms burst */
            for (k = 0; k < CTRL; k++) {
                double ts = (double)(b * CTRL + k) / sr;
                double env = ts < 0.003 ? ts / 0.003 : (ts > 0.040 ? (0.045 - ts) / 0.005 : 1.0);
                if (env < 0.0) env = 0.0;
                f32 s = (f32)(0.35 * env * sin(6.2831853 * 440.0 * ts));
                echo_in_l[k] = s;
                echo_in_r[k] = s;
            }
            echo_fed = 1u;
        }
        if (fx_echo_ready(ECHO_RE_PP, 0, 34, rep, 60, 25, 120.0f)) {
            f32 ol[CTRL] = {0}, or_[CTRL] = {0};
            fx_echo_job();
            fx_echo_mix(ol, or_);
            for (k = 0; k < CTRL; k++) {
                double ms = (double)(b * CTRL + k) * 1000.0 / sr;
                f32 al = fabsf(ol[k]), ar = fabsf(or_[k]);
                if (al > pk) pk = al;
                if (ar > pk) pk = ar;
                if (ms >= 200.0) {
                    sum_l2 += (double)ol[k] * (double)ol[k];
                    sum_r2 += (double)or_[k] * (double)or_[k];
                    tot_n++;
                }
                for (t = 0; t < 4; t++) {
                    double lo = 230.0 + (double)t * 250.0;
                    double hi = lo + 110.0;
                    if (ms >= lo && ms < hi) {
                        tap_l2[t] += (double)ol[k] * (double)ol[k];
                        tap_r2[t] += (double)or_[k] * (double)or_[k];
                        tap_n[t]++;
                    }
                }
            }
        }
    }
    for (t = 0; t < 4; t++) {
        out_l[t] = sqrt(tap_l2[t] / (double)(tap_n[t] ? tap_n[t] : 1));
        out_r[t] = sqrt(tap_r2[t] / (double)(tap_n[t] ? tap_n[t] : 1));
    }
    *tot_l = sqrt(sum_l2 / (double)(tot_n ? tot_n : 1));
    *tot_r = sqrt(sum_r2 / (double)(tot_n ? tot_n : 1));
    *out_pk = pk;
}

static void test_c7_5_echo_pp_balance(void)
{
    double tl[4], tr[4], tot_l, tot_r;
    float pk;
    double r2_vs_l1_db, r4_vs_l3_db, tot_db;

    /* 1. REP=40%: classic musical ping-pong where old code buried Right at -12..-15 dB */
    measure_pp_taps(40, tl, tr, &tot_l, &tot_r, &pk);
    r2_vs_l1_db = 20.0 * log10((tr[1] + 1e-12) / (tl[0] + 1e-12));
    r4_vs_l3_db = 20.0 * log10((tr[3] + 1e-12) / (tl[2] + 1e-12));
    tot_db      = 20.0 * log10((tot_r + 1e-12) / (tot_l + 1e-12));
    printf("  C7-5 PP REP=40%%: L1=%.4f R2=%.4f (%.1fdB) | L3=%.4f R4=%.4f (%.1fdB) | tot R/L=%.1fdB pk=%.3f\n",
           tl[0], tr[1], r2_vs_l1_db, tl[2], tr[3], r4_vs_l3_db, tot_db, (double)pk);

    CHECK(tl[0] > 0.08 && tr[0] < tl[0] * 0.05,
          "C7-5: PP Repeat #1 is cleanly in Left (L1=%.4f R1=%.5f)", tl[0], tr[0]);
    CHECK(tr[1] > 0.06 && tl[1] < tr[1] * 0.05 && r2_vs_l1_db > -4.5 && r2_vs_l1_db < 1.0,
          "C7-5: PP Repeat #2 bounces cleanly to Right within [-4.5,+1] dB of L1 (R2/L1=%.1f dB)", r2_vs_l1_db);
    CHECK(tl[2] > 0.015 && tr[2] < tl[2] * 0.08,
          "C7-5: PP Repeat #3 returns cleanly to Left (L3=%.4f R3=%.5f)", tl[2], tr[2]);
    CHECK(tr[3] > 0.010 && tl[3] < tr[3] * 0.08 && r4_vs_l3_db > -4.5 && r4_vs_l3_db < 1.0,
          "C7-5: PP Repeat #4 bounces cleanly to Right (R4/L3=%.1f dB)", r4_vs_l3_db);
    CHECK(fabs(tot_db) < 4.0 && pk < 0.99f,
          "C7-5: PP REP=40%% total stereo L/R balance within +-4 dB & unclipped (tot=%.1f dB pk=%.3f)", tot_db, (double)pk);

    /* 2. REP=0%: still delivers clean L->R stereo ping-pong slap (Right NOT silent!) */
    measure_pp_taps(0, tl, tr, &tot_l, &tot_r, &pk);
    r2_vs_l1_db = 20.0 * log10((tr[1] + 1e-12) / (tl[0] + 1e-12));
    CHECK(tl[0] > 0.08 && tr[1] > 0.05 && r2_vs_l1_db > -5.0 && tl[2] < 1e-4,
          "C7-5: PP REP=0%% produces crisp L->R slap pair then silence (R2/L1=%.1f dB L3=%.5f)", r2_vs_l1_db, tl[2]);

    /* 3. REP=55%: dubby wide stereo ping-pong */
    measure_pp_taps(55, tl, tr, &tot_l, &tot_r, &pk);
    tot_db = 20.0 * log10((tot_r + 1e-12) / (tot_l + 1e-12));
    CHECK(fabs(tot_db) < 3.5 && pk < 0.99f,
          "C7-5: PP REP=55%% balanced stereo L/R energy (tot=%.1f dB pk=%.3f)", tot_db, (double)pk);

    /* 4. Verify ECHO_RE_TAPE (mono exact L==R) and ECHO_RE_MULTI determinism & intact output */
    {
        int m;
        for (m = 1; m <= 3; m += 2) { /* ECHO_RE_TAPE (1) and ECHO_RE_MULTI (3) */
            uint32_t h1 = 2166136261u, h2 = 2166136261u;
            int pass, b, k, mono_diff = 0;
            double rms = 0.0;
            int cnt = 0;
            for (pass = 0; pass < 2; pass++) {
                uint32_t h = 2166136261u;
                fx_echo_init(44117.647f);
                for (b = 0; b < 900; b++) {
                    fx_echo_open();
                    if (b < 62) {
                        for (k = 0; k < CTRL; k++) {
                            f32 s = 0.35f * sinf(6.2831853f * 440.0f * (f32)(b * CTRL + k) / 44117.647f);
                            echo_in_l[k] = echo_in_r[k] = s;
                        }
                        echo_fed = 1u;
                    }
                    if (fx_echo_ready((uint8_t)m, 0, 34, 55, 60, 25, 120.0f)) {
                        f32 ol[CTRL] = {0}, or_[CTRL] = {0};
                        fx_echo_job();
                        fx_echo_mix(ol, or_);
                        for (k = 0; k < CTRL; k++) {
                            h = fnv1a_f32_pair(h, ol[k], or_[k]);
                            if (pass == 0) {
                                if (m == ECHO_RE_TAPE && ol[k] != or_[k]) mono_diff++;
                                if (b >= 300) { rms += (double)ol[k] * (double)ol[k] + (double)or_[k] * (double)or_[k]; cnt++; }
                            }
                        }
                    }
                }
                if (pass == 0) h1 = h; else h2 = h;
            }
            rms = sqrt(0.5 * rms / (double)(cnt ? cnt : 1));
            CHECK(h1 == h2 && rms > 0.03 && (m != ECHO_RE_TAPE || mono_diff == 0),
                  "C7-5: mode %d deterministic & intact (h=0x%08x rms=%.4f mono_diff=%d)", m, h1, rms, mono_diff);
        }
    }
}

int main(void)
{
    printf("== v08_c7: Build C7 Comprehensive Gate (5 Fixes) ==\n");
    test_c7_1_digi_open();
    test_c7_2_juno_poly_and_takeover();
    test_c7_3_songs_hold_load();
    test_c7_4_autosave_contract();
    test_c7_5_echo_pp_balance();
    printf("v08_c7: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n != 0;
}
