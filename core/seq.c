/* h1 - Phase 3 Elektron Digitakt-style 4x8x64 sequencer (SRAM-budgeted 5-slot
 * atomic pointer-swap pat_pool[5]). SRAM: 12.5 KB (6 x 1,824 B of patterns with the undo copy, and 1,536 B
 * of Euclid settings). */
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

/* Default 8-track template (D3 owner-approved): T1 BONK (drum),
 * T2 KNOT, T3 LAVA, T4 COZY, T5 ORBIT, T6 TIDE, T7 PIP (6 synths), T8 TILT (drum). */
static const uint8_t DEF_INST[SQ_NTRK] = {6, 10, 9, 0, 1, 4, 5, 13};
static const uint8_t DEF_DRUM[SQ_NTRK] = {1, 0, 0, 0, 0, 0, 0, 1};

/* 5-slot atomic pattern pool: 4 immutable active patterns + 1 UI edit slot */
static SeqPat   pat_pool[SQ_NPAT + 1] H1_POOL;
static SeqPat   undo_pat H1_POOL;
static SeqEuc   euc_ui[SQ_NPAT][SQ_NTRK][SQ_NLANE]; /* UI-only, never read by ISR */
static SeqChain chain_buf[2];
static SeqChain chain_work;

static volatile uint8_t pat_slot[SQ_NPAT];  /* active immutable slot per pattern 0..3 */
static uint8_t  work_slot;                  /* current UI edit slot (0..4, != any pat_slot) */
static uint8_t  work_pat;                   /* which pattern work_slot currently mirrors */
static volatile uint8_t pending_pat;        /* 0xFF = none, else 0..3 waiting for ISR swap */
static volatile uint8_t pending_slot;       /* slot to swap into pat_slot[pending_pat] */
static volatile uint8_t chain_active;
static volatile uint8_t chain_pending;
static uint8_t  undo_idx, undo_valid;
static uint32_t edit_gen;

/* Audio-side transport state */
static volatile int playing;
static volatile int fill_held;
static volatile uint8_t queued = SQ_NPAT;    /* the pattern to move to at the end; SQ_NPAT: none */
static uint8_t  cur_pat;
static uint8_t  cur_chain_idx;
static uint8_t  cur_chain_rep;
static uint8_t  chain_entered;
static uint32_t master_tick;
static uint32_t mpos;
static uint32_t pat_loop;
static uint8_t  prefired;
static uint8_t  prefired_next;
static uint8_t  prev_cond_ok[SQ_NTRK];
static uint32_t seq_rng = 0x5EED1234u;
static f32      tick_frac;

typedef struct RatState {
    uint8_t  rem;
    uint8_t  idx;
    uint8_t  pat;
    uint8_t  step;
    uint32_t period;
    uint32_t next_tick;
} RatState;
static RatState rat_st[SQ_NTRK];
static struct {                                  /* (written by the main loop, read by the clock) */
    volatile uint32_t until;
    volatile uint16_t bits;
    volatile uint8_t step;
} skip_st[SQ_NTRK];
static const uint8_t RAT_TICKS[3] = {24, 12, 6};

APART static void zero_bytes(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    while (n--) *p++ = 0;
}

APART static void copy_bytes(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
}

SMALL static void pat_init_defaults(SeqPat *p)
{
    int t, s;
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
        /* Balanced default drum lane volumes (BD=15/100%, SD/toms/rim=13/85%, CP=12/80%, SH/CB=11/70%, CH/OH=10/65%, CR=9/60%):
         * keeps hats/cymbals from choking BD out of the box while remaining 100% adjustable up to 100% via SELECT. */
        static const uint8_t DEF_LVOL[6] = {
            (uint8_t)(15u | (13u << 4)),         /* 0: BD=15 (100%), 1: RM=13 (85%) */
            (uint8_t)(13u | (12u << 4)),         /* 2: SD=13 (85%),  3: CP=12 (80%) */
            (uint8_t)(13u | (13u << 4)),         /* 4: LT=13 (85%),  5: MT=13 (85%) */
            (uint8_t)(10u | (13u << 4)),         /* 6: CH=10 (65%),  7: HT=13 (85%) */
            (uint8_t)(11u | (11u << 4)),         /* 8: SH=11 (70%),  9: CB=11 (70%) */
            (uint8_t)(10u | ( 9u << 4)),         /* 10: OH=10 (65%), 11: CR=9 (60%) */
        };
        for (s = 0; s < 6; s++)
            tr->lvol[s] = tr->is_drum ? DEF_LVOL[s] : 0xFFu;
        for (s = 0; s < SQ_NSTEP; s++)
            tr->step_idx[s] = SQ_STEP_NONE;
    }
    for (s = 0; s < SQ_NACTIVE; s++)
        p->steps[s].ratchet = 1;                 /* (as a sanitized pattern has it: publishing changes nothing) */
    for (s = 0; s < SQ_NACTIVE - 1; s++)
        p->step_next[s] = (uint8_t)(s + 1);
    p->step_next[SQ_NACTIVE - 1] = SQ_STEP_NONE;
    p->step_free = 0;
    p->step_used = 0;

    for (s = 0; s < SQ_NSOUND; s++)
        p->snd[s].key = SQ_SOUND_FREE;

    for (s = 0; s < SQ_NLOCKS - 1; s++)
        p->locks[s].next = (uint8_t)(s + 1);
    p->locks[SQ_NLOCKS - 1].next = SQ_LOCK_NONE;
    p->lock_free = 0;
    p->lock_used = 0;
}

/* The drum machines: their tracks' steps are lanes (lane_mask), every other instrument's are notes */
int seq_inst_is_drum(int inst)
{
    return inst >= 0 && inst < NINST && (insts[inst] == &inst_bonk || insts[inst] == &inst_tilt);
}

/* A track goes from drum to synth or back: its steps keep their rhythm. A lane becomes the note the drum track
 * played it as (60 + lane, the first SQ_NPOLY lanes of a step), a note the lane of its pitch class. Without this
 * the step's bytes would be read the other way (lane bit 0 as MIDI note 0). The lanes' own sounds go. */
SMALL static void steps_convert(SeqPat *pat, int trk, int drum)
{
    SeqTrack *tr = &pat->trk[trk];
    int s, k, n;
    seq_sound_clear(pat, (uint8_t)trk, -1);
    tr->lmute[0] = tr->lmute[1] = 0;
    for (s = 0; s < SQ_NSTEP; s++) {
        SeqStep *stp;
        uint16_t m = 0;
        if (tr->step_idx[s] == SQ_STEP_NONE || tr->step_idx[s] >= SQ_NACTIVE)
            continue;
        stp = &pat->steps[tr->step_idx[s]];
        if (drum) {
            for (k = 0; k < SQ_NPOLY; k++)
                if (stp->d.notes[k])
                    m |= (uint16_t)(1u << ((stp->d.notes[k] - 1u) % 12u));
            for (k = 0; k < SQ_NPOLY; k++)
                stp->d.notes[k] = 0;
            stp->d.lane_mask = m;
        } else {
            m = stp->d.lane_mask;
            for (k = 0; k < SQ_NPOLY; k++)
                stp->d.notes[k] = 0;
            for (k = 0, n = 0; k < SQ_NLANE && n < SQ_NPOLY; k++)
                if (m >> k & 1u)
                    stp->d.notes[n++] = (uint8_t)(60 + k + 1);
            m = stp->d.notes[0];
        }
        if (!m)
            stp->flags &= (uint8_t)~SQF_NOTE;
    }
}

SMALL static void pat_sanitize(SeqPat *pat)
{
    int t, s;
    if (pat->mlen < 1) pat->mlen = 1;
    if (pat->mlen > SQ_NSTEP) pat->mlen = SQ_NSTEP;
    if (pat->swing < 50) pat->swing = 50;
    if (pat->swing > 80) pat->swing = 80;
    if (pat->bpm < 30) pat->bpm = 30;
    if (pat->bpm > 240) pat->bpm = 240;
    for (t = 0; t < SQ_NTRK; t++) {
        SeqTrack *tr = &pat->trk[t];
        if (tr->inst >= NINST) tr->inst = DEF_INST[t];
        if (tr->algo >= NALGO) tr->algo = 0;
        if (tr->is_drum != (uint8_t)seq_inst_is_drum(tr->inst)) {   /* (a song saved when the instrument in this slot
                                                                         * was another: TILT, a drum machine, is FilM now) */
            for (s = 0; s < SQ_NSTEP; s++)
                if (tr->step_idx[s] != SQ_STEP_NONE && tr->step_idx[s] >= SQ_NACTIVE)
                    tr->step_idx[s] = SQ_STEP_NONE;
            tr->is_drum = (uint8_t)seq_inst_is_drum(tr->inst);
            steps_convert(pat, t, tr->is_drum);
        }
        if (tr->len < 1) tr->len = 1;
        if (tr->len > SQ_NSTEP) tr->len = SQ_NSTEP;
        if (tr->speed >= SQ_NSPEED) tr->speed = SQ_SPD_1;
        if (tr->level > 100) tr->level = 100;
        if (tr->pan < -50) tr->pan = -50;
        if (tr->pan > 50) tr->pan = 50;
        if (tr->rev_send > 100) tr->rev_send = 100;
        if (tr->del_send > 100) tr->del_send = 100;
        tr->lmute[1] &= 0x0Fu;
        for (s = 0; s < SQ_NSTEP; s++)
            if (tr->step_idx[s] != SQ_STEP_NONE && tr->step_idx[s] >= SQ_NACTIVE)
                tr->step_idx[s] = SQ_STEP_NONE;
    }
    for (s = 0; s < SQ_NSOUND; s++) {
        SeqSound *sn = &pat->snd[s];
        if (sn->key != SQ_SOUND_FREE && ((sn->key >> 4) >= SQ_NTRK || (sn->key & 15u) > SQ_SOUND_TRACK))
            sn->key = SQ_SOUND_FREE;
        for (t = 0; t < 4; t++)
            if (sn->knob[t] > 100) sn->knob[t] = 100;
    }
    for (s = 0; s < SQ_NACTIVE; s++) {
        SeqStep *stp = &pat->steps[s];
        if (stp->vel > 127) stp->vel = 127;
        if (stp->micro < -23) stp->micro = -23;
        if (stp->micro > 23) stp->micro = 23;
        if (stp->ratchet < 1) stp->ratchet = 1;
        if (stp->ratchet > 8) stp->ratchet = 8;
        if (stp->rat_rate > 2) stp->rat_rate = 2;
    }
}

SMALL static void chain_sanitize(SeqChain *ch)
{
    int i, p;
    if (ch->chain_len > SQ_NCHAIN) ch->chain_len = SQ_NCHAIN;
    if (ch->chain_on > 1u) ch->chain_on = 1u;
    for (i = 0; i < SQ_NCHAIN; i++) {
        uint8_t r = ch->chain_rep[i];
        if (ch->chain[i] >= SQ_NPAT) ch->chain[i] = 0;
        if (r != 1u && r != 2u && r != 4u && r != 8u) ch->chain_rep[i] = 1u;
    }
    if (ch->start_pat >= SQ_NPAT) ch->start_pat = 0;
    if (ch->sc[0] > 40u) ch->sc[0] = 40u;
    if (ch->sc[1] < 1u || ch->sc[1] > 20u) ch->sc[1] = 4u;
    if (ch->sc[2] < 1u || ch->sc[2] > 100u) ch->sc[2] = 11u;
    if (ch->sc[3] > 100u) ch->sc[3] = 100u;
    ch->pat_mfx_set &= 0x0Fu;
    for (p = 0; p < SQ_NPAT; p++) {
        if (ch->pat_mfx[p][0] > 100u) ch->pat_mfx[p][0] = 100u;
        if (ch->pat_mfx[p][1] > 7u)   ch->pat_mfx[p][1] = 7u;
        if (ch->pat_mfx[p][2] > 100u) ch->pat_mfx[p][2] = 100u;
        if (ch->pat_mfx[p][3] > 100u) ch->pat_mfx[p][3] = 100u;
    }
}

static inline void sync_snapshots(void)
{
    uint8_t pp = pending_pat;
    uint8_t cp = chain_pending;
    if (pp < SQ_NPAT) {
        __asm__ volatile ("" ::: "memory");
        pat_slot[pp] = pending_slot;
        pending_pat = 0xFFu;
    }
    if (cp != chain_active) {
        __asm__ volatile ("" ::: "memory");
        chain_active = cp;
    }
}

static uint8_t song_dirty;

SMALL void seq_init(void)
{
    int p, t, l;
    playing = 0;
    fill_held = 0;
    __asm__ volatile ("" ::: "memory");
    for (p = 0; p < SQ_NPAT; p++) {
        pat_init_defaults(&pat_pool[p]);
        pat_slot[p] = (uint8_t)p;
    }
    copy_bytes(&pat_pool[SQ_NPAT], &pat_pool[0], (uint32_t)sizeof(SeqPat));
    work_slot = SQ_NPAT;
    work_pat = 0;
    pending_pat = 0xFFu;
    pending_slot = 0;

    for (p = 0; p < SQ_NPAT; p++)
        for (t = 0; t < SQ_NTRK; t++)
            for (l = 0; l < SQ_NLANE; l++) {
                euc_ui[p][t][l].pulses = 0;
                euc_ui[p][t][l].steps = 16;
                euc_ui[p][t][l].rot = 0;
                euc_ui[p][t][l].prob = 100;
            }

    zero_bytes(&chain_work, (uint32_t)sizeof(chain_work));
    chain_work.sc[0] = 20u;                      /* -20 dB, 4:1, 110 ms (swells back on 120 BPM offbeat), off */
    chain_work.sc[1] = 4u;
    chain_work.sc[2] = 11u;
    copy_bytes(&chain_buf[0], &chain_work, (uint32_t)sizeof(chain_work));
    copy_bytes(&chain_buf[1], &chain_work, (uint32_t)sizeof(chain_work));
    chain_active = 0;
    chain_pending = 0;
    undo_valid = 0;
    undo_idx = 0;
    song_dirty = 0;

    playing = 0;
    fill_held = 0;
    cur_pat = 0;
    queued = SQ_NPAT;
    cur_chain_idx = 0;
    cur_chain_rep = 0;
    chain_entered = 0;
    master_tick = 0;
    mpos = 0;
    pat_loop = 0;
    prefired = 0;
    prefired_next = 0;
    zero_bytes(prev_cond_ok, (uint32_t)sizeof(prev_cond_ok));
    zero_bytes(rat_st, (uint32_t)sizeof(rat_st));
    zero_bytes(skip_st, (uint32_t)sizeof(skip_st));
    seq_rng = 0x5EED1234u;
    tick_frac = 0.0f;
    edit_gen++;
}

SMALL void seq_seed_rng(uint32_t seed) { seq_rng = seed ? seed : 0x5EED1234u; }

SMALL SeqPat *seq_edit_pat(uint8_t pat_idx)
{
    if (pat_idx >= SQ_NPAT) pat_idx = 0;
    if (work_pat != pat_idx) {
        copy_bytes(&pat_pool[work_slot], &pat_pool[pat_slot[pat_idx]], (uint32_t)sizeof(SeqPat));
        work_pat = pat_idx;
    }
    return &pat_pool[work_slot];
}

/* Publishing assumes the main loop and the audio interrupt share core 1: the interrupt cannot be preempted and
 * keeps no pointer into a pattern between blocks, so the old slot is free the moment the slot number is swapped.
 * The second core only renders voices and must never call into the sequencer (there is no core number to assert
 * on in plat.h). */
SMALL void seq_commit_pat(uint8_t pat_idx)
{
    uint8_t old_slot;
    if (pat_idx >= SQ_NPAT) return;
    edit_gen++;
    song_dirty = 1;
    pat_sanitize(&pat_pool[work_slot]);
    old_slot = pat_slot[pat_idx];
    if (!playing) {
        __asm__ volatile ("" ::: "memory");
        pat_slot[pat_idx] = work_slot;
        work_slot = old_slot;
        copy_bytes(&pat_pool[work_slot], &pat_pool[pat_slot[pat_idx]], (uint32_t)sizeof(SeqPat));
        work_pat = pat_idx;
    } else {
        pending_slot = work_slot;
        __asm__ volatile ("" ::: "memory");
        pending_pat = pat_idx;
        /* In host/single-threaded or immediate swap, sync now if ISR hasn't */
        sync_snapshots();
        work_slot = old_slot;
        copy_bytes(&pat_pool[work_slot], &pat_pool[pat_slot[pat_idx]], (uint32_t)sizeof(SeqPat));
        work_pat = pat_idx;
    }
}

const SeqPat *seq_live_pat(uint8_t pat_idx)
{
    if (pat_idx >= SQ_NPAT) pat_idx = 0;
    return &pat_pool[pat_slot[pat_idx]];
}

SMALL SeqChain *seq_chain_work(void) { return &chain_work; }

SMALL void seq_chain_commit(void)
{
    uint8_t next = (uint8_t)(chain_active ^ 1u);
    chain_sanitize(&chain_work);
    song_dirty = 1;
    copy_bytes(&chain_buf[next], &chain_work, (uint32_t)sizeof(chain_work));
    __asm__ volatile ("" ::: "memory");
    chain_pending = next;
    if (!playing) sync_snapshots();
}

const SeqChain *seq_chain_live(void) { return &chain_buf[chain_active]; }

const SeqStep *seq_step_get(const SeqPat *pat, uint8_t trk, uint8_t step)
{
    uint8_t idx;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return 0;
    idx = pat->trk[trk].step_idx[step];
    if (idx == SQ_STEP_NONE || idx >= SQ_NACTIVE) return 0;
    return &pat->steps[idx];
}

static uint8_t full_count;
SMALL uint8_t seq_full_count(void) { return full_count; }

SMALL SeqStep *seq_step_get_mut(SeqPat *pat, uint8_t trk, uint8_t step)
{
    uint8_t idx;
    SeqStep *stp;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return 0;
    idx = pat->trk[trk].step_idx[step];
    if (idx != SQ_STEP_NONE && idx < SQ_NACTIVE)
        return &pat->steps[idx];
    if (pat->step_free == SQ_STEP_NONE || pat->step_free >= SQ_NACTIVE) {
        full_count++;
        return 0; /* STEPS FULL */
    }
    idx = pat->step_free;
    pat->step_free = pat->step_next[idx];
    pat->step_next[idx] = SQ_STEP_NONE;
    pat->step_used++;
    pat->trk[trk].step_idx[step] = idx;
    stp = &pat->steps[idx];
    zero_bytes(stp, (uint32_t)sizeof(*stp));
    stp->vel = 127;
    stp->len = 4;
    stp->ratchet = 1;
    stp->lock_head = SQ_LOCK_NONE;
    return stp;
}

SMALL void seq_track_set_inst(SeqPat *pat, uint8_t trk, uint8_t inst, uint8_t algo)
{
    SeqTrack *tr;
    if (!pat || trk >= SQ_NTRK || inst >= NINST) return;
    tr = &pat->trk[trk];
    if (tr->inst != inst) {                      /* another instrument's knobs are not these: its own sounds and */
        int s;                                   /* locks go (another algorithm keeps the same knobs, and both) */
        tr->lmute[0] = tr->lmute[1] = 0;
        seq_sound_clear(pat, trk, -1);
        for (s = 0; s < SQ_NSTEP; s++) {
            const SeqStep *stp = seq_step_get(pat, trk, (uint8_t)s);
            if (stp) {
                seq_step_clear_locks(pat, trk, (uint8_t)s);
                if (!(stp->flags & SQF_NOTE))
                    seq_step_clear(pat, trk, (uint8_t)s);
            }
        }
    }
    if (tr->is_drum != (uint8_t)seq_inst_is_drum(inst))
        steps_convert(pat, trk, seq_inst_is_drum(inst));
    tr->inst = inst;
    tr->algo = algo < NALGOS(inst) ? algo : 0;
    tr->is_drum = (uint8_t)seq_inst_is_drum(inst);
}

static SeqSound *sound_find(const SeqPat *pat, unsigned key)
{
    int i;
    for (i = 0; i < SQ_NSOUND; i++)
        if (pat->snd[i].key == key)
            return (SeqSound *)&pat->snd[i];
    return 0;
}

const uint8_t *seq_sound_get(const SeqPat *pat, uint8_t trk, uint8_t lane)
{
    const SeqSound *s = pat && trk < SQ_NTRK ? sound_find(pat, (unsigned)trk << 4 | lane) : 0;
    return s ? s->knob : 0;
}

SMALL uint8_t *seq_sound_mut(SeqPat *pat, uint8_t trk, uint8_t lane, const uint8_t init[4])
{
    unsigned key = (unsigned)trk << 4 | lane;
    SeqSound *s;
    int i;
    if (!pat || trk >= SQ_NTRK || lane > SQ_SOUND_TRACK)
        return 0;
    s = sound_find(pat, key);
    if (!s) {
        s = sound_find(pat, SQ_SOUND_FREE);
        if (!s)
            return 0;
        s->key = (uint8_t)key;
        for (i = 0; i < 4; i++)
            s->knob[i] = init[i];
    }
    return s->knob;
}

SMALL void seq_sound_clear(SeqPat *pat, uint8_t trk, int lane)
{
    int i;
    for (i = 0; pat && i < SQ_NSOUND; i++)
        if (pat->snd[i].key != SQ_SOUND_FREE && (pat->snd[i].key >> 4) == trk &&
            (lane < 0 || (pat->snd[i].key & 15) == lane))
            pat->snd[i].key = SQ_SOUND_FREE;
}

SMALL int seq_lock_set(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t val)
{
    SeqStep *stp;
    uint8_t cur, idx;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return -1;
    stp = seq_step_get_mut(pat, trk, step);
    if (!stp) return -1;
    for (cur = stp->lock_head; cur != SQ_LOCK_NONE && cur < SQ_NLOCKS; cur = pat->locks[cur].next) {
        if (pat->locks[cur].param == param) {
            pat->locks[cur].val = val > 127 ? 127 : val;
            return 0;
        }
    }
    if (pat->lock_free == SQ_LOCK_NONE || pat->lock_free >= SQ_NLOCKS)
        return -1;
    idx = pat->lock_free;
    pat->lock_free = pat->locks[idx].next;
    pat->locks[idx].param = param;
    pat->locks[idx].val = val > 127 ? 127 : val;
    pat->locks[idx].next = stp->lock_head;
    stp->lock_head = idx;
    pat->lock_used++;
    return 0;
}

SMALL int seq_lock_get(const SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t *out_val)
{
    const SeqStep *stp = seq_step_get(pat, trk, step);
    uint8_t cur;
    if (!stp) return 0;
    for (cur = stp->lock_head; cur != SQ_LOCK_NONE && cur < SQ_NLOCKS; cur = pat->locks[cur].next) {
        if (pat->locks[cur].param == param) {
            if (out_val) *out_val = pat->locks[cur].val;
            return 1;
        }
    }
    return 0;
}

SMALL int seq_lock_del(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param)
{
    uint8_t sidx, cur, prev = SQ_LOCK_NONE;
    SeqStep *stp;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return 0;
    sidx = pat->trk[trk].step_idx[step];
    if (sidx == SQ_STEP_NONE || sidx >= SQ_NACTIVE) return 0;
    stp = &pat->steps[sidx];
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

SMALL void seq_step_clear_locks(SeqPat *pat, uint8_t trk, uint8_t step)
{
    uint8_t sidx, cur, nxt;
    SeqStep *stp;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return;
    sidx = pat->trk[trk].step_idx[step];
    if (sidx == SQ_STEP_NONE || sidx >= SQ_NACTIVE) return;
    stp = &pat->steps[sidx];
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

SMALL void seq_step_clear(SeqPat *pat, uint8_t trk, uint8_t step)
{
    uint8_t sidx;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return;
    sidx = pat->trk[trk].step_idx[step];
    if (sidx == SQ_STEP_NONE || sidx >= SQ_NACTIVE) return;
    seq_step_clear_locks(pat, trk, step);
    pat->trk[trk].step_idx[step] = SQ_STEP_NONE;
    pat->step_next[sidx] = pat->step_free;
    pat->step_free = sidx;
    if (pat->step_used > 0) pat->step_used--;
}

SMALL uint64_t seq_euclid_mask(uint8_t pulses, uint8_t steps, uint8_t rot)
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

SMALL int seq_euclid_has_existing(const SeqPat *pat, uint8_t trk, uint8_t lane)
{
    const SeqTrack *tr;
    uint16_t bit;
    int s;
    if (!pat || trk >= SQ_NTRK) return 0;
    tr = &pat->trk[trk];
    if (tr->is_drum) {
        if (lane >= SQ_NLANE) return 0;
        bit = (uint16_t)(1u << lane);
        for (s = 0; s < SQ_NSTEP; s++) {
            const SeqStep *stp = seq_step_get(pat, trk, (uint8_t)s);
            if (stp && (stp->flags & SQF_NOTE) && (stp->d.lane_mask & bit))
                return 1;
        }
        return 0;
    }
    for (s = 0; s < SQ_NSTEP; s++) {
        const SeqStep *stp = seq_step_get(pat, trk, (uint8_t)s);
        if (stp && (stp->flags & SQF_NOTE))
            return 1;
    }
    return 0;
}

SMALL const SeqEuc *seq_euclid_state(uint8_t pat_idx, uint8_t trk, uint8_t lane)
{
    if (pat_idx >= SQ_NPAT || trk >= SQ_NTRK || lane >= SQ_NLANE) return 0;
    return &euc_ui[pat_idx][trk][lane];
}

SMALL void seq_euclid_apply(SeqPat *pat, uint8_t pat_idx, uint8_t trk, uint8_t lane,
                      uint8_t pulses, uint8_t steps, uint8_t rot, uint8_t prob,
                      uint8_t note)
{
    SeqTrack *tr;
    uint64_t mask;
    int s;
    if (!pat || pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return;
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
        euc_ui[pat_idx][trk][lane].pulses = pulses;
        euc_ui[pat_idx][trk][lane].steps = steps;
        euc_ui[pat_idx][trk][lane].rot = rot;
        euc_ui[pat_idx][trk][lane].prob = prob;
        for (s = 0; s < SQ_NSTEP; s++) {
            int hit = (s < steps) && (((mask >> s) & 1ull) != 0ull);
            if (hit) {
                SeqStep *stp = seq_step_get_mut(pat, trk, (uint8_t)s);
                uint16_t had_other;
                if (!stp) continue;
                had_other = (uint16_t)(stp->d.lane_mask & (uint16_t)~bit);
                stp->d.lane_mask |= bit;
                stp->flags |= SQF_NOTE;
                if (!had_other)
                    stp->cond = prob < 100u ? SQC_PROB(prob) : SQC_ALWAYS;
            } else {
                uint8_t sidx = tr->step_idx[s];
                if (sidx != SQ_STEP_NONE && sidx < SQ_NACTIVE) {
                    SeqStep *stp = &pat->steps[sidx];
                    stp->d.lane_mask &= (uint16_t)~bit;
                    if (stp->d.lane_mask == 0u) {
                        stp->flags &= (uint8_t)~SQF_NOTE;
                        if (!(stp->flags & SQF_LOCK))
                            seq_step_clear(pat, trk, (uint8_t)s);
                    }
                }
            }
        }
    } else {
        /* What the last Euclid laid here and this one covers goes; lock-only steps stay, and so does anything
         * entered past both lengths */
        int own = euc_ui[pat_idx][trk][0].pulses ? euc_ui[pat_idx][trk][0].steps : 0;
        if (steps > own) own = steps;
        euc_ui[pat_idx][trk][0].pulses = pulses;
        euc_ui[pat_idx][trk][0].steps = steps;
        euc_ui[pat_idx][trk][0].rot = rot;
        euc_ui[pat_idx][trk][0].prob = prob;
        for (s = 0; s < own; s++) {
            const SeqStep *cur = seq_step_get(pat, trk, (uint8_t)s);
            if (!cur || (cur->flags & SQF_NOTE) || !(cur->flags & SQF_LOCK))
                seq_step_clear(pat, trk, (uint8_t)s);
            if (s < steps && (((mask >> s) & 1ull) != 0ull)) {
                SeqStep *stp = seq_step_get_mut(pat, trk, (uint8_t)s);
                if (!stp) continue;
                stp->flags = SQF_NOTE;
                stp->d.notes[1] = stp->d.notes[2] = stp->d.notes[3] = 0;
                stp->d.notes[0] = (uint8_t)((note < 128u ? note : 60u) + 1u);
                stp->vel = 127;
                stp->len = 4;
                stp->cond = prob < 100u ? SQC_PROB(prob) : SQC_ALWAYS;
            }
        }
    }
}

SMALL void seq_chain_clear(SeqChain *ch, uint8_t pat_idx)
{
    int i;
    if (!ch) return;
    ch->chain_len = 0;
    ch->chain_on = 0;
    for (i = 0; i < SQ_NCHAIN; i++)
        ch->chain_rep[i] = 1u;
    ch->start_pat = pat_idx < SQ_NPAT ? pat_idx : 0;
}

SMALL int seq_chain_push(SeqChain *ch, uint8_t pat_idx)
{
    if (!ch || pat_idx >= SQ_NPAT || ch->chain_len >= SQ_NCHAIN) return -1;
    ch->chain[ch->chain_len] = pat_idx;
    ch->chain_rep[ch->chain_len] = 1u;
    ch->chain_len++;
    ch->chain_on = 1u;
    return 0;
}

SMALL int seq_chain_pop(SeqChain *ch)
{
    if (!ch || ch->chain_len == 0) return -1;
    ch->chain_len--;
    ch->chain_rep[ch->chain_len] = 1u;
    if (ch->chain_len == 0) ch->chain_on = 0;
    return 0;
}

SMALL int seq_pat_has_notes(uint8_t pat_idx)
{
    const SeqPat *pat = seq_live_pat(pat_idx);
    int t, s;
    for (t = 0; t < SQ_NTRK; t++)
        for (s = 0; s < SQ_NSTEP; s++) {
            const SeqStep *stp = seq_step_get(pat, (uint8_t)t, (uint8_t)s);
            if (stp && (stp->flags & SQF_NOTE))
                return 1;
        }
    return 0;
}

SMALL int seq_copy_step(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_step,
                  const SeqPat *src_pat, uint8_t src_trk, uint8_t src_step)
{
    const SeqStep *sstp;
    SeqStep tmp, *dstp;
    uint8_t cur;
    int rc = 0;
    if (!dst_pat || !src_pat || dst_trk >= SQ_NTRK || src_trk >= SQ_NTRK ||
        dst_step >= SQ_NSTEP || src_step >= SQ_NSTEP)
        return -1;
    if (dst_pat == src_pat && dst_trk == src_trk && dst_step == src_step)
        return 0;
    sstp = seq_step_get(src_pat, src_trk, src_step);
    if (!sstp) {
        seq_step_clear(dst_pat, dst_trk, dst_step);
        return 0;
    }
    tmp = *sstp;
    cur = tmp.lock_head;
    seq_step_clear(dst_pat, dst_trk, dst_step);
    dstp = seq_step_get_mut(dst_pat, dst_trk, dst_step);
    if (!dstp) return -1;
    tmp.lock_head = SQ_LOCK_NONE;
    *dstp = tmp;
    while (cur != SQ_LOCK_NONE && cur < SQ_NLOCKS) {
        if (seq_lock_set(dst_pat, dst_trk, dst_step, src_pat->locks[cur].param, src_pat->locks[cur].val) != 0)
            rc = -1;
        cur = src_pat->locks[cur].next;
    }
    return rc;
}

SMALL int seq_copy_page(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_page,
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

SMALL int seq_copy_track(SeqPat *dst_pat, uint8_t dst_trk,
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
    dtr->lmute[0] = str->lmute[0];
    dtr->lmute[1] = str->lmute[1];
    for (i = 0; i < 6; i++)
        dtr->lvol[i] = str->lvol[i];
    seq_sound_clear(dst_pat, dst_trk, -1);
    for (i = 0; i < SQ_NSOUND; i++) {
        const SeqSound *s = &src_pat->snd[i];
        if (s->key != SQ_SOUND_FREE && (s->key >> 4) == src_trk) {
            uint8_t *k = seq_sound_mut(dst_pat, dst_trk, (uint8_t)(s->key & 15u), s->knob);
            if (!k)
                rc = -1;
        }
    }
    for (i = 0; i < SQ_NSTEP; i++) {
        if (seq_copy_step(dst_pat, dst_trk, (uint8_t)i, src_pat, src_trk, (uint8_t)i) != 0)
            rc = -1;
    }
    return rc;
}

SMALL void seq_copy_pat(SeqPat *dst_pat, const SeqPat *src_pat)
{
    if (!dst_pat || !src_pat || dst_pat == src_pat) return;
    copy_bytes(dst_pat, src_pat, (uint32_t)sizeof(*dst_pat));
}

SMALL void seq_undo_push(uint8_t pat_idx)
{
    SeqPat *p = seq_edit_pat(pat_idx);
    copy_bytes(&undo_pat, p, (uint32_t)sizeof(SeqPat));
    undo_idx = pat_idx < SQ_NPAT ? pat_idx : 0;
    undo_valid = 1;
}

SMALL int seq_undo_pat(void) { return undo_valid ? (int)undo_idx : -1; }
SMALL uint32_t seq_edit_gen(void) { return edit_gen; }

SMALL int seq_undo_pop(uint8_t pat_idx)
{
    SeqPat *cur;
    uint32_t i;
    uint8_t *a, *b;
    if (!undo_valid || undo_idx != pat_idx || pat_idx >= SQ_NPAT) return 0;
    cur = seq_edit_pat(pat_idx);
    a = (uint8_t *)cur;
    b = (uint8_t *)&undo_pat;
    for (i = 0; i < (uint32_t)sizeof(SeqPat); i++) {
        uint8_t t = a[i];
        a[i] = b[i];
        b[i] = t;
    }
    seq_commit_pat(pat_idx);                     /* (what is restored is what plays) */
    return 1;
}

SMALL static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

SMALL static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

SMALL static uint32_t seq_crc32(uint32_t c, const uint8_t *p, uint32_t n)   /* c: ~0 to start, ~ of it at the end */
{
    while (n--) {
        int b;
        c ^= *p++;
        for (b = 0; b < 8; b++)
            c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1u)));
    }
    return c;
}

/* ---- saved songs (seq.h) -----------------------------------------------------------------
 * A part: magic, version 8, the part's number, the payload's length, the generation, the CRC-32 of those twelve
 * bytes and the payload; then the payload. Part 0: TEMPO, echo/reverb (5), chain length, start, chain, sidechain,
 * patterns A and B. Part 1: patterns C and D. A pattern: mlen, swing, eight tracks of 13 bytes; its sounds (a count,
 * 5 bytes each); its Euclid generators with pulses (a count, 5 each, 16 at most); its steps (a count; each the
 * track, the step, 11 bytes of the step and its locks: a count, 2 bytes each). The worst case of a part is checked
 * below to fit. */
#define SONG_HDR 16u
#define SONG_EUC 16
#define SONG_TRK_V8 13
#define SONG_TRK 19                              /* v9: 13 base bytes + 6 bytes packed lvol[6] */
#define SONG_STEP 14
#define SONG_PAT_MAX (2 + SQ_NTRK * SONG_TRK + 1 + SQ_NSOUND * 5 + 1 + SONG_EUC * 5 + 1 + SQ_NACTIVE * SONG_STEP + SQ_NLOCKS * 2)
#define SONG_TOP 28
#define SONG_TOP_V10_EXTRA 34                    /* chain_on(1) + chain_rep[16] + pat_mfx_set(1) + pat_mfx[4][4] */
typedef char a_song_part_fits[SONG_HDR + SONG_TOP + SONG_TOP_V10_EXTRA + 2 * SONG_PAT_MAX <= SQ_PART_MAX ? 1 : -1];

static seq_read_fn song_rd;
static seq_write_fn song_wr;
static uint8_t *song_buf;

void seq_store_io(seq_read_fn rd, seq_write_fn wr, uint8_t *buf)
{
    song_rd = rd;
    song_wr = wr;
    song_buf = buf;
}

SMALL static uint8_t *enc_pat(uint8_t *d, int p)
{
    const SeqPat *pat = seq_live_pat((uint8_t)p);
    uint8_t *count;
    int t, s, i, n;
    *d++ = pat->mlen;
    *d++ = pat->swing;
    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        *d++ = tr->inst;      *d++ = tr->algo;     *d++ = tr->is_drum;  *d++ = tr->len;
        *d++ = tr->speed;     *d++ = tr->level;    *d++ = (uint8_t)tr->pan;
        *d++ = tr->mute;      *d++ = tr->solo;     *d++ = tr->rev_send; *d++ = tr->del_send;
        *d++ = tr->lmute[0];  *d++ = tr->lmute[1];
        for (s = 0; s < 6; s++)
            *d++ = tr->lvol[s];
    }
    count = d++;
    for (i = 0, n = 0; i < SQ_NSOUND; i++)
        if (pat->snd[i].key != SQ_SOUND_FREE) {
            *d++ = pat->snd[i].key;
            for (s = 0; s < 4; s++)
                *d++ = pat->snd[i].knob[s];
            n++;
        }
    *count = (uint8_t)n;
    count = d++;
    for (i = 0, n = 0; i < SQ_NTRK * SQ_NLANE && n < SONG_EUC; i++) {
        const SeqEuc *e = &euc_ui[p][i / SQ_NLANE][i % SQ_NLANE];
        if (e->pulses) {
            *d++ = (uint8_t)((i / SQ_NLANE) << 4 | (i % SQ_NLANE));
            *d++ = e->pulses;  *d++ = e->steps;  *d++ = e->rot;  *d++ = e->prob;
            n++;
        }
    }
    *count = (uint8_t)n;
    count = d++;
    for (i = 0, n = 0; i < SQ_NTRK * SQ_NSTEP; i++) {
        const SeqStep *stp = seq_step_get(pat, (uint8_t)(i / SQ_NSTEP), (uint8_t)(i % SQ_NSTEP));
        uint8_t *nl, l;
        if (!stp)
            continue;
        *d++ = (uint8_t)(i / SQ_NSTEP);
        *d++ = (uint8_t)(i % SQ_NSTEP);
        *d++ = stp->flags;
        for (s = 0; s < SQ_NPOLY; s++)
            *d++ = stp->d.notes[s];
        *d++ = stp->vel;   *d++ = stp->len;      *d++ = (uint8_t)stp->micro;
        *d++ = stp->cond;  *d++ = stp->ratchet;  *d++ = stp->rat_rate;
        nl = d++;
        *nl = 0;
        for (l = stp->lock_head; l < SQ_NLOCKS && *nl < SQ_NLOCKS; l = pat->locks[l].next) {
            *d++ = pat->locks[l].param;
            *d++ = pat->locks[l].val;
            ++*nl;
        }
        n++;
    }
    *count = (uint8_t)n;
    return d;
}

/* One pattern read from d (not past end): checked, and with apply also built. NULL: not a pattern */
SMALL static const uint8_t *dec_pat(const uint8_t *d, const uint8_t *end, int p, int apply, int ver)
{
    SeqPat *pat = 0;
    int t, i, n, k, locks = 0, trk_sz = ver >= 9 ? SONG_TRK : SONG_TRK_V8;
    if (end - d < 2 + SQ_NTRK * trk_sz + 1)
        return 0;
    if (apply) {
        pat = seq_edit_pat((uint8_t)p);
        pat_init_defaults(pat);
        pat->mlen = d[0];
        pat->swing = d[1];
        for (i = 0; i < SQ_NTRK * SQ_NLANE; i++) {
            SeqEuc *e = &euc_ui[p][i / SQ_NLANE][i % SQ_NLANE];
            e->pulses = 0;  e->steps = 16;  e->rot = 0;  e->prob = 100;
        }
    }
    d += 2;
    for (t = 0; t < SQ_NTRK; t++, d += trk_sz) {
        SeqTrack *tr;
        if (!apply)
            continue;
        tr = &pat->trk[t];                       /* (out of range: put right by seq_commit_pat) */
        tr->inst = d[0];      tr->algo = d[1];     tr->is_drum = d[2] != 0;   tr->len = d[3];
        if (ver <= 10) {                         /* pre-BARD-removal: 12=BARD->8(TWANG,0), 13=TURBO->12, 14=TILT->13 */
            if (tr->inst == 12u) { tr->inst = 8u; tr->algo = 0u; }
            else if (tr->inst > 12u) tr->inst--;
        }
        tr->speed = d[4];     tr->level = d[5];    tr->pan = (int8_t)d[6];
        tr->mute = d[7] != 0; tr->solo = d[8] != 0; tr->rev_send = d[9];      tr->del_send = d[10];
        tr->lmute[0] = d[11]; tr->lmute[1] = d[12];
        if (ver >= 9)
            for (k = 0; k < 6; k++) tr->lvol[k] = d[13 + k];
    }
    n = *d++;
    if (n > SQ_NSOUND || end - d < n * 5 + 1)
        return 0;
    for (i = 0; i < n; i++, d += 5) {
        if ((d[0] >> 4) >= SQ_NTRK || (d[0] & 15u) > SQ_SOUND_TRACK)
            return 0;
        if (apply) {
            pat->snd[i].key = d[0];
            for (k = 0; k < 4; k++)
                pat->snd[i].knob[k] = d[k + 1];
        }
    }
    n = *d++;
    if (n > SONG_EUC || end - d < n * 5 + 1)
        return 0;
    for (i = 0; i < n; i++, d += 5) {
        if ((d[0] >> 4) >= SQ_NTRK || (d[0] & 15u) >= SQ_NLANE || d[1] > SQ_NSTEP || d[2] < 1 || d[2] > SQ_NSTEP ||
            d[3] >= SQ_NSTEP || d[4] > 100)
            return 0;
        if (apply) {
            SeqEuc *e = &euc_ui[p][d[0] >> 4][d[0] & 15u];
            e->pulses = d[1];  e->steps = d[2];  e->rot = d[3];  e->prob = d[4];
        }
    }
    n = *d++;
    if (n > SQ_NACTIVE)
        return 0;
    for (i = 0; i < n; i++) {
        int nl;
        if (end - d < SONG_STEP || d[0] >= SQ_NTRK || d[1] >= SQ_NSTEP)
            return 0;
        nl = d[13];
        locks += nl;
        if (locks > SQ_NLOCKS || end - d < SONG_STEP + nl * 2)
            return 0;
        if (apply) {
            SeqStep *stp = seq_step_get_mut(pat, d[0], d[1]);
            if (!stp)
                return 0;
            stp->flags = d[2] & (SQF_NOTE | SQF_LOCK | SQF_SLIDE);
            for (k = 0; k < SQ_NPOLY; k++)
                stp->d.notes[k] = d[3 + k];
            stp->vel = d[7];
            stp->len = (uint8_t)iclamp(d[8], 1, 64);
            stp->micro = (int8_t)d[9];
            stp->cond = d[10];
            stp->ratchet = d[11];
            stp->rat_rate = d[12];
            for (k = 0; k < nl; k++)
                seq_lock_set(pat, d[0], d[1], d[SONG_STEP + k * 2], d[SONG_STEP + k * 2 + 1]);
        }
        d += SONG_STEP + nl * 2;
    }
    if (apply)
        seq_commit_pat((uint8_t)p);
    return d;
}

/* The part in song_buf (len bytes of it): 1 when all of it is good. With apply, taken */
SMALL static int song_part(int len, int part, int apply)
{
    const uint8_t *b = song_buf, *d, *end;
    uint32_t n;
    int i;
    if (len < (int)SONG_HDR || len > (int)SQ_PART_MAX || get_u32(b) != SQ_SONG_MAGIC || (b[4] < 8 || b[4] > 11) || b[5] != part)
        return 0;
    n = (uint32_t)b[6] | (uint32_t)b[7] << 8;
    if ((uint32_t)len != SONG_HDR + n || get_u32(b + 12) != ~seq_crc32(seq_crc32(~0u, b, 12), b + SONG_HDR, n))
        return 0;
    d = b + SONG_HDR;
    end = d + n;
    if (part == 0) {
        int extra = (b[4] >= 10) ? (1 + SQ_NCHAIN + 1 + SQ_NPAT * 4) : 0;
        if (end - d < SONG_TOP + extra || d[6] > SQ_NCHAIN)
            return 0;
        if (apply) {
            int p, k;
            st.glo[0] = (uint8_t)iclamp(d[0], 40, 240);
            eng_master_put(d + 1);
            chain_work.chain_len = d[6];
            chain_work.start_pat = d[7];
            for (i = 0; i < SQ_NCHAIN; i++) {
                chain_work.chain[i] = d[8 + i];
                chain_work.chain_rep[i] = 1u;
            }
            for (i = 0; i < 4; i++)
                chain_work.sc[i] = d[24 + i];
            if (b[4] >= 10) {
                const uint8_t *ex = d + SONG_TOP;
                chain_work.chain_on = ex[0];
                for (i = 0; i < SQ_NCHAIN; i++)
                    chain_work.chain_rep[i] = ex[1 + i];
                chain_work.pat_mfx_set = ex[1 + SQ_NCHAIN];
                for (p = 0; p < SQ_NPAT; p++)
                    for (k = 0; k < 4; k++)
                        chain_work.pat_mfx[p][k] = ex[2 + SQ_NCHAIN + p * 4 + k];
            } else {
                chain_work.chain_on = (uint8_t)(chain_work.chain_len > 0);
                chain_work.pat_mfx_set = 0;
            }
            seq_chain_commit();
        }
        d += SONG_TOP + extra;
    }
    for (i = 0; i < 2; i++)
        if (!(d = dec_pat(d, end, part * 2 + i, apply, b[4])))
            return 0;
    return d == end;
}

SMALL static int song_read(int slot, int bank, int part)
{
    return song_rd ? song_rd((uint32_t)(slot * 4 + bank * 2 + part), song_buf, SQ_PART_MAX) : -1;
}

/* a bank's generation when both its parts are good and of one save; else 0 */
SMALL static uint32_t song_bank(int slot, int bank)
{
    uint32_t gen = 0;
    int part;
    for (part = 0; part < 2; part++) {
        if (!song_part(song_read(slot, bank, part), part, 0) || (part && get_u32(song_buf + 8) != gen))
            return 0;
        gen = get_u32(song_buf + 8);
    }
    return gen;
}

SMALL static int song_best(int slot, uint32_t *gen)     /* the bank that holds the slot's song, -1 none */
{
    uint32_t a = song_bank(slot, 0), b = song_bank(slot, 1);
    *gen = b > a ? b : a;
    return !*gen ? -1 : b > a;
}

SMALL uint32_t seq_song_gen(int slot)
{
    uint32_t gen;
    song_best(slot, &gen);
    return gen;
}

typedef char a_slot_has_its_objects[SQ_STORE_OBJS == SQ_NSLOTS * 4u ? 1 : -1];

SMALL int seq_song_save(int slot)
{
    uint32_t gen = 0, g;
    int i, bank, part;
    if (!song_wr || slot < 0 || slot >= (int)SQ_NSLOTS || playing)
        return -1;
    bank = song_best(slot, &g) == 0;             /* not the bank the slot's song is in */
    for (i = 0; i < (int)SQ_STORE_OBJS; i++)     /* one past every part that checks out (junk is not counted) */
        if (song_part(song_rd((uint32_t)i, song_buf, SQ_PART_MAX), i & 1, 0) && get_u32(song_buf + 8) > gen)
            gen = get_u32(song_buf + 8);
    gen++;
    for (part = 0; part < 2; part++) {
        uint8_t *d = song_buf + SONG_HDR;
        uint32_t n;
        if (part == 0) {
            const SeqChain *ch = seq_chain_live();
            int p, k;
            *d++ = st.glo[0];
            eng_master_get(d);
            d += 5;
            *d++ = ch->chain_len;
            *d++ = ch->start_pat;
            for (i = 0; i < SQ_NCHAIN; i++)
                *d++ = ch->chain[i];
            for (i = 0; i < 4; i++)
                *d++ = chain_work.sc[i];
            *d++ = ch->chain_on;
            for (i = 0; i < SQ_NCHAIN; i++)
                *d++ = ch->chain_rep[i] ? ch->chain_rep[i] : 1u;
            *d++ = ch->pat_mfx_set;
            for (p = 0; p < SQ_NPAT; p++)
                for (k = 0; k < 4; k++)
                    *d++ = ch->pat_mfx[p][k];
        }
        for (i = 0; i < 2; i++)
            d = enc_pat(d, part * 2 + i);
        n = (uint32_t)(d - song_buf) - SONG_HDR;
        put_u32(song_buf, SQ_SONG_MAGIC);
        song_buf[4] = 11;
        song_buf[5] = (uint8_t)part;
        song_buf[6] = (uint8_t)n;
        song_buf[7] = (uint8_t)(n >> 8);
        put_u32(song_buf + 8, gen);
        put_u32(song_buf + 12, ~seq_crc32(seq_crc32(~0u, song_buf, 12), song_buf + SONG_HDR, n));
        if (song_wr((uint32_t)(slot * 4 + bank * 2 + part), song_buf, SONG_HDR + n) != 0)
            return -1;
    }
    song_dirty = 0;
    return 0;
}

SMALL int seq_song_load(int slot)
{
    uint32_t gen;
    int bank, part;
    if (slot < 0 || slot >= (int)SQ_NSLOTS || playing || (bank = song_best(slot, &gen)) < 0)
        return -1;
    for (part = 0; part < 2; part++)             /* (both were just checked whole) */
        if (!song_part(song_read(slot, bank, part), part, 1))
            return -1;
    undo_valid = 0;
    song_dirty = 0;
    return 0;
}

int seq_song_dirty(void) { return song_dirty != 0; }
void seq_song_mark_dirty(void) { song_dirty = 1; }

SMALL int seq_song_boot(void)
{
    uint32_t best = 0;
    int slot, at = -1;
    for (slot = 0; slot < (int)SQ_NSLOTS; slot++) {
        uint32_t g = seq_song_gen(slot);
        if (g > best)
            best = g, at = slot;
    }
    return at >= 0 && seq_song_load(at) == 0 ? at : -1;
}

SMALL void seq_skip_set(uint8_t trk, uint8_t step, unsigned bits, uint32_t ticks)
{
    if (trk >= SQ_NTRK)
        return;
    bits |= seq_skip_get(trk, step, master_tick);    /* (a second hit on the same step) */
    skip_st[trk].bits = 0;
    skip_st[trk].step = step;
    skip_st[trk].until = master_tick + ticks;
    skip_st[trk].bits = (uint16_t)bits;
}

unsigned seq_skip_get(uint8_t trk, uint8_t step, uint32_t tick)
{
    return trk < SQ_NTRK && skip_st[trk].step == step && (int32_t)(skip_st[trk].until - tick) > 0 ? skip_st[trk].bits : 0u;
}

void seq_play(int on)
{
    int i;
    for (i = 0; i < SQ_NTRK; i++)
        skip_st[i].bits = 0;
    queued = SQ_NPAT;
    sync_snapshots();
    if (on) {
        const SeqChain *ch = seq_chain_live();
        playing = 0;                              /* (running state is set up first, the audio side sees 'playing' last) */
        master_tick = 0;
        mpos = 0;
        pat_loop = 0;
        cur_chain_idx = 0;
        cur_chain_rep = 0;
        chain_entered = (uint8_t)(ch->chain_on && ch->chain_len > 0);
        cur_pat = chain_entered ? ch->chain[0] : ch->start_pat;
        prefired = 0;
        prefired_next = 0;
        zero_bytes(prev_cond_ok, (uint32_t)sizeof(prev_cond_ok));
        zero_bytes(rat_st, (uint32_t)sizeof(rat_st));
        tick_frac = 1.0f; /* fire beat 1 (tick 0) immediately on the first audio block */
        __asm__ volatile ("" ::: "memory");
        playing = 1;
    } else {
        playing = 0;
        zero_bytes(rat_st, (uint32_t)sizeof(rat_st));
    }
}

int seq_playing(void) { return playing; }
SMALL void seq_queue(uint8_t pat_idx) { queued = pat_idx < SQ_NPAT && pat_idx != cur_pat ? pat_idx : SQ_NPAT; }
uint8_t seq_queued(void) { return queued; }
void seq_set_fill(int held) { fill_held = held ? 1 : 0; }
uint8_t seq_cur_pat(void) { return cur_pat; }
uint8_t seq_cur_chain_idx(void) { return cur_chain_idx; }
uint8_t seq_cur_chain_rep(void) { return cur_chain_rep; }
uint8_t seq_chain_entered(void) { return chain_entered; }
uint32_t seq_master_tick(void) { return master_tick; }
uint32_t seq_pat_pos_ticks(void) { return mpos; }
uint32_t seq_speed_ticks(uint8_t speed) { return speed < SQ_NSPEED ? SPEED_TICKS[speed] : 24u; }

static int32_t step_fire_tick(const SeqPat *pat, const SeqStep *stp, uint32_t s, uint32_t st_ticks)
{
    int32_t nom = (int32_t)(s * st_ticks);
    int32_t sw = (s & 1u) ? (int32_t)(((uint32_t)(pat->swing - 50u) * 2u * st_ticks + 50u) / 100u) : 0;
    int32_t m = stp->micro;
    int32_t lim = (int32_t)st_ticks - 1;
    if (m < -lim) m = -lim;
    if (m > lim)  m = lim;
    return nom + sw + m;
}

static uint8_t next_pattern_of(const SeqChain *ch)
{
    if (ch->chain_on && ch->chain_len > 0) {
        if (!chain_entered)
            return ch->chain[0];
        uint8_t idx = cur_chain_idx < ch->chain_len ? cur_chain_idx : 0u;
        uint8_t want = ch->chain_rep[idx] ? ch->chain_rep[idx] : 1u;
        if (cur_chain_rep + 1u < want)
            return ch->chain[idx];
        return ch->chain[(uint8_t)((idx + 1u) % ch->chain_len)];
    }
    return cur_pat;
}

static int eval_cond(uint8_t cond, uint8_t trk_idx, uint32_t loop_n)
{
    int ok = 1;
    if (cond == SQC_ALWAYS) return 1;
    if (cond == SQC_FILL) ok = fill_held != 0;
    else if (cond == SQC_NOT_FILL) ok = fill_held == 0;
    else if (cond == SQC_PRE) return prev_cond_ok[trk_idx] != 0;
    else if (cond == SQC_NOT_PRE) return prev_cond_ok[trk_idx] == 0;
    else if (cond == SQC_FIRST) ok = (loop_n == 0u);
    else if (cond == SQC_NOT_FIRST) ok = (loop_n > 0u);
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

static void emit_step(uint8_t pat_idx, uint8_t trk_idx, uint8_t step_idx, uint8_t pre,
                      uint32_t loop_n, const SeqStep *stp, seq_fire_fn cb, void *ctx)
{
    SeqFire ev;
    const SeqTrack *tr = &seq_live_pat(pat_idx)->trk[trk_idx];
    if (!eval_cond(stp->cond, trk_idx, loop_n))
        return;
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

/* The pattern runs as long as its longest track with a step (or custom length/speed), and never less than mlen;
 * shorter tracks wrap inside it, and a chain moves on at its end */
static uint32_t pat_ticks(const SeqPat *pat)
{
    const uint32_t bar = 16u * (uint32_t)SQ_PPQ16;
    uint32_t m = (uint32_t)pat->mlen * SQ_PPQ16, n = m;
    int t, s;
    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        uint32_t l = (uint32_t)(tr->len ? tr->len : 16u) * seq_speed_ticks(tr->speed);
        if (l <= n) continue;
        if (tr->len != 16u || tr->speed != SQ_SPD_1) {
            n = l;
            continue;
        }
        for (s = 0; s < SQ_NSTEP; s++)
            if (tr->step_idx[s] != SQ_STEP_NONE) { n = l; break; }
    }
    /* Keep bar-aligned master patterns aligned to whole 16-step bars when a track stretches past mlen
     * (e.g. LEN=33 -> 48 steps) so 16-step drum tracks never wrap mid-bar and double-hit step 1. */
    if (n > m && (pat->mlen & 15u) == 0u && (n % bar) != 0u)
        n += bar - (n % bar);
    return n;
}

static void tick_one(seq_fire_fn cb, void *ctx)
{
    const SeqPat *pat = seq_live_pat(cur_pat);
    const SeqChain *ch = seq_chain_live();
    uint32_t mlen_ticks = pat_ticks(pat);
    uint32_t rem;
    uint8_t next_pat = queued;
    int switching;
    uint8_t t;

    if (next_pat >= SQ_NPAT)
        next_pat = next_pattern_of(ch);
    switching = (next_pat != cur_pat);
    if (mlen_ticks == 0u) mlen_ticks = SQ_PPQ16;
    if (mpos >= mlen_ticks) mpos %= mlen_ticks;
    rem = mlen_ticks - mpos;

    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        uint32_t st_ticks = seq_speed_ticks(tr->speed);
        uint32_t len = tr->len ? tr->len : 16u;
        uint32_t l_ticks = len * st_ticks;
        uint32_t tpos = mpos % l_ticks;
        uint32_t s_cur = tpos / st_ticks;
        uint32_t cands[3];
        int nc = 0, ci;

        if (rat_st[t].rem > 0u && rat_st[t].next_tick == master_tick) {
            RatState *rs = &rat_st[t];
            const SeqStep *rstp = seq_step_get(seq_live_pat(rs->pat), t, rs->step);
            if (cb && rstp) {
                SeqFire rev;
                rev.pat = rs->pat;
                rev.trk = t;
                rev.step = rs->step;
                rev.prefired = 0u;
                rev.slide = 0u;
                rev.ratchet_idx = rs->idx;
                rev.master_tick = master_tick;
                rev.st = rstp;
                cb(&rev, ctx);
            }
            rs->rem--;
            rs->idx++;
            rs->next_tick += rs->period;
        }

        cands[nc++] = s_cur;
        if (len > 1u) {
            cands[nc++] = (s_cur + len - 1u) % len;
            if (len > 2u) cands[nc++] = (s_cur + 1u) % len;
        }

        for (ci = 0; ci < nc; ci++) {
            uint32_t s = cands[ci];
            const SeqStep *stp = seq_step_get(pat, t, (uint8_t)s);
            int32_t ft, wrapped;
            if (!stp || !(stp->flags & (SQF_NOTE | SQF_LOCK)))
                continue;
            if (s == 0u && mpos < st_ticks && (prefired & (1u << t)))
                continue;
            ft = step_fire_tick(pat, stp, s, st_ticks);
            if (s == 0u && master_tick == 0u && ft < 0) {
                emit_step(cur_pat, t, 0u, 0u, pat_loop, stp, cb, ctx);
                prefired |= (uint8_t)(1u << t);
                continue;
            }
            if (s == 0u && ft < 0 && switching && rem <= st_ticks)
                continue;
            wrapped = ft;
            if (wrapped < 0) wrapped += (int32_t)l_ticks;
            else if (wrapped >= (int32_t)l_ticks) wrapped -= (int32_t)l_ticks;
            if ((uint32_t)wrapped == tpos) {
                uint8_t pre = (s == 0u && ft < 0) ? 1u : 0u;
                uint32_t ln = pre ? (pat_loop + 1u) : pat_loop;
                emit_step(cur_pat, t, (uint8_t)s, pre, ln, stp, cb, ctx);
                if (pre) prefired_next |= (uint8_t)(1u << t);
            }
        }

        if (!switching && rem < st_ticks) {              /* the bar wraps and this track restarts: step 1's early fire */
            const SeqStep *s0 = seq_step_get(pat, t, 0u);
            if (s0 && (s0->flags & (SQF_NOTE | SQF_LOCK))) {
                int32_t ft0 = step_fire_tick(pat, s0, 0u, st_ticks);
                /* (a track that divides the pattern reaches it by itself, at l_ticks + ft0) */
                if (ft0 < 0 && (uint32_t)(-ft0) == rem && tpos != (uint32_t)((int32_t)l_ticks + ft0)) {
                    emit_step(cur_pat, t, 0u, 1u, pat_loop + 1u, s0, cb, ctx);
                    prefired_next |= (uint8_t)(1u << t);
                }
            }
        }

        if (switching && rem <= 23u) {
            const SeqPat *npat = seq_live_pat(next_pat);
            const SeqStep *nst = seq_step_get(npat, t, 0u);
            if (nst && (nst->flags & (SQF_NOTE | SQF_LOCK))) {
                uint32_t nst_ticks = seq_speed_ticks(npat->trk[t].speed);
                int32_t nft = step_fire_tick(npat, nst, 0u, nst_ticks);
                if (nft < 0 && (uint32_t)(-nft) == rem) {
                    emit_step(next_pat, t, 0u, 1u, 0u, nst, cb, ctx);
                    prefired_next |= (uint8_t)(1u << t);
                }
            }
        }
    }

    master_tick++;
    mpos++;
    if (mpos >= mlen_ticks) {
        mpos = 0u;
        if (queued < SQ_NPAT) {
            cur_pat = next_pat;
            queued = SQ_NPAT;
            cur_chain_rep = 0u;
            pat_loop = 0u;
        } else if (ch->chain_on && ch->chain_len > 0) {
            if (!chain_entered) {
                cur_chain_idx = 0u;
                cur_chain_rep = 0u;
                cur_pat = ch->chain[0];
                chain_entered = 1u;
            } else {
                uint8_t idx = cur_chain_idx < ch->chain_len ? cur_chain_idx : 0u;
                uint8_t want = ch->chain_rep[idx] ? ch->chain_rep[idx] : 1u;
                if (++cur_chain_rep >= want) {
                    cur_chain_rep = 0u;
                    cur_chain_idx = (uint8_t)((idx + 1u) % ch->chain_len);
                    cur_pat = ch->chain[cur_chain_idx];
                }
            }
            pat_loop = switching ? 0u : (pat_loop + 1u);
        } else {
            chain_entered = 0u;
            cur_chain_rep = 0u;
            pat_loop++;
        }
        prefired = prefired_next;
        prefired_next = 0u;
    }
}

void seq_step_ticks(uint32_t nticks, seq_fire_fn cb, void *ctx)
{
    if (!playing) return;
    sync_snapshots();
    while (nticks--) {
        tick_one(cb, ctx);
        sync_snapshots();
    }
}

void seq_advance_frames(uint32_t nframes, f32 sr, seq_fire_fn cb, void *ctx)
{
    f32 tps;
    uint32_t whole;
    if (!playing || sr <= 0.0f) return;
    sync_snapshots();
    tps = (f32)iclamp(st.glo[0], 40, 240) * ((f32)SQ_PPQ16 * 4.0f / 60.0f);   /* (TEMPO, as the loop and the click) */
    tick_frac += (f32)nframes * (tps / sr);
    whole = (uint32_t)tick_frac;
    if (whole > 0u) {
        tick_frac -= (f32)whole;
        seq_step_ticks(whole, cb, ctx);
    }
}
