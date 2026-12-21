/* Gate: Phase 3 Step 3.1 — sequencer clock, 5-slot pat_pool invariants,
 * rational per-track speeds (zero drift), swing, and negative microtiming across
 * step-0 loop wrap and pattern-chain boundaries (zero ghost notes). */
#include "gate_common.h"
#include "../../core/seq.h"

typedef struct Log {
    uint32_t counts[SQ_NTRK];
    uint32_t ticks[64];
    uint8_t  pats[64];
    uint8_t  steps[64];
    uint8_t  notes[64];
    int      n;
} Log;

static void on_fire(const SeqFire *ev, void *ctx)
{
    Log *lg = (Log *)ctx;
    lg->counts[ev->trk]++;
    if (lg->n < 64) {
        lg->ticks[lg->n] = ev->master_tick;
        lg->pats[lg->n] = ev->pat;
        lg->steps[lg->n] = ev->step;
        lg->notes[lg->n] = ev->st->d.notes[0];
        lg->n++;
    }
}

int main(void)
{
    /* 1. mlen=0 & trk.len=0 invariant (kills the P0 infinite-loop defect) */
    {
        SeqPat *p;
        Log lg;
        memset(&lg, 0, sizeof lg);
        seq_init();
        p = seq_edit_pat(0);
        p->mlen = 0;
        p->trk[0].len = 0;
        seq_commit_pat(0);
        seq_play(1);
        seq_step_ticks(500, on_fire, &lg);
        gate_result(seq_live_pat(0)->mlen >= 1 && seq_live_pat(0)->trk[0].len >= 1,
                    "seq_clock", "mlen_never_zero", "mlen", seq_live_pat(0)->mlen);
    }

    /* 2. Zero drift across all 7 rational speeds over 192,000 master ticks (8,000 x1 steps) */
    {
        SeqPat *p;
        Log lg;
        int t, ok = 1;
        uint32_t total_ticks = 192000u;
        memset(&lg, 0, sizeof lg);
        seq_init();
        p = seq_edit_pat(0);
        p->mlen = 64;
        for (t = 0; t < SQ_NSPEED; t++) {
            SeqStep *stp = seq_step_get_mut(p, (uint8_t)t, 0);
            p->trk[t].len = 1;
            p->trk[t].speed = (uint8_t)t;
            stp->flags = SQF_NOTE;
            stp->d.notes[0] = (uint8_t)(60 + t + 1);
        }
        seq_commit_pat(0);
        seq_play(1);
        seq_step_ticks(total_ticks, on_fire, &lg);
        for (t = 0; t < SQ_NSPEED; t++) {
            uint32_t exp = total_ticks / seq_speed_ticks((uint8_t)t);
            if (lg.counts[t] != exp) ok = 0;
        }
        gate_result(ok, "seq_clock", "zero_drift_all_7_speeds", "x1_count", lg.counts[SQ_SPD_1]);
    }

    /* 3. Negative microtiming across step-0 wrap on looping pattern (no double-fire, exact ticks) */
    {
        SeqPat *p;
        SeqStep *stp;
        Log lg;
        int ok;
        memset(&lg, 0, sizeof lg);
        seq_init();
        p = seq_edit_pat(0);
        p->mlen = 16;
        p->trk[0].len = 16;
        stp = seq_step_get_mut(p, 0, 0);
        stp->flags = SQF_NOTE; stp->d.notes[0] = 61; stp->micro = -12;
        seq_commit_pat(0);
        seq_play(1);
        seq_step_ticks(768, on_fire, &lg);
        ok = (lg.n == 3 && lg.ticks[0] == 0 && lg.ticks[1] == 372 && lg.ticks[2] == 756);
        gate_result(ok, "seq_clock", "neg_micro_loop_wrap", "fires", lg.n);
    }

    /* 4. Negative microtiming across pattern chain A -> B (no ghost note from A, B prefires cleanly) */
    {
        SeqPat *p;
        SeqStep *stp;
        SeqChain *ch;
        Log lg;
        int ok;
        memset(&lg, 0, sizeof lg);
        seq_init();
        ch = seq_chain_work();
        seq_chain_clear(ch, 0);
        seq_chain_push(ch, 0);
        seq_chain_push(ch, 1);
        seq_chain_commit();

        p = seq_edit_pat(0);
        p->mlen = 16; p->trk[0].len = 16;
        stp = seq_step_get_mut(p, 0, 0);
        stp->flags = SQF_NOTE; stp->d.notes[0] = 61; stp->micro = -10;
        seq_commit_pat(0);

        p = seq_edit_pat(1);
        p->mlen = 16; p->trk[0].len = 16;
        stp = seq_step_get_mut(p, 0, 0);
        stp->flags = SQF_NOTE; stp->d.notes[0] = 73; stp->micro = -12;
        seq_commit_pat(1);

        seq_play(1);
        seq_step_ticks(768, on_fire, &lg);
        ok = (lg.n == 3 &&
              lg.ticks[0] == 0   && lg.pats[0] == 0 && lg.notes[0] == 61 &&
              lg.ticks[1] == 372 && lg.pats[1] == 1 && lg.notes[1] == 73 &&
              lg.ticks[2] == 758 && lg.pats[2] == 0 && lg.notes[2] == 61);
        gate_result(ok, "seq_clock", "neg_micro_chain_no_ghost", "fires", lg.n);
    }

    /* 5. Swing (75% on x1 => odd 0-based steps delayed by +12 ticks) */
    {
        SeqPat *p;
        SeqStep *s0, *s1, *s2;
        Log lg;
        int ok;
        memset(&lg, 0, sizeof lg);
        seq_init();
        p = seq_edit_pat(0);
        p->mlen = 4; p->swing = 75; p->trk[0].len = 4;
        s0 = seq_step_get_mut(p, 0, 0); s0->flags = SQF_NOTE; s0->d.notes[0] = 61;
        s1 = seq_step_get_mut(p, 0, 1); s1->flags = SQF_NOTE; s1->d.notes[0] = 63;
        s2 = seq_step_get_mut(p, 0, 2); s2->flags = SQF_NOTE; s2->d.notes[0] = 65;
        seq_commit_pat(0);
        seq_play(1);
        seq_step_ticks(96, on_fire, &lg);
        ok = (lg.n == 3 && lg.ticks[0] == 0 && lg.ticks[1] == 36 && lg.ticks[2] == 48);
        gate_result(ok, "seq_clock", "swing_75pct", "step1_tick", lg.n >= 2 ? lg.ticks[1] : 0);
    }

    /* 6. Polymetric track LEN=10 inside mlen=16: wraps cleanly 0..9, 0..9, 0..9 (never chops to 6 at bar boundary) */
    {
        SeqPat *p;
        SeqStep *stp;
        Log lg;
        int ok = 1, k;
        memset(&lg, 0, sizeof lg);
        seq_init();
        p = seq_edit_pat(0);
        p->mlen = 16;
        p->trk[2].len = 10;
        stp = seq_step_get_mut(p, 2, 0);
        stp->flags = SQF_NOTE; stp->d.notes[0] = 61;
        seq_commit_pat(0);
        seq_play(1);
        seq_step_ticks(960, on_fire, &lg);
        if (lg.n != 4) ok = 0;
        for (k = 0; k < 4 && k < lg.n; k++)
            if (lg.ticks[k] != (uint32_t)(k * 240)) ok = 0;
        gate_result(ok, "seq_clock", "polymetric_len10_no_bar_chop", "fires", lg.n);
    }

    return 0;
}
