/* BOB-OS V08 — Universal 8-Track Digitakt + Syntakt Sequencer (Song v12).
 *
 * 5-slot atomic pointer-swap pat_pool[5]: 4 immutable active patterns (A..D) + 1 UI edit slot.
 * Every track T1..T8 is universal (any Machine M0..M8) with its own 17-byte TrackStrip and
 * 128-entry Digitakt Sparse Lock Pool (SeqLockEntry[SEQ_MAX_LOCKS], 12 bytes exact).
 * Song v12 serializes sparsely into 2x SQ_PART_MAX (3584 B) flash parts with compile-time
 * proof, and migrates legacy Song v8..v11 cleanly without bricking existing saves. */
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

/* Milestone 3 default 8-track Digitakt + Syntakt Showcase Boot Kit (all V08 machines ready on boot!):
 *  T1: BD-ANLG (909 PUNCH)  T2: SD-CLAP (909 SNARE) T3: HH-METL (808 HAT, chokes T4) T4: DT-SMP (043 909 OH)
 *  T5: BASS303 (303 SAW)    T6: VA-POLY (JUNO SAW)  T7: DUBCHRD (MINOR 7)            T8: FM-4OP (2X2 EPNO) */
static const uint8_t DEF_INST[SQ_NTRK] = {
    MACH_BD_ANALOG, MACH_SD_CLAP, MACH_HH_METAL, MACH_DT_SMP,
    MACH_BASS_303,  MACH_VA_POLY, MACH_DUB_CHORD, MACH_FM_4OP
};
static const uint8_t DEF_ALGO[SQ_NTRK] = {
    0,   /* BD-ANLG: 909 PUNCH */
    0,   /* SD-CLAP: 909 SNARE */
    0,   /* HH-METL: 808 HAT */
    42,  /* DT-SMP: 043 909 OH */
    0,   /* BASS303: 303 SAW */
    0,   /* VA-POLY: JUNO SAW */
    0,   /* DUBCHRD: MINOR 7 */
    1    /* FM-4OP: 2X2 EPNO */
};
static const uint8_t DEF_DRUM_BUS[SQ_NTRK] = {1, 1, 1, 1, 0, 0, 0, 0};
static const uint8_t DEF_VMODE[SQ_NTRK] = {
    VMODE_MONO, VMODE_MONO, VMODE_MONO, VMODE_MONO,
    VMODE_MONO_LEGATO, VMODE_POLY, VMODE_CHORD1, VMODE_POLY
};
static const uint8_t DEF_LEVEL[SQ_NTRK] = {92, 86, 74, 70, 86, 80, 82, 78};

/* 5-slot atomic pattern pool + undo + Euclid (per-track: 4 * 8 * 4 = 128 B!) */
static SeqPat   pat_pool[SQ_NPAT + 1] H1_POOL;
static SeqPat   undo_pat H1_POOL;
static SeqEuc   euc_ui[SQ_NPAT][SQ_NTRK];
static SeqChain chain_buf[2];
static SeqChain chain_work;

static volatile uint8_t pat_slot[SQ_NPAT];
static uint8_t  work_slot;
static uint8_t  work_pat;
static volatile uint8_t pending_pat;
static volatile uint8_t pending_slot;
static volatile uint8_t chain_active;
static volatile uint8_t chain_pending;
static uint8_t  undo_idx, undo_valid;
static uint32_t edit_gen;
static uint8_t  song_dirty;

/* Audio-side transport state */
static volatile int playing;
static volatile int fill_held;
static volatile uint8_t queued = SQ_NPAT;
static uint8_t  cur_pat;
static uint8_t  cur_chain_idx;
static uint8_t  cur_chain_rep;
static uint8_t  chain_entered;
static uint32_t master_tick;
static uint32_t mpos;
static uint32_t pat_tick;
static uint32_t pat_loop;
static uint8_t  prefired;
static uint8_t  prefired_next;
static uint8_t  prev_cond_ok[SQ_NTRK];
static uint32_t seq_rng = 0x5EED1234u;
static f32      tick_frac;

typedef struct RatState {
    uint8_t  rem;
    uint8_t  idx;
    uint8_t  cnt;
    uint8_t  vcurve;         /* 0=FLAT, 1=UP, 2=DN, 3=ACC */
    uint8_t  pat;
    uint8_t  step;
    uint32_t period;
    uint32_t next_tick;
} RatState;
static RatState rat_st[SQ_NTRK];
static struct {
    volatile uint32_t until;
    volatile uint16_t bits;
    volatile uint8_t step;
} skip_st[SQ_NTRK];
static const uint8_t RAT_TICKS[3] = {24, 12, 6};
static const uint8_t RETRIG_TICKS[7] = {48, 32, 24, 16, 12, 8, 6}; /* 1/8, 1/12, 1/16, 1/24, 1/32, 1/48, 1/64 */

APART static void zero_bytes(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    while (n--) *p++ = 0;
}

#if defined(__clang__) || defined(__GNUC__)
typedef uint32_t __attribute__((may_alias)) seq_u32_alias;
#endif

static void copy_bytes(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
#if defined(__clang__) || defined(__GNUC__)
    if ((((uintptr_t)d | (uintptr_t)s) & 3u) == 0u) {
        seq_u32_alias *dw = (seq_u32_alias *)dst;
        const seq_u32_alias *sw = (const seq_u32_alias *)src;
        while (n >= 4u) { *dw++ = *sw++; n -= 4u; }
        d = (uint8_t *)dw;
        s = (const uint8_t *)sw;
    }
#endif
    while (n--) *d++ = *s++;
}

SMALL static void lock_entry_clear(SeqLockEntry *e)
{
    e->sound_slot = 0xFFu;
    e->src[0] = e->src[1] = e->src[2] = e->src[3] = 0xFFu;
    e->cutoff = e->reso = e->drive = e->decay = 0xFFu;
    e->send_ec = e->send_rv = 0xFFu;
    e->retrig = 0u;
}

SMALL static int lock_entry_empty(const SeqLockEntry *e)
{
    return e->sound_slot == 0xFFu &&
           e->src[0] == 0xFFu && e->src[1] == 0xFFu && e->src[2] == 0xFFu && e->src[3] == 0xFFu &&
           e->cutoff == 0xFFu && e->reso == 0xFFu && e->drive == 0xFFu && e->decay == 0xFFu &&
           e->send_ec == 0xFFu && e->send_rv == 0xFFu && e->retrig == 0u;
}

SMALL static void pat_init_defaults(SeqPat *p)
{
    int t, s;
    zero_bytes(p, (uint32_t)sizeof(*p));
    p->mlen = 16;
    p->swing = 50;
    p->bpm = 120;
    p->choke_flags = 1u;                         /* choke_34 ON by default (T3 CH chokes T4 OH) */
    for (t = 0; t < SQ_NTRK; t++) {
        SeqTrack *tr = &p->trk[t];
        tr->inst = DEF_INST[t];
        tr->algo = DEF_ALGO[t];
        tr->drum_bus = DEF_DRUM_BUS[t];
        tr->vmode = DEF_VMODE[t];
        tr->len = 16;
        tr->speed = SQ_SPD_1;
        tr->level = DEF_LEVEL[t];
        tr->pan = 0;
        strip_default(&tr->strip, tr->inst);
        /* Musical send defaults for Dub Chord & FM E.Piano (without clobbering M3 machine TrackStrips!) */
        if (t == 6) { tr->rev_send = 32; tr->del_send = 38; }
        else if (t == 7) { tr->rev_send = 24; }
        for (s = 0; s < SQ_NSTEP; s++)
            tr->step_idx[s] = SQ_STEP_NONE;
    }
    for (s = 0; s < SQ_NACTIVE; s++) {
        p->steps[s].ratchet = 1;
        p->steps[s].lock_idx = SQ_LOCK_NONE;
    }
    for (s = 0; s < SQ_NACTIVE - 1; s++)
        p->step_next[s] = (uint8_t)(s + 1);
    p->step_next[SQ_NACTIVE - 1] = SQ_STEP_NONE;
    p->step_free = 0;
    p->step_used = 0;

    for (s = 0; s < (int)SEQ_MAX_LOCKS; s++) {
        lock_entry_clear(&p->locks[s]);
        p->lock_next[s] = (s + 1 < (int)SEQ_MAX_LOCKS) ? (uint8_t)(s + 1) : SQ_LOCK_NONE;
    }
    p->lock_free = 0;
    p->lock_used = 0;
}

int seq_inst_is_drum(int inst)
{
    return inst >= 0 && inst < NINST && mach_meta[inst].def_drum_bus != 0u;
}

SMALL static void pat_sanitize(SeqPat *pat)
{
    int t, s, k;
    if (pat->mlen < 1) pat->mlen = 1;
    if (pat->mlen > SQ_NSTEP) pat->mlen = SQ_NSTEP;
    if (pat->swing < 50) pat->swing = 50;
    if (pat->swing > 80) pat->swing = 80;
    if (pat->bpm < 30) pat->bpm = 30;
    if (pat->bpm > 240) pat->bpm = 240;
    for (t = 0; t < SQ_NTRK; t++) {
        SeqTrack *tr = &pat->trk[t];
        TrackStrip *ts = &tr->strip;
        if (tr->inst >= NINST) tr->inst = MACH_DT_SMP;
        if (tr->algo >= NALGOS(tr->inst)) tr->algo = 0;
        if (tr->vmode > VMODE_POLY) tr->vmode = mach_meta[tr->inst].def_vmode;
        if (tr->len < 1) tr->len = 1;
        if (tr->len > SQ_NSTEP) tr->len = SQ_NSTEP;
        if (tr->speed >= SQ_NSPEED) tr->speed = SQ_SPD_1;
        if (tr->level > 100) tr->level = 100;
        if (tr->pan < -50) tr->pan = -50;
        if (tr->pan > 50) tr->pan = 50;
        if (tr->rev_send > 100) tr->rev_send = 100;
        if (tr->del_send > 100) tr->del_send = 100;
        for (k = 0; k < 4; k++) {
            if (ts->src[k] > 100u) ts->src[k] = 100u;
            if (ts->amp[k] > 100u) ts->amp[k] = 100u;
        }
        if (ts->flt[0] > 100u) ts->flt[0] = 100u;
        if (ts->flt[1] > 100u) ts->flt[1] = 100u;
        if (ts->flt[2] > 100u) ts->flt[2] = 50u;
        if (ts->flt[3] >= FLT_NTYPES) ts->flt[3] = FLT_LP2;
        if (ts->lfo[0] > 5u) ts->lfo[0] = 0u;
        if (ts->lfo[1] > 100u) ts->lfo[1] = 100u;
        if (ts->lfo[2] > 100u) ts->lfo[2] = 50u;
        if (ts->lfo[3] >= LFOD_COUNT) ts->lfo[3] = 0u;
        if (ts->lfo_mode >= LFO_NMODES) ts->lfo_mode = LFO_FREE;
        for (s = 0; s < SQ_NSTEP; s++)
            if (tr->step_idx[s] != SQ_STEP_NONE && tr->step_idx[s] >= SQ_NACTIVE)
                tr->step_idx[s] = SQ_STEP_NONE;
    }
    for (s = 0; s < SQ_NACTIVE; s++) {
        SeqStep *stp = &pat->steps[s];
        if (stp->vel > 127) stp->vel = 127;
        if (stp->micro < -23) stp->micro = -23;
        if (stp->micro > 23) stp->micro = 23;
        if (stp->ratchet < 1) stp->ratchet = 1;
        if (stp->ratchet > 8) stp->ratchet = 8;
        if (stp->rat_rate > 2) stp->rat_rate = 2;
        if (stp->lock_idx != SQ_LOCK_NONE && stp->lock_idx >= SEQ_MAX_LOCKS)
            stp->lock_idx = SQ_LOCK_NONE;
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
    if (ch->master_glue > 100u) ch->master_glue = 100u;
    if (ch->sc_src >= SQ_NTRK) ch->sc_src = 0u;
    if (ch->sc_mode > 1u) ch->sc_mode = 1u;
    if (ch->rumble > 100u) ch->rumble = 100u;
    if (ch->sc_curve > 3u) ch->sc_curve = (uint8_t)(ch->sc_curve < 34u ? 0u : ch->sc_curve < 68u ? 1u : 2u);
    if (ch->glue_hpf > 4u) ch->glue_hpf = 2u;
    if (ch->rumble_tail > 100u) ch->rumble_tail = 45u;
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

/* Helper for M4.2 curated factory showcase patterns (PAT B, C, D — PAT A stays 100% clean first-open blank!) */
SMALL static void demo_put(SeqPat *p, uint8_t trk, uint8_t step, uint8_t note, uint8_t vel, uint8_t len, uint8_t flags)
{
    SeqStep *s = seq_step_get_mut(p, trk, step);
    if (!s) return;
    s->flags = (uint8_t)(SQF_NOTE | flags);
    s->notes[0] = (uint8_t)(note + 1u);
    s->vel = vel;
    s->len = len;
}

SMALL static void pat_init_showcase(SeqPat *p, int pat_idx)
{
    int i;
    if (pat_idx == 1) {
        /* PAT B: Berlin Rumble Techno (16 steps — HARD Kick + 909 Clap + Choked Hats + 303 Acid + Dub Min7!) */
        seq_track_set_inst(p, 0, MACH_BD_ANALOG, 3);   /* HARD techno kick */
        seq_track_set_inst(p, 1, MACH_SD_CLAP,   2);   /* 909 CLAP */
        p->trk[4].strip.src[1] = 32; p->trk[4].strip.src[2] = 74; p->trk[4].strip.src[3] = 76;
        for (i = 0; i < 16; i += 4) demo_put(p, 0, (uint8_t)i, 60, 127, 4, 0);
        demo_put(p, 1, 4, 60, 120, 4, 0); demo_put(p, 1, 12, 60, 124, 4, 0);
        for (i = 0; i < 16; i += 2)
            if ((i & 3) == 0) demo_put(p, 2, (uint8_t)i, 60, 88, 4, 0);
            else              demo_put(p, 3, (uint8_t)i, 60, 108, 4, 0);
        demo_put(p, 2, 7, 60, 96, 4, 0); demo_put(p, 2, 15, 60, 102, 4, 0);
        /* Acid 303 bassline with Slide + Accent */
        demo_put(p, 4,  0, 36, 127, 4, SQF_ACC);
        demo_put(p, 4,  3, 36,  96, 4, 0);
        demo_put(p, 4,  6, 39, 100, 6, SQF_SLIDE);
        demo_put(p, 4, 10, 43, 127, 4, SQF_ACC);
        demo_put(p, 4, 14, 34, 100, 6, SQF_SLIDE);
        /* Dub Min7 chord stabs */
        demo_put(p, 6,  2, 60, 112, 6, 0);
        demo_put(p, 6, 11, 58, 104, 6, 0);
    } else if (pat_idx == 2) {
        /* PAT C: 303 Acid & Classic House Chords (909 Kick + 808 Clap w/ Retrig + Ring Hat + 303 SQR + M1 Organ!) */
        seq_track_set_inst(p, 1, MACH_SD_CLAP,   3);   /* 808 CLAP */
        seq_track_set_inst(p, 2, MACH_HH_METAL,  2);   /* RING HAT */
        seq_track_set_inst(p, 4, MACH_BASS_303,  1);   /* 303 SQR */
        seq_track_set_inst(p, 6, MACH_DUB_CHORD, 6);   /* M1 ORGAN */
        p->trk[4].strip.src[1] = 28; p->trk[4].strip.src[2] = 84; p->trk[4].strip.src[3] = 80;
        for (i = 0; i < 16; i += 4) demo_put(p, 0, (uint8_t)i, 60, 127, 4, 0);
        demo_put(p, 1, 4, 60, 118, 4, 0); demo_put(p, 1, 12, 60, 124, 4, 0);
        demo_put(p, 1, 15, 60, 115, 4, 0);
        seq_lock_set(p, 1, 15, SQLP_RETRIG, (uint8_t)((2u << 6) | (1u << 3) | 2u)); /* 1/16 X2 DN */
        for (i = 0; i < 16; i += 2) demo_put(p, 2, (uint8_t)i, 60, (i & 2) ? 112 : 76, 4, 0);
        demo_put(p, 4,  0, 41, 127, 4, SQF_ACC);
        demo_put(p, 4,  2, 53, 104, 6, SQF_SLIDE);
        demo_put(p, 4,  4, 44,  96, 4, 0);
        demo_put(p, 4,  6, 48, 127, 4, SQF_ACC);
        demo_put(p, 4,  8, 41, 100, 4, 0);
        demo_put(p, 4, 11, 51, 104, 6, SQF_SLIDE);
        demo_put(p, 4, 14, 48, 127, 4, SQF_ACC);
        /* Classic House Organ chord rhythm */
        demo_put(p, 6,  0, 60, 114, 4, 0);
        demo_put(p, 6,  3, 63, 110, 4, 0);
        demo_put(p, 6,  6, 60, 108, 4, 0);
        demo_put(p, 6, 10, 58, 112, 4, 0);
        demo_put(p, 6, 14, 55, 106, 4, 0);
    } else if (pat_idx == 3) {
        /* PAT D: Electro FM & Wave Showcase (808 + Electro Snare + Cowbell + PERC Tom/Zap + Juno + FM/Wave!) */
        seq_track_set_inst(p, 0, MACH_BD_ANALOG, 1);   /* 808 */
        seq_track_set_inst(p, 1, MACH_SD_CLAP,   5);   /* ELECTRO */
        seq_track_set_inst(p, 2, MACH_HH_METAL,  5);   /* 808 COWBELL */
        seq_track_set_inst(p, 3, MACH_PERC,      6);   /* ELECTRO ZAP */
        seq_track_set_inst(p, 6, MACH_WAVE_SCW,  2);   /* PPG DIGITAL */
        seq_track_set_inst(p, 7, MACH_FM_4OP,    2);   /* FM BELL PLUCK */
        demo_put(p, 0,  0, 60, 127, 4, 0);
        demo_put(p, 0,  6, 60, 120, 4, 0);
        demo_put(p, 0, 10, 60, 124, 4, 0);
        demo_put(p, 1,  4, 60, 122, 4, 0);
        demo_put(p, 1, 12, 60, 126, 4, 0);
        demo_put(p, 2,  2, 60, 102, 4, 0);
        demo_put(p, 2,  7, 60,  94, 4, 0);
        demo_put(p, 2, 10, 60, 108, 4, 0);
        demo_put(p, 2, 14, 60,  98, 4, 0);
        /* Warm stereo Juno chord pads on T6 */
        {
            SeqStep *c0 = seq_step_get_mut(p, 5, 0);
            SeqStep *c1 = seq_step_get_mut(p, 5, 8);
            if (c0) { c0->flags = SQF_NOTE; c0->notes[0] = 61; c0->notes[1] = 64; c0->notes[2] = 68; c0->vel = 100; c0->len = 28; }
            if (c1) { c1->flags = SQF_NOTE; c1->notes[0] = 59; c1->notes[1] = 63; c1->notes[2] = 66; c1->vel = 100; c1->len = 28; }
        }
        /* Glassy FM Bell & PPG Wave electro melody */
        demo_put(p, 7,  0, 72, 106, 4, 0);
        demo_put(p, 7,  3, 67,  98, 4, 0);
        demo_put(p, 7,  6, 75, 104, 4, 0);
        demo_put(p, 7,  8, 70, 100, 4, 0);
        demo_put(p, 7, 11, 65,  96, 4, 0);
        demo_put(p, 7, 14, 74, 108, 4, 0);
        demo_put(p, 6,  0, 48,  92, 8, 0);
        demo_put(p, 6,  8, 46,  92, 8, 0);
    }
}

SMALL void seq_init(void)
{
    int p, t;
    playing = 0;
    fill_held = 0;
    __asm__ volatile ("" ::: "memory");
    for (p = 0; p < SQ_NPAT; p++) {
        pat_init_defaults(&pat_pool[p]);
        if (p > 0) pat_init_showcase(&pat_pool[p], p);
        pat_slot[p] = (uint8_t)p;
    }
    copy_bytes(&pat_pool[SQ_NPAT], &pat_pool[0], (uint32_t)sizeof(SeqPat));
    work_slot = SQ_NPAT;
    work_pat = 0;
    pending_pat = 0xFFu;
    pending_slot = 0;

    for (p = 0; p < SQ_NPAT; p++)
        for (t = 0; t < SQ_NTRK; t++) {
            euc_ui[p][t].pulses = 0;
            euc_ui[p][t].steps = 16;
            euc_ui[p][t].rot = 0;
            euc_ui[p][t].prob = 100;
        }

    zero_bytes(&chain_work, (uint32_t)sizeof(chain_work));
    chain_work.sc[0] = 16u;
    chain_work.sc[1] = 17u;
    chain_work.sc[2] = 45u;
    chain_work.sc_mode = 1u;
    chain_work.sc_curve = 1u;
    chain_work.glue_hpf = 2u;
    chain_work.rumble_tail = 45u;
    copy_bytes(&chain_buf[0], &chain_work, (uint32_t)sizeof(chain_work));
    copy_bytes(&chain_buf[1], &chain_work, (uint32_t)sizeof(chain_work));
    chain_active = 0;
    chain_pending = 0;
    undo_valid = 0;
    undo_idx = 0;
    song_dirty = 0;
    cur_pat = 0;
    queued = SQ_NPAT;
    cur_chain_idx = 0;
    cur_chain_rep = 0;
    chain_entered = 0;
    master_tick = 0;
    mpos = 0;
    pat_tick = 0;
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
    sync_snapshots();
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
        return 0;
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
    stp->lock_idx = SQ_LOCK_NONE;
    return stp;
}

SMALL void seq_track_set_inst(SeqPat *pat, uint8_t trk, uint8_t inst, uint8_t algo)
{
    SeqTrack *tr;
    if (!pat || trk >= SQ_NTRK || inst >= NINST) return;
    tr = &pat->trk[trk];
    if (tr->inst != inst) {
        int s;
        for (s = 0; s < SQ_NSTEP; s++) {
            const SeqStep *stp = seq_step_get(pat, trk, (uint8_t)s);
            if (stp) {
                seq_step_clear_locks(pat, trk, (uint8_t)s);
                if (!(stp->flags & SQF_NOTE))
                    seq_step_clear(pat, trk, (uint8_t)s);
            }
        }
        strip_default(&tr->strip, inst);
        tr->vmode = mach_meta[inst].def_vmode;
        tr->drum_bus = mach_meta[inst].def_drum_bus;
    }
    {
        int was_scw = (tr->inst == MACH_DT_SMP && dtsmp_sample_is_scw(tr->algo));
        tr->inst = inst;
        tr->algo = algo < NALGOS(inst) ? algo : 0u;
        if (inst == MACH_DT_SMP) {
            int is_scw = dtsmp_sample_is_scw(tr->algo);
            tr->drum_bus = is_scw ? 0u : 1u;
            tr->vmode = is_scw ? VMODE_POLY : VMODE_MONO;
            if (is_scw && !was_scw) {
                tr->strip.src[1] = 24u;
                tr->strip.src[2] = 30u;
            } else if (!is_scw && was_scw) {
                tr->strip.src[1] = 0u;
                tr->strip.src[2] = 99u;
            }
        }
    }
}

/* ---- Sparse Digitakt Lock Pool (SeqLockEntry[SEQ_MAX_LOCKS]) -------------------------- */
const SeqLockEntry *seq_step_lock(const SeqPat *pat, const SeqStep *stp)
{
    if (!pat || !stp || stp->lock_idx == SQ_LOCK_NONE || stp->lock_idx >= SEQ_MAX_LOCKS)
        return 0;
    return &pat->locks[stp->lock_idx];
}

SMALL SeqLockEntry *seq_step_lock_mut(SeqPat *pat, uint8_t trk, uint8_t step)
{
    SeqStep *stp = seq_step_get_mut(pat, trk, step);
    uint8_t idx;
    if (!stp) return 0;
    if (stp->lock_idx != SQ_LOCK_NONE && stp->lock_idx < SEQ_MAX_LOCKS)
        return &pat->locks[stp->lock_idx];
    if (pat->lock_free == SQ_LOCK_NONE || pat->lock_free >= SEQ_MAX_LOCKS)
        return 0;
    idx = pat->lock_free;
    pat->lock_free = pat->lock_next[idx];
    pat->lock_next[idx] = SQ_LOCK_NONE;
    lock_entry_clear(&pat->locks[idx]);
    stp->lock_idx = idx;
    pat->lock_used++;
    return &pat->locks[idx];
}

static uint8_t *lock_field(SeqLockEntry *e, uint8_t param)
{
    switch (param) {
    case SQLP_SRC0:    return &e->src[0];
    case SQLP_SRC1:    return &e->src[1];
    case SQLP_SRC2:    return &e->src[2];
    case SQLP_SRC3:    return &e->src[3];
    case SQLP_CUTOFF:  return &e->cutoff;
    case SQLP_RESO:    return &e->reso;
    case SQLP_DRIVE:   return &e->drive;
    case SQLP_DECAY:   return &e->decay;
    case SQLP_SEND_EC: return &e->send_ec;
    case SQLP_SEND_RV: return &e->send_rv;
    case SQLP_SOUND:   return &e->sound_slot;
    case SQLP_RETRIG:  return &e->retrig;
    default:           return 0;
    }
}

SMALL int seq_lock_set(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t val)
{
    SeqStep *stp;
    SeqLockEntry *e;
    uint8_t *f;
    if (!pat || param >= SQLP_COUNT) return -1;
    e = seq_step_lock_mut(pat, trk, step);
    if (!e) return -1;
    f = lock_field(e, param);
    if (!f) return -1;
    *f = (param == SQLP_RETRIG || param == SQLP_SOUND) ? val : (val > 100u ? 100u : val);
    stp = seq_step_get_mut(pat, trk, step);
    if (stp) stp->flags |= SQF_LOCK;
    return 0;
}

SMALL int seq_lock_get(const SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t *out_val)
{
    const SeqStep *stp = seq_step_get(pat, trk, step);
    const SeqLockEntry *e = seq_step_lock(pat, stp);
    uint8_t v;
    if (!e || param >= SQLP_COUNT) return 0;
    v = *lock_field((SeqLockEntry *)e, param);
    if (param == SQLP_RETRIG ? (v == 0u) : (v == 0xFFu))
        return 0;
    if (out_val) *out_val = v;
    return 1;
}

SMALL int seq_lock_del(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param)
{
    uint8_t sidx;
    SeqStep *stp;
    SeqLockEntry *e;
    uint8_t *f;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP || param >= SQLP_COUNT) return 0;
    sidx = pat->trk[trk].step_idx[step];
    if (sidx == SQ_STEP_NONE || sidx >= SQ_NACTIVE) return 0;
    stp = &pat->steps[sidx];
    if (stp->lock_idx == SQ_LOCK_NONE || stp->lock_idx >= SEQ_MAX_LOCKS) return 0;
    e = &pat->locks[stp->lock_idx];
    f = lock_field(e, param);
    if (!f) return 0;
    *f = (param == SQLP_RETRIG) ? 0u : 0xFFu;
    if (lock_entry_empty(e))
        seq_step_clear_locks(pat, trk, step);
    return 1;
}

SMALL void seq_step_clear_locks(SeqPat *pat, uint8_t trk, uint8_t step)
{
    uint8_t sidx, li;
    SeqStep *stp;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return;
    sidx = pat->trk[trk].step_idx[step];
    if (sidx == SQ_STEP_NONE || sidx >= SQ_NACTIVE) return;
    stp = &pat->steps[sidx];
    li = stp->lock_idx;
    if (li != SQ_LOCK_NONE && li < SEQ_MAX_LOCKS) {
        lock_entry_clear(&pat->locks[li]);
        pat->lock_next[li] = pat->lock_free;
        pat->lock_free = li;
        if (pat->lock_used > 0) pat->lock_used--;
    }
    stp->lock_idx = SQ_LOCK_NONE;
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

/* ---- Euclid generator (per-track) ----------------------------------------------------- */
SMALL uint64_t seq_euclid_mask(uint8_t pulses, uint8_t steps, uint8_t rot)
{
    uint64_t m = 0ull;
    uint32_t i;
    if (steps < 1u) steps = 1u;
    if (steps > SQ_NSTEP) steps = SQ_NSTEP;
    if (pulses > steps) pulses = steps;
    if (pulses == 0u) return 0ull;
    rot = (uint8_t)(rot % steps);
    for (i = 0u; i < steps; i++)
        if (((i * pulses) % steps) < pulses)
            m |= (1ull << ((i + rot) % steps));
    return m;
}

SMALL int seq_euclid_has_existing(const SeqPat *pat, uint8_t trk, uint8_t lane)
{
    int s;
    (void)lane;
    if (!pat || trk >= SQ_NTRK) return 0;
    for (s = 0; s < SQ_NSTEP; s++) {
        const SeqStep *stp = seq_step_get(pat, trk, (uint8_t)s);
        if (stp && (stp->flags & SQF_NOTE)) return 1;
    }
    return 0;
}

SMALL const SeqEuc *seq_euclid_state(uint8_t pat_idx, uint8_t trk, uint8_t lane)
{
    (void)lane;
    if (pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return 0;
    return &euc_ui[pat_idx][trk];
}

SMALL void seq_euclid_apply(SeqPat *pat, uint8_t pat_idx, uint8_t trk, uint8_t lane,
                            uint8_t pulses, uint8_t steps, uint8_t rot, uint8_t prob,
                            uint8_t note)
{
    uint64_t mask;
    int s, own;
    (void)lane;
    if (!pat || pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return;
    if (steps < 1u) steps = 1u;
    if (steps > SQ_NSTEP) steps = SQ_NSTEP;
    if (pulses > steps) pulses = steps;
    rot = (uint8_t)(rot % steps);
    if (prob > 100u) prob = 100u;
    mask = seq_euclid_mask(pulses, steps, rot);
    own = euc_ui[pat_idx][trk].pulses ? euc_ui[pat_idx][trk].steps : 0;
    if (steps > own) own = steps;
    euc_ui[pat_idx][trk].pulses = pulses;
    euc_ui[pat_idx][trk].steps = steps;
    euc_ui[pat_idx][trk].rot = rot;
    euc_ui[pat_idx][trk].prob = prob;
    for (s = 0; s < own; s++) {
        const SeqStep *cur = seq_step_get(pat, trk, (uint8_t)s);
        if (!cur || (cur->flags & SQF_NOTE) || !(cur->flags & SQF_LOCK))
            seq_step_clear(pat, trk, (uint8_t)s);
        if (s < steps && (((mask >> s) & 1ull) != 0ull)) {
            SeqStep *stp = seq_step_get_mut(pat, trk, (uint8_t)s);
            if (!stp) continue;
            stp->flags = SQF_NOTE;
            stp->notes[1] = stp->notes[2] = stp->notes[3] = 0;
            stp->notes[0] = (uint8_t)((note < 128u ? note : 60u) + 1u);
            stp->vel = 127;
            stp->len = 4;
            stp->cond = prob < 100u ? SQC_PROB(prob) : SQC_ALWAYS;
        }
    }
}

/* ---- Chain, Copy/Paste, Undo ---------------------------------------------------------- */
SMALL void seq_chain_clear(SeqChain *ch, uint8_t pat_idx)
{
    int i;
    if (!ch) return;
    ch->chain_len = 0;
    ch->chain_on = 0;
    for (i = 0; i < SQ_NCHAIN; i++) ch->chain_rep[i] = 1u;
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
            if (stp && (stp->flags & SQF_NOTE)) return 1;
        }
    return 0;
}

SMALL int seq_copy_step(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_step,
                        const SeqPat *src_pat, uint8_t src_trk, uint8_t src_step)
{
    const SeqStep *sstp;
    const SeqLockEntry *slk;
    SeqStep tmp, *dstp;
    SeqLockEntry lk_tmp;
    int has_lk = 0;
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
    slk = seq_step_lock(src_pat, sstp);
    if (slk) { lk_tmp = *slk; has_lk = 1; }
    seq_step_clear(dst_pat, dst_trk, dst_step);
    dstp = seq_step_get_mut(dst_pat, dst_trk, dst_step);
    if (!dstp) return -1;
    tmp.lock_idx = SQ_LOCK_NONE;
    *dstp = tmp;
    if (has_lk) {
        SeqLockEntry *dlk = seq_step_lock_mut(dst_pat, dst_trk, dst_step);
        if (!dlk) return -1;
        *dlk = lk_tmp;
    }
    return 0;
}

SMALL int seq_copy_page(SeqPat *dst_pat, uint8_t dst_trk, uint8_t dst_page,
                        const SeqPat *src_pat, uint8_t src_trk, uint8_t src_page)
{
    int i, rc = 0;
    if (dst_page >= 4u || src_page >= 4u) return -1;
    for (i = 0; i < 16; i++)
        if (seq_copy_step(dst_pat, dst_trk, (uint8_t)(dst_page * 16u + (uint8_t)i),
                          src_pat, src_trk, (uint8_t)(src_page * 16u + (uint8_t)i)) != 0)
            rc = -1;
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
    dtr->drum_bus = str->drum_bus;
    dtr->vmode = str->vmode;
    dtr->len = str->len;
    dtr->speed = str->speed;
    dtr->level = str->level;
    dtr->pan = str->pan;
    dtr->mute = str->mute;
    dtr->solo = str->solo;
    dtr->rev_send = str->rev_send;
    dtr->del_send = str->del_send;
    dtr->strip = str->strip;
    for (i = 0; i < SQ_NSTEP; i++)
        if (seq_copy_step(dst_pat, dst_trk, (uint8_t)i, src_pat, src_trk, (uint8_t)i) != 0)
            rc = -1;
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
    edit_gen++;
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
        uint8_t t = a[i]; a[i] = b[i]; b[i] = t;
    }
    seq_commit_pat(pat_idx);
    return 1;
}

/* ---- Song v12 Serialization & v8..v11 -> v12 Migration -------------------------------- */
SMALL static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
SMALL static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
SMALL static uint32_t seq_crc32(uint32_t c, const uint8_t *p, uint32_t n)
{
    while (n--) {
        int b;
        c ^= *p++;
        for (b = 0; b < 8; b++)
            c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1u)));
    }
    return c;
}

#define SONG_HDR 16u
#define SONG_TOP 28u
#define SONG_TOP_V10_EXTRA 34u
#define SONG_TRK_V8 13
#define SONG_TRK_V9 19
#define SONG_TRK_V12 29           /* 12 track fields + 17 TrackStrip */
#define SONG_STEP_V11 14
#define SONG_STEP_V12 10          /* grouped by track: step, flags, notes[4], vel, len, micro, cond */
#define SONG_EUC_V12 8            /* 1 Euclid per track */
#define SONG_LOCK_BUDGET 820u     /* sparse lock payload budget per pattern */
#define SONG_PAT_V12_MAX (3u + SQ_NTRK * SONG_TRK_V12 + 1u + SONG_EUC_V12 * 5u + SQ_NTRK + SQ_NACTIVE * SONG_STEP_V12 + SONG_LOCK_BUDGET)
typedef char a_song_part_fits[SONG_HDR + SONG_TOP + SONG_TOP_V10_EXTRA + 2u * SONG_PAT_V12_MAX + 7u <= SQ_PART_MAX ? 1 : -1];

static seq_read_fn song_rd;
static seq_write_fn song_wr;
static uint8_t *song_buf;

void seq_store_io(seq_read_fn rd, seq_write_fn wr, uint8_t *buf)
{
    song_rd = rd;
    song_wr = wr;
    song_buf = buf;
}

/* Compute 12-bit sparse presence mask for a SeqLockEntry */
SMALL static uint16_t lock_mask_of(const SeqLockEntry *e)
{
    uint16_t m = 0u;
    int i;
    for (i = 0; i < 4; i++)
        if (e->src[i] <= 100u) m |= (uint16_t)(1u << i);
    if (e->cutoff <= 100u)  m |= 1u << SQLP_CUTOFF;
    if (e->reso <= 100u)    m |= 1u << SQLP_RESO;
    if (e->drive <= 100u)   m |= 1u << SQLP_DRIVE;
    if (e->decay <= 100u)   m |= 1u << SQLP_DECAY;
    if (e->send_ec <= 100u) m |= 1u << SQLP_SEND_EC;
    if (e->send_rv <= 100u) m |= 1u << SQLP_SEND_RV;
    if (e->sound_slot != 0xFFu) m |= 1u << SQLP_SOUND;
    if (e->retrig != 0u)    m |= 1u << SQLP_RETRIG;
    return m;
}

SMALL static uint8_t *enc_pat_v12(uint8_t *d, int p)
{
    const SeqPat *pat = seq_live_pat((uint8_t)p);
    uint8_t *count;
    uint32_t lk_used = 0u;
    int t, s, n;

    *d++ = pat->mlen;
    *d++ = pat->swing;
    *d++ = pat->choke_flags;

    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        const TrackStrip *ts = &tr->strip;
        *d++ = tr->inst;      *d++ = tr->algo;     *d++ = tr->drum_bus; *d++ = tr->len;
        *d++ = tr->speed;     *d++ = tr->level;    *d++ = (uint8_t)tr->pan;
        *d++ = tr->mute;      *d++ = tr->solo;     *d++ = tr->rev_send; *d++ = tr->del_send;
        *d++ = tr->vmode;
        for (s = 0; s < 4; s++) *d++ = ts->src[s];
        for (s = 0; s < 4; s++) *d++ = ts->flt[s];
        for (s = 0; s < 4; s++) *d++ = ts->amp[s];
        for (s = 0; s < 4; s++) *d++ = ts->lfo[s];
        *d++ = ts->lfo_mode;
    }

    count = d++;
    for (t = 0, n = 0; t < SQ_NTRK; t++) {
        const SeqEuc *e = &euc_ui[p][t];
        if (e->pulses) {
            *d++ = (uint8_t)t;
            *d++ = e->pulses; *d++ = e->steps; *d++ = e->rot; *d++ = e->prob;
            n++;
        }
    }
    *count = (uint8_t)n;

    /* Steps grouped by track (saves 56 bytes vs per-step trk byte), with sparse lock bitmask */
    for (t = 0; t < SQ_NTRK; t++) {
        count = d++;
        n = 0;
        for (s = 0; s < SQ_NSTEP; s++) {
            const SeqStep *stp = seq_step_get(pat, (uint8_t)t, (uint8_t)s);
            const SeqLockEntry *lk;
            uint16_t lm = 0u;
            uint32_t lbytes = 0u;
            int k;
            if (!stp) continue;
            lk = seq_step_lock(pat, stp);
            if (lk) {
                lm = lock_mask_of(lk);
                if (lm) {
                    lbytes = 2u;
                    for (k = 0; k < SQLP_COUNT; k++)
                        if (lm >> k & 1u) lbytes++;
                    if (lk_used + lbytes > SONG_LOCK_BUDGET) {
                        lm = 0u;
                        lbytes = 0u;
                    }
                }
            }
            *d++ = (uint8_t)s;
            *d++ = (uint8_t)((stp->flags & 0x0Fu) | (lm ? 0x80u : 0u));
            for (k = 0; k < SQ_NPOLY; k++) *d++ = stp->notes[k];
            *d++ = stp->vel;
            *d++ = stp->len;
            *d++ = (uint8_t)stp->micro;
            *d++ = stp->cond;
            if (lm) {
                *d++ = (uint8_t)(lm & 0xFFu);
                *d++ = (uint8_t)(lm >> 8);
                for (k = 0; k < SQLP_COUNT; k++)
                    if (lm >> k & 1u)
                        *d++ = *lock_field((SeqLockEntry *)lk, (uint8_t)k);
                lk_used += lbytes;
            }
            n++;
        }
        *count = (uint8_t)n;
    }
    return d;
}

/* Decode Song v12 pattern */
SMALL static const uint8_t *dec_pat_v12(const uint8_t *d, const uint8_t *end, int p, int apply)
{
    SeqPat *pat = 0;
    int t, i, n, k, total_steps = 0;
    if (end - d < 3 + SQ_NTRK * SONG_TRK_V12 + 1)
        return 0;
    if (apply) {
        pat = seq_edit_pat((uint8_t)p);
        pat_init_defaults(pat);
        pat->mlen = d[0];
        pat->swing = d[1];
        pat->choke_flags = d[2];
        for (t = 0; t < SQ_NTRK; t++) {
            euc_ui[p][t].pulses = 0; euc_ui[p][t].steps = 16;
            euc_ui[p][t].rot = 0; euc_ui[p][t].prob = 100;
        }
    }
    d += 3;
    for (t = 0; t < SQ_NTRK; t++, d += SONG_TRK_V12) {
        if (!apply) continue;
        {
            SeqTrack *tr = &pat->trk[t];
            TrackStrip *ts = &tr->strip;
            tr->inst = d[0]; tr->algo = d[1]; tr->drum_bus = d[2] != 0; tr->len = d[3];
            tr->speed = d[4]; tr->level = d[5]; tr->pan = (int8_t)d[6];
            tr->mute = d[7] != 0; tr->solo = d[8] != 0; tr->rev_send = d[9]; tr->del_send = d[10];
            tr->vmode = d[11];
            for (k = 0; k < 4; k++) ts->src[k] = d[12 + k];
            for (k = 0; k < 4; k++) ts->flt[k] = d[16 + k];
            for (k = 0; k < 4; k++) ts->amp[k] = d[20 + k];
            for (k = 0; k < 4; k++) ts->lfo[k] = d[24 + k];
            ts->lfo_mode = d[28];
        }
    }
    n = *d++;
    if (n > SONG_EUC_V12 || end - d < n * 5 + SQ_NTRK)
        return 0;
    for (i = 0; i < n; i++, d += 5) {
        if (d[0] >= SQ_NTRK || d[1] > SQ_NSTEP || d[2] < 1 || d[2] > SQ_NSTEP || d[3] >= SQ_NSTEP || d[4] > 100)
            return 0;
        if (apply) {
            euc_ui[p][d[0]].pulses = d[1]; euc_ui[p][d[0]].steps = d[2];
            euc_ui[p][d[0]].rot = d[3]; euc_ui[p][d[0]].prob = d[4];
        }
    }
    for (t = 0; t < SQ_NTRK; t++) {
        if (d >= end) return 0;
        n = *d++;
        total_steps += n;
        if (total_steps > SQ_NACTIVE) return 0;
        for (i = 0; i < n; i++) {
            uint8_t step, fl;
            if (end - d < SONG_STEP_V12) return 0;
            step = d[0];
            fl = d[1];
            if (step >= SQ_NSTEP) return 0;
            if (apply) {
                SeqStep *stp = seq_step_get_mut(pat, (uint8_t)t, step);
                if (!stp) return 0;
                stp->flags = fl & 0x0Fu;
                for (k = 0; k < SQ_NPOLY; k++) stp->notes[k] = d[2 + k];
                stp->vel = d[6];
                stp->len = (uint8_t)iclamp(d[7], 1, 64);
                stp->micro = (int8_t)d[8];
                stp->cond = d[9];
            }
            d += SONG_STEP_V12;
            if (fl & 0x80u) {
                uint16_t lm;
                if (end - d < 2) return 0;
                lm = (uint16_t)((uint16_t)d[0] | ((uint16_t)d[1] << 8));
                d += 2;
                for (k = 0; k < SQLP_COUNT; k++) {
                    if (lm >> k & 1u) {
                        if (d >= end) return 0;
                        if (apply)
                            seq_lock_set(pat, (uint8_t)t, step, (uint8_t)k, *d);
                        d++;
                    }
                }
            }
        }
    }
    if (apply)
        seq_commit_pat((uint8_t)p);
    return d;
}

/* Migrate legacy Song v8..v11 patterns cleanly into V08 Song v12! */
SMALL static const uint8_t *dec_pat_legacy(const uint8_t *d, const uint8_t *end, int p, int apply, int ver)
{
    SeqPat *pat = 0;
    uint8_t was_drum[SQ_NTRK];
    int t, i, n, k, locks = 0, trk_sz = ver >= 9 ? SONG_TRK_V9 : SONG_TRK_V8;
    if (end - d < 2 + SQ_NTRK * trk_sz + 1)
        return 0;
    if (apply) {
        pat = seq_edit_pat((uint8_t)p);
        pat_init_defaults(pat);
        pat->mlen = d[0];
        pat->swing = d[1];
    }
    d += 2;
    for (t = 0; t < SQ_NTRK; t++, d += trk_sz) {
        uint8_t old_inst = d[0];
        was_drum[t] = d[2] != 0;
        if (!apply) continue;
        if (ver <= 10) {
            if (old_inst == 12u) old_inst = 8u;
            else if (old_inst > 12u) old_inst--;
        }
        {
            SeqTrack *tr = &pat->trk[t];
            uint8_t mi = v08_migrate_inst(old_inst);
            tr->inst = mi;
            tr->algo = d[1] < NALGOS(mi) ? d[1] : 0u;
            tr->drum_bus = mach_meta[mi].def_drum_bus;
            tr->vmode = mach_meta[mi].def_vmode;
            strip_default(&tr->strip, mi);
            tr->len = d[3]; tr->speed = d[4]; tr->level = d[5]; tr->pan = (int8_t)d[6];
            tr->mute = d[7] != 0; tr->solo = d[8] != 0; tr->rev_send = d[9]; tr->del_send = d[10];
        }
    }
    /* Skip legacy SeqSound[n] (5 B each), applying whole-track sounds to strip.src */
    n = *d++;
    if (n > 16 || end - d < n * 5 + 1) return 0;
    for (i = 0; i < n; i++, d += 5) {
        if ((d[0] >> 4) >= SQ_NTRK || (d[0] & 15u) > 12u) return 0;
        if (apply && (d[0] & 15u) == 12u) {
            for (k = 0; k < 4; k++)
                pat->trk[d[0] >> 4].strip.src[k] = d[k + 1] > 100u ? 100u : d[k + 1];
        }
    }
    /* Legacy Euclid */
    n = *d++;
    if (n > 16 || end - d < n * 5 + 1) return 0;
    for (i = 0; i < n; i++, d += 5) {
        if ((d[0] >> 4) >= SQ_NTRK || (d[0] & 15u) >= SQ_NLANE || d[1] > SQ_NSTEP || d[2] < 1 || d[2] > SQ_NSTEP ||
            d[3] >= SQ_NSTEP || d[4] > 100) return 0;
        if (apply && (d[0] & 15u) == 0u) {
            euc_ui[p][d[0] >> 4].pulses = d[1]; euc_ui[p][d[0] >> 4].steps = d[2];
            euc_ui[p][d[0] >> 4].rot = d[3]; euc_ui[p][d[0] >> 4].prob = d[4];
        }
    }
    /* Legacy Steps */
    n = *d++;
    if (n > SQ_NACTIVE) return 0;
    for (i = 0; i < n; i++) {
        int nl;
        if (end - d < SONG_STEP_V11 || d[0] >= SQ_NTRK || d[1] >= SQ_NSTEP) return 0;
        nl = d[13];
        locks += nl;
        if (locks > 96 || end - d < SONG_STEP_V11 + nl * 2) return 0;
        if (apply) {
            SeqStep *stp = seq_step_get_mut(pat, d[0], d[1]);
            if (!stp) return 0;
            stp->flags = d[2] & (SQF_NOTE | SQF_LOCK | SQF_SLIDE);
            if (was_drum[d[0]]) {
                uint16_t lm = (uint16_t)((uint16_t)d[3] | ((uint16_t)d[4] << 8));
                int nn = 0;
                for (k = 0; k < SQ_NLANE && nn < SQ_NPOLY; k++)
                    if (lm >> k & 1u) stp->notes[nn++] = (uint8_t)(60 + k + 1);
            } else {
                for (k = 0; k < SQ_NPOLY; k++) stp->notes[k] = d[3 + k];
            }
            stp->vel = d[7];
            stp->len = (uint8_t)iclamp(d[8], 1, 64);
            stp->micro = (int8_t)d[9];
            stp->cond = d[10];
            stp->ratchet = d[11];
            stp->rat_rate = d[12];
            for (k = 0; k < nl; k++) {
                uint8_t lp = d[SONG_STEP_V11 + k * 2];
                uint8_t lv = d[SONG_STEP_V11 + k * 2 + 1];
                if (lp < 4u)
                    seq_lock_set(pat, d[0], d[1], lp, lv);
            }
        }
        d += SONG_STEP_V11 + nl * 2;
    }
    if (apply)
        seq_commit_pat((uint8_t)p);
    return d;
}

SMALL static int song_part(int len, int part, int apply)
{
    const uint8_t *b = song_buf, *d, *end;
    uint32_t n;
    int i;
    if (len < (int)SONG_HDR || len > (int)SQ_PART_MAX || get_u32(b) != SQ_SONG_MAGIC ||
        (b[4] < 8u || b[4] > SQ_SONG_VER) || b[5] != part)
        return 0;
    n = (uint32_t)b[6] | (uint32_t)b[7] << 8;
    if ((uint32_t)len != SONG_HDR + n || get_u32(b + 12) != ~seq_crc32(seq_crc32(~0u, b, 12), b + SONG_HDR, n))
        return 0;
    d = b + SONG_HDR;
    end = d + n;
    if (part == 0) {
        int extra = (b[4] >= 10) ? (int)SONG_TOP_V10_EXTRA : 0;
        if (end - d < (int)SONG_TOP + extra || d[6] > SQ_NCHAIN)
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
            for (i = 0; i < 4; i++) chain_work.sc[i] = d[24 + i];
            if (b[4] >= 10) {
                const uint8_t *ex = d + SONG_TOP;
                chain_work.chain_on = ex[0];
                for (i = 0; i < SQ_NCHAIN; i++) chain_work.chain_rep[i] = ex[1 + i];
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
    for (i = 0; i < 2; i++) {
        d = (b[4] >= 12u) ? dec_pat_v12(d, end, part * 2 + i, apply)
                          : dec_pat_legacy(d, end, part * 2 + i, apply, b[4]);
        if (!d) return 0;
    }
    if (part == 0 && b[4] >= 12u && (end - d == 2 || end - d == 4 || end - d == 7)) {
        if (apply) {
            chain_work.master_glue = d[0] <= 100u ? d[0] : 0u;
            chain_work.sc_src = d[1] < SQ_NTRK ? d[1] : 0u;
            if (end - d >= 4) {
                chain_work.sc_mode = d[2] ? 1u : 0u;
                chain_work.rumble = d[3] <= 100u ? d[3] : 0u;
            } else {
                chain_work.sc_mode = 0u;
                chain_work.rumble = 0u;
            }
            if (end - d >= 7) {
                chain_work.sc_curve = d[4] <= 3u ? d[4] : (uint8_t)(d[4] < 34u ? 0u : d[4] < 68u ? 1u : 2u);
                chain_work.glue_hpf = d[5] <= 4u ? d[5] : 2u;
                chain_work.rumble_tail = d[6] <= 100u ? d[6] : 45u;
            } else {
                chain_work.sc_curve = 1u;
                chain_work.glue_hpf = 2u;
                chain_work.rumble_tail = 45u;
            }
            seq_chain_commit();
        }
        d = end;
    } else if (part == 0 && apply) {
        chain_work.master_glue = 0u;
        chain_work.sc_src = 0u;
        chain_work.sc_mode = 0u;
        chain_work.rumble = 0u;
        chain_work.sc_curve = 1u;
        chain_work.glue_hpf = 2u;
        chain_work.rumble_tail = 45u;
        seq_chain_commit();
    }
    return d == end;
}

SMALL static int song_read(int slot, int bank, int part)
{
    return song_rd ? song_rd((uint32_t)(slot * 4 + bank * 2 + part), song_buf, SQ_PART_MAX) : -1;
}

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

SMALL static int song_best(int slot, uint32_t *gen)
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
    bank = song_best(slot, &g) == 0;
    for (i = 0; i < (int)SQ_STORE_OBJS; i++)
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
            for (i = 0; i < SQ_NCHAIN; i++) *d++ = ch->chain[i];
            for (i = 0; i < 4; i++) *d++ = chain_work.sc[i];
            *d++ = ch->chain_on;
            for (i = 0; i < SQ_NCHAIN; i++) *d++ = ch->chain_rep[i] ? ch->chain_rep[i] : 1u;
            *d++ = ch->pat_mfx_set;
            for (p = 0; p < SQ_NPAT; p++)
                for (k = 0; k < 4; k++) *d++ = ch->pat_mfx[p][k];
        }
        for (i = 0; i < 2; i++)
            d = enc_pat_v12(d, part * 2 + i);
        if (part == 0) {
            const SeqChain *ch2 = seq_chain_live();
            *d++ = ch2->master_glue <= 100u ? ch2->master_glue : 0u;
            *d++ = ch2->sc_src < SQ_NTRK ? ch2->sc_src : 0u;
            *d++ = ch2->sc_mode ? 1u : 0u;
            *d++ = ch2->rumble <= 100u ? ch2->rumble : 0u;
            *d++ = ch2->sc_curve <= 3u ? ch2->sc_curve : 1u;
            *d++ = ch2->glue_hpf <= 4u ? ch2->glue_hpf : 2u;
            *d++ = ch2->rumble_tail <= 100u ? ch2->rumble_tail : 45u;
        }
        n = (uint32_t)(d - song_buf) - SONG_HDR;
        put_u32(song_buf, SQ_SONG_MAGIC);
        song_buf[4] = SQ_SONG_VER;
        song_buf[5] = (uint8_t)part;
        song_buf[6] = (uint8_t)n;
        song_buf[7] = (uint8_t)(n >> 8);
        put_u32(song_buf + 8, gen);
        put_u32(song_buf + 12, ~seq_crc32(seq_crc32(~0u, song_buf, 12), song_buf + SONG_HDR, n));
        if (song_wr((uint32_t)(slot * 4 + bank * 2 + part), song_buf, SONG_HDR + n) != 0)
            return -1;
    }
    song_dirty = 0;
    st.trk_ov_mask = 0u;
    st.trk_ov_flags = 0u;
    h1_state_touch();
    return 0;
}

SMALL int seq_song_load(int slot)
{
    uint32_t gen;
    int bank, part;
    if (slot < 0 || slot >= (int)SQ_NSLOTS || playing || (bank = song_best(slot, &gen)) < 0)
        return -1;
    for (part = 0; part < 2; part++)
        if (!song_part(song_read(slot, bank, part), part, 1))
            return -1;
    undo_valid = 0;
    song_dirty = 0;
    st.trk_ov_mask = 0u;
    st.trk_ov_flags = 0u;
    return 0;
}

int seq_song_dirty(void) { return song_dirty != 0; }
void seq_song_mark_dirty(void) { song_dirty = 1; }

SMALL int seq_song_boot(void)
{
    uint32_t best = 0;
    int slot, at = -1;
    uint8_t keep_ov = st.trk_ov_mask;
    if (st.trk_ov_flags & 1u)                    /* ALL RESET requested clean V08 kit on boot */
        return -1;
    for (slot = 0; slot < (int)SQ_NSLOTS; slot++) {
        uint32_t g = seq_song_gen(slot);
        if (g > best) best = g, at = slot;
    }
    if (at < 0 || seq_song_load(at) != 0)
        return -1;
    st.trk_ov_mask = keep_ov;
    h1_state_apply_ov();                         /* preserve newer HOME/State v12 track edits over older Song */
    return at;
}

/* ---- Transport & Audio-Side Clock ----------------------------------------------------- */
SMALL void seq_skip_set(uint8_t trk, uint8_t step, unsigned bits, uint32_t ticks)
{
    if (trk >= SQ_NTRK) return;
    bits |= seq_skip_get(trk, step, master_tick);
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
    for (i = 0; i < SQ_NTRK; i++) skip_st[i].bits = 0;
    queued = SQ_NPAT;
    sync_snapshots();
    if (on) {
        const SeqChain *ch = seq_chain_live();
        playing = 0;
        master_tick = 0; mpos = 0; pat_tick = 0; pat_loop = 0;
        cur_chain_idx = 0; cur_chain_rep = 0;
        chain_entered = (uint8_t)(ch->chain_on && ch->chain_len > 0);
        cur_pat = chain_entered ? ch->chain[0] : ch->start_pat;
        prefired = 0; prefired_next = 0;
        zero_bytes(prev_cond_ok, (uint32_t)sizeof(prev_cond_ok));
        zero_bytes(rat_st, (uint32_t)sizeof(rat_st));
        tick_frac = 1.0f;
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
uint32_t seq_pat_tick(void) { return pat_tick; }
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
        if (!chain_entered) return ch->chain[0];
        uint8_t idx = cur_chain_idx < ch->chain_len ? cur_chain_idx : 0u;
        uint8_t want = ch->chain_rep[idx] ? ch->chain_rep[idx] : 1u;
        if (cur_chain_rep + 1u < want) return ch->chain[idx];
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
        uint32_t a = (code >> 3) + 1u, b = (code & 7u) + 1u;
        ok = ((loop_n % b) == (a - 1u));
    }
    prev_cond_ok[trk_idx] = (uint8_t)ok;
    return ok;
}

static uint8_t retrig_vel(uint8_t base_vel, uint8_t idx, uint8_t cnt, uint8_t vcurve)
{
    int v = base_vel ? (int)base_vel : 127;
    int den = cnt > 1u ? (int)(cnt - 1u) : 1;
    if (vcurve == 1u)      v = (v * (22 + (78 * (int)idx) / den)) / 100;       /* dramatic UP crescendo */
    else if (vcurve == 2u) v = (v * (100 - (80 * (int)idx) / den)) / 100;      /* dramatic DN fade */
    else if (vcurve == 3u) v = (idx == 0u || idx + 1u == cnt) ? imin(127, v + 22) : (v * 38) / 100; /* punchy ACC */
    return (uint8_t)iclamp(v, 1, 127);
}

static void emit_step(uint8_t pat_idx, uint8_t trk_idx, uint8_t step_idx, uint8_t pre,
                      uint32_t loop_n, const SeqStep *stp, seq_fire_fn cb, void *ctx)
{
    const SeqPat *pat = seq_live_pat(pat_idx);
    const SeqLockEntry *lk = seq_step_lock(pat, stp);
    uint8_t base_vel = (stp->flags & SQF_ACC) ? 127u : (stp->vel ? stp->vel : 127u);
    uint8_t vcurve = 0u, rcnt = 1u;
    SeqFire ev;
    if (!eval_cond(stp->cond, trk_idx, loop_n))
        return;
    if ((stp->flags & SQF_NOTE) && lk && lk->retrig != 0u) {
        uint8_t rate = lk->retrig & 7u;
        uint32_t per = RETRIG_TICKS[rate < 7u ? rate : 2u];
        rcnt = (uint8_t)(((lk->retrig >> 3) & 7u) + 1u);
        vcurve = (uint8_t)((lk->retrig >> 6) & 3u);
        if (rcnt > 1u) {
            rat_st[trk_idx].rem = (uint8_t)(rcnt - 1u);
            rat_st[trk_idx].idx = 1u;
            rat_st[trk_idx].cnt = rcnt;
            rat_st[trk_idx].vcurve = vcurve;
            rat_st[trk_idx].pat = pat_idx;
            rat_st[trk_idx].step = step_idx;
            rat_st[trk_idx].period = per;
            rat_st[trk_idx].next_tick = master_tick + per;
        } else {
            rat_st[trk_idx].rem = 0u;
        }
    } else if ((stp->flags & SQF_NOTE) && stp->ratchet > 1u) {
        uint32_t per = RAT_TICKS[stp->rat_rate < 3u ? stp->rat_rate : 0u];
        rcnt = stp->ratchet;
        rat_st[trk_idx].rem = (uint8_t)(stp->ratchet - 1u);
        rat_st[trk_idx].idx = 1u;
        rat_st[trk_idx].cnt = rcnt;
        rat_st[trk_idx].vcurve = 0u;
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
    ev.vel_ov = (rcnt > 1u || (stp->flags & SQF_ACC)) ? retrig_vel(base_vel, 0u, rcnt, vcurve) : 0u;
    ev.pad_f = 0u;
    ev.master_tick = master_tick;
    ev.st = stp;
    cb(&ev, ctx);
}

static uint32_t pat_ticks(const SeqPat *pat)
{
    const uint32_t bar = 16u * (uint32_t)SQ_PPQ16;
    uint32_t m = (uint32_t)pat->mlen * SQ_PPQ16, n = m;
    int t, s;
    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        uint32_t l = (uint32_t)(tr->len ? tr->len : 16u) * seq_speed_ticks(tr->speed);
        if (l <= n) continue;
        if (tr->len != 16u || tr->speed != SQ_SPD_1) { n = l; continue; }
        for (s = 0; s < SQ_NSTEP; s++)
            if (tr->step_idx[s] != SQ_STEP_NONE) { n = l; break; }
    }
    if (n > m && (pat->mlen & 15u) == 0u && (n % bar) != 0u)
        n += bar - (n % bar);
    return n;
}

static void tick_one(seq_fire_fn cb, void *ctx)
{
    const SeqPat *pat = seq_live_pat(cur_pat);
    const SeqChain *ch = seq_chain_live();
    uint32_t mlen_ticks = pat_ticks(pat), rem;
    uint8_t next_pat = queued;
    int switching;
    uint8_t t;

    if (next_pat >= SQ_NPAT) next_pat = next_pattern_of(ch);
    switching = (next_pat != cur_pat);
    if (mlen_ticks == 0u) mlen_ticks = SQ_PPQ16;
    if (mpos >= mlen_ticks) mpos %= mlen_ticks;
    rem = mlen_ticks - mpos;

    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        uint32_t st_ticks = seq_speed_ticks(tr->speed);
        uint32_t len = tr->len ? tr->len : 16u;
        uint32_t l_ticks = len * st_ticks;
        uint32_t tpos = pat_tick % l_ticks;
        uint32_t s_cur = tpos / st_ticks;
        uint32_t cands[3];
        int nc = 0, ci;

        cands[nc++] = s_cur;
        if (len > 1u) {
            cands[nc++] = (s_cur + len - 1u) % len;
            if (len > 2u) cands[nc++] = (s_cur + 1u) % len;
        }
        for (ci = 0; ci < nc; ci++) {
            uint32_t s = cands[ci];
            const SeqStep *stp = seq_step_get(pat, t, (uint8_t)s);
            int32_t ft, wrapped;
            if (!stp || !(stp->flags & (SQF_NOTE | SQF_LOCK))) continue;
            if (s == 0u && pat_tick < st_ticks && (prefired & (1u << t))) continue;
            ft = step_fire_tick(pat, stp, s, st_ticks);
            if (s == 0u && master_tick == 0u && ft < 0) {
                emit_step(cur_pat, t, 0u, 0u, pat_loop, stp, cb, ctx);
                prefired |= (uint8_t)(1u << t);
                continue;
            }
            if (s == 0u && ft < 0 && switching && rem <= st_ticks) continue;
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
        /* Process pending retrig AFTER new step triggers so adjacent steps cleanly cancel old rolls! */
        if (rat_st[t].rem > 0u && rat_st[t].next_tick == master_tick) {
            RatState *rs = &rat_st[t];
            const SeqStep *rstp = seq_step_get(seq_live_pat(rs->pat), t, rs->step);
            if (cb && rstp) {
                SeqFire rev;
                uint8_t bv = (rstp->flags & SQF_ACC) ? 127u : (rstp->vel ? rstp->vel : 127u);
                rev.pat = rs->pat; rev.trk = t; rev.step = rs->step;
                rev.prefired = 0u; rev.slide = 0u; rev.ratchet_idx = rs->idx;
                rev.vel_ov = retrig_vel(bv, rs->idx, rs->cnt ? rs->cnt : 2u, rs->vcurve);
                rev.pad_f = 0u;
                rev.master_tick = master_tick; rev.st = rstp;
                cb(&rev, ctx);
            }
            rs->rem--; rs->idx++; rs->next_tick += rs->period;
        }
    }

    master_tick++; pat_tick++; mpos++;
    if (mpos >= mlen_ticks) {
        uint8_t prev_pat = cur_pat;
        mpos = 0u;
        if (queued < SQ_NPAT) {
            cur_pat = next_pat; queued = SQ_NPAT; cur_chain_rep = 0u; pat_loop = 0u;
        } else if (ch->chain_on && ch->chain_len > 0) {
            if (!chain_entered) {
                cur_chain_idx = 0u; cur_chain_rep = 0u; cur_pat = ch->chain[0]; chain_entered = 1u;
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
            chain_entered = 0u; cur_chain_rep = 0u; pat_loop++;
        }
        if (cur_pat != prev_pat) {
            pat_tick = 0u;
            zero_bytes(rat_st, (uint32_t)sizeof(rat_st)); /* P2-3: cancel stale pattern retrigs */
        }
        prefired = prefired_next; prefired_next = 0u;
    }
}

void seq_step_ticks(uint32_t nticks, seq_fire_fn cb, void *ctx)
{
    if (!playing) return;
    sync_snapshots();
    while (nticks--) { tick_one(cb, ctx); sync_snapshots(); }
}

void seq_advance_frames(uint32_t nframes, f32 sr, seq_fire_fn cb, void *ctx)
{
    f32 tps;
    uint32_t whole;
    if (!playing || sr <= 0.0f) return;
    sync_snapshots();
    tps = (f32)iclamp(st.glo[0], 40, 240) * ((f32)SQ_PPQ16 * 4.0f / 60.0f);
    tick_frac += (f32)nframes * (tps / sr);
    whole = (uint32_t)tick_frac;
    if (whole > 0u) {
        tick_frac -= (f32)whole;
        seq_step_ticks(whole, cb, ctx);
    }
}

f32 seq_beat_phase(void)
{
    f32 b = ((f32)(mpos % (SQ_PPQ16 * 4u)) + tick_frac) * (1.0f / (f32)(SQ_PPQ16 * 4u));
    if (b < 0.0f) b = 0.0f;
    if (b >= 1.0f) b -= 1.0f;
    return b;
}
