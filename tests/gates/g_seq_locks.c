/* Gate: Phase 3 Step 3.2 — p-lock pool (exhaustion reported, 0 orphans on clear),
 * Elektron trig conditions (FIRST/!FIRST, A:B, FILL/!FILL, PRE/!PRE, %), slide flag,
 * drum ratchets (1-8 @ 1/16..1/64), and track instrument reassignment. */
#include "gate_common.h"
#include "../../core/seq.h"

typedef struct LLog {
    uint32_t ticks[512];
    uint8_t  steps[512];
    uint8_t  slides[512];
    uint8_t  ridx[512];
    int      n;
} LLog;

static void on_fire(const SeqFire *ev, void *ctx)
{
    LLog *lg = (LLog *)ctx;
    if (lg->n < 512) {
        lg->ticks[lg->n] = ev->master_tick;
        lg->steps[lg->n] = ev->step;
        lg->slides[lg->n] = ev->slide;
        lg->ridx[lg->n] = ev->ratchet_idx;
        lg->n++;
    }
}

int main(void)
{
    /* 1. Lock pool exhaustion + update-in-place + 0 orphans on step clear */
    {
        SeqPat *pat;
        uint8_t v = 0;
        int i, full_rc, upd_rc, ok;
        seq_init();
        pat = seq_edit_pat(0);
        /* Put locks across 32 steps (<= SQ_NACTIVE) until all SQ_NLOCKS (192) are used */
        for (i = 0; i < SQ_NLOCKS; i++) {
            int rc = seq_lock_set(pat, (uint8_t)(i & 7), (uint8_t)((i >> 3) & 3), (uint8_t)(i >> 5), (uint8_t)(i & 127));
            if (rc != 0) break;
        }
        full_rc = seq_lock_set(pat, 0, 0, 99, 55);   /* pool full -> must report -1 */
        upd_rc  = seq_lock_set(pat, 0, 0, 0, 111);   /* existing lock -> updates in place */
        ok = (i == SQ_NLOCKS && pat->lock_used == SQ_NLOCKS && full_rc == -1 && upd_rc == 0 &&
              seq_lock_get(pat, 0, 0, 0, &v) && v == 111);
        gate_result(ok, "seq_locks", "pool_exhaustion_reported", "used", pat->lock_used);

        for (i = 0; i < SQ_NTRK; i++) {
            int s;
            for (s = 0; s < SQ_NSTEP; s++)
                seq_step_clear(pat, (uint8_t)i, (uint8_t)s);
        }
        for (i = 0; i < SQ_NLOCKS; i++)
            if (seq_lock_set(pat, (uint8_t)(i & 7), (uint8_t)((i >> 3) & 3), (uint8_t)(i >> 5), 42) != 0) break;
        gate_result(i == SQ_NLOCKS && pat->lock_used == SQ_NLOCKS, "seq_locks", "zero_orphans_on_clear", "reallocated", i);
    }

    /* 2. Conditions: FIRST, !FIRST, 2:4 ratio, PRE, !PRE */
    {
        SeqPat *pat;
        SeqStep *stp;
        LLog lg;
        int c0 = 0, c1 = 0, c2 = 0, c3 = 0, c4 = 0, i;
        memset(&lg, 0, sizeof lg);
        seq_init();
        pat = seq_edit_pat(0);
        pat->mlen = 8; pat->trk[0].len = 8;
        stp = seq_step_get_mut(pat, 0, 0); stp->flags = SQF_NOTE; stp->cond = SQC_FIRST;
        stp = seq_step_get_mut(pat, 0, 1); stp->flags = SQF_NOTE; stp->cond = SQC_NOT_FIRST;
        stp = seq_step_get_mut(pat, 0, 2); stp->flags = SQF_NOTE; stp->cond = SQC_RATIO(2, 4);
        stp = seq_step_get_mut(pat, 0, 3); stp->flags = SQF_NOTE; stp->cond = SQC_PRE;
        stp = seq_step_get_mut(pat, 0, 4); stp->flags = SQF_NOTE; stp->cond = SQC_NOT_PRE;
        seq_commit_pat(0);
        seq_play(1);
        seq_step_ticks(8 * 24 * 8, on_fire, &lg);
        for (i = 0; i < lg.n; i++) {
            if (lg.steps[i] == 0) c0++;
            else if (lg.steps[i] == 1) c1++;
            else if (lg.steps[i] == 2) c2++;
            else if (lg.steps[i] == 3) c3++;
            else if (lg.steps[i] == 4) c4++;
        }
        gate_result(c0 == 1 && c1 == 7 && c2 == 2 && c3 == 2 && c4 == 6,
                    "seq_locks", "conditions_first_ratio_pre", "ratio_fires", c2);
    }

    /* 3. Conditions: FILL / !FILL + Probability 50% */
    {
        SeqPat *pat;
        SeqStep *stp;
        LLog lg;
        int f_on = 0, f_off = 0, i;
        memset(&lg, 0, sizeof lg);
        seq_init();
        pat = seq_edit_pat(0);
        pat->mlen = 2; pat->trk[0].len = 2;
        stp = seq_step_get_mut(pat, 0, 0); stp->flags = SQF_NOTE; stp->cond = SQC_FILL;
        stp = seq_step_get_mut(pat, 0, 1); stp->flags = SQF_NOTE; stp->cond = SQC_NOT_FILL;
        seq_commit_pat(0);
        seq_play(1);
        seq_set_fill(0); seq_step_ticks(2 * 24 * 2, on_fire, &lg);
        seq_set_fill(1); seq_step_ticks(2 * 24 * 2, on_fire, &lg);
        for (i = 0; i < lg.n; i++) { if (lg.steps[i] == 0) f_on++; else f_off++; }
        gate_result(f_on == 2 && f_off == 2, "seq_locks", "conditions_fill", "fill_fires", f_on);

        memset(&lg, 0, sizeof lg);
        seq_init();
        seq_seed_rng(0x12345678u);
        pat = seq_edit_pat(0);
        pat->mlen = 1; pat->trk[0].len = 1;
        stp = seq_step_get_mut(pat, 0, 0); stp->flags = SQF_NOTE; stp->cond = SQC_PROB(50);
        seq_commit_pat(0);
        seq_play(1);
        seq_step_ticks(400 * 24, on_fire, &lg);
        gate_result(lg.n >= 160 && lg.n <= 240, "seq_locks", "condition_prob_50", "fires_of_400", lg.n);
    }

    /* 4. Drum ratchets (4x @ 1/64 = 6 ticks) + Slide flag + Track reassignment */
    {
        SeqPat *pat;
        SeqStep *stp;
        LLog lg;
        int ok;
        memset(&lg, 0, sizeof lg);
        seq_init();
        pat = seq_edit_pat(0);
        pat->mlen = 4;
        pat->trk[0].len = 4;
        stp = seq_step_get_mut(pat, 0, 0);
        stp->flags = SQF_NOTE; stp->d.lane_mask = 1u; stp->ratchet = 4; stp->rat_rate = 2;
        pat->trk[3].len = 4;
        stp = seq_step_get_mut(pat, 3, 1);
        stp->flags = SQF_NOTE | SQF_SLIDE; stp->d.notes[0] = 49; stp->ratchet = 4;
        seq_commit_pat(0);
        seq_play(1);
        seq_step_ticks(4 * 24, on_fire, &lg);
        ok = (lg.n == 5 &&
              lg.ticks[0] == 0  && lg.ridx[0] == 0 &&
              lg.ticks[1] == 6  && lg.ridx[1] == 1 &&
              lg.ticks[2] == 12 && lg.ridx[2] == 2 &&
              lg.ticks[3] == 18 && lg.ridx[3] == 3 &&
              lg.ticks[4] == 24 && lg.slides[4] == 1 && lg.ridx[4] == 0);
        gate_result(ok, "seq_locks", "drum_ratchets_and_slide", "fires", lg.n);

        seq_track_set_inst(pat, 3, 6, 0);
        seq_track_set_inst(pat, 0, 0, 0);
        gate_result(pat->trk[3].is_drum == 1 && pat->trk[0].is_drum == 0,
                    "seq_locks", "track_reassign_updates_pool", "drum_flag", pat->trk[3].is_drum);
    }

    return 0;
}
