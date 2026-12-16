/* h1 - Phase 3 Elektron Digitakt-style 4x8x64 sequencer (Step 3.1: data model,
 * double-buffered SeqSnap, drift-free rational clock, wrap-safe microtiming). */
#include "seq.h"
#include "internal.h"

static const uint8_t SPEED_TICKS[SQ_NSPEED] = {
    192, /* SQ_SPD_1_8 */
     96, /* SQ_SPD_1_4 */
     48, /* SQ_SPD_1_2 */
     32, /* SQ_SPD_3_4 */
     24, /* SQ_SPD_1   */
     16, /* SQ_SPD_3_2 */
     12  /* SQ_SPD_2   */
};

/* Default 8-track template (owner-approved): T1 BONK, T2 TILT, T3 PLUNK (drums),
 * T4 LAVA, T5 COZY, T6 ORBIT, T7 TIDE, T8 PIP (synths). All freely reassignable via PRESETS. */
static const uint8_t DEF_INST[SQ_NTRK] = {
    6,  /* T1 BONK  */
    14, /* T2 TILT  */
    15, /* T3 PLUNK */
    9,  /* T4 LAVA  */
    0,  /* T5 COZY  */
    1,  /* T6 ORBIT */
    4,  /* T7 TIDE  */
    5   /* T8 PIP   */
};

static const uint8_t DEF_DRUM[SQ_NTRK] = {1, 1, 1, 0, 0, 0, 0, 0};

/* Double-buffered immutable snapshots (audio reads snap[snap_active], UI edits work) */
static SeqSnap snap[2] H1_POOL;
static SeqSnap work H1_POOL;
static volatile uint32_t snap_active;
static volatile uint32_t snap_pending;

/* Audio-side transport state */
static volatile int playing;
static volatile int fill_held;
static uint8_t  cur_pat;
static uint8_t  cur_chain_idx;
static uint32_t master_tick;       /* total master ticks since PLAY */
static uint32_t mpos;              /* tick within current pattern: 0 .. mlen*24 - 1 */
static uint32_t pat_loop;          /* how many times current pattern has looped */
static uint8_t  prefired;          /* bitmask of tracks whose step 0 already fired early */
static uint8_t  prefired_next;     /* bitmask queued for next pattern's step 0 */
static f32      tick_frac;         /* fractional ticks from sample frames */

static void zero_bytes(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    while (n--) *p++ = 0;
}

static void copy_bytes(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
}

static void pat_init_defaults(SeqPat *p)
{
    int t, s, l;
    zero_bytes(p, (uint32_t)sizeof(*p));
    p->mlen = 16;
    p->swing = 50;
    p->bpm = 120;
    for (t = 0; t < SQ_NTRK; t++) {
        SeqTrack *tr = &p->trk[t];
        tr->inst = DEF_INST[t];
        tr->algo = 0;
        tr->is_drum = DEF_DRUM[t];
        tr->len = 16;
        tr->speed = SQ_SPD_1;
        tr->level = 100;
        tr->pan = 0;
        for (l = 0; l < SQ_NLANE; l++) {
            tr->euc[l].pulses = 0;
            tr->euc[l].steps = 16;
            tr->euc[l].rot = 0;
            tr->euc[l].prob = 100;
        }
        for (s = 0; s < SQ_NSTEP; s++) {
            tr->steps[s].vel = 127;
            tr->steps[s].len = 4;
            tr->steps[s].ratchet = 1;
            tr->steps[s].lock_head = SQ_LOCK_NONE;
        }
    }
    /* Initialize free-list for p-lock pool */
    for (s = 0; s < SQ_NLOCKS - 1; s++)
        p->locks[s].next = (uint16_t)(s + 1);
    p->locks[SQ_NLOCKS - 1].next = SQ_LOCK_NONE;
    p->lock_free = 0;
    p->lock_used = 0;
}

/* Enforce hard invariants on a snapshot BEFORE it is ever exposed to the audio ISR */
static void snap_sanitize(SeqSnap *sn)
{
    int p, t, s;
    if (sn->chain_len > SQ_NCHAIN)
        sn->chain_len = SQ_NCHAIN;
    for (p = 0; p < SQ_NCHAIN; p++)
        if (sn->chain[p] >= SQ_NPAT)
            sn->chain[p] = 0;
    if (sn->start_pat >= SQ_NPAT)
        sn->start_pat = 0;
    for (p = 0; p < SQ_NPAT; p++) {
        SeqPat *pat = &sn->pat[p];
        if (pat->mlen < 1) pat->mlen = 1;
        if (pat->mlen > SQ_NSTEP) pat->mlen = SQ_NSTEP;
        if (pat->swing < 50) pat->swing = 50;
        if (pat->swing > 80) pat->swing = 80;
        if (pat->bpm < 30) pat->bpm = 30;
        if (pat->bpm > 240) pat->bpm = 240;
        for (t = 0; t < SQ_NTRK; t++) {
            SeqTrack *tr = &pat->trk[t];
            if (tr->inst >= NINST) tr->inst = 0;
            if (tr->algo >= NALGO) tr->algo = 0;
            if (tr->len < 1) tr->len = 1;
            if (tr->len > SQ_NSTEP) tr->len = SQ_NSTEP;
            if (tr->speed >= SQ_NSPEED) tr->speed = SQ_SPD_1;
            if (tr->level > 100) tr->level = 100;
            if (tr->pan < -50) tr->pan = -50;
            if (tr->pan > 50) tr->pan = 50;
            if (tr->rev_send > 100) tr->rev_send = 100;
            if (tr->del_send > 100) tr->del_send = 100;
            for (s = 0; s < SQ_NSTEP; s++) {
                SeqStep *stp = &tr->steps[s];
                if (stp->vel > 127) stp->vel = 127;
                if (stp->micro < -23) stp->micro = -23;
                if (stp->micro > 23) stp->micro = 23;
                if (stp->ratchet < 1) stp->ratchet = 1;
                if (stp->ratchet > 8) stp->ratchet = 8;
                if (stp->rat_rate > 2) stp->rat_rate = 2;
            }
        }
    }
}

void seq_init(void)
{
    int p;
    zero_bytes(&work, (uint32_t)sizeof(work));
    for (p = 0; p < SQ_NPAT; p++)
        pat_init_defaults(&work.pat[p]);
    work.chain_len = 0;
    work.start_pat = 0;
    snap_sanitize(&work);
    copy_bytes(&snap[0], &work, (uint32_t)sizeof(work));
    copy_bytes(&snap[1], &work, (uint32_t)sizeof(work));
    snap_active = 0;
    snap_pending = 0;
    playing = 0;
    fill_held = 0;
    cur_pat = 0;
    cur_chain_idx = 0;
    master_tick = 0;
    mpos = 0;
    pat_loop = 0;
    prefired = 0;
    prefired_next = 0;
    tick_frac = 0.0f;
}

SeqSnap *seq_work(void) { return &work; }

void seq_commit(void)
{
    uint32_t next = snap_active ^ 1u;
    snap_sanitize(&work);
    copy_bytes(&snap[next], &work, (uint32_t)sizeof(work));
    __sync_synchronize();
    snap_pending = next;
}

const SeqSnap *seq_live(void)
{
    return &snap[snap_active];
}

static inline void sync_snapshot(void)
{
    uint32_t p = snap_pending;
    if (p != snap_active) {
        __sync_synchronize();
        snap_active = p;
    }
}

void seq_play(int on)
{
    sync_snapshot();
    if (on) {
        const SeqSnap *sn = &snap[snap_active];
        playing = 1;
        master_tick = 0;
        mpos = 0;
        pat_loop = 0;
        cur_chain_idx = 0;
        cur_pat = sn->chain_len > 0 ? sn->chain[0] : sn->start_pat;
        prefired = 0;
        prefired_next = 0;
        tick_frac = 0.0f;
    } else {
        playing = 0;
    }
}

int seq_playing(void) { return playing; }
void seq_set_fill(int held) { fill_held = held ? 1 : 0; }
uint8_t seq_cur_pat(void) { return cur_pat; }
uint8_t seq_cur_chain_idx(void) { return cur_chain_idx; }
uint32_t seq_master_tick(void) { return master_tick; }
uint32_t seq_pat_pos_ticks(void) { return mpos; }
uint32_t seq_speed_ticks(uint8_t speed) { return speed < SQ_NSPEED ? SPEED_TICKS[speed] : 24u; }

/* Compute effective fire offset (signed, in master ticks) for step s of track tr. */
static int32_t step_fire_tick(const SeqPat *pat, const SeqTrack *tr, uint32_t s, uint32_t st_ticks)
{
    int32_t nom = (int32_t)(s * st_ticks);
    int32_t sw = (s & 1u) ? (int32_t)(((uint32_t)(pat->swing - 50u) * 2u * st_ticks + 50u) / 100u) : 0;
    int32_t m = tr->steps[s].micro;
    int32_t lim = (int32_t)st_ticks - 1;
    if (m < -lim) m = -lim;
    if (m > lim)  m = lim;
    return nom + sw + m;
}

static uint8_t next_pattern_of(const SeqSnap *sn)
{
    if (sn->chain_len > 0) {
        uint8_t ni = (uint8_t)((cur_chain_idx + 1u) % sn->chain_len);
        return sn->chain[ni];
    }
    return cur_pat;
}

static void emit_step(uint8_t pat_idx, uint8_t trk_idx, uint8_t step_idx, uint8_t pre,
                      const SeqStep *stp, seq_fire_fn cb, void *ctx)
{
    SeqFire ev;
    if (!cb) return;
    ev.pat = pat_idx;
    ev.trk = trk_idx;
    ev.step = step_idx;
    ev.prefired = pre;
    ev.master_tick = master_tick;
    ev.st = stp;
    cb(&ev, ctx);
}

/* Process exactly one master tick at current (cur_pat, mpos). */
static void tick_one(const SeqSnap *sn, seq_fire_fn cb, void *ctx)
{
    const SeqPat *pat = &sn->pat[cur_pat];
    uint32_t mlen_ticks = (uint32_t)pat->mlen * SQ_PPQ16;
    uint32_t rem;
    uint8_t next_pat = next_pattern_of(sn);
    int switching = (next_pat != cur_pat);
    uint8_t t;

    if (mlen_ticks == 0u) mlen_ticks = SQ_PPQ16;   /* belt-and-suspenders guard */
    if (mpos >= mlen_ticks) mpos %= mlen_ticks;
    rem = mlen_ticks - mpos;

    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        uint32_t st_ticks = SPEED_TICKS[tr->speed];
        uint32_t len = tr->len;
        uint32_t l_ticks = len * st_ticks;
        uint32_t tpos = mpos % l_ticks;
        uint32_t s_cur = tpos / st_ticks;
        uint32_t cands[3];
        int nc = 0, ci;

        cands[nc++] = s_cur;
        if (len > 1u) {
            cands[nc++] = (s_cur + len - 1u) % len;
            if (len > 2u)
                cands[nc++] = (s_cur + 1u) % len;
        }

        for (ci = 0; ci < nc; ci++) {
            uint32_t s = cands[ci];
            const SeqStep *stp = &tr->steps[s];
            int32_t ft, wrapped;
            if (!(stp->flags & (SQF_NOTE | SQF_LOCK)))
                continue;
            /* Step 0 already prefired across previous wrap/chain boundary: skip */
            if (s == 0u && mpos < st_ticks && (prefired & (1u << t)))
                continue;
            ft = step_fire_tick(pat, tr, s, st_ticks);
            /* On very first tick of playback (master_tick == 0), a negative-micro step 0 fires immediately */
            if (s == 0u && master_tick == 0u && ft < 0) {
                emit_step(cur_pat, t, 0u, 0u, stp, cb, ctx);
                prefired |= (uint8_t)(1u << t);
                continue;
            }
            /* If step 0 has negative microtiming near pattern end AND we are switching to a DIFFERENT
             * pattern, suppress cur_pat's step 0 (no ghost note!); next_pat's step 0 is handled below. */
            if (s == 0u && ft < 0 && switching && rem <= st_ticks)
                continue;
            wrapped = ft;
            if (wrapped < 0) wrapped += (int32_t)l_ticks;
            else if (wrapped >= (int32_t)l_ticks) wrapped -= (int32_t)l_ticks;
            if ((uint32_t)wrapped == tpos) {
                uint8_t pre = (s == 0u && ft < 0) ? 1u : 0u;
                emit_step(cur_pat, t, (uint8_t)s, pre, stp, cb, ctx);
                if (pre)
                    prefired_next |= (uint8_t)(1u << t);
            }
        }

        /* Lookahead into NEXT pattern's step 0 when chaining A -> B with negative microtiming */
        if (switching && rem <= 23u) {
            const SeqPat *npat = &sn->pat[next_pat];
            const SeqTrack *ntr = &npat->trk[t];
            const SeqStep *nst = &ntr->steps[0];
            if (nst->flags & (SQF_NOTE | SQF_LOCK)) {
                uint32_t nst_ticks = SPEED_TICKS[ntr->speed];
                int32_t nft = step_fire_tick(npat, ntr, 0u, nst_ticks);
                if (nft < 0 && (uint32_t)(-nft) == rem) {
                    emit_step(next_pat, t, 0u, 1u, nst, cb, ctx);
                    prefired_next |= (uint8_t)(1u << t);
                }
            }
        }
    }

    /* Advance clocks */
    master_tick++;
    mpos++;
    if (mpos >= mlen_ticks) {
        mpos = 0u;
        if (switching) {
            cur_chain_idx = (uint8_t)((cur_chain_idx + 1u) % sn->chain_len);
            cur_pat = sn->chain[cur_chain_idx];
            pat_loop = 0u;
        } else {
            if (sn->chain_len > 0)
                cur_chain_idx = (uint8_t)((cur_chain_idx + 1u) % sn->chain_len);
            pat_loop++;
        }
        prefired = prefired_next;
        prefired_next = 0u;
    }
}

void seq_step_ticks(uint32_t nticks, seq_fire_fn cb, void *ctx)
{
    if (!playing) return;
    sync_snapshot();
    while (nticks--) {
        const SeqSnap *sn = &snap[snap_active];
        tick_one(sn, cb, ctx);
        sync_snapshot();
    }
}

void seq_advance_frames(uint32_t nframes, f32 sr, seq_fire_fn cb, void *ctx)
{
    const SeqSnap *sn;
    f32 tps;
    uint32_t whole;
    if (!playing || sr <= 0.0f) return;
    sync_snapshot();
    sn = &snap[snap_active];
    tps = (f32)sn->pat[cur_pat].bpm * ((f32)SQ_PPQ16 * 4.0f / 60.0f);  /* 96 PPQN = bpm * 96 / 60 ticks/sec */
    tick_frac += (f32)nframes * (tps / sr);
    whole = (uint32_t)tick_frac;
    if (whole > 0u) {
        tick_frac -= (f32)whole;
        seq_step_ticks(whole, cb, ctx);
    }
}
