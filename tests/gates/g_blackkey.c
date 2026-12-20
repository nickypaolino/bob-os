/* Gate: a drum track's black key is the same drum whether REC is off (picked AND played on the first press: GRID, EUCLID, TRACKS) or LIVE REC
 * is on (played, written), and it is the drum the key picks: lane BK_LANE[k] of the grid, note 60 + lane. (Owner, fix 1:
 * "black key with REC off plays a weird version of the drum sound; right only with REC on".) Per black key on each
 * drum track: the lane that sounds (voice note - 60) with REC off, with LIVE REC, and the lane a written step of the
 * picked lane sounds; and the energy and peak of the REC-off and LIVE REC strikes of the same key, which must be the same sound. */
#include "gate_common.h"
#include "../../core/seq.h"
#include "../../core/ui_seq.h"

static const uint8_t BKK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static const uint8_t BKL[11] = {0, 2, 3, 6, 10, 4, 7, 1, 8, 9, 11};     /* (core/ui_seq.c's BK_LANE) */
static float cl[8192], cr[8192];
static int cn, capon;
static void go(int frames)
{
    static uint32_t ms = 5000;
    static int32_t out[512];
    int i, j;
    for (i = 0; i < frames; i++) {
        h1_render(out, 256);
        if (capon && cn + 256 <= 8192)
            for (j = 0; j < 256; j++, cn++) { cl[cn] = (float)(out[2 * j] / FS24); cr[cn] = (float)(out[2 * j + 1] / FS24); }
        h1_frame(ms += 17);
    }
}
static void press(int b) { h1_button(b, 1); go(3); }
static void rel(int b) { h1_button(b, 0); go(3); }
static void tap_b(int b) { press(b); rel(b); }
static void key_tap(int k) { h1_key(k, 1); go(3); h1_key(k, 0); go(3); }
static void enter_plain(void) { if (h1_instrument() == 0 && !ui_seq_mode()) h1_control_set(H1_ENC_PRESET, 6); tap_b(H1_BTN_SEQ); go(20); }
static void to_track(int t) { static const int W[8] = {0, 2, 4, 6, 7, 9, 11, 12}; tap_b(H1_BTN_SEL); key_tap(W[t]); tap_b(H1_BTN_HOME); }
static int heard_note(void)                          /* the note of the sequencer-owned voice that sounds now, or -1 */
{
    int i, n = -1;
    for (i = 0; i < NVOICE; i++)
        if (voices[i].stage && voices[i].trk >= 128) n = voices[i].note;
    return n;
}
static void fresh(int trk) { h1_init(SRATE); go(100); enter_plain(); if (trk) to_track(trk); cn = 0; capon = 0; }

static void to_mode(int m)                           /* from the grid: 1 EUCLID (SEQ + ARP), 2 TRACKS (SEL) */
{
    if (m == 1) { press(H1_BTN_SEQ); tap_b(H1_BTN_ARP); rel(H1_BTN_SEQ); }
    else if (m == 2) tap_b(H1_BTN_SEL);
    go(10);
}
/* First press of a black key is SILENT (GRID/EUCLID/TRACKS); on GRID/EUCLID a quick double-tap previews its lane. */
static void bk_check(int trk, int k, int m, int *first_silent, int *note, double *en, double *pk)
{
    int i;
    fresh(trk);
    to_mode(m);
    if (m < 2)
        seq_play(1);                                 /* playing mode: 1st tap picks silently, quick 2nd tap previews */
    eng_rng = 0x2F6E2B1u;
    h1_key(BKK[k], 1); go(2); *first_silent = (heard_note() < 0); h1_key(BKK[k], 0); go(2);
    *note = -1; *en = 0; *pk = 0;
    if (m < 2) {
        eng_rng = 0x2F6E2B1u;
        h1_key(BKK[k], 1); go(2); *note = heard_note(); capon = 1; go(60); h1_key(BKK[k], 0);
        seq_play(0);
        for (i = 0; i < cn; i++) { *en += cl[i] * (double)cl[i]; if (fabs(cl[i]) > *pk) *pk = fabs(cl[i]); }
    }
}

int main(void)
{
    int trk, k, m;
    static const char *const MN[3] = {"grid", "euclid", "tracks"};
    for (m = 0; m < 3; m++)
        for (trk = 0; trk < 3; trk++) {
            int bad_silent = 0, bad_note = 0, bad_pcm = 0, n_drum = 0;
            char nm[80];
            for (k = 0; k < 11; k++) {
                int silent, note, nl; double e, pk, el, pl; int i;
                fresh(trk);
                if (!seq_live_pat(0)->trk[trk].is_drum) break;
                n_drum = 1;
                if (m == 2 && BKL[k] == 0) continue;     /* (TRACKS: the already-picked lane, 0, is the mute toggle) */
                bk_check(trk, k, m, &silent, &note, &e, &pk);
                if (!silent) bad_silent++;
                if (m == 2) continue;
                fresh(trk);                          /* the same key played live (LIVE REC) */
                press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC); go(10);
                eng_rng = 0x2F6E2B1u;
                h1_key(BKK[k], 1); go(2); nl = heard_note(); capon = 1; go(60); h1_key(BKK[k], 0);
                el = 0; pl = 0;
                for (i = 0; i < cn; i++) { el += cl[i] * (double)cl[i]; if (fabs(cl[i]) > pl) pl = fabs(cl[i]); }
                if (note != 60 + BKL[k] || nl != note) bad_note++;
                if (!(e > 0 && el > 0 && fabs(e / el - 1.0) < 0.05 && fabs(pk / pl - 1.0) < 0.10)) bad_pcm++;
            }
            if (!n_drum) continue;
            snprintf(nm, sizeof nm, "t%d_%s_first_black_press_is_silent", trk + 1, MN[m]);
            gate_result(bad_silent == 0, "blackkey", nm, "audible_keys", bad_silent);
            if (m < 2) {
                snprintf(nm, sizeof nm, "t%d_%s_double_tap_sounds_its_lane", trk + 1, MN[m]);
                gate_result(bad_note == 0, "blackkey", nm, "silent_or_wrong_keys", bad_note);
                snprintf(nm, sizeof nm, "t%d_%s_double_tap_is_the_live_drum", trk + 1, MN[m]);
                gate_result(bad_pcm == 0, "blackkey", nm, "differing_keys", bad_pcm);
            }
        }
    for (trk = 0; trk < 3; trk++) {
        int bad_off = 0, bad_on = 0, bad_step = 0, bad_pcm = 0, n_drum = 0;
        char nm[64];
        for (k = 0; k < 11; k++) {
            float offl[8192]; int offn, i;
            double ro = 0, rn = 0, po = 0, pn = 0;
            int n_off, n_on, n_step;
            fresh(trk);
            if (!seq_live_pat(0)->trk[trk].is_drum) break;
            n_drum = 1;
                                                     /* REC off: quick double-tap previews the drum */
            key_tap(BKK[k]); go(2);
            eng_rng = 0x2F6E2B1u;
            h1_key(BKK[k], 1); go(2); n_off = heard_note(); capon = 1; go(60); h1_key(BKK[k], 0);
            memcpy(offl, cl, sizeof offl); offn = cn;
            fresh(trk);                              /* LIVE REC: the key is played (and would be written) */
            press(H1_BTN_REC); tap_b(H1_BTN_PLAY); rel(H1_BTN_REC); go(10);
            eng_rng = 0x2F6E2B1u;
            h1_key(BKK[k], 1); go(2); n_on = heard_note(); capon = 1; go(60); h1_key(BKK[k], 0);
            for (i = 0; i < offn && i < cn; i++) {
                ro += offl[i] * (double)offl[i]; rn += cl[i] * (double)cl[i];
                if (fabs(offl[i]) > po) po = fabs(offl[i]);
                if (fabs(cl[i]) > pn) pn = fabs(cl[i]);
            }
            fresh(trk);                              /* a step of the lane the key picks */
            key_tap(BKK[k]); key_tap(0); tap_b(H1_BTN_PLAY); go(1); n_step = heard_note(); tap_b(H1_BTN_PLAY);
            if (n_off != 60 + BKL[k]) bad_off++;
            if (n_on != 60 + BKL[k]) bad_on++;
            if (n_step != 60 + BKL[k]) bad_step++;
            if (!(ro > 0 && fabs(rn / ro - 1.0) < 0.05 && fabs(pn / po - 1.0) < 0.10)) bad_pcm++;   /* (energy and peak: one drum, not another) */
        }
        if (!n_drum) continue;
        snprintf(nm, sizeof nm, "t%d_black_keys_rec_off_play_their_lane", trk + 1);
        gate_result(bad_off == 0, "blackkey", nm, "wrong_keys", bad_off);
        snprintf(nm, sizeof nm, "t%d_black_keys_live_rec_play_the_same_lane", trk + 1);
        gate_result(bad_on == 0, "blackkey", nm, "wrong_keys", bad_on);
        snprintf(nm, sizeof nm, "t%d_black_key_step_sounds_the_lane_it_picked", trk + 1);
        gate_result(bad_step == 0, "blackkey", nm, "wrong_keys", bad_step);
        snprintf(nm, sizeof nm, "t%d_rec_off_and_live_rec_are_the_same_sound", trk + 1);
        gate_result(bad_pcm == 0, "blackkey", nm, "differing_keys", bad_pcm);
    }
    /* EUCLID M2 (SELECT) steps a drum lane in physical top-key order (BK_LANE[0..10]), never visiting dropped lane 5;
     * K4 controls drum EUCLID probability (0..100%). */
    {
        unsigned mask = 0;
        int i, s2, nst = 0, got_prob = 0;
        fresh(0);
        to_mode(1);
        for (i = 0; i < 5; i++) { h1_encoder(H1_ENC_SELECT, 1); go(3); } /* BK1(0)->BK2(2)->BK3(3)->BK4(6)->BK5(10)->BK6(4) */
        h1_encoder(H1_ENC_K1, 4); go(3);                                 /* 4 pulses */
        h1_encoder(H1_ENC_K4, -2); go(3);                                /* 100 -> 90 -> 75% (exact COND_LIST match) */
        tap_b(H1_BTN_REC);
        if (ui_seq_mode() == UISQ_EUCLID) tap_b(H1_BTN_REC);             /* (the overwrite prompt, if there were steps) */
        go(20);
        for (s2 = 0; s2 < 64; s2++) {
            const SeqStep *st = seq_step_get(seq_live_pat(0), 0, (uint8_t)s2);
            if (st) { mask |= st->d.lane_mask; nst++; if (st->cond == SQC_PROB(75)) got_prob = 1; }
        }
        gate_result((mask & (1u << 5)) == 0 && (mask & (1u << 4)) != 0, "blackkey", "euclid_m2_steps_in_bk_order_and_skips_lane_5", "lane_mask", (int)mask);
        gate_result(nst > 0 && got_prob, "blackkey", "euclid_drum_k4_applies_probability", "steps", nst);
        /* and back down: from BK6 (lane 4), M2 -1 lands on BK5 (lane 10, OHH) */
        fresh(0);
        to_mode(1);
        for (i = 0; i < 5; i++) { h1_encoder(H1_ENC_SELECT, 1); go(3); }
        h1_encoder(H1_ENC_SELECT, -1); go(3);
        h1_encoder(H1_ENC_K1, 4); go(3);
        tap_b(H1_BTN_REC);
        if (ui_seq_mode() == UISQ_EUCLID) tap_b(H1_BTN_REC);
        go(20);
        for (mask = 0, s2 = 0; s2 < 64; s2++) {
            const SeqStep *st = seq_step_get(seq_live_pat(0), 0, (uint8_t)s2);
            if (st) mask |= st->d.lane_mask;
        }
        gate_result(mask == (1u << 10), "blackkey", "euclid_m2_down_from_bk6_lands_on_bk5", "lane_mask", (int)mask);
    }
    return 0;
}
