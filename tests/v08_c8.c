/* BOB-OS V08 Build C8 Gate: MACH_JUNO Pure 4-Voice Sharing, Rapid-Tap Immunity & Clean Collision PCM
 *   C8-1: Pure 4-voice sharing on Pattern 3 TECH (B24 BRIGHT PLUCK 16th-note arp):
 *         1 live note = 0 SEQ steals; 2 live notes = 0 SEQ steals; 3 live notes = 1 steal (3 live + 1 SEQ);
 *         4 live notes = all 4 owned by hand (0 lost live notes) -> releasing returns full SEQ arp immediately.
 *   C8-2: Rapid 1-key tapping (60/80/125 ms, both different-pitch AND exact-same-pitch 77, at normal 10% load
 *         AND realistic FM-1 Pattern 3 load 78%/82%/84%) NEVER steals all SEQ notes — zero early sq_drum_cut
 *         chops, 100% SEQ survival on different-pitch taps, exact-same-pitch-only yield on same-pitch taps.
 *   C8-3: Same-instant & near-instant live + SEQ collision PCM quality (+0 ms, +1 ms, +5 ms, -5 ms, both
 *         different pitch & exact same pitch): bounded sample-to-sample jumps, ALL three same-pitch cases
 *         (same_0, same_p1, same_p5) verified against an untapped reference (zero dropout hole on jring=2
 *         VCA continuity), zero NaN/clip, exact dry stereo balance, zero stuck/ghost voices after stop.
 *   C8-4: juno_room() jnew_ttl[NVOICE] resilience at 82%/84% load_s: reusing an existing Juno voice slot
 *         never inflates phantom +JUNO_LOAD or collapses polyphony to 1.
 *   C8-5: jcap 82..88% recovery after H1_LOAD_CUT (Finding 1): sustained 83% and jittered 79..87% load
 *         both recover jcap -> 4 and preserve >= 90% of untapped arp held time under 80 ms tapping;
 *         anti-flap exponential backoff (1s -> 2s -> 4s) widens on repeated probe-induced overruns.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/internal.h"
#include "../core/seq.h"
#include "../core/ui_seq.h"
#include "../core/juno.h"

void ui_seq_set_trk(uint8_t);
#ifdef H1_FUZZ
extern int eng_test_cut(int i);
#endif

static int pass_n, fail_n;
#define CHECK(cond, ...) do { \
    if (cond) { pass_n++; } \
    else { fail_n++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } \
} while (0)

static int32_t g_pcm[CTRL * 2];

static void setup_pat3(int solo_t8, int load_pct)
{
    SeqChain *cw;
    SeqPat *ep;
    int i;
    h1_init(44100);
    cw = seq_chain_work();
    cw->start_pat = 2u; /* Pattern 3 = TECH (0-indexed 2) */
    seq_chain_commit();
    eng_view_pat(2);
    st.active_trk = 7u;
    ui_seq_set_trk(7u);
    if (solo_t8) {
        ep = seq_edit_pat(2);
        ep->trk[7].solo = 1u;
        ep->trk[7].rev_send = 0u;
        ep->trk[7].del_send = 0u;
        seq_commit_pat(2);
    }
    for (i = 0; i < 200; i++) {
        h1_render(g_pcm, CTRL);
        if ((i & 7) == 7) h1_load(load_pct);
    }
}

static void count_juno(int *tot, int *sg, int *lg, int *col)
{
    int i, t = 0, s = 0, l = 0, c = 0;
    uint32_t seen_idx = 0u;
    uint8_t seen_note[16];
    int nn = 0;
    for (i = 0; i < NVOICE; i++) {
        const Voice *v = &voices[i];
        if (!v->stage || PART_INST(v->part) != MACH_JUNO) continue;
        t++;
        if (seen_idx & (1u << v->idx)) c++;
        seen_idx |= (1u << v->idx);
        if (v->gate && v->stage != 4) {
            int k;
            if (v->seq == 2u) s++;
            else              l++;
            for (k = 0; k < nn; k++)
                if (seen_note[k] == v->note) c++;
            if (nn < 16) seen_note[nn++] = v->note;
        }
    }
    if (t > 4) c++;
    if (tot) *tot = t;
    if (sg)  *sg  = s;
    if (lg)  *lg  = l;
    if (col) *col += c;
}

/* ---- C8-1: Pure 4-Voice Sharing on Pattern 3 TECH (1, 2, 3, 4 Live Notes) ---- */
static void test_c8_1_pure_4v_sharing(void)
{
    static const int LIVE_N[4] = {48, 52, 55, 60};
    int blk, tot = 0, sg = 0, lg = 0, col = 0;
    int seq_blks_1 = 0, seq_blks_2 = 0, seq_blks_3 = 0, seq_blks_4 = 0, seq_blks_after = 0;
    int live_ok_1 = 1, live_ok_2 = 1, live_ok_3 = 1, live_ok_4 = 1;

    setup_pat3(1, 10);
    seq_play(1);
    for (blk = 0; blk < 344; blk++) h1_render(g_pcm, CTRL); /* 2 steps warmup */

    /* 1 live note held for 0.5 s (4 SEQ steps) */
    eng_post_note(1, LIVE_N[0], 115, 0);
    for (blk = 0; blk < 688; blk++) {
        h1_render(g_pcm, CTRL);
        count_juno(&tot, &sg, &lg, &col);
        if (sg > 0) seq_blks_1++;
        if (lg != 1) live_ok_1 = 0;
    }

    /* 2 live notes held for 0.5 s (4 SEQ steps) */
    eng_post_note(1, LIVE_N[1], 115, 0);
    for (blk = 0; blk < 688; blk++) {
        h1_render(g_pcm, CTRL);
        count_juno(&tot, &sg, &lg, &col);
        if (sg > 0) seq_blks_2++;
        if (lg != 2) live_ok_2 = 0;
    }

    /* 3 live notes held for 0.5 s (3 live + 1 SEQ voice) */
    eng_post_note(1, LIVE_N[2], 115, 0);
    for (blk = 0; blk < 688; blk++) {
        h1_render(g_pcm, CTRL);
        count_juno(&tot, &sg, &lg, &col);
        if (sg > 0) seq_blks_3++;
        if (lg != 3) live_ok_3 = 0;
    }

    /* 4 live notes held for 0.5 s (hand owns all 4 voices; SEQ yields cleanly) */
    eng_post_note(1, LIVE_N[3], 115, 0);
    for (blk = 0; blk < 688; blk++) {
        h1_render(g_pcm, CTRL);
        count_juno(&tot, &sg, &lg, &col);
        if (blk > 2 && sg > 0) seq_blks_4++;
        if (lg != 4) live_ok_4 = 0;
    }

    /* Release all 4 live notes -> SEQ arp resumes immediately */
    for (blk = 0; blk < 4; blk++) eng_post_note(0, LIVE_N[blk], 0, 0);
    for (blk = 0; blk < 688; blk++) {
        h1_render(g_pcm, CTRL);
        count_juno(&tot, &sg, &lg, &col);
        if (sg > 0) seq_blks_after++;
    }
    seq_play(0);

    printf("  C8-1 4v share: 1L(seq=%d) 2L(seq=%d) 3L(seq=%d) 4L(seq=%d) after(seq=%d) col=%d\n",
           seq_blks_1, seq_blks_2, seq_blks_3, seq_blks_4, seq_blks_after, col);
    CHECK(live_ok_1 && seq_blks_1 >= 480 && col == 0,
          "C8-1: 1 live note keeps 1 live + full SEQ arp (ok=%d seq=%d col=%d)", live_ok_1, seq_blks_1, col);
    CHECK(live_ok_2 && seq_blks_2 >= 480 && col == 0,
          "C8-1: 2 live notes keep 2 live + full SEQ arp (ok=%d seq=%d col=%d)", live_ok_2, seq_blks_2, col);
    CHECK(live_ok_3 && seq_blks_3 >= 480 && col == 0,
          "C8-1: 3 live notes keep 3 live + 1 SEQ arp voice (ok=%d seq=%d col=%d)", live_ok_3, seq_blks_3, col);
    CHECK(live_ok_4 && seq_blks_4 == 0 && col == 0,
          "C8-1: 4 live notes own all 4 voices cleanly (ok=%d seq=%d col=%d)", live_ok_4, seq_blks_4, col);
    CHECK(seq_blks_after >= 400,
          "C8-1: releasing 4 live notes restores full SEQ arp (after=%d)", seq_blks_after);
}

/* ---- C8-2: Rapid 1-Key Tapping Immunity (Diff Pitch & Same Pitch, Low & High FM-1 Load) ---- */
typedef struct {
    int seq_hits;
    int seq_g_blks;
    int live_hits;
    int early_cuts;
    int col;
    float max_pk;
} TapRes;

static TapRes run_rapid_tap(int solo_t8, int load_pct, int period_ms, int hold_ms, int note)
{
    TapRes r = {0, 0, 0, 0, 0, 0.0f};
    int blk, i;
    int total_blks = (int)(4.0 * 44100.0 / CTRL);
    int per_blks = (int)((double)period_ms * 44.1 / CTRL);
    int hold_blks = (int)((double)hold_ms * 44.1 / CTRL);
    uint32_t last_seq_st = 0u, last_live_st = 0u;

    setup_pat3(solo_t8, load_pct);
    seq_play(1);
    for (blk = 0; blk < total_blks; blk++) {
        if (blk >= 688 && period_ms > 0) {
            int ph = (blk - 688) % per_blks;
            if (ph == 0) eng_post_note(1, note, 127, 0);
            if (ph == hold_blks) eng_post_note(0, note, 0, 0);
        }
        h1_render(g_pcm, CTRL);
        if ((blk & 7) == 7) h1_load(load_pct);

        if (blk >= 688) {
            int sg = 0, tot = 0, lg = 0;
            count_juno(&tot, &sg, &lg, &r.col);
            for (i = 0; i < NVOICE; i++) {
                const Voice *v = &voices[i];
                if (!v->stage || PART_INST(v->part) != MACH_JUNO) continue;
#ifdef H1_FUZZ
                if (eng_test_cut(i) && v->age < 0.06f) r.early_cuts++;
#endif
                if (v->gate && v->stage != 4) {
                    if (v->seq == 2u) {
                        if (v->stamp > last_seq_st) { last_seq_st = v->stamp; r.seq_hits++; }
                    } else {
                        if (v->stamp > last_live_st) { last_live_st = v->stamp; r.live_hits++; }
                    }
                }
            }
            if (sg > 0) r.seq_g_blks++;
        }
        for (i = 0; i < CTRL; i++) {
            float l = (float)g_pcm[2 * i] * (1.0f / 8388608.0f);
            float rr = (float)g_pcm[2 * i + 1] * (1.0f / 8388608.0f);
            float a = fabsf(l) > fabsf(rr) ? fabsf(l) : fabsf(rr);
            if (a > r.max_pk) r.max_pk = a;
        }
    }
    seq_play(0);
    return r;
}

static void test_c8_2_rapid_tap_immunity(void)
{
    TapRes base   = run_rapid_tap(1, 10,   0,  0, 48);
    TapRes t125   = run_rapid_tap(1, 10, 125, 50, 48);
    TapRes t80    = run_rapid_tap(1, 10,  80, 35, 48);
    TapRes t60    = run_rapid_tap(1, 10,  60, 25, 48);
    TapRes t80_78 = run_rapid_tap(1, 78,  80, 35, 48);
    TapRes t80_82 = run_rapid_tap(0, 82,  80, 35, 48);
    TapRes t80_84 = run_rapid_tap(0, 84,  80, 35, 48);
    TapRes same60 = run_rapid_tap(1, 10,  60, 25, 77); /* MIDI 77 = odd steps of TECH_JARP */

    printf("  C8-2 rapid tap: base=%d(%d) | 125ms=%d(%d) 80ms=%d(%d) 60ms=%d(%d) | 78%%=%d 82%%=%d 84%%=%d | same77=%d(%d)\n",
           base.seq_hits, base.seq_g_blks,
           t125.seq_hits, t125.seq_g_blks, t80.seq_hits, t80.seq_g_blks, t60.seq_hits, t60.seq_g_blks,
           t80_78.seq_hits, t80_82.seq_hits, t80_84.seq_hits,
           same60.seq_hits, same60.seq_g_blks);

    CHECK(base.seq_hits == 28 && base.seq_g_blks == 3640,
          "C8-2: baseline Pat 3 TECH fires 28/28 SEQ arp notes (got %d, g=%d)", base.seq_hits, base.seq_g_blks);
    CHECK(t125.seq_hits == 28 && t125.seq_g_blks == 3640 && t125.early_cuts == 0 && t125.col == 0 && t125.live_hits >= 25,
          "C8-2: 125 ms 16th-note rapid tap steals 0/28 SEQ notes (was 0/28 in C7! got %d, g=%d, cut=%d)",
          t125.seq_hits, t125.seq_g_blks, t125.early_cuts);
    CHECK(t80.seq_hits == 28 && t80.seq_g_blks == 3640 && t80.early_cuts == 0 && t80.col == 0 && t80.live_hits >= 40,
          "C8-2: 80 ms rapid tap steals 0/28 SEQ notes (got %d, g=%d, cut=%d)",
          t80.seq_hits, t80.seq_g_blks, t80.early_cuts);
    CHECK(t60.seq_hits == 28 && t60.seq_g_blks == 3640 && t60.early_cuts == 0 && t60.col == 0 && t60.live_hits >= 55,
          "C8-2: 60 ms rapid tap steals 0/28 SEQ notes (got %d, g=%d, cut=%d)",
          t60.seq_hits, t60.seq_g_blks, t60.early_cuts);
    CHECK(t80_78.seq_hits == 28 && t80_82.seq_hits == 28 && t80_84.seq_hits == 28 &&
          t80_82.seq_g_blks == 3640 && t80_84.seq_g_blks == 3640 && t80_84.col == 0,
          "C8-2: full Pat 3 TECH rapid tap at 78%%/82%%/84%% load_s keeps 28/28 SEQ notes (got %d/%d/%d)",
          t80_78.seq_hits, t80_82.seq_hits, t80_84.seq_hits);
    /* Same-pitch 77 rapid tap: all non-77 steps (14+ of 28) MUST keep playing smoothly! */
    CHECK(same60.seq_hits >= 16 && same60.seq_g_blks >= 1400 && same60.early_cuts == 0 && same60.col == 0,
          "C8-2: same-pitch (77) 60 ms tap preserves all non-77 SEQ arp steps (hits=%d g=%d cut=%d col=%d)",
          same60.seq_hits, same60.seq_g_blks, same60.early_cuts, same60.col);
}

/* ---- C8-3: Collision PCM Quality (Same-Block, +-5 ms, Same Pitch & Diff Pitch) ---- */
typedef struct {
    float max_pk;
    float max_bdj;
    float max_dj;
    float min_post_pk;
    float min_rel_ref; /* min ratio (bpk / ref_bpk) over [+2..+7] blocks where ref_bpk > 0.05 */
    float stereo_diff;
    int bad_nan;
    int stuck;
    int col;
} ColPcm;

static ColPcm measure_collision(int hit_blk, int live_note, int vel, int hold_blks, const float *ref_bpk)
{
    ColPcm m = {0.0f, 0.0f, 0.0f, 99.0f, 99.0f, 0.0f, 0, 0, 0};
    int blk, i;
    float prev_l = 0.0f;

    setup_pat3(1, 10);
    seq_play(1);
    for (blk = 0; blk < 450; blk++) {
        if (blk == hit_blk && live_note >= 0) eng_post_note(1, live_note, vel, 0);
        if (blk == hit_blk + hold_blks && live_note >= 0) eng_post_note(0, live_note, 0, 0);
        h1_render(g_pcm, CTRL);
        count_juno(0, 0, 0, &m.col);

        if (blk >= hit_blk - 2 && blk <= hit_blk + 30) {
            float bpk = 0.0f;
            float s0 = (float)g_pcm[0] * (1.0f / 8388608.0f);
            float bdj = fabsf(s0 - prev_l);
            if (blk >= hit_blk && bdj > m.max_bdj) m.max_bdj = bdj;
            for (i = 0; i < CTRL; i++) {
                float l = (float)g_pcm[2 * i] * (1.0f / 8388608.0f);
                float r = (float)g_pcm[2 * i + 1] * (1.0f / 8388608.0f);
                if (!isfinite(l) || !isfinite(r)) m.bad_nan++;
                float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
                float d = fabsf(l - prev_l);
                float sd = fabsf(l - r);
                if (a > bpk) bpk = a;
                if (a > m.max_pk) m.max_pk = a;
                if (d > m.max_dj) m.max_dj = d;
                if (sd > m.stereo_diff) m.stereo_diff = sd;
                prev_l = l;
            }
            /* Track minimum block peak & ratio vs untapped reference in [+2..+7] blocks after hit */
            if (blk >= hit_blk + 2 && blk <= hit_blk + 7) {
                if (bpk < m.min_post_pk) m.min_post_pk = bpk;
                if (ref_bpk && ref_bpk[blk] > 0.05f) {
                    float rel = bpk / ref_bpk[blk];
                    if (rel < m.min_rel_ref) m.min_rel_ref = rel;
                }
            }
        } else {
            prev_l = (float)g_pcm[2 * (CTRL - 1)] * (1.0f / 8388608.0f);
        }
    }
    if (live_note >= 0) eng_post_note(0, live_note, 0, 0);
    seq_play(0);
    for (blk = 0; blk < 1200; blk++) h1_render(g_pcm, CTRL);
    for (i = 0; i < NVOICE; i++) if (voices[i].stage) m.stuck++;
    return m;
}

static void test_c8_3_collision_pcm(void)
{
    float ref_bpk[450];
    int blk, i;

    /* Record untapped SEQ reference per-block peak */
    setup_pat3(1, 10);
    seq_play(1);
    for (blk = 0; blk < 450; blk++) {
        float bpk = 0.0f;
        h1_render(g_pcm, CTRL);
        for (i = 0; i < CTRL; i++) {
            float l = fabsf((float)g_pcm[2 * i] * (1.0f / 8388608.0f));
            float r = fabsf((float)g_pcm[2 * i + 1] * (1.0f / 8388608.0f));
            float a = l > r ? l : r;
            if (a > bpk) bpk = a;
        }
        ref_bpk[blk] = bpk;
    }
    seq_play(0);

    /* Step 1 (MIDI 77, vel 76) fires at blk=172 */
    ColPcm diff_0  = measure_collision(172, 48, 127, 80, ref_bpk); /* Exact same block, diff pitch */
    ColPcm diff_p5 = measure_collision(179, 48, 127, 80, ref_bpk); /* +5 ms after step 1, diff pitch */
    ColPcm diff_m5 = measure_collision(165, 48, 127, 80, ref_bpk); /* -5 ms before step 1, diff pitch */
    ColPcm same_0  = measure_collision(172, 77, 127, 80, ref_bpk); /* Exact same block, same pitch */
    ColPcm same_p1 = measure_collision(174, 77, 127, 80, ref_bpk); /* +1.5 ms after step 1, same pitch */
    ColPcm same_p5 = measure_collision(179, 77, 127, 80, ref_bpk); /* +5 ms after step 1, same pitch */

    printf("  C8-3 PCM: diff(+0/+5/-5) pk=%.3f/%.3f/%.3f bdj=%.4f/%.4f/%.4f | same(+0/+1/+5) rel_ref=%.2f/%.2f/%.2f bdj=%.4f/%.4f/%.4f\n",
           (double)diff_0.max_pk, (double)diff_p5.max_pk, (double)diff_m5.max_pk,
           (double)diff_0.max_bdj, (double)diff_p5.max_bdj, (double)diff_m5.max_bdj,
           (double)same_0.min_rel_ref, (double)same_p1.min_rel_ref, (double)same_p5.min_rel_ref,
           (double)same_0.max_bdj, (double)same_p1.max_bdj, (double)same_p5.max_bdj);

    CHECK(diff_0.max_pk > 0.25f && diff_0.max_pk < 0.85f && diff_0.max_bdj < 0.06f &&
          diff_0.bad_nan == 0 && diff_0.stuck == 0 && diff_0.col == 0 && diff_0.stereo_diff < 1e-4f,
          "C8-3: diff-pitch same-block collision is clean, unclipped, balanced, 0 stuck (pk=%.3f bdj=%.4f)",
          (double)diff_0.max_pk, (double)diff_0.max_bdj);
    CHECK(diff_p5.max_pk > 0.25f && diff_p5.max_pk < 0.85f && diff_p5.max_bdj < 0.06f &&
          diff_p5.min_post_pk > 0.09f && diff_p5.bad_nan == 0 && diff_p5.stuck == 0 && diff_p5.col == 0,
          "C8-3: diff-pitch +5ms collision preserves both voices w/o mid-attack chop (min_post=%.4f bdj=%.4f)",
          (double)diff_p5.min_post_pk, (double)diff_p5.max_bdj);
    CHECK(diff_m5.max_pk > 0.25f && diff_m5.max_pk < 0.85f && diff_m5.max_bdj < 0.06f &&
          diff_m5.bad_nan == 0 && diff_m5.stuck == 0 && diff_m5.col == 0,
          "C8-3: diff-pitch -5ms collision is clean w/ 0 stuck (pk=%.3f bdj=%.4f)",
          (double)diff_m5.max_pk, (double)diff_m5.max_bdj);
    CHECK(same_0.max_pk > 0.20f && same_0.max_pk < 0.85f && same_0.max_bdj < 0.06f &&
          same_0.min_rel_ref >= 0.85f && same_0.bad_nan == 0 && same_0.stuck == 0 && same_0.col == 0 &&
          same_0.stereo_diff < 1e-4f,
          "C8-3: same-pitch +0ms matches/exceeds untapped ref w/ zero click (rel_ref=%.2f bdj=%.4f)",
          (double)same_0.min_rel_ref, (double)same_0.max_bdj);
    CHECK(same_p1.max_pk > 0.20f && same_p1.max_pk < 0.85f && same_p1.max_bdj < 0.06f &&
          same_p1.min_rel_ref >= 0.90f && same_p1.bad_nan == 0 && same_p1.stuck == 0 && same_p1.col == 0 &&
          same_p1.stereo_diff < 1e-4f,
          "C8-3: same-pitch +1.5ms has ZERO dropout vs untapped ref (rel_ref=%.2f bdj=%.4f)",
          (double)same_p1.min_rel_ref, (double)same_p1.max_bdj);
    CHECK(same_p5.min_post_pk > 0.14f && same_p5.min_rel_ref >= 0.95f && same_p5.max_bdj < 0.04f &&
          same_p5.max_pk < 0.85f && same_p5.bad_nan == 0 && same_p5.stuck == 0 && same_p5.col == 0 &&
          same_p5.stereo_diff < 1e-4f,
          "C8-3: same-pitch +5ms takeover has ZERO -12 dB dropout hole vs ref (min_post=%.4f rel_ref=%.2f bdj=%.4f)",
          (double)same_p5.min_post_pk, (double)same_p5.min_rel_ref, (double)same_p5.max_bdj);
}

/* ---- C8-4: juno_room() JV_NEW Resilience at 84% load_s ---- */
static void test_c8_4_juno_room_high_load(void)
{
    int blk, sg = 0, lg = 0, col = 0, both_blks = 0;

    setup_pat3(1, 84);
    seq_play(1);
    /* Wait 10 ms into step 0 (MIDI 70, age=10ms < 50ms!) while load_s == 84%:
     * C7 had l = 84 + 4 + 4 = 92 (92 < 92 FALSE) -> juno_room() == 1 -> live key STOLE step 0!
     * C8 MUST allow both voices (sg == 1 && lg == 1)! */
    for (blk = 0; blk < 14; blk++) {
        h1_render(g_pcm, CTRL);
        if ((blk & 7) == 7) h1_load(84);
    }
    eng_post_note(1, 48, 127, 0);
    for (blk = 0; blk < 60; blk++) {
        h1_render(g_pcm, CTRL);
        if ((blk & 7) == 7) h1_load(84);
        count_juno(0, &sg, &lg, &col);
        if (sg >= 1 && lg == 1) both_blks++;
    }
    eng_post_note(0, 48, 0, 0);
    seq_play(0);

    printf("  C8-4 84%% load_s room: both_blks=%d/60 col=%d\n", both_blks, col);
    CHECK(both_blks >= 55 && col == 0,
          "C8-4: at 84%% load_s with fresh SEQ note (<50ms), live key takes voice #2 instead of stealing (both=%d col=%d)",
          both_blks, col);
}

/* ---- C8-5: Finding 1 Regression — jcap Recovery After H1_LOAD_CUT & Anti-Flap Backoff ---- */
static int run_overrun_recovery(int base_pct, int jit, int cut, int tap, int *out_jend)
{
    int b, i, held = 0;
    uint32_t rng = 12345u;
    setup_pat3(0, base_pct);
    seq_play(1);
    /* Warmup (0.5 s) + optional H1_LOAD_CUT at blk=679 + 4.5 s recovery + 8 s tapping window */
    for (b = 0; b < 690 + 6200 + 11025; b++) {
        if (tap && b >= 690 + 6200) {
            int p = (b - (690 + 6200)) % 110; /* 80 ms rapid taps */
            if (p == 0) eng_post_note(1, 48, 100, 0);
            if (p == 48) eng_post_note(0, 48, 0, 0);
        }
        h1_render(g_pcm, CTRL);
        if ((b & 7) == 7) {
            int l;
            rng = rng * 1103515245u + 12345u;
            l = base_pct + (jit ? (int)((rng >> 16) % (uint32_t)(2 * jit + 1)) - jit : 0);
            if (cut && b == 679) l = H1_LOAD_CUT;
            h1_load(l);
        }
        if (b >= 690 + 6200) {
            for (i = 0; i < NVOICE; i++) {
                const Voice *v = &voices[i];
                if (v->stage && v->gate && v->seq == 2u && PART_INST(v->part) == MACH_JUNO
#ifdef H1_FUZZ
                    && !eng_test_cut(i)
#endif
                ) {
                    held++;
                    break;
                }
            }
        }
    }
    if (out_jend) *out_jend = eng_jcap();
    seq_play(0);
    return held;
}

static void test_c8_5_jcap_recovery_and_backoff(void)
{
    int j_ref = 0, j_83 = 0, j_jit = 0;
    int ref_held = run_overrun_recovery(80, 0, 0, 0, &j_ref);
    int held_83  = run_overrun_recovery(83, 0, 1, 1, &j_83);
    int held_jit = run_overrun_recovery(83, 4, 1, 1, &j_jit); /* 79%..87% */
    int pct_83  = ref_held ? (100 * held_83) / ref_held : 0;
    int pct_jit = ref_held ? (100 * held_jit) / ref_held : 0;

    printf("  C8-5 jcap recovery: 83%% cut+tap jcap=%d (%d%% arp) | 79..87%% cut+tap jcap=%d (%d%% arp)\n",
           j_83, pct_83, j_jit, pct_jit);
    CHECK(j_83 == 4 && pct_83 >= 90,
          "C8-5: sustained 83%% recovers jcap->4 after H1_LOAD_CUT & keeps >=90%% arp (jcap=%d pct=%d%%)", j_83, pct_83);
    CHECK(j_jit == 4 && pct_jit >= 90,
          "C8-5: jittered 79..87%% recovers jcap->4 after H1_LOAD_CUT & keeps >=90%% arp (jcap=%d pct=%d%%)", j_jit, pct_jit);

    /* Anti-flap exponential backoff (1s -> 2s -> 4s) on repeated probe-triggered overruns */
    {
        int t1 = -1, t2 = -1, t3 = -1, turn, prev_j;
        setup_pat3(0, 83);
        seq_play(1);
        /* Let 2+ Juno voices become active, then hit H1_LOAD_CUT to drop jcap */
        for (turn = 0; turn < 85; turn++) {
            int k;
            for (k = 0; k < 8; k++) h1_render(g_pcm, CTRL);
            h1_load(turn == 84 ? H1_LOAD_CUT : 83);
        }
        prev_j = eng_jcap();
        CHECK(prev_j < 4, "C8-5: setup H1_LOAD_CUT dropped jcap below 4 (got %d)", prev_j);

        /* Wait for 1st recovery (~1s = ~172 turns), immediately cut again during 2s probe window */
        for (turn = 1; turn <= 300; turn++) {
            int k;
            for (k = 0; k < 8; k++) h1_render(g_pcm, CTRL);
            h1_load(83);
            if (eng_jcap() > prev_j) { t1 = turn; break; }
        }
        /* Inject overrun inside 2s probe window after 2nd Juno voice starts (must double backoff 1s -> 2s!) */
        for (turn = 0; turn < 30; turn++) {
            int k;
            for (k = 0; k < 8; k++) h1_render(g_pcm, CTRL);
            h1_load(turn == 25 ? H1_LOAD_CUT : 83);
        }
        prev_j = eng_jcap();

        /* Wait for 2nd recovery (MUST take ~2s = ~344 turns, NOT ~1s!) */
        for (turn = 1; turn <= 500; turn++) {
            int k;
            for (k = 0; k < 8; k++) h1_render(g_pcm, CTRL);
            h1_load(83);
            if (eng_jcap() > prev_j) { t2 = turn; break; }
        }
        /* Inject overrun inside 2s probe window after 2nd probe (must double backoff 2s -> 4s!) */
        for (turn = 0; turn < 30; turn++) {
            int k;
            for (k = 0; k < 8; k++) h1_render(g_pcm, CTRL);
            h1_load(turn == 25 ? H1_LOAD_CUT : 83);
        }
        prev_j = eng_jcap();

        /* Wait for 3rd recovery (MUST take ~4s = ~688 turns, NOT ~2s!) */
        for (turn = 1; turn <= 900; turn++) {
            int k;
            for (k = 0; k < 8; k++) h1_render(g_pcm, CTRL);
            h1_load(83);
            if (eng_jcap() > prev_j) { t3 = turn; break; }
        }
        seq_play(0);
        printf("  C8-5 anti-flap backoff turns: t1=%d (~1s) t2=%d (~2s) t3=%d (~4s)\n", t1, t2, t3);
        CHECK(t1 >= 150 && t1 <= 210 && t2 >= 310 && t2 <= 390 && t3 >= 640 && t3 <= 760,
              "C8-5: exponential backoff widens 1s->2s->4s on repeated probe cuts (t1=%d t2=%d t3=%d)", t1, t2, t3);
    }
}

int main(void)
{
    printf("== v08_c8: Build C8 JUNO Pure 4-Voice Sharing & Collision Gate ==\n");
    test_c8_1_pure_4v_sharing();
    test_c8_2_rapid_tap_immunity();
    test_c8_3_collision_pcm();
    test_c8_4_juno_room_high_load();
    test_c8_5_jcap_recovery_and_backoff();
    printf("v08_c8: %d passed, %d failed\n", pass_n, fail_n);
    return fail_n != 0;
}
