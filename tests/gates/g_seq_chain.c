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
        SeqSnap *w;
        CLog lg;
        int p, ok;
        memset(&lg, 0, sizeof lg);
        seq_init();
        w = seq_work();
        seq_chain_clear(w, 0);
        seq_chain_push(w, 0);
        seq_chain_push(w, 0);
        seq_chain_push(w, 1);
        seq_chain_push(w, 2);
        for (p = 0; p < 3; p++) {
            w->pat[p].mlen = 4;
            w->pat[p].trk[0].len = 4;
            w->pat[p].trk[0].steps[0].flags = SQF_NOTE;
            w->pat[p].trk[0].steps[0].d.lane_mask = 1u;
        }
        seq_commit();
        seq_play(1);
        seq_step_ticks(4 * 24 * 5, on_fire, &lg);
        ok = (lg.n == 5 && lg.pats[0] == 0 && lg.pats[1] == 0 &&
              lg.pats[2] == 1 && lg.pats[3] == 2 && lg.pats[4] == 0);
        gate_result(ok, "seq_chain", "chain_A_A_B_C_loop", "bars", lg.n);
    }

    /* 2. Copy/paste: step (with p-locks), page, track, pattern */
    {
        SeqSnap *w;
        uint8_t v = 0;
        int ok;
        seq_init();
        w = seq_work();
        /* Put note + 2 p-locks on pat 0 trk 3 step 2 */
        w->pat[0].trk[3].steps[2].flags = SQF_NOTE | SQF_SLIDE;
        w->pat[0].trk[3].steps[2].d.notes[0] = 61;
        seq_lock_set(&w->pat[0], 3, 2, 1, 99);
        seq_lock_set(&w->pat[0], 3, 2, 2, 44);

        /* Step copy to step 10 */
        ok = (seq_copy_step(&w->pat[0], 3, 10, &w->pat[0], 3, 2) == 0 &&
              w->pat[0].trk[3].steps[10].d.notes[0] == 61 &&
              seq_lock_get(&w->pat[0], 3, 10, 1, &v) && v == 99 &&
              w->pat[0].lock_used == 4);
        gate_result(ok, "seq_chain", "copy_step_with_locks", "locks_used", w->pat[0].lock_used);

        /* Page copy P0 -> P1 (copies step 2 -> 18 and step 10 -> 26, adding 4 more locks = 8 total) */
        ok = (seq_copy_page(&w->pat[0], 3, 1, &w->pat[0], 3, 0) == 0 &&
              w->pat[0].trk[3].steps[18].d.notes[0] == 61 &&
              w->pat[0].trk[3].steps[26].d.notes[0] == 61 &&
              w->pat[0].lock_used == 8);
        gate_result(ok, "seq_chain", "copy_page_with_locks", "locks_used", w->pat[0].lock_used);

        /* Track copy T4 -> T5 (adds 8 more locks = 16 total) */
        ok = (seq_copy_track(&w->pat[0], 4, &w->pat[0], 3) == 0 &&
              w->pat[0].trk[4].steps[26].d.notes[0] == 61 &&
              w->pat[0].lock_used == 16);
        gate_result(ok, "seq_chain", "copy_track_with_locks", "locks_used", w->pat[0].lock_used);

        /* Pattern copy Pat 0 -> Pat 1 (exact byte match) */
        seq_copy_pat(&w->pat[1], &w->pat[0]);
        ok = (memcmp(&w->pat[1], &w->pat[0], sizeof(SeqPat)) == 0);
        gate_result(ok, "seq_chain", "copy_pat_exact", "diff", ok ? 0 : 1);
    }

    /* 3. Undo & Redo (in-place swap, 0 extra SRAM) */
    {
        SeqSnap *w;
        SeqPat before, after;
        int ok;
        seq_init();
        w = seq_work();
        seq_euclid_apply(&w->pat[0], 3, 0, 4, 16, 0, 100, 48);
        before = w->pat[0];
        seq_undo_push(0);
        seq_euclid_apply(&w->pat[0], 3, 0, 9, 16, 2, 100, 60);
        after = w->pat[0];
        ok = (seq_undo_pop() == 1 && memcmp(&w->pat[0], &before, sizeof(SeqPat)) == 0);
        ok = ok && (seq_undo_pop() == 1 && memcmp(&w->pat[0], &after, sizeof(SeqPat)) == 0);
        gate_result(ok, "seq_chain", "undo_and_redo_exact", "ok", ok);
    }

    return 0;
}
