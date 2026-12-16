/* Gate: Phase 3 Step 3.1 — sequencer clock, double-buffered SeqSnap invariants,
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
        SeqSnap *w;
        Log lg;
        memset(&lg, 0, sizeof lg);
        seq_init();
        w = seq_work();
        w->pat[0].mlen = 0;
        w->pat[0].trk[0].len = 0;
        seq_commit();
        seq_play(1);
        seq_step_ticks(500, on_fire, &lg);
        gate_result(seq_live()->pat[0].mlen >= 1 && seq_live()->pat[0].trk[0].len >= 1,
                    "seq_clock", "mlen_never_zero", "mlen", seq_live()->pat[0].mlen);
    }

    /* 2. Zero drift across all 7 rational speeds over 192,000 master ticks (8,000 x1 steps) */
    {
        SeqSnap *w;
        Log lg;
        int t, ok = 1;
        uint32_t total_ticks = 192000u;
        memset(&lg, 0, sizeof lg);
        seq_init();
        w = seq_work();
        w->pat[0].mlen = 64;
        for (t = 0; t < SQ_NSPEED; t++) {
            w->pat[0].trk[t].len = 1;
            w->pat[0].trk[t].speed = (uint8_t)t;
            w->pat[0].trk[t].steps[0].flags = SQF_NOTE;
            w->pat[0].trk[t].steps[0].d.notes[0] = (uint8_t)(60 + t + 1);
        }
        seq_commit();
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
        SeqSnap *w;
        Log lg;
        int ok;
        memset(&lg, 0, sizeof lg);
        seq_init();
        w = seq_work();
        w->pat[0].mlen = 16;                     /* 384 ticks */
        w->pat[0].trk[0].len = 16;
        w->pat[0].trk[0].steps[0].flags = SQF_NOTE;
        w->pat[0].trk[0].steps[0].d.notes[0] = 61;
        w->pat[0].trk[0].steps[0].micro = -12;
        seq_commit();
        seq_play(1);
        seq_step_ticks(768, on_fire, &lg);
        ok = (lg.n == 3 && lg.ticks[0] == 0 && lg.ticks[1] == 372 && lg.ticks[2] == 756);
        gate_result(ok, "seq_clock", "neg_micro_loop_wrap", "fires", lg.n);
    }

    /* 4. Negative microtiming across pattern chain A -> B (no ghost note from A, B prefires cleanly) */
    {
        SeqSnap *w;
        Log lg;
        int ok;
        memset(&lg, 0, sizeof lg);
        seq_init();
        w = seq_work();
        w->chain_len = 2;
        w->chain[0] = 0; w->chain[1] = 1;
        w->pat[0].mlen = 16; w->pat[0].trk[0].len = 16;
        w->pat[0].trk[0].steps[0].flags = SQF_NOTE;
        w->pat[0].trk[0].steps[0].d.notes[0] = 61; /* pat A = note 60 */
        w->pat[0].trk[0].steps[0].micro = -10;
        w->pat[1].mlen = 16; w->pat[1].trk[0].len = 16;
        w->pat[1].trk[0].steps[0].flags = SQF_NOTE;
        w->pat[1].trk[0].steps[0].d.notes[0] = 73; /* pat B = note 72 */
        w->pat[1].trk[0].steps[0].micro = -12;
        seq_commit();
        seq_play(1);
        seq_step_ticks(768, on_fire, &lg);
        /* Expect: t=0 pat 0 (note 61), t=372 pat 1 (note 73), t=758 pat 0 (note 61). Zero ghost at t=374! */
        ok = (lg.n == 3 &&
              lg.ticks[0] == 0   && lg.pats[0] == 0 && lg.notes[0] == 61 &&
              lg.ticks[1] == 372 && lg.pats[1] == 1 && lg.notes[1] == 73 &&
              lg.ticks[2] == 758 && lg.pats[2] == 0 && lg.notes[2] == 61);
        gate_result(ok, "seq_clock", "neg_micro_chain_no_ghost", "fires", lg.n);
    }

    /* 5. Swing (75% on x1 => odd 0-based steps delayed by +12 ticks) */
    {
        SeqSnap *w;
        Log lg;
        int ok;
        memset(&lg, 0, sizeof lg);
        seq_init();
        w = seq_work();
        w->pat[0].mlen = 4;
        w->pat[0].swing = 75;
        w->pat[0].trk[0].len = 4;
        w->pat[0].trk[0].steps[0].flags = SQF_NOTE; w->pat[0].trk[0].steps[0].d.notes[0] = 61;
        w->pat[0].trk[0].steps[1].flags = SQF_NOTE; w->pat[0].trk[0].steps[1].d.notes[0] = 63;
        w->pat[0].trk[0].steps[2].flags = SQF_NOTE; w->pat[0].trk[0].steps[2].d.notes[0] = 65;
        seq_commit();
        seq_play(1);
        seq_step_ticks(96, on_fire, &lg);
        ok = (lg.n == 3 && lg.ticks[0] == 0 && lg.ticks[1] == 36 && lg.ticks[2] == 48);
        gate_result(ok, "seq_clock", "swing_75pct", "step1_tick", lg.n >= 2 ? lg.ticks[1] : 0);
    }

    return 0;
}
