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
static SeqPat  undo_pat H1_POOL;
static uint8_t undo_idx, undo_valid;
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
static uint8_t  prev_cond_ok[SQ_NTRK]; /* PRE / !PRE condition memory per track */
static uint32_t seq_rng = 0x5EED1234u;
static f32      tick_frac;         /* fractional ticks from sample frames */

/* Per-track drum ratchet scheduler (zero dynamic allocation) */
typedef struct RatState {
    uint8_t  rem;                  /* remaining retrigs to fire */
    uint8_t  idx;                  /* next ratchet_idx (1..7) */
    uint8_t  pat;
    uint8_t  step;
    uint32_t period;               /* ticks between retrigs: 24 (1/16), 12 (1/32), 6 (1/64) */
    uint32_t next_tick;            /* master_tick of next retrig */
} RatState;
static RatState rat_st[SQ_NTRK];
static const uint8_t RAT_TICKS[3] = {24, 12, 6};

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
        p->locks[s].next = (uint8_t)(s + 1);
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
    undo_valid = 0;
    undo_idx = 0;
    playing = 0;
    fill_held = 0;
    cur_pat = 0;
    cur_chain_idx = 0;
    master_tick = 0;
    mpos = 0;
    pat_loop = 0;
    prefired = 0;
    prefired_next = 0;
    zero_bytes(prev_cond_ok, (uint32_t)sizeof(prev_cond_ok));
    zero_bytes(rat_st, (uint32_t)sizeof(rat_st));
    seq_rng = 0x5EED1234u;
    tick_frac = 0.0f;
}

void seq_seed_rng(uint32_t seed) { seq_rng = seed ? seed : 0x5EED1234u; }

void seq_track_set_inst(SeqPat *pat, uint8_t trk, uint8_t inst, uint8_t algo)
{
    SeqTrack *tr;
    if (!pat || trk >= SQ_NTRK || inst >= NINST) return;
    tr = &pat->trk[trk];
    tr->inst = inst;
    tr->algo = algo < NALGOS(inst) ? algo : 0;
    tr->is_drum = (insts[inst] == &inst_bonk || insts[inst] == &inst_tilt || insts[inst] == &inst_plunk) ? 1u : 0u;
}

int seq_lock_set(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t val)
{
    SeqStep *stp;
    uint8_t cur, idx;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return -1;
    stp = &pat->trk[trk].steps[step];
    for (cur = stp->lock_head; cur != SQ_LOCK_NONE && cur < SQ_NLOCKS; cur = pat->locks[cur].next) {
        if (pat->locks[cur].param == param) {
            pat->locks[cur].val = val > 127 ? 127 : val;
            return 0;
        }
    }
    if (pat->lock_free == SQ_LOCK_NONE || pat->lock_free >= SQ_NLOCKS)
        return -1; /* LOCKS FULL: caller shows visible toast */
    idx = pat->lock_free;
    pat->lock_free = pat->locks[idx].next;
    pat->locks[idx].param = param;
    pat->locks[idx].val = val > 127 ? 127 : val;
    pat->locks[idx].next = stp->lock_head;
    stp->lock_head = idx;
    pat->lock_used++;
    return 0;
}

int seq_lock_get(const SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t *out_val)
{
    uint8_t cur;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return 0;
    for (cur = pat->trk[trk].steps[step].lock_head; cur != SQ_LOCK_NONE && cur < SQ_NLOCKS; cur = pat->locks[cur].next) {
        if (pat->locks[cur].param == param) {
            if (out_val) *out_val = pat->locks[cur].val;
            return 1;
        }
    }
    return 0;
}

int seq_lock_del(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param)
{
    SeqStep *stp;
    uint8_t cur, prev = SQ_LOCK_NONE;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return 0;
    stp = &pat->trk[trk].steps[step];
    for (cur = stp->lock_head; cur != SQ_LOCK_NONE && cur < SQ_NLOCKS; prev = cur, cur = pat->locks[cur].next) {
        if (pat->locks[cur].param == param) {
            if (prev == SQ_LOCK_NONE) stp->lock_head = pat->locks[cur].next;
            else pat->locks[prev].next = pat->locks[cur].next;
            pat->locks[cur].next = pat->lock_free;
            pat->lock_free = cur;
            if (pat->lock_used > 0) pat->lock_used--;
            return 1;
        }
    }
    return 0;
}

void seq_step_clear_locks(SeqPat *pat, uint8_t trk, uint8_t step)
{
    SeqStep *stp;
    uint8_t cur, nxt;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return;
    stp = &pat->trk[trk].steps[step];
    cur = stp->lock_head;
    while (cur != SQ_LOCK_NONE && cur < SQ_NLOCKS) {
        nxt = pat->locks[cur].next;
        pat->locks[cur].next = pat->lock_free;
        pat->lock_free = cur;
        if (pat->lock_used > 0) pat->lock_used--;
        cur = nxt;
    }
    stp->lock_head = SQ_LOCK_NONE;
}

void seq_step_clear(SeqPat *pat, uint8_t trk, uint8_t step)
{
    SeqStep *stp;
    int i;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return;
    seq_step_clear_locks(pat, trk, step);
    stp = &pat->trk[trk].steps[step];
    for (i = 0; i < SQ_NPOLY; i++) stp->d.notes[i] = 0;
    stp->d.lane_mask = 0;
    stp->vel = 127;
    stp->len = 4;
    stp->micro = 0;
    stp->cond = SQC_ALWAYS;
    stp->flags = 0;
    stp->ratchet = 1;
    stp->rat_rate = 0;
}

uint64_t seq_euclid_mask(uint8_t pulses, uint8_t steps, uint8_t rot)
{
    uint64_t m = 0ull;
    uint32_t i;
    if (steps < 1u) steps = 1u;
    if (steps > SQ_NSTEP) steps = SQ_NSTEP;
    if (pulses > steps) pulses = steps;
    if (pulses == 0u) return 0ull;
    rot = (uint8_t)(rot % steps);
    for (i = 0u; i < steps; i++) {
        if (((i * pulses) % steps) < pulses) {
            uint32_t pos = (i + rot) % steps;
            m |= (1ull << pos);
        }
    }
    return m;
}

int seq_euclid_has_existing(const SeqPat *pat, uint8_t trk, uint8_t lane)
{
    const SeqTrack *tr;
    uint16_t bit;
    int s;
    if (!pat || trk >= SQ_NTRK) return 0;
    tr = &pat->trk[trk];
    if (tr->is_drum) {
        if (lane >= SQ_NLANE) return 0;
        bit = (uint16_t)(1u << lane);
        for (s = 0; s < SQ_NSTEP; s++)
            if ((tr->steps[s].flags & SQF_NOTE) && (tr->steps[s].d.lane_mask & bit))
                return 1;
        return 0;
    }
    for (s = 0; s < SQ_NSTEP; s++)
        if (tr->steps[s].flags & SQF_NOTE)
            return 1;
    return 0;
}

void seq_euclid_apply(SeqPat *pat, uint8_t trk, uint8_t lane,
                      uint8_t pulses, uint8_t steps, uint8_t rot, uint8_t prob,
                      uint8_t note)
{
    SeqTrack *tr;
    uint64_t mask;
    int s;
    if (!pat || trk >= SQ_NTRK) return;
    tr = &pat->trk[trk];
    if (steps < 1u) steps = 1u;
    if (steps > SQ_NSTEP) steps = SQ_NSTEP;
    if (pulses > steps) pulses = steps;
    rot = (uint8_t)(rot % steps);
    if (prob > 100u) prob = 100u;
    mask = seq_euclid_mask(pulses, steps, rot);

    if (tr->is_drum) {
        uint16_t bit;
        if (lane >= SQ_NLANE) return;
        bit = (uint16_t)(1u << lane);
        tr->euc[lane].pulses = pulses;
        tr->euc[lane].steps = steps;
        tr->euc[lane].rot = rot;
        tr->euc[lane].prob = prob;
        /* Strictly isolated to this drum lane: never alters tr->len or other lanes */
        for (s = 0; s < SQ_NSTEP; s++) {
            SeqStep *stp = &tr->steps[s];
            int hit = (s < steps) && (((mask >> s) & 1ull) != 0ull);
            if (hit) {
                uint16_t had_other = (uint16_t)(stp->d.lane_mask & (uint16_t)~bit);
                stp->d.lane_mask |= bit;
                stp->flags |= SQF_NOTE;
                if (!had_other)
                    stp->cond = prob < 100u ? SQC_PROB(prob) : SQC_ALWAYS;
            } else {
                stp->d.lane_mask &= (uint16_t)~bit;
                if (stp->d.lane_mask == 0u) {
                    stp->flags &= (uint8_t)~SQF_NOTE;
                    if (!(stp->flags & SQF_LOCK))
                        seq_step_clear_locks(pat, trk, (uint8_t)s);
                }
            }
        }
    } else {
        tr->euc[0].pulses = pulses;
        tr->euc[0].steps = steps;
        tr->euc[0].rot = rot;
        tr->euc[0].prob = prob;
        for (s = 0; s < SQ_NSTEP; s++) {
            SeqStep *stp = &tr->steps[s];
            seq_step_clear(pat, trk, (uint8_t)s);
            if (s < steps && (((mask >> s) & 1ull) != 0ull)) {
                stp->flags = SQF_NOTE;
                stp->d.notes[0] = (uint8_t)((note < 128u ? note : 60u) + 1u);
                stp->vel = 127;
                stp->len = 4;
                stp->cond = prob < 100u ? SQC_PROB(prob) : SQC_ALWAYS;
            }
        }
    }
}

void seq_chain_clear(SeqSnap *sn, uint8_t pat_idx)
{
    if (!sn) return;
    sn->chain_len = 0;
    sn->start_pat = pat_idx < SQ_NPAT ? pat_idx : 0;
}

int seq_chain_push(SeqSnap *sn, uint8_t pat_idx)
{
    if (!sn || pat_idx >= SQ_NPAT) return -1;
    if (sn->chain_len >= SQ_NCHAIN) return -1;
    sn->chain[sn->chain_len++] = pat_idx;
    return 0;
}

int seq_copy_step(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_step,
                  const SeqPat *src_pat, uint8_t src_trk, uint8_t src_step)
{
    SeqStep tmp;
    uint8_t cur;
    int rc = 0;
    if (!dst_pat || !src_pat || dst_trk >= SQ_NTRK || src_trk >= SQ_NTRK ||
        dst_step >= SQ_NSTEP || src_step >= SQ_NSTEP)
        return -1;
    if (dst_pat == src_pat && dst_trk == src_trk && dst_step == src_step)
        return 0;
    /* Copy fields first (safe even if dst_pat == src_pat), then re-allocate p-locks in dst_pat */
    tmp = src_pat->trk[src_trk].steps[src_step];
    cur = tmp.lock_head;
    seq_step_clear_locks(dst_pat, dst_trk, dst_step);
    tmp.lock_head = SQ_LOCK_NONE;
    dst_pat->trk[dst_trk].steps[dst_step] = tmp;
    while (cur != SQ_LOCK_NONE && cur < SQ_NLOCKS) {
        if (seq_lock_set(dst_pat, dst_trk, dst_step, src_pat->locks[cur].param, src_pat->locks[cur].val) != 0)
            rc = -1;
        cur = src_pat->locks[cur].next;
    }
    return rc;
}

int seq_copy_page(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_page,
                  const SeqPat *src_pat, uint8_t src_trk, uint8_t src_page)
{
    int i, rc = 0;
    if (dst_page >= 4u || src_page >= 4u) return -1;
    for (i = 0; i < 16; i++) {
        if (seq_copy_step(dst_pat, dst_trk, (uint8_t)(dst_page * 16u + (uint8_t)i),
                          src_pat, src_trk, (uint8_t)(src_page * 16u + (uint8_t)i)) != 0)
            rc = -1;
    }
    return rc;
}

int seq_copy_track(SeqPat *dst_pat, uint8_t dst_trk,
                   const SeqPat *src_pat, uint8_t src_trk)
{
    SeqTrack *dtr;
    const SeqTrack *str;
    int i, rc = 0;
    if (!dst_pat || !src_pat || dst_trk >= SQ_NTRK || src_trk >= SQ_NTRK) return -1;
    if (dst_pat == src_pat && dst_trk == src_trk) return 0;
    dtr = &dst_pat->trk[dst_trk];
    str = &src_pat->trk[src_trk];
    dtr->inst = str->inst;
    dtr->algo = str->algo;
    dtr->is_drum = str->is_drum;
    dtr->len = str->len;
    dtr->speed = str->speed;
    dtr->level = str->level;
    dtr->pan = str->pan;
    dtr->mute = str->mute;
    dtr->solo = str->solo;
    dtr->rev_send = str->rev_send;
    dtr->del_send = str->del_send;
    for (i = 0; i < SQ_NLANE; i++) dtr->euc[i] = str->euc[i];
    for (i = 0; i < SQ_NSTEP; i++) {
        if (seq_copy_step(dst_pat, dst_trk, (uint8_t)i, src_pat, src_trk, (uint8_t)i) != 0)
            rc = -1;
    }
    return rc;
}

void seq_copy_pat(SeqPat *dst_pat, const SeqPat *src_pat)
{
    if (!dst_pat || !src_pat || dst_pat == src_pat) return;
    copy_bytes(dst_pat, src_pat, (uint32_t)sizeof(*dst_pat));
}

void seq_undo_push(uint8_t pat_idx)
{
    if (pat_idx >= SQ_NPAT) return;
    copy_bytes(&undo_pat, &work.pat[pat_idx], (uint32_t)sizeof(SeqPat));
    undo_idx = pat_idx;
    undo_valid = 1;
}

int seq_undo_pop(void)
{
    SeqPat *cur;
    uint32_t i;
    uint8_t *a, *b;
    if (!undo_valid || undo_idx >= SQ_NPAT) return 0;
    /* Swap in place so a second undo acts as redo with 0 extra SRAM */
    cur = &work.pat[undo_idx];
    a = (uint8_t *)cur;
    b = (uint8_t *)&undo_pat;
    for (i = 0; i < (uint32_t)sizeof(SeqPat); i++) {
        uint8_t t = a[i];
        a[i] = b[i];
        b[i] = t;
    }
    return 1;
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t seq_crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        int b;
        c ^= *p++;
        for (b = 0; b < 8; b++)
            c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1u)));
    }
    return c ^ 0xFFFFFFFFu;
}

/* Rebuild lock free-list & break any malformed/cyclic lock chains in a loaded pattern */
static void pat_repair_locks(SeqPat *pat)
{
    uint8_t used[SQ_NLOCKS];
    int t, s, i;
    zero_bytes(used, (uint32_t)sizeof(used));
    pat->lock_used = 0;
    for (t = 0; t < SQ_NTRK; t++) {
        for (s = 0; s < SQ_NSTEP; s++) {
            uint8_t *link = &pat->trk[t].steps[s].lock_head;
            while (*link != SQ_LOCK_NONE) {
                uint8_t idx = *link;
                if (idx >= SQ_NLOCKS || used[idx]) {
                    *link = SQ_LOCK_NONE;
                    break;
                }
                used[idx] = 1;
                if (pat->locks[idx].val > 127) pat->locks[idx].val = 127;
                pat->lock_used++;
                link = &pat->locks[idx].next;
            }
        }
    }
    pat->lock_free = SQ_LOCK_NONE;
    for (i = SQ_NLOCKS - 1; i >= 0; i--) {
        if (!used[i]) {
            pat->locks[i].next = pat->lock_free;
            pat->lock_free = (uint8_t)i;
        }
    }
}

uint32_t seq_save_blob(uint8_t *out, uint32_t cap)
{
    const SeqSnap *src;
    uint32_t psz = (uint32_t)sizeof(SeqSnap);
    uint32_t crc;
    if (!out || cap < SQ_BLOB_HDR_SIZE + psz)
        return 0u;
    /* Serialize from the immutable active snapshot: never tears live RAM during playback */
    src = seq_live();
    copy_bytes(out + SQ_BLOB_HDR_SIZE, src, psz);
    crc = seq_crc32(out + SQ_BLOB_HDR_SIZE, psz);
    put_u32(out + 0, SQ_PERSIST_MAGIC);
    put_u32(out + 4, SQ_PERSIST_VERSION);
    put_u32(out + 8, psz);
    put_u32(out + 12, crc);
    return SQ_BLOB_HDR_SIZE + psz;
}

int seq_load_blob(const uint8_t *blob, uint32_t size)
{
    uint32_t psz = (uint32_t)sizeof(SeqSnap);
    uint32_t magic, ver, len, want_crc, got_crc;
    int p;
    if (!blob || size != SQ_BLOB_HDR_SIZE + psz)
        return -1;
    magic    = get_u32(blob + 0);
    ver      = get_u32(blob + 4);
    len      = get_u32(blob + 8);
    want_crc = get_u32(blob + 12);
    if (magic != SQ_PERSIST_MAGIC || ver != SQ_PERSIST_VERSION || len != psz)
        return -1;
    got_crc = seq_crc32(blob + SQ_BLOB_HDR_SIZE, psz);
    if (got_crc != want_crc)
        return -1;
    copy_bytes(&work, blob + SQ_BLOB_HDR_SIZE, psz);
    for (p = 0; p < SQ_NPAT; p++)
        pat_repair_locks(&work.pat[p]);
    seq_commit();
    return 0;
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
        zero_bytes(prev_cond_ok, (uint32_t)sizeof(prev_cond_ok));
        zero_bytes(rat_st, (uint32_t)sizeof(rat_st));
        tick_frac = 0.0f;
    } else {
        playing = 0;
        zero_bytes(rat_st, (uint32_t)sizeof(rat_st));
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

static int eval_cond(uint8_t cond, uint8_t trk_idx, uint32_t loop_n)
{
    int ok = 1;
    if (cond == SQC_ALWAYS)
        return 1;
    if (cond == SQC_FILL)
        ok = fill_held != 0;
    else if (cond == SQC_NOT_FILL)
        ok = fill_held == 0;
    else if (cond == SQC_PRE)
        return prev_cond_ok[trk_idx] != 0;
    else if (cond == SQC_NOT_PRE)
        return prev_cond_ok[trk_idx] == 0;
    else if (cond == SQC_FIRST)
        ok = (loop_n == 0u);
    else if (cond == SQC_NOT_FIRST)
        ok = (loop_n > 0u);
    else if (cond >= SQC_PROB_BASE && cond < SQC_PROB_BASE + 100) {
        uint32_t pct = (uint32_t)(cond - SQC_PROB_BASE + 1);
        ok = ((rng_next(&seq_rng) % 100u) < pct);
    } else if (cond >= SQC_RATIO_BASE) {
        uint32_t code = (uint32_t)(cond - SQC_RATIO_BASE);
        uint32_t a = (code >> 3) + 1u;
        uint32_t b = (code & 7u) + 1u;
        ok = ((loop_n % b) == (a - 1u));
    }
    prev_cond_ok[trk_idx] = (uint8_t)ok;
    return ok;
}

static void emit_step(const SeqSnap *sn, uint8_t pat_idx, uint8_t trk_idx, uint8_t step_idx, uint8_t pre,
                      uint32_t loop_n, const SeqStep *stp, seq_fire_fn cb, void *ctx)
{
    SeqFire ev;
    const SeqTrack *tr = &sn->pat[pat_idx].trk[trk_idx];
    if (!eval_cond(stp->cond, trk_idx, loop_n))
        return;
    /* Drum ratchets: schedule remaining (ratchet - 1) retrigs on drum tracks */
    if (tr->is_drum && (stp->flags & SQF_NOTE) && stp->ratchet > 1u) {
        uint32_t per = RAT_TICKS[stp->rat_rate < 3u ? stp->rat_rate : 0u];
        rat_st[trk_idx].rem = (uint8_t)(stp->ratchet - 1u);
        rat_st[trk_idx].idx = 1u;
        rat_st[trk_idx].pat = pat_idx;
        rat_st[trk_idx].step = step_idx;
        rat_st[trk_idx].period = per;
        rat_st[trk_idx].next_tick = master_tick + per;
    } else {
        rat_st[trk_idx].rem = 0u;
    }
    if (!cb) return;
    ev.pat = pat_idx;
    ev.trk = trk_idx;
    ev.step = step_idx;
    ev.prefired = pre;
    ev.slide = (uint8_t)((stp->flags & SQF_SLIDE) != 0);
    ev.ratchet_idx = 0u;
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

        /* Fire any pending drum ratchet retrig due on this tick */
        if (rat_st[t].rem > 0u && rat_st[t].next_tick == master_tick) {
            RatState *rs = &rat_st[t];
            if (cb) {
                SeqFire rev;
                rev.pat = rs->pat;
                rev.trk = t;
                rev.step = rs->step;
                rev.prefired = 0u;
                rev.slide = 0u;
                rev.ratchet_idx = rs->idx;
                rev.master_tick = master_tick;
                rev.st = &sn->pat[rs->pat].trk[t].steps[rs->step];
                cb(&rev, ctx);
            }
            rs->rem--;
            rs->idx++;
            rs->next_tick += rs->period;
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
                emit_step(sn, cur_pat, t, 0u, 0u, pat_loop, stp, cb, ctx);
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
                uint32_t ln = pre ? (pat_loop + 1u) : pat_loop;
                emit_step(sn, cur_pat, t, (uint8_t)s, pre, ln, stp, cb, ctx);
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
                    emit_step(sn, next_pat, t, 0u, 1u, 0u, nst, cb, ctx);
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
