/* Gate: Phase 3 Step 3.4 — pattern chaining (A->A->B->C->loop), copy/paste
 * (step, page, track, pattern with p-lock deep copy & pool-full detection), and undo/redo. */
#include "gate_common.h"
#include "../../core/seq.h"

typedef struct CLog {
    uint8_t pats[32];
    int     n;
} CLog;

static void on_fire(const SeqFire *ev, void *ctx)
{
    CLog *lg = (CLog *)ctx;
    if (lg->n < 32 && ev->step == 0)
        lg->pats[lg->n++] = ev->pat;
}

int main(void)
{
    /* 1. Pattern chain A -> A -> B -> C -> loop (5 bars => A, A, B, C, A) */
    {
        SeqChain *ch;
        CLog lg;
        int p, ok;
        memset(&lg, 0, sizeof lg);
        seq_init();
        ch = seq_chain_work();
        seq_chain_clear(ch, 0);
        seq_chain_push(ch, 0);
        seq_chain_push(ch, 0);
        seq_chain_push(ch, 1);
        seq_chain_push(ch, 2);
        seq_chain_commit();
        for (p = 0; p < 3; p++) {
            SeqPat *pat = seq_edit_pat((uint8_t)p);
            SeqStep *stp;
            pat->mlen = 4; pat->trk[0].len = 4;
            stp = seq_step_get_mut(pat, 0, 0);
            stp->flags = SQF_NOTE; stp->d.lane_mask = 1u;
            seq_commit_pat((uint8_t)p);
        }
        seq_play(1);
        seq_step_ticks(4 * 24 * 5, on_fire, &lg);
        ok = (lg.n == 5 && lg.pats[0] == 0 && lg.pats[1] == 0 &&
              lg.pats[2] == 1 && lg.pats[3] == 2 && lg.pats[4] == 0);
        gate_result(ok, "seq_chain", "chain_A_A_B_C_loop", "bars", lg.n);
    }

    /* 2. Copy/paste: step (with p-locks), page, track, pattern */
    {
        SeqPat *pat0, *pat1;
        SeqStep *stp;
        const SeqStep *cstp;
        uint8_t v = 0;
        int ok;
        seq_init();
        pat0 = seq_edit_pat(0);
        stp = seq_step_get_mut(pat0, 3, 2);
        stp->flags = SQF_NOTE | SQF_SLIDE; stp->d.notes[0] = 61;
        seq_lock_set(pat0, 3, 2, 1, 99);
        seq_lock_set(pat0, 3, 2, 2, 44);

        ok = (seq_copy_step(pat0, 3, 10, pat0, 3, 2) == 0 &&
              (cstp = seq_step_get(pat0, 3, 10)) != NULL && cstp->d.notes[0] == 61 &&
              seq_lock_get(pat0, 3, 10, 1, &v) && v == 99 &&
              pat0->lock_used == 4);
        gate_result(ok, "seq_chain", "copy_step_with_locks", "locks_used", pat0->lock_used);

        ok = (seq_copy_page(pat0, 3, 1, pat0, 3, 0) == 0 &&
              (cstp = seq_step_get(pat0, 3, 18)) != NULL && cstp->d.notes[0] == 61 &&
              (cstp = seq_step_get(pat0, 3, 26)) != NULL && cstp->d.notes[0] == 61 &&
              pat0->lock_used == 8);
        gate_result(ok, "seq_chain", "copy_page_with_locks", "locks_used", pat0->lock_used);

        ok = (seq_copy_track(pat0, 4, pat0, 3) == 0 &&
              (cstp = seq_step_get(pat0, 4, 26)) != NULL && cstp->d.notes[0] == 61 &&
              pat0->lock_used == 16);
        gate_result(ok, "seq_chain", "copy_track_with_locks", "locks_used", pat0->lock_used);

        seq_commit_pat(0);
        pat1 = seq_edit_pat(1);
        seq_copy_pat(pat1, seq_live_pat(0));
        seq_commit_pat(1);
        ok = (memcmp(seq_live_pat(1), seq_live_pat(0), sizeof(SeqPat)) == 0);
        gate_result(ok, "seq_chain", "copy_pat_exact", "diff", ok ? 0 : 1);
    }

    /* 3. Undo & Redo (compact single-track in-place swap) */
    {
        SeqPat *pat0, before, after;
        int ok, s;
        seq_init();
        pat0 = seq_edit_pat(0);
        seq_tb3po_generate(pat0, 0, 4);
        before = *pat0;
        seq_undo_push_trk(0, 4);
        seq_tb3po_new(pat0, 0, 4, 0x1234u);
        after = *pat0;
        ok = (seq_undo_pop(0) == 1);
        for (s = 0; s < SQ_NSTEP && ok; s++) {
            const SeqStep *a = seq_step_get(seq_edit_pat(0), 4, (uint8_t)s);
            const SeqStep *b = seq_step_get(&before, 4, (uint8_t)s);
            if ((a != 0) != (b != 0)) ok = 0;
            else if (a && memcmp(a, b, offsetof(SeqStep, lock_head)) != 0) ok = 0;
        }
        ok = ok && (seq_undo_pop(0) == 1);
        for (s = 0; s < SQ_NSTEP && ok; s++) {
            const SeqStep *a = seq_step_get(seq_edit_pat(0), 4, (uint8_t)s);
            const SeqStep *b = seq_step_get(&after, 4, (uint8_t)s);
            if ((a != 0) != (b != 0)) ok = 0;
            else if (a && memcmp(a, b, offsetof(SeqStep, lock_head)) != 0) ok = 0;
        }
        gate_result(ok, "seq_chain", "undo_and_redo_exact", "ok", ok);

        seq_init();                                  /* and what it restores is what plays */
        pat0 = seq_edit_pat(0);
        seq_tb3po_generate(pat0, 0, 4);
        seq_commit_pat(0);
        seq_undo_push_trk(0, 4);
        pat0 = seq_edit_pat(0);
        seq_tb3po_new(pat0, 0, 4, 0x5678u);
        seq_commit_pat(0);
        ok = seq_undo_pop(0) == 1 && seq_step_get(seq_live_pat(0), 4, 0) != 0;
        gate_result(ok, "seq_chain", "undo_is_what_plays", "ok", ok);
    }

    return 0;
}
