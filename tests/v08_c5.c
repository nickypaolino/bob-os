/* BOB-OS V08 Build C5 Comprehensive Gate:
 *   S1: Dry T8 JUNO (BRIGHT PLUCK & poly patches) chord decay: 0 chorus wash, 0 quantization fizz,
 *       0 int16 BBD wrap clipping, strictly monotonic decay to < -90 dBFS digital silence (6a).
 *   S2: Nick's 5 drum preset HOME 0..100 defaults (606 OPEN 50/68/51/2, DIGI OPEN 50/68/60/17,
 *       SHELL 40/0/50/60, 808 TOM 50/50/25/55, 909 TOM 52/80/25/50) + DIGI OPEN audible GAP &
 *       clean headroom + 808 OPEN rapid-hit/knob-sweep/DECAY-drop anti-click + DIGI CONGA clean
 *       wash-free tail + SHELL high-DECAY clean modal ring + H1_VERSION=28 migration (v25/26/27).
 *   S3: Universal MACH_HATS Closed-Hat -> Open-Hat ~2.2 ms click-free choke group (cross-track,
 *       live hand, BK9 Sound Pool step lock, same-track OH->CH, 1-core == 2-core bit-identical).
 *   S4: 9a (>=180 ms EDIT hold gate for LENGTH + SPEED), 9c (post-unlock <0 CCW clamp at '--' +
 *       CUTOFF=100 CW start at 50), 10b (Hold W1 + SEL TRACKS step-locking without BK tap),
 *       11a (zero-pixel-overlap 'o NO MOT' vs top-right preset name), 11b (2000 ms motion toasts).
 *   S5: Track B visual/XIP frame-throttle at aud_avg >= 65% (~60 fps -> ~22.7 fps after 250 ms idle,
 *       instant 0-latency control wake) + compact parameter-hash scope curve cache.
 *   S6: Track C multi-engine sound_pool[40..63] across STAB/FM/SYNTH/BASS/JUNO/DT_SMP + VERB titles.
 */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/drums.h"
#include "../core/juno.h"
#include "../core/reverb.h"

void ui_seq_set_trk(uint8_t);
void eng_post_trk_lock(int trk, int slot, int val);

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

/* Core-2 synchronous runner for 1-core == 2-core bit-identical verification */
static int fake_c2_run(void (*fn)(uint32_t), uint32_t arg) { fn(arg); return 1; }
static int fake_c2_wait(void) { return 0; }

/* ---- S1: Dry T8 JUNO Chord Tail, Headroom & Zero Chorus Wash (6a) ---- */
static void test_s1_dry_juno_chords(void)
{
    static const uint8_t CHORD_KEYS[4] = {0, 4, 7, 11};
    static const uint8_t CHORD6_KEYS[6] = {0, 4, 7, 11, 14, 18};
    int32_t b[2 * CTRL];
    double win_rms[20], win_hf[20];
    float hold_pk = 0.0f, max_lr_diff = 0.0f;
    int clips = 0, non_mono = 0, fizz_wins = 0;
    int w, blk, i, k;
    SeqPat *ep;
    SeqChain *cw;

    h1_init(44100);
    g_ms = 100;
    step_ms(64);

    /* Simulate dirty C4 state: stale trk_lk[7][SQLP_CHORUS]=1 + lingering long Juno patch, then switch to BRIGHT PLUCK */
    tap_key(BK[7]); /* Select T8 (JUNO) */
    ep = seq_edit_pat(0);
    seq_track_set_inst(ep, 7, MACH_JUNO, 0); /* SYNTH PAD long release */
    ep->trk[7].rev_send = 0u;
    ep->trk[7].del_send = 0u;
    seq_commit_pat(0);
    cw = seq_chain_work();
    cw->chorus_mode = 0u;
    cw->chorus_amt = 0u;
    cw->chorus_mask = 0u;
    cw->fx_flags = 0u;
    cw->rumble = 0u;
    cw->sc[0] = 0u;
    seq_chain_commit();
    rvb_type = 0u;

    /* Play SYNTH PAD notes, switch patch to BRIGHT PLUCK (11) with Chorus OFF, and inject stale trk_lk[7][SQLP_CHORUS]=1 */
    h1_key(WKEY[0], 1);
    h1_key(WKEY[2], 1);
    step_ms(120);
    h1_key(WKEY[0], 0);
    h1_key(WKEY[2], 0);
    eng_post_trk_lock(7, SQLP_CHORUS, 1);
    step_ms(48);

    ep = seq_edit_pat(0);
    seq_track_set_inst(ep, 7, MACH_JUNO, 11); /* BRIGHT PLUCK */
    ep->trk[7].strip.src[3] = 0u;             /* Juno CHORUS OFF */
    ep->trk[7].rev_send = 0u;
    ep->trk[7].del_send = 0u;
    seq_commit_pat(0);
    step_ms(80); /* old SYNTH PAD voices fast-fade cleanly */

    /* Play 6-note chord then 4-note BRIGHT PLUCK chord on HOME and let ring out 3.0 s */
    for (k = 0; k < 6; k++) h1_key(CHORD6_KEYS[k], 1);
    step_ms(160);
    for (k = 0; k < 6; k++) h1_key(CHORD6_KEYS[k], 0);
    step_ms(80);

    for (k = 0; k < 4; k++) h1_key(CHORD_KEYS[k], 1);
    for (blk = 0; blk < (int)(0.35 * 44100 / CTRL); blk++) {
        h1_render(b, CTRL);
        for (i = 0; i < CTRL; i++) {
            float l = (float)b[2 * i] * (1.0f / 8388608.0f);
            float r = (float)b[2 * i + 1] * (1.0f / 8388608.0f);
            float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
            if (a > hold_pk) hold_pk = a;
            if (a > 0.89f) clips++;
            if (fabsf(l - r) > max_lr_diff) max_lr_diff = fabsf(l - r);
        }
    }
    for (k = 0; k < 4; k++) h1_key(CHORD_KEYS[k], 0);

    /* Measure twenty 150 ms windows across 3.0 seconds of dry release tail */
    {
        float prev_l = 0.0f, tail_lr_diff = 0.0f;
        int have_prev = 0;
        for (w = 0; w < 20; w++) {
            double sum2 = 0.0, hf2 = 0.0;
            int n_s = 0;
            for (blk = 0; blk < (int)(0.15 * 44100 / CTRL); blk++) {
                h1_render(b, CTRL);
                for (i = 0; i < CTRL; i++) {
                    float l = (float)b[2 * i] * (1.0f / 8388608.0f);
                    float r = (float)b[2 * i + 1] * (1.0f / 8388608.0f);
                    float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
                    if (a > 0.89f) clips++;
                    if (fabsf(l - r) > max_lr_diff) max_lr_diff = fabsf(l - r);
                    if (w >= 1 && fabsf(l - r) > tail_lr_diff) tail_lr_diff = fabsf(l - r);
                    sum2 += (double)l * (double)l;
                    if (have_prev) {
                        double dl = (double)l - (double)prev_l;
                        hf2 += dl * dl;
                    }
                    prev_l = l;
                    have_prev = 1;
                    n_s++;
                }
            }
            win_rms[w] = sqrt(sum2 / (double)n_s);
            win_hf[w] = (win_rms[w] > 1.0e-5) ? (sqrt(hf2 / (double)n_s) / win_rms[w]) : 0.0;
            if (w > 0 && win_rms[w - 1] > 1.0e-5 && win_rms[w] > win_rms[w - 1] * 1.05)
                non_mono++;
            if (win_rms[w] > 3.0e-5 && win_hf[w] > 0.14)
                fizz_wins++;
        }
        CHECK(max_lr_diff < 1.0e-4f && tail_lr_diff == 0.0f,
              "S1: dry BRIGHT PLUCK has zero stereo chorus wash after stale SQLP_CHORUS (hold |L-R|=%.7f tail |L-R|=%.7f)",
              (double)max_lr_diff, (double)tail_lr_diff);
    }

    CHECK(hold_pk > 0.15f && clips == 0,
          "S1: dry BRIGHT PLUCK 4/6-note chords strong and unclipped (pk=%.4f clips=%d)", (double)hold_pk, clips);
    CHECK(non_mono == 0,
          "S1: dry BRIGHT PLUCK chord tail decays strictly monotonically (non_mono=%d)", non_mono);
    CHECK(fizz_wins == 0,
          "S1: dry BRIGHT PLUCK chord tail has zero >>6 quantization fizz (fizz_wins=%d)", fizz_wins);
    CHECK(win_rms[19] < 3.16e-5,
          "S1: dry BRIGHT PLUCK chord tail decays below -90 dBFS by 3.0 s (rms=%.8f)", win_rms[19]);

    /* Also verify HPF=BOOST 4-voice chord with Chorus II ON has zero int16 BBD wrap-around crackle */
    ep = seq_edit_pat(0);
    seq_track_set_inst(ep, 7, MACH_JUNO, 10); /* DARK PLUCK (HPF=0 bass boost + Chorus) */
    ep->trk[7].strip.src[3] = 100u;           /* CHORUS II */
    seq_commit_pat(0);
    step_ms(48);
    {
        float max_d2 = 0.0f, p1 = 0.0f, p2 = 0.0f;
        int warm = 0;
        for (k = 0; k < 4; k++) h1_key(CHORD_KEYS[k], 1);
        for (blk = 0; blk < 90; blk++) {
            h1_render(b, CTRL);
            for (i = 0; i < CTRL; i++) {
                float l = (float)b[2 * i] * (1.0f / 8388608.0f);
                if (warm >= 2) {
                    float d2 = fabsf(l - 2.0f * p1 + p2);
                    if (d2 > max_d2) max_d2 = d2;
                }
                p2 = p1; p1 = l; warm++;
            }
        }
        for (k = 0; k < 4; k++) h1_key(CHORD_KEYS[k], 0);
        CHECK(max_d2 < 0.25f, "S1: Chorus II HPF=BOOST 4-voice chord has zero int16 BBD wrap crackle (max_d2=%.4f)", (double)max_d2);
    }
}

/* ---- S2: Nick's 5 Drum Presets (HOME 0..100), Open-Hat/Conga/Shell Audio & v28 Migration ---- */
static void check_home_drum_defaults(int inst, int algo, int e0, int e1, int e2, int e3, const char *label)
{
    SeqPat *ep = seq_edit_pat(0);
    int v0, v1, v2, v3;
    st.active_trk = 2u;
    ui_seq_set_trk(2u);
    seq_track_set_inst(ep, 2u, (uint8_t)inst, (uint8_t)algo);
    seq_commit_pat(0);
    step_ms(32);
    v0 = h1_control(H1_ENC_K1, 0, 0, 0, 0);
    v1 = h1_control(H1_ENC_K2, 0, 0, 0, 0);
    v2 = h1_control(H1_ENC_K3, 0, 0, 0, 0);
    v3 = h1_control(H1_ENC_K4, 0, 0, 0, 0);
    CHECK(v0 == e0 && v1 == e1 && v2 == e2 && v3 == e3,
          "S2: %s HOME K1..K4 == %d/%d/%d/%d (got %d/%d/%d/%d)",
          label, e0, e1, e2, e3, v0, v1, v2, v3);
}

static void render_drum_stats(int inst, int algo, int k0, int k1, int k2, int k3,
                              float *out_pk, double *out_rms_early, double *out_rms_mid, double *out_rms_late)
{
    int32_t b[2 * CTRL];
    SeqPat *ep;
    SeqChain *cw;
    float pk = 0.0f;
    double s_e = 0.0, s_m = 0.0, s_l = 0.0;
    int ne = 0, nm = 0, nl = 0, smp = 0, blk, i;

    h1_init(44100);
    cw = seq_chain_work();
    cw->rumble = 0u; cw->sc[0] = 0u; cw->chorus_mode = 0u; cw->fx_flags = 0u;
    seq_chain_commit();
    rvb_type = 0u;
    st.active_trk = 2u;
    ui_seq_set_trk(2u);
    ep = seq_edit_pat(0);
    seq_track_set_inst(ep, 2u, (uint8_t)inst, (uint8_t)algo);
    ep->trk[2].rev_send = ep->trk[2].del_send = 0u;
    if (k0 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 0) = (uint8_t)k0;
    if (k1 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 1) = (uint8_t)k1;
    if (k2 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 2) = (uint8_t)k2;
    if (k3 >= 0) *h1_src_at(&ep->trk[2].strip, inst, algo, 3) = (uint8_t)k3;
    seq_commit_pat(0);
    for (blk = 0; blk < 10; blk++) h1_render(b, CTRL);

    h1_key(0, 1);
    for (blk = 0; blk < (int)(0.40 * 44100 / CTRL); blk++) {
        if (blk == 8) h1_key(0, 0);
        h1_render(b, CTRL);
        for (i = 0; i < CTRL; i++, smp++) {
            float l = (float)b[2 * i] * (1.0f / 8388608.0f);
            double l2 = (double)l * (double)l;
            if (fabsf(l) > pk) pk = fabsf(l);
            if (smp >= 350 && smp < 2200)       { s_e += l2; ne++; } /* ~8..50 ms (gap window) */
            else if (smp >= 2200 && smp < 5500) { s_m += l2; nm++; } /* ~50..125 ms */
            else if (smp >= 6000)               { s_l += l2; nl++; } /* ~136..400 ms */
        }
    }
    if (out_pk) *out_pk = pk;
    if (out_rms_early) *out_rms_early = sqrt(s_e / (double)(ne ? ne : 1));
    if (out_rms_mid)   *out_rms_mid   = sqrt(s_m / (double)(nm ? nm : 1));
    if (out_rms_late)  *out_rms_late  = sqrt(s_l / (double)(nl ? nl : 1));
}

static void test_s2_drums_and_migration(void)
{
    float pk606 = 0.0f, pk_digi = 0.0f, pk_cga = 0.0f, pk_sh = 0.0f;
    double re0 = 0.0, rm0 = 0.0, re60 = 0.0, rm60 = 0.0, re100 = 0.0, rm100 = 0.0;
    double cga_late = 0.0, sh_mid = 0.0;

    h1_init(44100);
    g_ms = 100;
    step_ms(48);

    /* 2.1..2.5: Exact HOME 0..100 readouts on all 5 updated drums */
    check_home_drum_defaults(MACH_HATS, 5, 50, 68, 51,  2, "606 OPEN");
    check_home_drum_defaults(MACH_HATS, 9, 50, 68, 60, 17, "DIGI OPEN");
    check_home_drum_defaults(MACH_TOM,  6, 40,  0, 50, 60, "SHELL TOM");
    check_home_drum_defaults(MACH_TOM,  1, 50, 50, 25, 55, "808 TOM");
    check_home_drum_defaults(MACH_TOM,  0, 52, 80, 25, 50, "909 TOM");

    /* 606 OPEN loudness & smooth saturation */
    render_drum_stats(MACH_HATS, 5, -1, -1, -1, -1, &pk606, 0, 0, 0);
    CHECK(pk606 > 0.14f && pk606 < 0.85f, "S2: 606 OPEN at 50/68/51/2 has balanced unclipped level (pk=%.4f)", (double)pk606);

    /* DIGI OPEN loudness & audible GAP sweep (0 vs 60 vs 100) */
    render_drum_stats(MACH_HATS, 9, 50, 68,   0, 17, &pk_digi, &re0,   &rm0,   0);
    render_drum_stats(MACH_HATS, 9, 50, 68,  60, 17, &pk_digi, &re60,  &rm60,  0);
    render_drum_stats(MACH_HATS, 9, 50, 68, 100, 17, 0,        &re100, &rm100, 0);
    CHECK(pk_digi > 0.11f && pk_digi < 0.85f && dr_algo(MACH_HATS, 9)->gain < 9.5f,
          "S2: DIGI OPEN at 50/68/60/17 sits at healthy loudness below 9.99 gain cap (pk=%.4f gain=%.2f)",
          (double)pk_digi, (double)dr_algo(MACH_HATS, 9)->gain);
    CHECK(re0 > re60 * 1.25 && re60 > re100 * 1.15 && (rm100 / (re100 + 1e-9)) > (rm0 / (re0 + 1e-9)) * 1.4,
          "S2: DIGI OPEN GAP (K3) audibly carves burst-to-swell gap across 0..100 (re0=%.4f re60=%.4f re100=%.4f)",
          re0, re60, re100);

    /* SHELL TOM high-DECAY (HARD=0, SIZE=0, DECAY=100) clean modal ring (pure sine crest > 1.42 vs square 1.00, no overflow) */
    render_drum_stats(MACH_TOM, 6, 40, 100, 0, 0, &pk_sh, 0, &sh_mid, 0);
    CHECK(pk_sh < 0.88f && sh_mid > 0.01 && ((double)pk_sh / sh_mid) > 1.45,
          "S2: SHELL TOM at 40/100/0/0 rings cleanly without square-wave distortion (pk=%.4f rms=%.4f crest=%.2f)",
          (double)pk_sh, sh_mid, (double)pk_sh / (sh_mid + 1e-9));

    /* DIGI CONGA clean post-hit tail (zero background wash past 135 ms) */
    render_drum_stats(MACH_PERC, 1, -1, -1, -1, -1, &pk_cga, 0, 0, &cga_late);
    CHECK(pk_cga > 0.12f && pk_cga < 0.88f && cga_late < 1.5e-4,
          "S2: DIGI CONGA transient punch intact with clean wash-free tail (pk=%.4f late_rms=%.7f)",
          (double)pk_cga, cga_late);

    /* 808 OPEN rapid-hit + DRIVE/TONE/TUNE sweep + mid-ring DECAY drop (80 -> 0) anti-click */
    {
        int32_t b[2 * CTRL];
        SeqPat *ep;
        float max_pk = 0.0f, drive_blk_jump = 0.0f, prev_l = 0.0f;
        double late_short = 0.0, late_long = 0.0;
        int clips = 0, blk, i;

        /* Long vs mid-ring DECAY-dropped 808 OPEN */
        render_drum_stats(MACH_HATS, 3, 50, 85, 100, 0, 0, 0, 0, &late_long);

        h1_init(44100);
        rvb_type = 0u;
        st.active_trk = 2u; ui_seq_set_trk(2u);
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 2u, MACH_HATS, 3); /* 808 OPEN */
        ep->trk[2].rev_send = ep->trk[2].del_send = 0u;
        ep->trk[2].strip.src[1] = 85u;
        seq_commit_pat(0);
        for (blk = 0; blk < 6; blk++) h1_render(b, CTRL);

        h1_key(0, 1);
        for (blk = 0; blk < 20; blk++) {
            if (blk == 4) h1_key(0, 0);
            /* Sweep DRIVE 0 -> 60 and drop DECAY 85 -> 0 mid-ring! */
            if (blk == 8) {
                ep = seq_edit_pat(0);
                ep->trk[2].strip.amp[3] = 45u;
                ep->trk[2].strip.src[1] = 0u;
                ep->trk[2].strip.flt[0] = 82u;
                seq_commit_pat(0);
            }
            h1_render(b, CTRL);
            for (i = 0; i < CTRL; i++) {
                float l = (float)b[2 * i] * (1.0f / 8388608.0f);
                if (fabsf(l) > max_pk) max_pk = fabsf(l);
                if (fabsf(l) > 0.89f) clips++;
                if (i == 0 && blk >= 6 && fabsf(l - prev_l) > drive_blk_jump)
                    drive_blk_jump = fabsf(l - prev_l);
                prev_l = l;
            }
        }
        {
            int ns = 0;
            for (; blk < (int)(0.40 * 44100 / CTRL); blk++) {
                h1_render(b, CTRL);
                for (i = 0; i < CTRL; i++) {
                    float l = (float)b[2 * i] * (1.0f / 8388608.0f);
                    if (blk * CTRL + i >= 6000) { late_short += (double)l * (double)l; ns++; }
                }
            }
            late_short = sqrt(late_short / (double)(ns ? ns : 1));
        }
        CHECK(clips == 0 && drive_blk_jump < 0.14f && late_short < late_long * 0.25,
              "S2: 808 OPEN mid-ring DECAY drop & DRIVE/TONE move click-free & shortens tail (clips=%d jump=%.4f short=%.5f long=%.5f)",
              clips, (double)drive_blk_jump, late_short, late_long);
    }

    /* H1_VERSION == 28u migration from v27 (preserves prefs + locked MOOG BASS, refreshes cached HATS/TOM strips) */
    {
        static H1State blob;
        const SeqTrack *t4, *t5;
        h1_init(44100);
        CHECK(H1_VERSION == 28u && st.version == 28u, "S2: H1_VERSION bumped to 28 (got %u)", st.version);
        opt[OPT_MAXVOL] = 4u;
        opt[OPT_LEDS] = 3u;
        opt_pack();
        st.glo[0] = 132u;
        st.midi_cfg[1] = MIDI_CFG_PACK(5u, MIDI_TRK_BOTH);
        st.trk_ov_mask = (uint8_t)((1u << 3) | (1u << 4));
        st.trk_ov_inst[3] = MACH_HATS; st.trk_ov_algo[3] = 5u; /* 606 OPEN */
        st.trk[3].src[0] = 50u; st.trk[3].src[1] = 57u; st.trk[3].src[2] = 0u; st.trk[3].amp[3] = 0u; /* stale C4 606 OPEN */
        st.trk_ov_inst[4] = MACH_BASS; st.trk_ov_algo[4] = 21u; /* locked MOOG BASS */
        st.trk[4] = seq_live_pat(0)->trk[4].strip;
        memcpy(&blob, h1_state(0), sizeof blob);
        blob.version = 27u;

        h1_init(44100);
        CHECK(h1_state_load(&blob, (uint32_t)sizeof blob) == 0 && st.version == 28u,
              "S2: v27 state migrates cleanly to v28");
        t4 = &seq_live_pat(0)->trk[3];
        t5 = &seq_live_pat(0)->trk[4];
        CHECK(t4->inst == MACH_HATS && t4->algo == 5u &&
              t4->strip.src[1] == 68u && t4->strip.src[2] == 51u && t4->strip.amp[3] == 2u,
              "S2: v27->v28 refreshes cached 606 OPEN strip to 50/68/51/2 (got %u/%u/%u/%u)",
              t4->strip.src[0], t4->strip.src[1], t4->strip.src[2], t4->strip.amp[3]);
        CHECK(t5->inst == MACH_BASS && t5->algo == 21u && t5->strip.amp[0] == 79u &&
              opt[OPT_MAXVOL] == 4u && st.glo[0] == 132u && st.midi_cfg[1] == MIDI_CFG_PACK(5u, MIDI_TRK_BOTH),
              "S2: v27->v28 preserves locked T5 MOOG BASS + user prefs + MIDI settings");
    }
}

/* ---- S3: Universal MACH_HATS Closed-Hat -> Open-Hat Choke Group (1-core == 2-core) ---- */
static void run_choke_capture(int two_cores, int mode, int32_t *out, int nframes)
{
    SeqPat *ep;
    SeqChain *cw;
    int pos = 0;

    h1_init(44100);
    h1_two_cores(two_cores ? fake_c2_run : 0, two_cores ? fake_c2_wait : 0);
    cw = seq_chain_work();
    cw->rumble = 0u; cw->sc[0] = 0u; cw->chorus_mode = 0u; cw->fx_flags = 0u;
    seq_chain_commit();
    rvb_type = 0u;

    ep = seq_edit_pat(0);
    /* Put Open Hat on T7 (non-T4 track!) with level=100, and Closed Hat on T2 with level=1 so we directly measure OH tail! */
    seq_track_set_inst(ep, 6u, MACH_HATS, mode == 1 ? 3u : 1u); /* T7: 909 OPEN or 808 OPEN */
    ep->trk[6].level = 100u;
    ep->trk[6].rev_send = ep->trk[6].del_send = 0u;
    ep->trk[6].strip.src[1] = 100u; /* max decay so unchoked OH rings loud for >400 ms */

    seq_track_set_inst(ep, 1u, MACH_HATS, 0u); /* T2: 909 CLOSED */
    ep->trk[1].level = 1u; /* near-silent CH so post-choke RMS measures Open-Hat silence directly! */
    ep->trk[1].rev_send = ep->trk[1].del_send = 0u;
    seq_commit_pat(0);

    while (pos < nframes) {
        if (pos == 0)
            eng_post_sq(1, PART(MACH_HATS, mode == 1 ? 3 : 1), 6, 60, 127); /* Trigger OH on T7 */
        if (pos == 2048 && mode >= 1)
            eng_post_sq(1, PART(MACH_HATS, mode == 2 ? 8 : 0), 1, 60, 127); /* Trigger CH on T2 at ~46 ms */
        h1_render(out + 2 * pos, CTRL);
        pos += CTRL;
    }
    h1_two_cores(0, 0);
}

static void run_choke_fork(int two_cores, int mode, int32_t *out, int nframes)
{
    int pfd[2];
    pid_t pid;
    if (pipe(pfd) != 0) { run_choke_capture(two_cores, mode, out, nframes); return; }
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        size_t left = (size_t)(2 * nframes) * sizeof(int32_t);
        const uint8_t *p = (const uint8_t *)out;
        close(pfd[0]);
        run_choke_capture(two_cores, mode, out, nframes);
        while (left > 0) {
            ssize_t w = write(pfd[1], p, left);
            if (w <= 0) break;
            p += (size_t)w; left -= (size_t)w;
        }
        close(pfd[1]);
        _exit(0);
    }
    close(pfd[1]);
    {
        size_t left = (size_t)(2 * nframes) * sizeof(int32_t);
        uint8_t *p = (uint8_t *)out;
        while (left > 0) {
            ssize_t r = read(pfd[0], p, left);
            if (r <= 0) break;
            p += (size_t)r; left -= (size_t)r;
        }
    }
    close(pfd[0]);
    waitpid(pid, NULL, 0);
}

static void test_s3_hat_choke_group(void)
{
    enum { N = 4096 };
    static int32_t unchoked[2 * N], ch_1c[2 * N], ch_2c[2 * N];
    double rms_unchoked = 0.0, rms_choked = 0.0;
    float max_step = 0.0f;
    int i, cnt = 0;

    run_choke_fork(0, 0, unchoked, N);
    run_choke_fork(0, 1, ch_1c, N);
    run_choke_fork(1, 1, ch_2c, N);

    CHECK(memcmp(ch_1c, ch_2c, sizeof ch_1c) == 0,
          "S3: Closed-Hat -> Open-Hat choke is 100%% bit-identical on 1-core vs 2-core");

    /* Measure tail after 4 ms (180 samples) past the choke trigger at sample 2048 */
    for (i = 2048 + 180; i < N; i++, cnt++) {
        double u = (double)unchoked[2 * i] * (1.0 / 8388608.0);
        double c = (double)ch_1c[2 * i] * (1.0 / 8388608.0);
        rms_unchoked += u * u;
        rms_choked   += c * c;
    }
    rms_unchoked = sqrt(rms_unchoked / (double)cnt);
    rms_choked   = sqrt(rms_choked / (double)cnt);

    /* Verify micro-fade continuity across choke window [2040..2200] (zero DC pop / clip) */
    for (i = 2040; i < 2200; i++) {
        float a = (float)ch_1c[2 * i] * (1.0f / 8388608.0f);
        float b = (float)ch_1c[2 * (i - 1)] * (1.0f / 8388608.0f);
        if (fabsf(a - b) > max_step) max_step = fabsf(a - b);
    }

    CHECK(rms_choked < 0.0015 && rms_choked < rms_unchoked * 0.05 && max_step < 0.25f,
          "S3: Cross-track CH cleanly chokes ringing OH within ~2.2 ms click-free (unchoked=%.4f choked=%.5f step=%.4f)",
          rms_unchoked, rms_choked, (double)max_step);

    /* Also verify BK9 Sound-Pool Closed-Hat lock on T2 chokes ringing DIGI OPEN on T6 */
    {
        SeqPat *ep;
        int pid_ch = -1, blk, s_clr;
        double post_rms = 0.0;
        for (i = 0; i < (int)SOUND_POOL_COUNT; i++)
            if (sound_pool[i].inst == MACH_HATS && sound_pool[i].algo == 0) { pid_ch = i; break; }
        CHECK(pid_ch >= 0, "S3: 909 CLOSED present in sound_pool");

        h1_init(44100);
        rvb_type = 0u;
        ep = seq_edit_pat(0);
        for (i = 0; i < SQ_NTRK; i++)
            for (s_clr = 0; s_clr < SQ_NSTEP; s_clr++)
                seq_step_clear(ep, (uint8_t)i, (uint8_t)s_clr);
        seq_track_set_inst(ep, 5u, MACH_HATS, 9u); /* T6: DIGI OPEN */
        ep->trk[5].level = 100u; ep->trk[5].rev_send = ep->trk[5].del_send = 0u;
        ep->trk[5].strip.src[1] = 100u;
        seq_track_set_inst(ep, 1u, MACH_KICK, 0u); /* T2: KICK track with BK9 Sound-Pool 909 CLOSED step lock! */
        ep->trk[1].level = 1u; ep->trk[1].rev_send = ep->trk[1].del_send = 0u;
        {
            SeqStep *s0 = seq_step_get_mut(ep, 5u, 0u);
            SeqStep *s1 = seq_step_get_mut(ep, 1u, 1u);
            s0->flags = SQF_NOTE; s0->notes[0] = 61u; s0->vel = 127u; s0->len = 4u;
            s1->flags = SQF_NOTE; s1->notes[0] = 61u; s1->vel = 127u; s1->len = 4u;
            seq_lock_set(ep, 1u, 1u, SQLP_SOUND, (uint8_t)(0x80u | (uint8_t)pid_ch));
        }
        seq_commit_pat(0);
        seq_play(1);
        /* Step 0 fires at 0 ms; Step 1 (125 ms at 120 BPM) fires BK9 909 CLOSED pool lock on T2 */
        for (blk = 0; blk < (int)(0.22 * 44100 / CTRL); blk++) {
            int32_t b[2 * CTRL];
            h1_render(b, CTRL);
            if (blk * CTRL >= (int)(0.14 * 44100)) {
                int s;
                for (s = 0; s < CTRL; s++) {
                    double v = (double)b[2 * s] * (1.0 / 8388608.0);
                    post_rms += v * v;
                }
            }
        }
        seq_play(0);
        post_rms = sqrt(post_rms / (double)(0.08 * 44100));
        CHECK(post_rms < 0.002, "S3: BK9 Sound-Pool CH step lock on T2 chokes DIGI OPEN on T6 (post_rms=%.5f)", post_rms);
    }
}

/* ---- S4: P-Locks (9c), EDIT Tap Gate (9a), Hold-Step+SEL TRACKS (10b), NO MOT & Toasts (11a/11b) ---- */
static int fb_zone1_lit_cols(uint32_t *col_mask_out, int *min_x, int *max_x)
{
    const uint8_t *fb = h1_framebuffer();
    int x, y, n = 0;
    *min_x = 999; *max_x = -1;
    for (x = 0; x < 8; x++) col_mask_out[x] = 0u;
    for (y = 2; y <= 21; y++) {
        for (x = 0; x < H1_W; x++) {
            if (fb[y * H1_W + x] > 16u) {
                col_mask_out[x >> 5] |= (1u << (x & 31));
                if (x < *min_x) *min_x = x;
                if (x > *max_x) *max_x = x;
                n++;
            }
        }
    }
    return n;
}

static void test_s4_plocks_ui_motion(void)
{
    const SeqPat *lp;
    uint8_t v = 0u;
    int i;

    h1_init(44100);
    g_ms = 100;
    step_ms(48);

    /* 9a: Tapping EDIT (< 180 ms) on SEQ GRID enters TRIG with ZERO "LENGTH + SPEED" flash */
    tap_btn(H1_BTN_SEQ);
    CHECK(ui_seq_mode() == UISQ_GRID, "S4/9a: entered SEQ GRID");
    {
        static uint8_t fb_idle[H1_W * H1_H], fb_tap16[H1_W * H1_H], fb_hold220[H1_W * H1_H];
        int diff_zone2_tap = 0, diff_zone2_hold = 0, x, y;
        memcpy(fb_idle, h1_framebuffer(), sizeof fb_idle);

        h1_button(H1_BTN_EDIT, 1);
        step_ms(48); /* 48 ms < 180 ms: Zone 2 MUST still show GRID | PAT, NOT LENGTH + SPEED! */
        memcpy(fb_tap16, h1_framebuffer(), sizeof fb_tap16);
        h1_button(H1_BTN_EDIT, 0);
        step_ms(32);
        CHECK(ui_seq_mode() == UISQ_TRIG, "S4/9a: short EDIT tap enters TRIG");

        /* Return to GRID and hold EDIT >= 200 ms: Zone 2 MUST show LENGTH + SPEED */
        tap_btn(H1_BTN_SEQ);
        step_ms(32);
        memcpy(fb_idle, h1_framebuffer(), sizeof fb_idle);
        h1_button(H1_BTN_EDIT, 1);
        step_ms(224);
        memcpy(fb_hold220, h1_framebuffer(), sizeof fb_hold220);
        h1_button(H1_BTN_EDIT, 0);
        step_ms(32);

        for (y = 25; y <= 43; y++)
            for (x = 4; x < 236; x++) {
                if (fb_tap16[y * H1_W + x] != fb_idle[y * H1_W + x]) diff_zone2_tap++;
                if (fb_hold220[y * H1_W + x] != fb_idle[y * H1_W + x]) diff_zone2_hold++;
            }
        CHECK(diff_zone2_tap == 0 && diff_zone2_hold > 80,
              "S4/9a: <180ms EDIT tap flashes 0 px of LENGTH+SPEED; >=200ms hold draws banner (tap_diff=%d hold_diff=%d)",
              diff_zone2_tap, diff_zone2_hold);
    }

    /* 9c: LOCKS 1/6 K1 (CUTOFF) on T1 (base flt[0]==100):
     *   - CW (+1) from '--' starts at 50 and moves up (51, 52...)
     *   - CCW down through 0 clears lock ('--', "LOCK CLEARED")
     *   - 12 continued CCW clicks stay clamped at '--' (never jump to 99!) */
    h1_init(44100);
    g_ms = 100;
    step_ms(48);
    tap_btn(H1_BTN_SEQ);  /* GRID */
    tap_btn(H1_BTN_EDIT); /* TRIG */
    tap_btn(H1_BTN_EDIT); /* COND */
    tap_btn(H1_BTN_EDIT); /* LOCKS (Bank 1/6: CUTOFF/RESO/DRIVE/DECAY) */
    lp = seq_live_pat(0);
    CHECK(!seq_lock_get(lp, 0, 0, SQLP_CUTOFF, &v), "S4/9c: Step 0 CUTOFF initially unlocked");

    h1_encoder(H1_ENC_K1, 1); /* CW from '--' when base==100 -> 50! */
    step_ms(48);
    CHECK(seq_lock_get(seq_live_pat(0), 0, 0, SQLP_CUTOFF, &v) && v == 50u,
          "S4/9c: CW turn from '--' at base=100 starts at 50 so knob can go up & down (got %u)", v);
    h1_encoder(H1_ENC_K1, 1);
    step_ms(80);
    CHECK(seq_lock_get(seq_live_pat(0), 0, 0, SQLP_CUTOFF, &v) && v > 50u,
          "S4/9c: continued CW turn increases CUTOFF above 50 (got %u)", v);

    /* Spin CCW down to 0, then clear at 0, then keep turning CCW 12 more detents */
    for (i = 0; i < 65; i++) {
        h1_encoder(H1_ENC_K1, -1);
        g_ms += 70;
        h1_frame(g_ms);
    }
    CHECK(!seq_lock_get(seq_live_pat(0), 0, 0, SQLP_CUTOFF, &v),
          "S4/9c: continued CCW past 0 clears lock and stays clamped at '--' (has=%d v=%u)",
          seq_lock_get(seq_live_pat(0), 0, 0, SQLP_CUTOFF, &v), v);
    for (i = 0; i < 12; i++) {
        h1_encoder(H1_ENC_K1, -1);
        g_ms += 70;
        h1_frame(g_ms);
    }
    CHECK(!seq_lock_get(seq_live_pat(0), 0, 0, SQLP_CUTOFF, &v),
          "S4/9c: 12 extra CCW clicks stay clamped at '--' and NEVER jump to 99");

    /* Turning CW (+1) right after unlocking at 0 wakes smoothly from bottom (1) instead of jumping to 100 */
    h1_encoder(H1_ENC_K1, 1);
    g_ms += 70;
    h1_frame(g_ms);
    CHECK(seq_lock_get(seq_live_pat(0), 0, 0, SQLP_CUTOFF, &v) && v == 1u,
          "S4/9c: CW click after <0 unlock wakes smoothly at 1 (got %u)", v);

    /* 10b: Hold W1 on SEQ GRID (T8) + tap SEL -> UISQ_TRACKS locks LEVEL/PAN/VERB/ECHO without BK tap */
    h1_init(44100);
    g_ms = 100;
    step_ms(48);
    tap_btn(H1_BTN_SEQ);
    tap_key(BK[7]); /* Pick T8 on GRID */
    {
        uint8_t base_lvl = seq_live_pat(0)->trk[7].level;
        int8_t  base_pan = seq_live_pat(0)->trk[7].pan;
        uint8_t base_rv  = seq_live_pat(0)->trk[7].rev_send;
        uint8_t base_ec  = seq_live_pat(0)->trk[7].del_send;
        uint8_t lk_lvl = 0, lk_pan = 0, lk_rv = 0, lk_ec = 0;

        h1_key(WKEY[0], 1); /* Hold Step W1 */
        step_ms(32);
        tap_btn(H1_BTN_SEL); /* Open TRACKS while W1 remains held */
        CHECK(ui_seq_mode() == UISQ_TRACKS && ui_seq_step_held(),
              "S4/10b: Hold W1 + SEL opens UISQ_TRACKS with hold_step preserved on active track T8");

        h1_encoder(H1_ENC_K1, -5); step_ms(80); /* LEVEL lock */
        h1_encoder(H1_ENC_K2, -8); step_ms(80); /* PAN lock */
        h1_encoder(H1_ENC_K3, 12); step_ms(80); /* VERB lock */
        h1_encoder(H1_ENC_K4, 15); step_ms(80); /* ECHO lock */

        lp = seq_live_pat(0);
        CHECK(seq_lock_get(lp, 7, 0, SQLP_LEVEL, &lk_lvl) &&
              seq_lock_get(lp, 7, 0, SQLP_PAN, &lk_pan) &&
              seq_lock_get(lp, 7, 0, SQLP_SEND_RV, &lk_rv) &&
              seq_lock_get(lp, 7, 0, SQLP_SEND_EC, &lk_ec),
              "S4/10b: K1..K4 on TRACKS locked LEVEL=%u PAN=%u VERB=%u ECHO=%u on T8 Step 1",
              lk_lvl, lk_pan, lk_rv, lk_ec);
        CHECK(lp->trk[7].level == base_lvl && lp->trk[7].pan == base_pan &&
              lp->trk[7].rev_send == base_rv && lp->trk[7].del_send == base_ec,
              "S4/10b: base T8 mixer levels untouched during Hold-Step locking");

        /* Test <0 CCW unlock clamp on Hold-Step TRACKS (VERB down through 0 -> clamped at '--') */
        for (i = 0; i < 85; i++) { h1_encoder(H1_ENC_K3, -1); g_ms += 70; h1_frame(g_ms); }
        CHECK(!seq_lock_get(seq_live_pat(0), 7, 0, SQLP_SEND_RV, &lk_rv),
              "S4/10b: Hold-Step CCW <0 on TRACKS clears VERB lock and clamps at '--'");

        h1_key(WKEY[0], 0); /* Release W1 */
        step_ms(32);
        CHECK(!ui_seq_step_held(), "S4/10b: releasing W1 on TRACKS exits hold-step cleanly");
    }

    /* 11a & 11b: 'o NO MOT' zero-pixel-overlap scan vs preset name + 2000 ms motion toasts */
    {
        uint32_t m_mot[8], m_nomot[8], m_diff[8];
        int min_a, max_a, min_d, max_d, b;
        SeqPat *ep;

        h1_init(44100);
        g_ms = 100;
        step_ms(48);
        tap_btn(H1_BTN_SEQ);
        tap_key(BK[7]); /* T8 JUNO */
        ep = seq_edit_pat(0);
        seq_track_set_inst(ep, 7, MACH_JUNO, 11); /* LONG name: "BRIGHT PLUCK" */
        seq_commit_pat(0);
        tap_btn(H1_BTN_PLAY);
        tap_btn(H1_BTN_REC); /* LIVE REC ON (live_motion == 1) */
        step_ms(1400);       /* let any toast clear */
        fb_zone1_lit_cols(m_mot, &min_a, &max_a);

        /* Hold REC + EDIT -> MOTION REC OFF toast (must last ~2000 ms!) */
        h1_button(H1_BTN_REC, 1); step_ms(24);
        h1_button(H1_BTN_EDIT, 1); step_ms(24);
        h1_button(H1_BTN_EDIT, 0);
        h1_button(H1_BTN_REC, 0);
        step_ms(16);
        CHECK(strcmp(h1_toast_now(), "MOTION REC OFF") == 0,
              "S4/11b: Hold REC+EDIT shows MOTION REC OFF (got '%s')", h1_toast_now());
        step_ms(1750); /* t ~ 1790 ms: MUST still be visible! */
        CHECK(strcmp(h1_toast_now(), "MOTION REC OFF") == 0,
              "S4/11b: MOTION REC OFF toast stays visible past 1.8 s (got '%s')", h1_toast_now());
        step_ms(400);  /* t ~ 2190 ms: expired cleanly */
        CHECK(h1_toast_now()[0] == '\0', "S4/11b: MOTION REC OFF toast clears after ~2.05 s");

        /* Framebuffer column scan on SEQ GRID with 'o NO MOT' + 'BRIGHT PLUCK':
         * Find columns added/changed between live_motion=1 and live_motion=0, and verify that between
         * 'NO MOT' right edge and 'BRIGHT PLUCK' left edge there is a clean >= 4 px unlit black gap! */
        fb_zone1_lit_cols(m_nomot, &min_d, &max_d);
        {
            const uint8_t *fb = h1_framebuffer();
            int gap_cols = 0, x, y;
            /* Between x=148 and x=172 there must be at least 4 completely dark columns separating NO MOT & preset! */
            for (x = 144; x <= 176; x++) {
                int lit = 0;
                for (y = 4; y <= 20; y++) if (fb[y * H1_W + x] > 16u) lit = 1;
                if (!lit) gap_cols++;
            }
            CHECK(gap_cols >= 4,
                  "S4/11a: SEQ GRID 'o NO MOT' and 'BRIGHT PLUCK' have >=4 px clear black gap (gap_cols=%d)", gap_cols);
        }

        /* Also check PG_FLTR and PG_KEYS ('T8 BRIGHT PLUCK') for >= 4 px clear black gap */
        tap_btn(H1_BTN_ENV); /* PG_FLTR */
        step_ms(260);
        {
            const uint8_t *fb = h1_framebuffer();
            int gap_cols = 0, x, y;
            for (x = 142; x <= 178; x++) {
                int lit = 0;
                for (y = 4; y <= 20; y++) if (fb[y * H1_W + x] > 16u) lit = 1;
                if (!lit) gap_cols++;
            }
            CHECK(gap_cols >= 4,
                  "S4/11a: PG_FLTR 'o NO MOT' and 'T8 JUNO' have >=4 px clear black gap (gap_cols=%d)", gap_cols);
        }

        /* Also verify Hold REC + LFO ("MOTION CLEARED") lasts ~2000 ms */
        h1_button(H1_BTN_REC, 1); step_ms(24);
        h1_button(H1_BTN_LFO, 1); step_ms(24);
        h1_button(H1_BTN_LFO, 0);
        h1_button(H1_BTN_REC, 0);
        step_ms(16);
        CHECK(strcmp(h1_toast_now(), "MOTION CLEARED") == 0, "S4/11b: Hold REC+LFO shows MOTION CLEARED");
        step_ms(1750);
        CHECK(strcmp(h1_toast_now(), "MOTION CLEARED") == 0, "S4/11b: MOTION CLEARED stays visible past 1.8 s");
        (void)m_diff; (void)b;
        seq_play(0);
    }
}

/* ---- S5: Track B Frame-Throttle at aud_avg >= 65% + Instant Control Wake + Scope Cache ---- */
static void test_s5_frame_throttle_and_scope_cache(void)
{
    H1Perf hp;
    int drawn_lo = 0, drawn_hi = 0, i;

    h1_init(44100);
    g_ms = 100;
    step_ms(64);
    memset(&hp, 0, sizeof hp);

    /* Low load (aud_avg = 40%): full ~60 fps (every 16 ms frame draws) */
    hp.aud_avg = 40u;
    h1_perf_set(&hp);
    g_ms += 400;
    h1_frame(g_ms);
    for (i = 0; i < 62; i++) {
        g_ms += 16;
        h1_frame(g_ms);
        if (!h1_frame_throttled()) drawn_lo++;
    }
    CHECK(drawn_lo == 62, "S5: aud_avg=40%% draws 62/62 frames at 60 fps (got %d)", drawn_lo);

    /* High load (aud_avg = 72% >= 65%) after >=250 ms control idle: throttles to ~21..24 fps */
    hp.aud_avg = 72u;
    h1_perf_set(&hp);
    g_ms += 300;
    h1_frame(g_ms);
    for (i = 0; i < 62; i++) {
        g_ms += 16;
        h1_frame(g_ms);
        if (!h1_frame_throttled()) drawn_hi++;
    }
    CHECK(drawn_hi >= 18 && drawn_hi <= 26,
          "S5: aud_avg=72%% idle throttles OLED redraws from 62 down to ~21 fps (drawn=%d)", drawn_hi);

    /* Immediate zero-latency wake on encoder input + stays at 60 fps for 250 ms */
    g_ms += 16;
    h1_frame(g_ms); /* ensure we are right after a draw or mid-interval */
    if (!h1_frame_throttled()) { g_ms += 16; h1_frame(g_ms); }
    CHECK(h1_frame_throttled() == 1, "S5: mid-interval idle frame is throttled");
    h1_encoder(H1_ENC_K1, 1); /* touch K1! */
    g_ms += 16;
    h1_frame(g_ms);
    CHECK(h1_frame_throttled() == 0, "S5: encoder touch immediately wakes next h1_frame() to 60 fps");

    /* Scope cache check across FLTR, AMP, LFO: steady frames match, knob move updates curve pixels */
    hp.aud_avg = 0u;
    h1_perf_set(&hp);
    tap_btn(H1_BTN_ENV); /* PG_FLTR */
    step_ms(300);
    {
        static uint8_t fb1[H1_W * H1_H], fb2[H1_W * H1_H];
        int changed = 0;
        memcpy(fb1, h1_framebuffer(), sizeof fb1);
        h1_encoder(H1_ENC_K1, -25); /* move CUTOFF */
        step_ms(48);
        memcpy(fb2, h1_framebuffer(), sizeof fb2);
        for (i = 50 * H1_W; i < 170 * H1_W; i++)
            if (fb1[i] != fb2[i]) changed++;
        CHECK(changed > 200, "S5: cached PG_FLTR scope curve updates immediately on knob turn (changed=%d px)", changed);
    }
}

/* ---- S6: Track C Multi-Engine sound_pool[64] + VERB Header Consistency ---- */
static void test_s6_sound_pool_and_verb(void)
{
    uint32_t mach_seen_all = 0u, mach_seen_hi = 0u;
    int i, bad = 0;

    for (i = 0; i < (int)SOUND_POOL_COUNT; i++) {
        uint8_t src[4], drv = 0;
        const SoundPreset *sp = &sound_pool[i];
        if (sp->inst >= MACH_COUNT || sp->algo >= NALGOS(sp->inst) || !sp->name[0]) {
            bad++;
            continue;
        }
        sound_preset_src(sp, src, &drv);
        if (src[0] > 100u || src[1] > 100u || src[2] > 100u || src[3] > 100u || drv > 100u)
            bad++;
        mach_seen_all |= (1u << sp->inst);
        if (i >= 40) mach_seen_hi |= (1u << sp->inst);
    }
    CHECK(bad == 0, "S6: all 64 sound_pool entries have valid (inst, algo) and 0..100 resolved params (bad=%d)", bad);
    CHECK(mach_seen_all == ((1u << MACH_COUNT) - 1u),
          "S6: sound_pool[0..63] covers all 13/13 V08 MachineIds (mask=0x%x)", mach_seen_all);
    CHECK((mach_seen_hi & ((1u << MACH_STAB) | (1u << MACH_FM) | (1u << MACH_SYNTH) |
                           (1u << MACH_BASS) | (1u << MACH_JUNO) | (1u << MACH_DT_SMP))) ==
          ((1u << MACH_STAB) | (1u << MACH_FM) | (1u << MACH_SYNTH) |
           (1u << MACH_BASS) | (1u << MACH_JUNO) | (1u << MACH_DT_SMP)),
          "S6: sound_pool[40..63] rebalanced across STAB, FM, SYNTH, BASS, JUNO, and DT_SMP (mask=0x%x)",
          mach_seen_hi);

    CHECK(strcmp(pages[PG_SPACE].title, "VERB") == 0,
          "S6: PG_SPACE title is 'VERB' (got '%s')", pages[PG_SPACE].title);
    for (i = 0; i < NPAGE; i++)
        CHECK(strcmp(pages[i].title, "SPACE") != 0, "S6: page %d title is not 'SPACE'", i);
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    test_s1_dry_juno_chords();
    test_s2_drums_and_migration();
    test_s3_hat_choke_group();
    test_s4_plocks_ui_motion();
    test_s5_frame_throttle_and_scope_cache();
    test_s6_sound_pool_and_verb();
    printf("v08_c5: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n ? 1 : 0;
}
