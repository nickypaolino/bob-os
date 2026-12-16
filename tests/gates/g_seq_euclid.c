/* Gate: Phase 3 Step 3.3 — Euclid generator (per-track AND per-12-drum-lanes),
 * non-destructive preview/overwrite check, orphan-free p-lock cleanup, and strict
 * track/lane isolation (g_seq_isolation). */
#include "gate_common.h"
#include "../../core/seq.h"

static int pop64(uint64_t x)
{
    int c = 0;
    while (x) { x &= x - 1ull; c++; }
    return c;
}

typedef struct IsoCtx {
    uint8_t  skip_trk;
    uint16_t skip_lane_bit;
    uint64_t hash;
    uint32_t events;
} IsoCtx;

static void on_iso(const SeqFire *ev, void *ctx)
{
    IsoCtx *ic = (IsoCtx *)ctx;
    uint32_t rec[4];
    uint16_t lm = ev->st->d.lane_mask;
    if (ev->trk == ic->skip_trk) {
        if (ic->skip_lane_bit == 0u) return;
        lm &= (uint16_t)~ic->skip_lane_bit;
        if (lm == 0u) return;
    }
    rec[0] = ev->master_tick;
    rec[1] = ((uint32_t)ev->pat << 16) | ((uint32_t)ev->trk << 8) | ev->step;
    if (ev->trk == ic->skip_trk && ic->skip_lane_bit != 0u)
        rec[2] = ((uint32_t)lm << 16) | ev->st->vel;
    else
        rec[2] = ((uint32_t)lm << 16) | ((uint32_t)ev->st->d.notes[0] << 8) | ev->st->vel;
    rec[3] = ev->st->flags;
    ic->hash = fnv(rec, sizeof rec, ic->hash);
    ic->events++;
}

int main(void)
{
    /* 1. Exhaustive Euclid pulse count for all 1..64 steps x 0..steps pulses + classic patterns */
    {
        int n, k, bad = 0;
        uint64_t tresillo = seq_euclid_mask(3, 8, 0);
        uint64_t four     = seq_euclid_mask(4, 16, 0);
        for (n = 1; n <= 64; n++)
            for (k = 0; k <= n; k++)
                if (pop64(seq_euclid_mask((uint8_t)k, (uint8_t)n, (uint8_t)(k % n))) != k)
                    bad++;
        gate_result(bad == 0 && tresillo == 0x49ull && four == 0x1111ull,
                    "seq_euclid", "all_64x64_pulse_counts", "bad", bad);
    }

    /* 2. Per-12-drum-lanes independence (KICK + SNARE + CRASH lane 11) + shorten clears stale trigs */
    {
        SeqPat *pat;
        int s, kick_hits = 0, crash_hits = 0, snare_stale = 0, ok;
        seq_init();
        pat = seq_edit_pat(0);
        gate_result(seq_euclid_has_existing(pat, 0, 0) == 0, "seq_euclid", "empty_lane_detected", "has", 0);
        seq_euclid_apply(pat, 0, 0, 0, 5, 16, 0, 100, 0);
        seq_euclid_apply(pat, 0, 0, 1, 4, 16, 2, 100, 0);
        seq_euclid_apply(pat, 0, 0, 11, 2, 16, 0, 100, 0);
        gate_result(seq_euclid_has_existing(pat, 0, 0) == 1 && seq_euclid_has_existing(pat, 0, 11) == 1,
                    "seq_euclid", "existing_lane_detected", "has", 1);

        seq_euclid_apply(pat, 0, 0, 1, 3, 4, 0, 100, 0);
        for (s = 0; s < 16; s++) {
            const SeqStep *stp = seq_step_get(pat, 0, (uint8_t)s);
            if (!stp) continue;
            if (stp->d.lane_mask & (1u << 0))  kick_hits++;
            if (stp->d.lane_mask & (1u << 11)) crash_hits++;
            if (s >= 4 && (stp->d.lane_mask & (1u << 1))) snare_stale++;
        }
        ok = (kick_hits == 5 && crash_hits == 2 && snare_stale == 0 &&
              pat->trk[0].len == 16 &&
              seq_euclid_state(0, 0, 0)->pulses == 5 &&
              seq_euclid_state(0, 0, 1)->pulses == 3 &&
              seq_euclid_state(0, 0, 11)->pulses == 2);
        gate_result(ok, "seq_euclid", "per_12_drum_lanes_independent", "stale", snare_stale);
    }

    /* 3. Orphan-free p-lock cleanup on synth Euclid overwrite */
    {
        SeqPat *pat;
        int s;
        seq_init();
        pat = seq_edit_pat(0);
        for (s = 0; s < 16; s++) {
            SeqStep *stp = seq_step_get_mut(pat, 3, (uint8_t)s);
            stp->flags = SQF_NOTE; stp->d.notes[0] = 49;
            seq_lock_set(pat, 3, (uint8_t)s, 0, 80);
            seq_lock_set(pat, 3, (uint8_t)s, 1, 40);
        }
        seq_euclid_apply(pat, 0, 3, 0, 5, 16, 0, 100, 48);
        gate_result(pat->lock_used == 0, "seq_euclid", "zero_orphans_on_overwrite", "orphans", pat->lock_used);
    }

    /* 3b. A synth Euclid keeps lock-only steps, and what was entered past its own length */
    {
        SeqPat *pat;
        SeqStep *stp;
        uint8_t v = 0;
        int ok;
        seq_init();
        pat = seq_edit_pat(0);
        stp = seq_step_get_mut(pat, 3, 1);              /* lock-only, inside */
        stp->flags = SQF_LOCK; seq_lock_set(pat, 3, 1, 0, 70);
        stp = seq_step_get_mut(pat, 3, 12);             /* a note, past the Euclid's 8 */
        stp->flags = SQF_NOTE; stp->d.notes[0] = 49;
        seq_euclid_apply(pat, 0, 3, 0, 2, 8, 0, 100, 48);
        ok = seq_step_get(pat, 3, 1) && seq_lock_get(pat, 3, 1, 0, &v) && v == 70;
        gate_result(ok, "seq_euclid", "lock_only_step_kept", "val", v);
        gate_result(seq_step_get(pat, 3, 12) != NULL, "seq_euclid", "steps_past_its_length_kept", "has", seq_step_get(pat, 3, 12) != NULL);
        seq_euclid_apply(pat, 0, 3, 0, 1, 4, 0, 100, 48);   /* shorter: its own old trigs go */
        ok = seq_step_get(pat, 3, 4) == NULL && seq_step_get(pat, 3, 12) != NULL;
        gate_result(ok, "seq_euclid", "shorter_euclid_leaves_none_of_its_own", "ok", ok);
    }

    /* 4. Strict track & lane isolation (g_seq_isolation) */
    {
        SeqPat *pat;
        IsoCtx a, b;
        SeqTrack saved[SQ_NTRK];
        int t, bytes_ok = 1;
        seq_init();
        pat = seq_edit_pat(0);
        pat->mlen = 16;
        seq_euclid_apply(pat, 0, 0, 0, 4, 16, 0, 100, 0);
        seq_euclid_apply(pat, 0, 0, 1, 2, 16, 4, 100, 0);
        seq_euclid_apply(pat, 0, 3, 0, 5, 16, 0, 100, 48);
        seq_euclid_apply(pat, 0, 4, 0, 3, 16, 2, 100, 60);
        seq_euclid_apply(pat, 0, 5, 0, 7, 16, 1, 100, 72);
        memcpy(saved, pat->trk, sizeof saved);
        seq_commit_pat(0);

        a.skip_trk = 0; a.skip_lane_bit = (uint16_t)(1u << 3); a.hash = 14695981039346656037ull; a.events = 0;
        seq_play(1);
        seq_step_ticks(16 * 24 * 4, on_iso, &a);

        pat = seq_edit_pat(0);
        seq_euclid_apply(pat, 0, 0, 3, 11, 16, 1, 100, 0);
        for (t = 1; t < SQ_NTRK; t++)
            if (memcmp(&pat->trk[t], &saved[t], sizeof(SeqTrack)) != 0) bytes_ok = 0;
        seq_commit_pat(0);

        b.skip_trk = 0; b.skip_lane_bit = (uint16_t)(1u << 3); b.hash = 14695981039346656037ull; b.events = 0;
        seq_play(1);
        seq_step_ticks(16 * 24 * 4, on_iso, &b);
        gate_result(bytes_ok && a.hash == b.hash && a.events == b.events && a.events > 0,
                    "seq_isolation", "euclid_drum_lane_isolated", "hash_diff", a.hash != b.hash ? 1 : 0);

        pat = seq_edit_pat(0);
        memcpy(saved, pat->trk, sizeof saved);
        a.skip_trk = 3; a.skip_lane_bit = 0u; a.hash = 14695981039346656037ull; a.events = 0;
        seq_play(1);
        seq_step_ticks(16 * 24 * 4, on_iso, &a);

        seq_euclid_apply(pat, 0, 3, 0, 9, 12, 3, 100, 55);
        bytes_ok = 1;
        for (t = 0; t < SQ_NTRK; t++)
            if (t != 3 && memcmp(&pat->trk[t], &saved[t], sizeof(SeqTrack)) != 0) bytes_ok = 0;
        seq_commit_pat(0);

        b.skip_trk = 3; b.skip_lane_bit = 0u; b.hash = 14695981039346656037ull; b.events = 0;
        seq_play(1);
        seq_step_ticks(16 * 24 * 4, on_iso, &b);
        gate_result(bytes_ok && a.hash == b.hash && a.events == b.events && a.events > 0,
                    "seq_isolation", "euclid_synth_track_isolated", "hash_diff", a.hash != b.hash ? 1 : 0);
    }

    return 0;
}
