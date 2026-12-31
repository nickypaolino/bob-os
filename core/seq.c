/* BOB-OS V08 — Universal 8-Track Digitakt + Syntakt Sequencer (Song v13).
 *
 * 5-slot atomic pointer-swap pat_pool[5]: 4 immutable active patterns (A..D) + 1 UI edit slot.
 * Every track T1..T8 is universal (any Machine M0..M9) with its own 17-byte TrackStrip and
 * 128-entry Digitakt Sparse Lock Pool (SeqLockEntry[SEQ_MAX_LOCKS], 12 bytes exact).
 * Song v13 serializes sparsely into 2x SQ_PART_MAX (3584 B) flash parts with compile-time
 * proof, and refuses older (< v13) saves cleanly. */
#include "seq.h"
#if defined(__clang__) && defined(H1_DEVICE) && !defined(PLAT_HOST) && __clang_major__ >= 5
#pragma clang attribute push (__attribute__((minsize)), apply_to = function)
#endif
#include "internal.h"
#include "reverb.h"
#include "mach_synth.h"
#define TB3PO_ATTR SMALL
#define rng_f tb3po_rng_f
#include "../third_party/x0x/tb3po.c"
#undef rng_f
_Static_assert(sizeof(SeqTb3po) == sizeof(tb3po_cfg_t), "SeqTb3po matches tb3po_cfg_t");

static const uint8_t SPEED_TICKS[SQ_NSPEED] = {
    192, /* SQ_SPD_1_8 */
     96, /* SQ_SPD_1_4 */
     48, /* SQ_SPD_1_2 */
     32, /* SQ_SPD_3_4 */
     24, /* SQ_SPD_1   */
     16, /* SQ_SPD_3_2 */
     12  /* SQ_SPD_2   */
};

/* The kit at switch-on (INIT 1): 909 kit + MOOG BASS + STAB + FM-4BOB + crisp Juno pluck */
static const uint8_t DEF_KIT[SQ_NTRK][3] = {     /* machine, algorithm, level */
    {MACH_KICK,      0, 82},                     /* T1: 909 KICK */
    {MACH_SNARE,     0, 82},                     /* T2: 909 SNARE */
    {MACH_HATS,      0, 82},                     /* T3: 909 CLOSED, chokes T4 */
    {MACH_HATS,      1, 82},                     /* T4: 909 OPEN */
    {MACH_BASS,     21, 82},                     /* T5: MOOG BASS (fat, warm, round, smooth decay) */
    {MACH_STAB,      1, 82},                     /* T6: STAB (DUB-1 SAWS — 20 lightweight stabs) */
    {MACH_FM,        4, 82},                     /* T7: FM-4BOB (RHODES) */
    {MACH_JUNO,     11, 76},                     /* T8: JUNO (B24 BRIGHT PLUCK — tamed, musical) */
};

/* 5-slot atomic pattern pool + compact single-track undo + TB-3PO per-(pat,trk) state */
#define SQ_UNDO_CELLS 96u
typedef struct SeqUndoTrack {
    SeqTrack     trk;
    SeqStep      steps[SQ_NSTEP];
    SeqLockCell  lock_cells[SQ_UNDO_CELLS];
    uint8_t      lock_next[SQ_UNDO_CELLS];
    uint8_t      lock_of[SQ_NSTEP];
    uint8_t      mutes[SQ_NTRK];
    uint8_t      solos[SQ_NTRK];
} SeqUndoTrack;

const char *const TB3PO_STYLE_NAMES[SQ_TB3PO_NSTYLES] = {"ACID", "TECHNO", "FUNK", "SUB"};
static SeqPat      pat_pool[SQ_NPAT + 1] H1_POOL;
static SeqUndoTrack undo_trk H1_POOL;
static tb3po_cfg_t tb3po_ui[SQ_NPAT][SQ_NTRK];
static uint8_t     tb3po_style[SQ_NPAT][SQ_NTRK];
static uint32_t    tb3po_rng[SQ_NPAT][SQ_NTRK];
static SeqChain chain_buf[2];
static SeqChain chain_work;

static volatile uint8_t pat_slot[SQ_NPAT];
static uint8_t  work_slot;
static uint8_t  work_pat;
static volatile uint8_t pending_pat;
static volatile uint8_t pending_slot;
static volatile uint8_t chain_active;
static volatile uint8_t chain_pending;
static uint8_t    undo_idx, undo_valid, undo_trk_id, undo_is_mute;
static uint8_t    tb_undo_valid, tb_undo_pat, tb_undo_trk, tb_undo_style;
static tb3po_cfg_t tb_undo_cfg;
static uint32_t   tb_undo_rng;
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

SMALL void seq_lock_entry_clear(SeqLockEntry *e)
{
    int i;
    for (i = 0; i < SQLP_COUNT; i++) e->v[i] = 0xFFu;
    e->v[SQLP_RETRIG] = 0u;
}

SMALL uint8_t seq_lock_max_val(uint8_t param)
{
    switch (param) {
    case SQLP_SOUND:    return 255u;
    case SQLP_RETRIG:   return 255u;
    case SQLP_FTYPE:    return (uint8_t)(FLT_NTYPES - 1);
    case SQLP_LFO_WAVE: return 5u;
    case SQLP_LFO_DEST: return (uint8_t)(LFOD_COUNT - 1);
    case SQLP_LFO_MODE: return (uint8_t)(LFO_NMODES - 1);
    case SQLP_CHORUS:   return 1u;
    default:            return 100u;
    }
}

SMALL static void lock_cell_clear(SeqLockCell *c)
{
    c->p0 = 0xFFu; c->v0 = 0xFFu;
    c->p1 = 0xFFu; c->v1 = 0xFFu;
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
        tr->inst = DEF_KIT[t][0];
        tr->algo = DEF_KIT[t][1];
        tr->drum_bus = mach_meta[tr->inst].def_drum_bus;
        tr->vmode = mach_meta[tr->inst].def_vmode;
        tr->len = 16;
        tr->speed = SQ_SPD_1;
        tr->level = DEF_KIT[t][2];
        tr->pan = 0;
        strip_default(&tr->strip, tr->inst, tr->algo);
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

    for (s = 0; s < (int)SQ_LOCK_CELLS; s++) {
        lock_cell_clear(&p->lock_cells[s]);
        p->lock_next[s] = (s + 1 < (int)SQ_LOCK_CELLS) ? (uint8_t)(s + 1) : SQ_LOCK_NONE;
    }
    p->lock_free = 0;
    p->lock_used = 0;
    p->lock_cells_used = 0;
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
    for (t = s = 0; t < SQ_NTRK; t++)            /* one solo at most */
        if (pat->trk[t].solo && s++) pat->trk[t].solo = 0;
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
        if (stp->lock_idx != SQ_LOCK_NONE && stp->lock_idx >= SQ_LOCK_CELLS) {
            stp->lock_idx = SQ_LOCK_NONE;
            stp->flags &= (uint8_t)~SQF_LOCK;
        }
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
    if (ch->sc[0] > 100u) ch->sc[0] = 100u;
    if (ch->sc[1] >= PUMP_NTRIG) ch->sc[1] = PUMP_KICK;
    ch->sc[2] = (uint8_t)(ch->sc[2] < 10u ? 10u : ch->sc[2] > 100u ? 100u : ch->sc[2]);
    if (ch->sc[3] > 3u) ch->sc[3] = 1u;
    if (ch->master_glue > 100u) ch->master_glue = 100u;
    if (ch->rumble > 100u) ch->rumble = 100u;
    if (ch->glue_hpf > 4u) ch->glue_hpf = 2u;
    if (ch->rumble_tail > 100u) ch->rumble_tail = 45u;
    if ((ch->fx_flags & ECHO_FLAG_MODE_MASK) >= ECHO_NMODE)      /* the DigiTech modes are gone */
        ch->fx_flags = (uint8_t)((ch->fx_flags & ~ECHO_FLAG_MODE_MASK) | ECHO_RE_TAPE);
    ch->pat_mfx_set &= 0x0Fu;
    for (p = 0; p < SQ_NPAT; p++) {
        if (ch->pat_mfx[p][0] > 100u) ch->pat_mfx[p][0] = 100u;
        if (ch->pat_mfx[p][1] > 7u)   ch->pat_mfx[p][1] = 7u;
        if (ch->pat_mfx[p][2] > 100u) ch->pat_mfx[p][2] = 100u;
        if (ch->pat_mfx[p][3] > 100u) ch->pat_mfx[p][3] = 100u;
    }
    for (i = 0; i < SQ_NTRK; i++) {
        uint8_t mch = MIDI_CFG_CH(ch->midi_cfg[i]);
        uint8_t mmd = MIDI_CFG_MODE(ch->midi_cfg[i]);
        if (mch > 16u) mch = (uint8_t)(i + 1);
        if (mmd > MIDI_TRK_BOTH) mmd = MIDI_TRK_INT;
        ch->midi_cfg[i] = MIDI_CFG_PACK(mch, mmd);
    }
    {
        uint8_t clk = ch->midi_g[0] & 3u;
        uint8_t cc = (ch->midi_g[0] >> 2) & 3u;
        if (clk > MIDI_CLK_CONT) clk = MIDI_CLK_OFF;
        if (cc > MIDI_CC_PLK) cc = MIDI_CC_OFF;
        ch->midi_g[0] = (uint8_t)(clk | (cc << 2));
        ch->midi_g[1] &= (uint8_t)(MIDI_PORT_USB | MIDI_PORT_BLE | MIDI_BLE_BOOT);
        if (!(ch->midi_g[1] & (MIDI_PORT_USB | MIDI_PORT_BLE)))
            ch->midi_g[1] |= MIDI_PORT_USB;
    }
    if (ch->echo_time > 100u) ch->echo_time = 58u;
    if (ch->echo_fb > 115u) ch->echo_fb = 68u;
    if (ch->echo_tone > 100u) ch->echo_tone = 66u;
    if ((ch->echo_wow_pp & 0x7Fu) > 100u) ch->echo_wow_pp = (uint8_t)((ch->echo_wow_pp & 0x80u) | 34u);
    if (ch->chorus_mode > 3u) ch->chorus_mode = 0u;
    if (ch->chorus_amt > 100u) ch->chorus_amt = 70u;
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

/* The demo patterns, B, C and D (A opens empty) */
SMALL static void demo_put(SeqPat *p, uint8_t trk, uint8_t step, uint8_t note, uint8_t vel, uint8_t len, uint8_t flags)
{
    SeqStep *s = seq_step_get_mut(p, trk, step);
    if (!s) return;
    s->flags = (uint8_t)(SQF_NOTE | flags);
    s->notes[0] = (uint8_t)(note + 1u);
    s->vel = vel;
    s->len = len;
}
/* one bar of a drum: a velocity for each step where the text has a digit, 9 the loudest */
SMALL static void demo_row(SeqPat *p, uint8_t trk, const char *row)
{
    int i;
    for (i = 0; row[i]; i++)
        if (row[i] != '.') demo_put(p, trk, (uint8_t)i, 60, (uint8_t)(row[i] == '9' ? 127 : 14 * (row[i] - '0')), 4, 0);
}
/* one bar of the 303: {note or 0, flags} */
SMALL static void demo_acid(SeqPat *p, uint8_t trk, const uint8_t row[16][2])
{
    int i;
    for (i = 0; i < 16; i++)
        if (row[i][0]) demo_put(p, trk, (uint8_t)i, row[i][0], (row[i][1] & SQF_ACC) ? 127 : 96, 4, row[i][1]);
}

SMALL static void demo_chord(SeqPat *p, uint8_t trk, uint8_t step,
                             uint8_t n0, uint8_t n1, uint8_t n2, uint8_t n3,
                             uint8_t vel, uint8_t len)
{
    SeqStep *s = seq_step_get_mut(p, trk, step);
    if (!s) return;
    s->flags = SQF_NOTE;
    s->notes[0] = (uint8_t)(n0 + 1u);
    s->notes[1] = n1 ? (uint8_t)(n1 + 1u) : 0u;
    s->notes[2] = n2 ? (uint8_t)(n2 + 1u) : 0u;
    s->notes[3] = n3 ? (uint8_t)(n3 + 1u) : 0u;
    s->vel = vel;
    s->len = len;
}

SMALL static void pat_init_showcase(SeqPat *p, int pat_idx)
{
    /* Pattern B: ACID RAVE (909 kick, 606 hats, breathing squelchy 303 hook, clean sub counter-pulse, 909 RIDE, Juno RAVE LEAD) */
    static const uint8_t ACID_B[16][2] = {
        {33, SQF_ACC}, {45, SQF_SLIDE}, { 0, 0}, {36, 0},
        { 0, 0},       { 0, 0},         {40, SQF_ACC}, {45, SQF_SLIDE},
        { 0, 0},       {33, 0},         {48, SQF_ACC | SQF_SLIDE}, {45, 0},
        { 0, 0},       { 0, 0},         {36, 0}, {40, SQF_SLIDE}};
    static const uint8_t LEAD_B[8][4] = {
        { 0, 69, 114, 0},         { 2, 72, 104, SQF_SLIDE}, { 4, 76, 118, 0},         { 7, 74, 106, SQF_SLIDE},
        { 8, 72, 112, 0},         {10, 71, 102, 0},         {12, 69, 116, SQF_SLIDE}, {14, 76, 112, 0}};
    /* Pattern C: TECHNO (Driving Berlin Warehouse — ZERO 303 acid, rolling ANALOG SAW bass, FM DRUM, Juno upper-register ARP) */
    static const uint8_t TECH_BASS[16][3] = {
        {34,  92, 3}, {34,  86, 3}, {34, 104, 4}, {46,  92, 3},
        { 0,   0, 0}, {34,  86, 3}, {37, 102, 4}, {34,  88, 3},
        { 0,   0, 0}, {34,  86, 3}, {34, 104, 4}, {46,  94, 3},
        { 0,   0, 0}, {36,  90, 3}, {32, 102, 4}, {34,  88, 3}};
    static const uint8_t TECH_JARP[16][2] = {
        {70,  96}, {77,  76}, {73,  90}, {77,  74}, {72,  92}, {77,  74}, {80,  98}, {77,  76},
        {70,  94}, {77,  76}, {75,  92}, {77,  74}, {73,  96}, {80,  80}, {79,  94}, {77,  78}};
    /* Pattern D: DETROIT HOUSE (Shuffled pocket, round clean MOOG BASS, FM PERC, audible RHODES chords, Juno MORPHING PAD) */
    static const uint8_t HOUSE_MOOG[16][3] = {
        {36, 108, 6}, { 0,   0, 0}, { 0,   0, 0}, {31,  96, 3},
        {36, 104, 4}, { 0,   0, 0}, {39, 106, 5}, { 0,   0, 0},
        { 0,   0, 0}, {34,  98, 3}, {36, 108, 5}, { 0,   0, 0},
        {41, 104, 4}, { 0,   0, 0}, {43, 102, 4}, {34,  96, 4}};
    int i;

    if (pat_idx == 1) {                          /* B: ACID — 909 kick, 606 hats, original 303 hook, MOOG sub anchor, Juno LEAD */
        seq_track_set_inst(p, 0, MACH_KICK, 0);  /* 909 KICK */
        seq_track_set_inst(p, 1, MACH_SNARE, 0); /* 909 SNARE */
        p->trk[1].rev_send = 20u;
        seq_track_set_inst(p, 2, MACH_HATS, 4);  /* 606 CLOSED (clear of T4 open hats so OH rings free!) */
        seq_track_set_inst(p, 3, MACH_HATS, 5);  /* 606 OPEN */
        p->trk[3].strip.src[1] = 80u;
        seq_track_set_inst(p, 4, MACH_BASS, 0);  /* 303 SAW RAT */
        p->trk[4].strip.src[0] = 24u;
        p->trk[4].strip.src[1] = 66u;
        p->trk[4].strip.src[2] = 52u;
        p->trk[4].strip.src[3] = 38u;
        seq_track_set_inst(p, 5, MACH_BASS, 21); /* MOOG BASS clean sub counter-anchor in the 303 pockets */
        seq_track_set_inst(p, 6, MACH_CYMBAL, 0);/* 909 RIDE */
        seq_track_set_inst(p, 7, MACH_JUNO, 28); /* A51 LEAD 1 — soaring upper-register rave lead */
        p->trk[7].rev_send = 34u;
        p->trk[7].strip.lfo[1] = 24u;
        p->trk[7].strip.lfo[2] = 58u; /* bipolar: 50=0, 58=+16% gentle cutoff shimmer (never closes filter shut) */
        p->trk[7].strip.lfo[3] = LFOD_CUTOFF;
        demo_row(p, 0, "9...9...9...9.4.");
        demo_row(p, 1, "....9..4....9..5");
        demo_row(p, 2, "64..64..64..64..");
        demo_row(p, 3, "..8...8...8...8.");
        demo_acid(p, 4, ACID_B);
        demo_put(p, 5,  4, 33, 108, 6, 0);
        demo_put(p, 5, 12, 33, 108, 6, 0);
        demo_row(p, 6, "5.7.5.7.5.7.5.7.");
        for (i = 0; i < 8; i++)
            demo_put(p, 7, LEAD_B[i][0], LEAD_B[i][1], LEAD_B[i][2], 6, LEAD_B[i][3]);
    } else if (pat_idx == 2) {                   /* C: TECHNO — zero 303 acid; rolling ANALOG SAW bass, FM DRUM, Juno ARP */
        seq_track_set_inst(p, 0, MACH_KICK, 5);  /* PUNCH kick */
        seq_track_set_inst(p, 1, MACH_CLAP, 2);  /* DIGITAL clap */
        seq_track_set_inst(p, 2, MACH_HATS, 8);  /* DIGI CLOSED (clear of steps 2,6,10,14,15 so OH rings free!) */
        seq_track_set_inst(p, 3, MACH_HATS, 9);  /* DIGI OPEN */
        p->trk[3].strip.src[1] = 72u;
        seq_track_set_inst(p, 4, MACH_BASS, 26); /* ANALOG SAW rolling warehouse bass (non-acid!) */
        p->trk[4].strip.src[0] = 68u;
        seq_track_set_inst(p, 5, MACH_PERC, 9);  /* FM DRUM (deep Buchla FM perc) */
        seq_track_set_inst(p, 6, MACH_TOM, 7);   /* SIMMONS industrial toms */
        seq_track_set_inst(p, 7, MACH_JUNO, 11); /* B24 BRIGHT PLUCK — upper-register hypnotic ARP */
        p->trk[7].rev_send = 34u;
        p->trk[7].strip.amp[3] = 20u; /* crisp 16th-note pluck release so arp stays tight and clears on STOP */
        p->trk[7].strip.lfo[1] = 18u;
        p->trk[7].strip.lfo[2] = 60u; /* bipolar: 50=0, 60=+20% gentle arp cutoff movement */
        p->trk[7].strip.lfo[3] = LFOD_CUTOFF;
        demo_row(p, 0, "9...9...9...9.4.");
        demo_row(p, 1, "....8.......8...");
        demo_row(p, 2, "64..64..64..64..");
        demo_row(p, 3, "..8...8...8...8.");
        for (i = 0; i < 16; i++)
            if (TECH_BASS[i][0]) demo_put(p, 4, (uint8_t)i, TECH_BASS[i][0], TECH_BASS[i][1], TECH_BASS[i][2], 0);
        demo_row(p, 5, "..6..5...7..5...");
        demo_row(p, 6, "...5..6..7.6..8.");
        for (i = 0; i < 16; i++)
            demo_put(p, 7, (uint8_t)i, TECH_JARP[i][0], TECH_JARP[i][1], 3, 0);
    } else if (pat_idx == 3) {                   /* D: DETROIT HOUSE — shuffle, round MOOG BASS, FM PERC, RHODES, Juno MORPH PAD */
        p->swing = 57u;
        seq_track_set_inst(p, 0, MACH_KICK, 2);  /* ANALOG warm house kick */
        seq_track_set_inst(p, 1, MACH_CLAP, 0);  /* 909 CLAP */
        p->trk[1].rev_send = 24u;
        seq_track_set_inst(p, 2, MACH_HATS, 0);  /* 909 CLOSED (never chokes offbeat/step-15 open hat!) */
        seq_track_set_inst(p, 3, MACH_HATS, 1);  /* 909 OPEN */
        p->trk[3].strip.src[1] = 88u;
        seq_track_set_inst(p, 4, MACH_BASS, 21); /* MOOG BASS (fat, warm, round, clean!) */
        seq_track_set_inst(p, 5, MACH_PERC, 10); /* FM PERC (crisp 7:1 metallic FM perc) */
        seq_track_set_inst(p, 6, MACH_SYNTH, 0); /* RHODES suitcase electric piano chord stabs */
        p->trk[6].rev_send = 28u;
        seq_track_set_inst(p, 7, MACH_JUNO, 0);  /* A68 SYNTH PAD — morphing Detroit horizon pad */
        p->trk[7].rev_send = 42u;
        p->trk[7].strip.lfo[1] = 16u;
        p->trk[7].strip.lfo[2] = 60u; /* bipolar: 50=0, 60=+20% warm horizon pad swell */
        p->trk[7].strip.lfo[3] = LFOD_CUTOFF;
        demo_row(p, 0, "9...9...9...9...");
        demo_row(p, 1, "....8.......8...");
        demo_row(p, 2, "64..64..64..64..");
        demo_row(p, 3, "..8...8...8...8.");
        for (i = 0; i < 16; i++)
            if (HOUSE_MOOG[i][0]) demo_put(p, 4, (uint8_t)i, HOUSE_MOOG[i][0], HOUSE_MOOG[i][1], HOUSE_MOOG[i][2], 0);
        demo_row(p, 5, "..6..7....6.7...");
        demo_chord(p, 6,  2, 63, 70,  0,  0, 116, 5);
        demo_chord(p, 6, 10, 62, 67,  0,  0, 114, 5);
        demo_chord(p, 7,  0, 67, 70, 74,  0,  96, 34);
        demo_chord(p, 7,  8, 63, 67, 70,  0,  96, 34);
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
            static const uint8_t G2TB[8] = {0u, 5u, 0u, 5u, 3u, 3u, 4u, 5u};
            tb3po_defaults(&tb3po_ui[p][t], 0xBEEFu);
            tb3po_ui[p][t].density = 50u;
            tb3po_ui[p][t].accent  = 38u;
            tb3po_ui[p][t].slide   = 32u;
            tb3po_ui[p][t].root    = (uint8_t)(st.keys[0] % 12u);
            tb3po_ui[p][t].scale   = G2TB[st.keys[1] < 8u ? st.keys[1] : 0u];
            tb3po_style[p][t]      = TB3PO_STYLE_ACID;
            tb3po_rng[p][t]        = 0u;
        }

    zero_bytes(&chain_work, (uint32_t)sizeof(chain_work));
    chain_work.sc[0] = 0u;                       /* PUMP off, ready to follow the kick, PUNCH */
    chain_work.sc[1] = PUMP_KICK;
    chain_work.sc[2] = 60u;
    chain_work.sc[3] = 1u;
    chain_work.glue_hpf = 2u;
    chain_work.rumble_tail = 45u;
    for (t = 0; t < SQ_NTRK; t++)
        chain_work.midi_cfg[t] = MIDI_CFG_DEFAULT(t);
    chain_work.midi_g[0] = 0u;
    chain_work.midi_g[1] = MIDI_PORT_USB | MIDI_PORT_BLE;
    chain_work.echo_time = 50u;                  /* 1/8D SYNC ready when turned on (boot ECHO_OFF = 0% idle CPU!) */
    chain_work.echo_fb = 64u;
    chain_work.echo_tone = 66u;
    chain_work.echo_wow_pp = 32u;
    chain_work.chorus_mode = 0u;                 /* Global Juno BBD Chorus OFF at boot */
    chain_work.chorus_amt = 70u;
    chain_work.chorus_mask = 0xE0u;              /* T6..T8 armed so turning CHORUS up blooms synths cleanly */
    chain_work.fx_flags = ECHO_OFF;
    copy_bytes(&chain_buf[0], &chain_work, (uint32_t)sizeof(chain_work));
    copy_bytes(&chain_buf[1], &chain_work, (uint32_t)sizeof(chain_work));
    chain_active = 0;
    chain_pending = 0;
    undo_valid = 0;
    tb_undo_valid = 0;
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

int seq_trk_silent(const SeqPat *pat, int trk)
{
    int t;
    for (t = 0; t < SQ_NTRK; t++) if (pat->trk[t].solo) return !pat->trk[trk].solo;
    return pat->trk[trk].mute != 0u;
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

/* One JUNO a pattern: the other track that has it, -1 none */
SMALL int seq_juno_elsewhere(const SeqPat *pat, int trk)
{
    int t;
    for (t = 0; t < SQ_NTRK; t++) if (t != trk && pat->trk[t].inst == MACH_JUNO) return t;
    return -1;
}
/* Steps that borrow a JUNO from the pool count too: it is the JUNO track's, or else the first track's that borrows one */
SMALL int seq_juno_barred(const SeqPat *pat, int trk, int pid, int all)
{
    int t, s;
    if (sound_pool[pid].inst != MACH_JUNO || pat->trk[trk].inst == MACH_JUNO) return 0;
    if (seq_juno_elsewhere(pat, trk) >= 0) return 1;
    for (t = 0; t < (all ? SQ_NTRK : trk); t++)
        for (s = 0; s < SQ_NSTEP && t != trk; s++) {
            uint8_t sl = 0xFFu;
            if (seq_lock_get(pat, (uint8_t)t, (uint8_t)s, SQLP_SOUND, &sl) &&
                sl != 0xFFu && (sl & 0x80u) && (sl & 0x7Fu) < SOUND_POOL_COUNT &&
                sound_pool[sl & 0x7Fu].inst == MACH_JUNO) return 1;
        }
    return 0;
}
/* The menus see to that; a song file or a kept state may not: the selected track's stays, or the first */
SMALL void seq_one_juno(SeqPat *pat)
{
    int t, keep = pat->trk[st.active_trk & 7u].inst == MACH_JUNO ? st.active_trk & 7 : -1;
    for (t = 0; t < SQ_NTRK; t++) {
        if (pat->trk[t].inst != MACH_JUNO) continue;
        if (keep < 0) keep = t;
        if (t != keep) seq_track_set_inst(pat, (uint8_t)t, MACH_BASS, 0);
    }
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
        strip_default(&tr->strip, inst, algo < NALGOS(inst) ? algo : 0);
        tr->vmode = mach_meta[inst].def_vmode;
        tr->drum_bus = mach_meta[inst].def_drum_bus;
        tr->level = mach_meta[inst].def_level;
    } else if (tr->algo != algo && algo < NALGOS(inst)) {
        strip_algo(&tr->strip, inst, algo, tr->algo);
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
        } else if (inst == MACH_SYNTH) {
            tr->drum_bus = 0u;
            tr->vmode = syn_is_poly(tr->algo) ? VMODE_POLY : VMODE_CHORD1;
        }
    }
}

/* ---- Compact 128-Step / 24-Param Pooled Lock Engine (224 x 4 B 2-param cells) --------- */
int seq_step_has_locks(const SeqPat *pat, const SeqStep *stp)
{
    return pat && stp && stp->lock_idx < SQ_LOCK_CELLS;
}

uint8_t seq_lock_used(const SeqPat *pat) { return pat ? pat->lock_used : 0u; }
uint8_t seq_lock_cells_used(const SeqPat *pat) { return pat ? pat->lock_cells_used : 0u; }

SMALL int seq_step_lock_unpack(const SeqPat *pat, const SeqStep *stp, SeqLockEntry *out)
{
    uint8_t ci;
    int guard = 0, any = 0;
    if (!out) return 0;
    seq_lock_entry_clear(out);
    if (!pat || !stp || stp->lock_idx >= SQ_LOCK_CELLS) return 0;
    for (ci = stp->lock_idx; ci < SQ_LOCK_CELLS && guard < (int)SQ_LOCK_CELLS; ci = pat->lock_next[ci], guard++) {
        const SeqLockCell *c = &pat->lock_cells[ci];
        if (c->p0 < SQLP_COUNT) { out->v[c->p0] = c->v0; any = 1; }
        if (c->p1 < SQLP_COUNT) { out->v[c->p1] = c->v1; any = 1; }
    }
    return any;
}

SMALL int seq_step_lock_apply(SeqPat *pat, uint8_t trk, uint8_t step, const SeqLockEntry *in)
{
    int k, rc = 0;
    if (!pat || !in) return -1;
    for (k = 0; k < SQLP_COUNT; k++) {
        uint8_t v = in->v[k];
        if (k == SQLP_RETRIG ? (v != 0u) : (v != 0xFFu)) {
            int r = seq_lock_set(pat, trk, step, (uint8_t)k, v);
            if (r < 0 && rc == 0) rc = r;
        }
    }
    return rc;
}

/* Returns: 0 ok, -2 step lock limit (128/128), -3 cell pool full, -1 bad args/step full */
SMALL int seq_lock_set(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t val)
{
    SeqStep *stp;
    uint8_t mv, ci, free_ci = SQ_LOCK_NONE, free_slot = 0u;
    int guard = 0;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP || param >= SQLP_COUNT) return -1;
    if (param == SQLP_RETRIG && val == 0u) {
        seq_lock_del(pat, trk, step, param);
        return 0;
    }
    mv = seq_lock_max_val(param);
    if (val > mv) val = mv;
    stp = seq_step_get_mut(pat, trk, step);
    if (!stp) return -1;

    if (stp->lock_idx >= SQ_LOCK_CELLS) {
        if (pat->lock_used >= SEQ_MAX_LOCKS) return -2;
        if (pat->lock_free >= SQ_LOCK_CELLS) return -3;
        ci = pat->lock_free;
        pat->lock_free = pat->lock_next[ci];
        pat->lock_next[ci] = SQ_LOCK_NONE;
        pat->lock_cells[ci].p0 = param;
        pat->lock_cells[ci].v0 = val;
        pat->lock_cells[ci].p1 = 0xFFu;
        pat->lock_cells[ci].v1 = 0xFFu;
        stp->lock_idx = ci;
        stp->flags |= SQF_LOCK;
        pat->lock_used++;
        pat->lock_cells_used++;
        return 0;
    }

    for (ci = stp->lock_idx; ci < SQ_LOCK_CELLS && guard < (int)SQ_LOCK_CELLS; ci = pat->lock_next[ci], guard++) {
        SeqLockCell *c = &pat->lock_cells[ci];
        if (c->p0 == param) { c->v0 = val; stp->flags |= SQF_LOCK; return 0; }
        if (c->p1 == param) { c->v1 = val; stp->flags |= SQF_LOCK; return 0; }
        if (free_ci == SQ_LOCK_NONE) {
            if (c->p0 == 0xFFu)      { free_ci = ci; free_slot = 0u; }
            else if (c->p1 == 0xFFu) { free_ci = ci; free_slot = 1u; }
        }
    }
    if (free_ci < SQ_LOCK_CELLS) {
        SeqLockCell *c = &pat->lock_cells[free_ci];
        if (free_slot == 0u) { c->p0 = param; c->v0 = val; }
        else                 { c->p1 = param; c->v1 = val; }
        stp->flags |= SQF_LOCK;
        return 0;
    }
    if (pat->lock_free >= SQ_LOCK_CELLS) return -3;
    ci = pat->lock_free;
    pat->lock_free = pat->lock_next[ci];
    pat->lock_next[ci] = stp->lock_idx;
    pat->lock_cells[ci].p0 = param;
    pat->lock_cells[ci].v0 = val;
    pat->lock_cells[ci].p1 = 0xFFu;
    pat->lock_cells[ci].v1 = 0xFFu;
    stp->lock_idx = ci;
    stp->flags |= SQF_LOCK;
    pat->lock_cells_used++;
    return 0;
}

SMALL int seq_lock_get(const SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param, uint8_t *out_val)
{
    const SeqStep *stp = seq_step_get(pat, trk, step);
    uint8_t ci;
    int guard = 0;
    if (!pat || !stp || stp->lock_idx >= SQ_LOCK_CELLS || param >= SQLP_COUNT) return 0;
    for (ci = stp->lock_idx; ci < SQ_LOCK_CELLS && guard < (int)SQ_LOCK_CELLS; ci = pat->lock_next[ci], guard++) {
        const SeqLockCell *c = &pat->lock_cells[ci];
        if (c->p0 == param) {
            if (param == SQLP_RETRIG && c->v0 == 0u) return 0;
            if (out_val) *out_val = c->v0;
            return 1;
        }
        if (c->p1 == param) {
            if (param == SQLP_RETRIG && c->v1 == 0u) return 0;
            if (out_val) *out_val = c->v1;
            return 1;
        }
    }
    return 0;
}

SMALL int seq_lock_del(SeqPat *pat, uint8_t trk, uint8_t step, uint8_t param)
{
    uint8_t sidx, ci, prev = SQ_LOCK_NONE;
    SeqStep *stp;
    int guard = 0, found = 0;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP || param >= SQLP_COUNT) return 0;
    sidx = pat->trk[trk].step_idx[step];
    if (sidx == SQ_STEP_NONE || sidx >= SQ_NACTIVE) return 0;
    stp = &pat->steps[sidx];
    if (stp->lock_idx >= SQ_LOCK_CELLS) return 0;
    for (ci = stp->lock_idx; ci < SQ_LOCK_CELLS && guard < (int)SQ_LOCK_CELLS; prev = ci, ci = pat->lock_next[ci], guard++) {
        SeqLockCell *c = &pat->lock_cells[ci];
        if (c->p0 == param) { c->p0 = 0xFFu; c->v0 = 0xFFu; found = 1; }
        else if (c->p1 == param) { c->p1 = 0xFFu; c->v1 = 0xFFu; found = 1; }
        if (found) {
            if (c->p0 == 0xFFu && c->p1 == 0xFFu) {
                uint8_t nxt = pat->lock_next[ci];
                if (prev == SQ_LOCK_NONE) stp->lock_idx = nxt;
                else pat->lock_next[prev] = nxt;
                lock_cell_clear(c);
                pat->lock_next[ci] = pat->lock_free;
                pat->lock_free = ci;
                if (pat->lock_cells_used > 0u) pat->lock_cells_used--;
            }
            if (stp->lock_idx >= SQ_LOCK_CELLS) {
                stp->lock_idx = SQ_LOCK_NONE;
                stp->flags &= (uint8_t)~SQF_LOCK;
                if (pat->lock_used > 0u) pat->lock_used--;
                if (!(stp->flags & SQF_NOTE))
                    seq_step_clear(pat, trk, step);
            }
            return 1;
        }
    }
    return 0;
}

SMALL void seq_step_clear_locks(SeqPat *pat, uint8_t trk, uint8_t step)
{
    uint8_t sidx, ci;
    SeqStep *stp;
    int guard = 0;
    if (!pat || trk >= SQ_NTRK || step >= SQ_NSTEP) return;
    sidx = pat->trk[trk].step_idx[step];
    if (sidx == SQ_STEP_NONE || sidx >= SQ_NACTIVE) return;
    stp = &pat->steps[sidx];
    ci = stp->lock_idx;
    if (ci < SQ_LOCK_CELLS) {
        while (ci < SQ_LOCK_CELLS && guard < (int)SQ_LOCK_CELLS) {
            uint8_t nxt = pat->lock_next[ci];
            lock_cell_clear(&pat->lock_cells[ci]);
            pat->lock_next[ci] = pat->lock_free;
            pat->lock_free = ci;
            if (pat->lock_cells_used > 0u) pat->lock_cells_used--;
            ci = nxt;
            guard++;
        }
        if (pat->lock_used > 0u) pat->lock_used--;
    }
    stp->lock_idx = SQ_LOCK_NONE;
    stp->flags &= (uint8_t)~SQF_LOCK;            /* Build C4 5D: never leave ghost SQF_LOCK badge! */
}

SMALL void seq_track_clear_locks(SeqPat *pat, uint8_t trk)
{
    int s;
    if (!pat || trk >= SQ_NTRK) return;
    for (s = 0; s < SQ_NSTEP; s++) {
        const SeqStep *stp = seq_step_get(pat, trk, (uint8_t)s);
        if (!stp) continue;
        seq_step_clear_locks(pat, trk, (uint8_t)s);
        stp = seq_step_get(pat, trk, (uint8_t)s);
        if (stp && !(stp->flags & SQF_NOTE))
            seq_step_clear(pat, trk, (uint8_t)s);
    }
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

/* ---- TB-3PO bassline generator (per-pattern, per-track) ------------------------------- */
SMALL const SeqTb3po *seq_tb3po_get(uint8_t pat_idx, uint8_t trk)
{
    if (pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return 0;
    return (const SeqTb3po *)&tb3po_ui[pat_idx][trk];
}

SMALL uint8_t seq_tb3po_get_style(uint8_t pat_idx, uint8_t trk)
{
    if (pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return 0u;
    return (uint8_t)(tb3po_style[pat_idx][trk] % SQ_TB3PO_NSTYLES);
}

SMALL void seq_tb3po_set_style(uint8_t pat_idx, uint8_t trk, uint8_t style)
{
    if (pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return;
    tb3po_style[pat_idx][trk] = (uint8_t)iclamp(style, 0, SQ_TB3PO_NSTYLES - 1);
}

SMALL void seq_tb3po_sync_global_key(uint8_t root, uint8_t gscale)
{
    static const uint8_t G2TB[8] = {0u, 5u, 0u, 5u, 3u, 3u, 4u, 5u};
    uint8_t r = (uint8_t)(root % 12u);
    uint8_t sc = G2TB[gscale < 8u ? gscale : 0u];
    int p, t;
    for (p = 0; p < SQ_NPAT; p++)
        for (t = 0; t < SQ_NTRK; t++) {
            tb3po_ui[p][t].root = r;
            if (gscale != 0u)
                tb3po_ui[p][t].scale = sc;
        }
}

SMALL uint32_t seq_tb3po_get_rng(uint8_t pat_idx, uint8_t trk)
{
    if (pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return 0u;
    return tb3po_rng[pat_idx][trk];
}

SMALL void seq_tb3po_set_cfg(uint8_t pat_idx, uint8_t trk, const SeqTb3po *cfg, uint32_t rng)
{
    tb3po_cfg_t *g;
    if (!cfg || pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return;
    g = &tb3po_ui[pat_idx][trk];
    g->density     = (uint8_t)iclamp(cfg->density, 0, 100);
    g->accent      = (uint8_t)iclamp(cfg->accent, 0, 100);
    g->slide       = (uint8_t)iclamp(cfg->slide, 0, 100);
    g->oct_range   = (uint8_t)iclamp(cfg->oct_range, 1, 3);
    g->root        = (uint8_t)(cfg->root % 12u);
    g->scale       = (uint8_t)(cfg->scale < TB3PO_NSCALES ? cfg->scale : 0u);
    g->base_oct    = (uint8_t)iclamp(cfg->base_oct, 0, 4);
    g->mutate_bars = (uint8_t)iclamp(cfg->mutate_bars, 0, 16);
    g->seed        = (cfg->seed & 0xFFFFu) ? (cfg->seed & 0xFFFFu) : 0xBEEFu;
    tb3po_rng[pat_idx][trk] = rng;
}

/* True bass-register pitch anchor: F1..E2 (MIDI 29..40) for oct=0 so F..B roots never jump into nasal midrange */
SMALL static uint8_t tb_bass_note(const tb3po_cfg_t *g, const scale_t *sc, int deg, int oct)
{
    int root = (int)(g->root % 12u);
    int base = (root >= 5 ? 24 : 36) + root;
    int d = tb_clampi(deg, 0, (int)sc->len - 1);
    int o = tb_clampi(oct, 0, 2);
    return (uint8_t)tb_clampi(base + (int)sc->deg[d] + 12 * o, 24, 64);
}

/* Curated 16-step groove priority skeletons per style (2 pocket variations each; zero awkward 3-note clumps!) */
static const uint8_t TB_GROOVE_ORD[SQ_TB3PO_NSTYLES][2][16] = {
    /* ACID:   Classic 303 pedal + syncopated offbeat/16th hooks */
    {{0, 3, 6, 10, 14, 7, 12, 2, 9, 15, 4, 11, 1, 8, 5, 13},
     {0, 2, 6, 9, 12, 14, 3, 7, 11, 15, 10, 4, 8, 1, 13, 5}},
    /* TECHNO: Rolling Berlin offbeat + gallop pressure (beats 2/3/4 last so 4x4 kick owns the downbeats!) */
    {{0, 2, 6, 10, 14, 3, 7, 11, 15, 9, 5, 13, 1, 8, 4, 12},
     {0, 3, 2, 6, 10, 14, 7, 11, 15, 1, 5, 9, 13, 8, 12, 4}},
    /* FUNK:   Slap Beat-1, 1-a, 2-&, 3-e pocket, 4, 4-a walkup pickup */
    {{0, 3, 6, 9, 12, 15, 14, 7, 10, 4, 2, 11, 8, 13, 1, 5},
     {0, 6, 3, 9, 12, 14, 15, 10, 7, 2, 4, 11, 8, 13, 5, 1}},
    /* SUB:    Spacious Tresillo / UK-bass / 808 boom (wide breathing room for long sub sustains) */
    {{0, 6, 10, 14, 3, 12, 8, 7, 15, 4, 2, 11, 9, 13, 1, 5},
     {0, 3, 6, 10, 12, 14, 8, 15, 7, 4, 2, 11, 9, 13, 5, 1}}
};

/* Voice-led musical interval choice: anchors to low root/5th and steps smoothly instead of random circus leaps */
SMALL static void tb_roll_role(uint32_t *r, const tb3po_cfg_t *g, const scale_t *sc,
                               uint8_t style, int pos, int range, int prev_deg,
                               int *out_deg, int *out_oct, uint8_t *out_tens)
{
    int d_second = 1;
    int d_third  = (sc->len == 5) ? 1 : 2;
    int d_fourth = (sc->len == 5) ? 2 : 3;
    int d_fifth  = (sc->len == 5) ? 3 : 4;
    int d_color  = (g->scale == 1u) ? 1 : ((sc->len == 5) ? 2 : 5);
    int d_sev    = (int)sc->len - 1;
    uint32_t u   = rng_u32(r) % 100u;
    uint32_t uo  = rng_u32(r) % 100u;
    int deg = 0, oct = 0;
    uint8_t tens = 0u;

    if (pos == 0 || pos == 8) {
        /* Bar & half-bar anchor: rock-solid low Root (or 5th on half-bar answer) */
        deg = (pos == 8 && u < 24u) ? d_fifth : 0;
        oct = 0;
    } else if (pos == 14 || pos == 15) {
        /* Musical walk-up / turnaround resolving smoothly back into Beat 1 Root! */
        if (style == TB3PO_STYLE_FUNK) {
            deg = (pos == 14) ? d_fifth : d_sev;
            tens = 1u;
        } else if (style == TB3PO_STYLE_TECHNO) {
            deg = (u < 55u) ? d_second : d_sev;
            tens = 1u;
        } else if (style == TB3PO_STYLE_SUB) {
            deg = (u < 65u) ? d_sev : d_fifth;
            tens = 1u;
        } else {
            deg = (u < 45u) ? 0 : ((u < 75u) ? d_sev : d_color);
            if (range > 1 && deg == 0 && uo < 55u) oct = 1;
            tens = 1u;
        }
    } else if (style == TB3PO_STYLE_TECHNO) {
        /* Dark hypnotic 2/3-note Berlin pressure: Root pedal + b2/5th/b7, tight low register */
        if (u < 64u)      deg = 0;
        else if (u < 80u) { deg = d_second; tens = 1u; }
        else if (u < 92u) deg = d_fifth;
        else              { deg = d_sev; tens = 1u; }
        if (range > 1 && (pos & 3) == 2 && deg == 0 && uo < 18u) oct = 1;
    } else if (style == TB3PO_STYLE_FUNK) {
        /* Smooth voice-led funk pocket: steps from prev_deg around Root / b7 / 5th / 3rd / 4th */
        if (prev_deg == d_sev && u < 60u)      deg = 0;
        else if (prev_deg == d_third && u < 55u) deg = d_fourth;
        else if (u < 42u) deg = 0;
        else if (u < 64u) { deg = d_sev; tens = 1u; }
        else if (u < 82u) deg = d_fifth;
        else              deg = d_third;
        if (range > 1 && (pos & 3) == 2 && (deg == 0 || deg == d_sev) && uo < 34u) oct = 1;
    } else if (style == TB3PO_STYLE_SUB) {
        /* Deep heavy sub pocket: pure low Root / 5th / b7, zero high-octave squeaks */
        if (u < 72u)      deg = 0;
        else if (u < 88u) deg = d_fifth;
        else              { deg = d_sev; tens = 1u; }
        oct = 0;
    } else {
        /* ACID: classic 303 pedal-root + octave-root offbeat pops + 5th / b7 / color */
        if (u < 52u)      deg = 0;
        else if (u < 70u) deg = d_fifth;
        else if (u < 86u) { deg = d_sev; tens = 1u; }
        else if (u < 94u) deg = d_third;
        else              { deg = d_color; tens = 1u; }
        if (range > 1) {
            if (deg == 0 && ((pos & 3) == 2 || (pos & 3) == 3) && uo < 46u)
                oct = (range > 2 && uo < 10u) ? 2 : 1;
            else if (deg != 0 && uo < 18u)
                oct = 1;
        }
    }
    *out_deg = tb_clampi(deg, 0, (int)sc->len - 1);
    *out_oct = tb_clampi(oct, 0, range - 1);
    *out_tens = tens;
}

SMALL static void tb3po_apply_part_styled(SeqPat *pat, uint8_t trk, const tb3po_part_t *b, uint8_t style)
{
    int s, len;
    if (!pat || trk >= SQ_NTRK) return;
    len = pat->trk[trk].len ? (int)pat->trk[trk].len : 16;
    if (len > SQ_NSTEP) len = SQ_NSTEP;
    for (s = 0; s < len; s++) {
        const SeqStep *cur = seq_step_get(pat, trk, (uint8_t)s);
        if (!cur || (cur->flags & SQF_NOTE) || !(cur->flags & SQF_LOCK))
            seq_step_clear(pat, trk, (uint8_t)s);
    }
    for (s = 0; s < len; s++) {
        int prev = (s + len - 1) % len;
        int nx   = (s + 1) % len;
        int nx2  = (s + 2) % len;
        int sl_in  = (b->step[prev].flags & TB3PO_SLIDE) != 0u && tb3po_gate(&b->step[prev]) != TB3PO_REST;
        int sl_out = (b->step[s].flags & TB3PO_SLIDE) != 0u && tb3po_gate(&b->step[nx]) != TB3PO_REST;
        int acc = (b->step[s].flags & TB3PO_ACCENT) != 0u;
        uint8_t glen = 4u, vel = acc ? 127u : 98u;
        SeqStep *stp;
        if (tb3po_gate(&b->step[s]) == TB3PO_REST) continue;
        stp = seq_step_get_mut(pat, trk, (uint8_t)s);
        if (!stp) continue;
        if (sl_out) {
            glen = 5u; /* 1.25-step overlap guarantees true legato glide across all 37 basses */
        } else if (style == TB3PO_STYLE_SUB && tb3po_gate(&b->step[nx]) == TB3PO_REST) {
            glen = (tb3po_gate(&b->step[nx2]) == TB3PO_REST) ? 11u : 7u; /* deep booming sub sustain into rests */
            if (!acc) vel = 106u;
        } else if (style == TB3PO_STYLE_FUNK && !acc) {
            glen = ((s & 1) != 0) ? 2u : 3u; /* tight funky ghost-16th & staccato pocket */
            vel  = ((s & 1) != 0) ? 84u : 98u;
        } else if (style == TB3PO_STYLE_TECHNO && !acc) {
            glen = 3u; /* tight driving Berlin 16th separation */
            vel  = ((s & 3) == 2) ? 108u : 90u;
        }
        stp->flags = (uint8_t)(SQF_NOTE | (acc ? SQF_ACC : 0u) | (sl_in ? SQF_SLIDE : 0u));
        stp->notes[1] = stp->notes[2] = stp->notes[3] = 0;
        stp->notes[0] = (uint8_t)(iclamp((int)b->step[s].note, 0, 127) + 1);
        stp->vel = vel;
        stp->len = glen;
        stp->cond = SQC_ALWAYS;
    }
}

SMALL void seq_tb3po_generate(SeqPat *pat, uint8_t pat_idx, uint8_t trk)
{
    tb3po_part_t b;
    const tb3po_cfg_t *g;
    const scale_t *sc;
    uint8_t prio[16];
    uint32_t gate_u[SQ_NSTEP];
    uint8_t nt[SQ_NSTEP], raw_acc[SQ_NSTEP], raw_sl[SQ_NSTEP], hi_oct[SQ_NSTEP], tens[SQ_NSTEP];
    int m_deg[8], m_oct[8];
    uint8_t m_tens[8];
    uint8_t style, variant;
    uint32_t r;
    int i, j, len, range, target, prev_d = 0;
    if (!pat || pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return;
    len = pat->trk[trk].len ? (int)pat->trk[trk].len : 16;
    len = iclamp(len, 1, SQ_NSTEP);
    zero_bytes(&b, (uint32_t)sizeof(b));
    b.len = (uint8_t)len;
    b.gen = tb3po_ui[pat_idx][trk];
    g = &b.gen;
    style = (uint8_t)(tb3po_style[pat_idx][trk] % SQ_TB3PO_NSTYLES);
    sc = &SCALES[g->scale < TB3PO_NSCALES ? g->scale : 0u];
    range = tb_clampi(g->oct_range, 1, 3);
    r = (g->seed ? g->seed : 1u) ^ ((uint32_t)style * 0x45D9F3Bu);
    variant = (uint8_t)(rng_u32(&r) & 1u);

    /* 1. Curated groove-pocket priority skeleton (never clumps into ugly 3-note bursts!) */
    for (i = 0; i < 16; i++) prio[TB_GROOVE_ORD[style][variant][i] & 15u] = (uint8_t)i;

    /* 2. Roll voice-led 8-step musical hook motif (steps 0..7) so steps 8..13 answer it coherently */
    for (i = 0; i < 8; i++) {
        tb_roll_role(&r, g, sc, style, i, range, prev_d, &m_deg[i], &m_oct[i], &m_tens[i]);
        prev_d = m_deg[i];
    }

    /* 3. Populate per-step gates + motif + smooth bar-end walk-up turnaround (steps 14..15) */
    for (i = 0; i < len; i++) {
        int pos = i & 15, deg, oct;
        uint8_t tn;
        gate_u[i] = ((uint32_t)prio[pos] << 8) | (uint32_t)i;
        if (pos < 14) {
            deg = m_deg[pos & 7];
            oct = m_oct[pos & 7];
            tn  = m_tens[pos & 7];
            if (pos == 8) { deg = 0; oct = 0; tn = 0u; }
        } else {
            tb_roll_role(&r, g, sc, style, pos, range, prev_d, &deg, &oct, &tn);
        }
        prev_d     = deg;
        nt[i]      = tb_bass_note(g, sc, deg, oct);
        hi_oct[i]  = (uint8_t)(oct > 0);
        tens[i]    = tn;
        raw_acc[i] = (uint8_t)(((rng_u32(&r) & 0xFFFFu) * 100u) >> 16);
        raw_sl[i]  = (uint8_t)(((rng_u32(&r) & 0xFFFFu) * 100u) >> 16);
    }

    target = ((int)g->density * len + 50) / 100;
    if (g->density > 0u && target == 0) target = 1;
    if (target > len) target = len;
    for (i = 0; i < len; i++) {
        int rank = 0;
        for (j = 0; j < len; j++)
            if (gate_u[j] < gate_u[i])
                rank++;
        b.step[i].note = nt[i];
        b.step[i].flags = (rank < target) ? TB3PO_NOTE : TB3PO_REST;
    }

    /* 4. Style-shaped Accents & Slides: smooth interval glides; punchy offbeat/slap accents */
    for (i = 0; i < len; i++) {
        int nx = (i + 1) % len;
        int acc_th, sl_th;
        uint8_t fl = TB3PO_NOTE;
        if (tb3po_gate(&b.step[i]) == TB3PO_REST) continue;
        acc_th = (int)raw_acc[i];
        if (style == TB3PO_STYLE_FUNK && ((i & 7) == 0 || (i & 3) == 2)) acc_th -= 24;
        else if (((i & 3) == 2) || hi_oct[i]) acc_th -= 20;
        if (acc_th < (int)g->accent) fl |= TB3PO_ACCENT;

        if (tb3po_gate(&b.step[nx]) != TB3PO_REST) {
            sl_th = (int)raw_sl[i];
            if (style == TB3PO_STYLE_TECHNO) sl_th += 22;
            if (nt[i] != nt[nx]) {
                if (hi_oct[i] || tens[i]) sl_th -= 28;
                else                      sl_th -= 10;
            } else {
                sl_th += 45;
            }
            if (sl_th < (int)g->slide)
                fl = (uint8_t)((fl | TB3PO_SLIDE) & ~TB3PO_ACCENT);
        }
        b.step[i].flags = fl;
    }
    tb3po_rng[pat_idx][trk] = 0u;
    tb3po_apply_part_styled(pat, trk, &b, style);
}

SMALL void seq_tb3po_new(SeqPat *pat, uint8_t pat_idx, uint8_t trk, uint32_t entropy)
{
    uint32_t s;
    if (!pat || pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return;
    s = tb3po_new_seed(entropy ^ tb3po_ui[pat_idx][trk].seed) & 0xFFFFu;
    tb3po_ui[pat_idx][trk].seed = s ? s : 1u;
    seq_tb3po_generate(pat, pat_idx, trk);
}

SMALL void seq_tb3po_mutate(SeqPat *pat, uint8_t pat_idx, uint8_t trk)
{
    tb3po_part_t b;
    const tb3po_cfg_t *g;
    const scale_t *sc;
    uint8_t style;
    uint32_t r;
    int s, len, range, changed = 0;
    if (!pat || pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return;
    len = pat->trk[trk].len ? (int)pat->trk[trk].len : 16;
    if (len > SQ_NSTEP) len = SQ_NSTEP;
    zero_bytes(&b, (uint32_t)sizeof(b));
    b.len = (uint8_t)iclamp(len, 1, SQ_NSTEP);
    b.gen = tb3po_ui[pat_idx][trk];
    g = &b.gen;
    style = (uint8_t)(tb3po_style[pat_idx][trk] % SQ_TB3PO_NSTYLES);
    sc = &SCALES[g->scale < TB3PO_NSCALES ? g->scale : 0u];
    range = tb_clampi(g->oct_range, 1, 3);
    r = tb3po_rng[pat_idx][trk] ? tb3po_rng[pat_idx][trk] : ((g->seed ? g->seed : 1u) ^ 0xA5A5u);

    for (s = 0; s < len; s++) {
        const SeqStep *cur = seq_step_get(pat, trk, (uint8_t)s);
        const SeqStep *nx = seq_step_get(pat, trk, (uint8_t)((s + 1) % len));
        int sl_out = nx && (nx->flags & (SQF_NOTE | SQF_SLIDE)) == (SQF_NOTE | SQF_SLIDE);
        if (cur && (cur->flags & SQF_NOTE) && cur->notes[0]) {
            b.step[s].note = (uint8_t)(cur->notes[0] - 1u);
            b.step[s].flags = (uint8_t)(TB3PO_NOTE |
                                        ((cur->flags & SQF_ACC) ? TB3PO_ACCENT : 0u) |
                                        (sl_out ? TB3PO_SLIDE : 0u));
        } else {
            b.step[s].note = tb_bass_note(g, sc, 0, 0);
            b.step[s].flags = TB3PO_REST;
        }
    }

    /* Style-aware musical fill mutation: keeps Beat 1 anchor stable, focuses variation on second half / turnaround */
    for (s = 1; s < len; s++) {
        uint32_t chance = ((s & 15) >= 8) ? 34u : 14u;
        if ((rng_u32(&r) % 100u) >= chance) continue;
        if ((rng_u32(&r) % 100u) < 65u && tb3po_gate(&b.step[s]) != TB3PO_REST) {
            int deg, oct;
            uint8_t tn, fl = TB3PO_NOTE;
            tb_roll_role(&r, g, sc, style, s & 15, range, 0, &deg, &oct, &tn);
            b.step[s].note = tb_bass_note(g, sc, deg, oct);
            if ((rng_u32(&r) % 100u) < g->accent) fl |= TB3PO_ACCENT;
            if ((rng_u32(&r) % 100u) < g->slide)  fl = (uint8_t)((fl | TB3PO_SLIDE) & ~TB3PO_ACCENT);
            b.step[s].flags = fl;
            changed = 1;
        } else {
            if ((rng_u32(&r) % 100u) < g->density) {
                int deg, oct;
                uint8_t tn;
                tb_roll_role(&r, g, sc, style, s & 15, range, 0, &deg, &oct, &tn);
                b.step[s].note = tb_bass_note(g, sc, deg, oct);
                b.step[s].flags = ((rng_u32(&r) % 100u) < g->accent) ? (TB3PO_NOTE | TB3PO_ACCENT) : TB3PO_NOTE;
            } else {
                b.step[s].flags = TB3PO_REST;
            }
            changed = 1;
        }
    }
    if (!changed && len > 1) {
        int ts = len - 1 - (int)(rng_u32(&r) % (uint32_t)(len > 4 ? 4 : len - 1));
        int deg, oct;
        uint8_t tn;
        tb_roll_role(&r, g, sc, style, ts & 15, range, 0, &deg, &oct, &tn);
        b.step[ts].note = tb_bass_note(g, sc, deg, oct);
        b.step[ts].flags = TB3PO_NOTE | ((g->accent >= 25u) ? TB3PO_ACCENT : 0u);
    }
    for (s = 0; s < len; s++) {
        int nx = (s + 1) % len;
        if ((b.step[s].flags & TB3PO_SLIDE) && tb3po_gate(&b.step[nx]) == TB3PO_REST)
            b.step[s].flags &= (uint8_t)~TB3PO_SLIDE;
    }
    tb3po_rng[pat_idx][trk] = r;
    tb3po_apply_part_styled(pat, trk, &b, style);
}

SMALL static uint8_t undo_pack_chain(const SeqPat *pat, const SeqStep *stp,
                                     SeqLockCell *cells, uint8_t *next, uint8_t *used)
{
    uint8_t ci, head = SQ_LOCK_NONE, tail = SQ_LOCK_NONE;
    int guard = 0;
    if (!pat || !stp || stp->lock_idx >= SQ_LOCK_CELLS) return SQ_LOCK_NONE;
    for (ci = stp->lock_idx; ci < SQ_LOCK_CELLS && guard < (int)SQ_LOCK_CELLS; ci = pat->lock_next[ci], guard++) {
        uint8_t ni;
        if (*used >= SQ_UNDO_CELLS) break;
        ni = (*used)++;
        cells[ni] = pat->lock_cells[ci];
        next[ni] = SQ_LOCK_NONE;
        if (head == SQ_LOCK_NONE) head = ni;
        else next[tail] = ni;
        tail = ni;
    }
    return head;
}

SMALL static void undo_restore_chain(SeqPat *ep, uint8_t trk, uint8_t step,
                                     const SeqLockCell *cells, const uint8_t *next, uint8_t head)
{
    uint8_t ci;
    int guard = 0;
    for (ci = head; ci < SQ_UNDO_CELLS && guard < (int)SQ_UNDO_CELLS; ci = next[ci], guard++) {
        const SeqLockCell *c = &cells[ci];
        if (c->p0 < SQLP_COUNT) (void)seq_lock_set(ep, trk, step, c->p0, c->v0);
        if (c->p1 < SQLP_COUNT) (void)seq_lock_set(ep, trk, step, c->p1, c->v1);
    }
}

SMALL static void undo_trk_save(const SeqPat *pat, uint8_t trk)
{
    int s, t;
    uint8_t ncells = 0u;
    if (!pat || trk >= SQ_NTRK) return;
    undo_trk.trk = pat->trk[trk];
    for (t = 0; t < SQ_NTRK; t++) {
        undo_trk.mutes[t] = pat->trk[t].mute;
        undo_trk.solos[t] = pat->trk[t].solo;
    }
    for (s = 0; s < SQ_NSTEP; s++) {
        const SeqStep *stp = seq_step_get(pat, trk, (uint8_t)s);
        undo_trk.lock_of[s] = SQ_LOCK_NONE;
        if (stp) {
            undo_trk.steps[s] = *stp;
            undo_trk.steps[s].lock_idx = SQ_LOCK_NONE;
            undo_trk.lock_of[s] = undo_pack_chain(pat, stp, undo_trk.lock_cells, undo_trk.lock_next, &ncells);
        } else {
            zero_bytes(&undo_trk.steps[s], (uint32_t)sizeof(SeqStep));
        }
    }
}

SMALL static void undo_trk_swap(SeqPat *ep, uint8_t trk, int swap_meta)
{
    SeqLockCell old_cells[SQ_UNDO_CELLS];
    uint8_t old_next[SQ_UNDO_CELLS];
    uint8_t old_lk_of[SQ_NSTEP];
    uint8_t old_has[SQ_NSTEP];
    uint8_t ncells = 0u;
    int s;
    SeqTrack tmp_tr;
    if (!ep || trk >= SQ_NTRK) return;

    /* Preserve saved lock chains on stack and extract current track locks (freeing ep's locks first) */
    copy_bytes(old_cells, undo_trk.lock_cells, (uint32_t)sizeof(old_cells));
    copy_bytes(old_next, undo_trk.lock_next, (uint32_t)sizeof(old_next));
    copy_bytes(old_lk_of, undo_trk.lock_of, (uint32_t)sizeof(old_lk_of));
    for (s = 0; s < SQ_NSTEP; s++) {
        const SeqStep *cur = seq_step_get(ep, trk, (uint8_t)s);
        old_has[s] = (uint8_t)(undo_trk.steps[s].flags != 0u);
        undo_trk.lock_of[s] = SQ_LOCK_NONE;
        if (cur) {
            undo_trk.lock_of[s] = undo_pack_chain(ep, cur, undo_trk.lock_cells, undo_trk.lock_next, &ncells);
            seq_step_clear_locks(ep, trk, (uint8_t)s);
        }
    }

    /* Swap SeqTrack metadata while preserving ep->trk[trk].step_idx[] (skipped for surgical TB-3PO undo) */
    if (swap_meta) {
        tmp_tr = ep->trk[trk];
        ep->trk[trk] = undo_trk.trk;
        copy_bytes(ep->trk[trk].step_idx, tmp_tr.step_idx, (uint32_t)sizeof(tmp_tr.step_idx));
        undo_trk.trk = tmp_tr;
    }

    /* Pass 1: swap steps present in both ep and undo_trk in place (0 net allocs) */
    for (s = 0; s < SQ_NSTEP; s++) {
        uint8_t idx = ep->trk[trk].step_idx[s];
        if (idx != SQ_STEP_NONE && idx < SQ_NACTIVE && old_has[s]) {
            SeqStep cur_s = ep->steps[idx];
            ep->steps[idx] = undo_trk.steps[s];
            ep->steps[idx].lock_idx = SQ_LOCK_NONE;
            cur_s.lock_idx = SQ_LOCK_NONE;
            undo_trk.steps[s] = cur_s;
        }
    }
    /* Pass 2: move steps present only in ep into undo_trk and free them on ep first */
    for (s = 0; s < SQ_NSTEP; s++) {
        uint8_t idx = ep->trk[trk].step_idx[s];
        if (idx != SQ_STEP_NONE && idx < SQ_NACTIVE && !old_has[s]) {
            undo_trk.steps[s] = ep->steps[idx];
            undo_trk.steps[s].lock_idx = SQ_LOCK_NONE;
            seq_step_clear(ep, trk, (uint8_t)s);
        }
    }
    /* Pass 3: allocate steps present only in undo_trk on ep */
    for (s = 0; s < SQ_NSTEP; s++) {
        uint8_t idx = ep->trk[trk].step_idx[s];
        if ((idx == SQ_STEP_NONE || idx >= SQ_NACTIVE) && old_has[s]) {
            SeqStep *dst = seq_step_get_mut(ep, trk, (uint8_t)s);
            if (dst) {
                *dst = undo_trk.steps[s];
                dst->lock_idx = SQ_LOCK_NONE;
            }
            zero_bytes(&undo_trk.steps[s], (uint32_t)sizeof(SeqStep));
        }
    }
    /* Pass 4: restore saved lock chains onto ep */
    for (s = 0; s < SQ_NSTEP; s++) {
        if (old_lk_of[s] < SQ_UNDO_CELLS)
            undo_restore_chain(ep, trk, (uint8_t)s, old_cells, old_next, old_lk_of[s]);
    }
}

SMALL void seq_tb3po_undo_push(uint8_t pat_idx, uint8_t trk)
{
    if (pat_idx >= SQ_NPAT || trk >= SQ_NTRK) return;
    undo_trk_save(seq_live_pat(pat_idx), trk);
    tb_undo_pat = pat_idx;
    tb_undo_trk = trk;
    tb_undo_cfg = tb3po_ui[pat_idx][trk];
    tb_undo_style = tb3po_style[pat_idx][trk];
    tb_undo_rng = tb3po_rng[pat_idx][trk];
    tb_undo_valid = 1u;
    undo_valid = 0u;
}

SMALL int seq_tb3po_undo_swap(uint8_t pat_idx, uint8_t trk)
{
    SeqPat *ep;
    tb3po_cfg_t cur_cfg;
    uint8_t cur_style;
    uint32_t cur_rng;
    if (!tb_undo_valid || tb_undo_pat != pat_idx || tb_undo_trk != trk ||
        pat_idx >= SQ_NPAT || trk >= SQ_NTRK)
        return 0;
    ep = seq_edit_pat(pat_idx);
    undo_trk_swap(ep, trk, 0);
    cur_cfg = tb3po_ui[pat_idx][trk];
    cur_style = tb3po_style[pat_idx][trk];
    cur_rng = tb3po_rng[pat_idx][trk];
    tb3po_ui[pat_idx][trk] = tb_undo_cfg;
    tb3po_style[pat_idx][trk] = tb_undo_style;
    tb3po_rng[pat_idx][trk] = tb_undo_rng;
    tb_undo_cfg = cur_cfg;
    tb_undo_style = cur_style;
    tb_undo_rng = cur_rng;
    seq_commit_pat(pat_idx);
    seq_song_mark_dirty();
    return 1;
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
    has_lk = seq_step_lock_unpack(src_pat, sstp, &lk_tmp);
    seq_step_clear(dst_pat, dst_trk, dst_step);
    dstp = seq_step_get_mut(dst_pat, dst_trk, dst_step);
    if (!dstp) return -1;
    tmp.lock_idx = SQ_LOCK_NONE;
    if (!has_lk) tmp.flags &= (uint8_t)~SQF_LOCK;
    *dstp = tmp;
    if (has_lk) {
        int r = seq_step_lock_apply(dst_pat, dst_trk, dst_step, &lk_tmp);
        if (r < 0) return r;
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

/* Elektron-style bar extension: auto-duplicate existing bar(s) into newly revealed EMPTY bars */
SMALL static int page_has_steps(const SeqPat *pat, uint8_t trk, int pg)
{
    int i;
    for (i = 0; i < 16; i++)
        if (seq_step_get(pat, trk, (uint8_t)(pg * 16 + i))) return 1;
    return 0;
}

SMALL static void dup_empty_bars(SeqPat *pat, uint8_t trk, uint8_t old_len, uint8_t new_len)
{
    int old_b, new_b, b;
    if (!pat || trk >= SQ_NTRK || new_len <= old_len) return;
    old_b = iclamp(((int)(old_len ? old_len : 16u) + 15) >> 4, 1, 4);
    new_b = iclamp(((int)new_len + 15) >> 4, 1, 4);
    for (b = old_b; b < new_b; b++) {
        if (!page_has_steps(pat, trk, b))
            (void)seq_copy_page(pat, trk, (uint8_t)b, pat, trk, (uint8_t)(b % old_b));
    }
}

SMALL void seq_set_trk_len(SeqPat *pat, uint8_t trk, uint8_t new_len)
{
    uint8_t old_len;
    if (!pat || trk >= SQ_NTRK) return;
    new_len = (uint8_t)iclamp((int)new_len, 1, SQ_NSTEP);
    old_len = pat->trk[trk].len ? pat->trk[trk].len : 16u;
    pat->trk[trk].len = new_len;
    dup_empty_bars(pat, trk, old_len, new_len);
    if (new_len > pat->mlen)
        pat->mlen = (uint8_t)iclamp(((int)new_len + 15) & ~15, 16, SQ_NSTEP);
}

SMALL void seq_set_pat_len(SeqPat *pat, uint8_t new_len)
{
    uint8_t old_mlen, old_bar_len;
    int ti;
    if (!pat) return;
    new_len = (uint8_t)iclamp((int)new_len, 1, SQ_NSTEP);
    old_mlen = pat->mlen ? pat->mlen : 16u;
    old_bar_len = (uint8_t)iclamp(((int)old_mlen + 15) & ~15, 16, SQ_NSTEP);
    pat->mlen = new_len;
    for (ti = 0; ti < SQ_NTRK; ti++) {
        uint8_t tl = pat->trk[ti].len;
        if (tl == 0u || tl == old_mlen || tl == old_bar_len) {
            uint8_t old_t = tl ? tl : 16u;
            pat->trk[ti].len = new_len;
            dup_empty_bars(pat, (uint8_t)ti, old_t, new_len);
        }
    }
}

SMALL void seq_undo_push_trk(uint8_t pat_idx, uint8_t trk)
{
    SeqPat *p = seq_edit_pat(pat_idx);
    uint8_t t = trk < SQ_NTRK ? trk : 0u;
    undo_trk_save(p, t);
    undo_idx = pat_idx < SQ_NPAT ? pat_idx : 0u;
    undo_trk_id = t;
    undo_is_mute = 0u;
    undo_valid = 1u;
    tb_undo_valid = 0u;
    edit_gen++;
}

SMALL void seq_undo_push(uint8_t pat_idx)
{
    seq_undo_push_trk(pat_idx, (uint8_t)(st.active_trk & 7u));
}

SMALL void seq_undo_push_mutes(uint8_t pat_idx)
{
    const SeqPat *p = seq_edit_pat(pat_idx);
    int t;
    for (t = 0; t < SQ_NTRK; t++) {
        undo_trk.mutes[t] = p->trk[t].mute;
        undo_trk.solos[t] = p->trk[t].solo;
    }
    undo_idx = pat_idx < SQ_NPAT ? pat_idx : 0u;
    undo_is_mute = 1u;
    undo_valid = 1u;
    tb_undo_valid = 0u;
    edit_gen++;
}

SMALL int seq_undo_pat(void) { return undo_valid ? (int)undo_idx : -1; }
SMALL uint32_t seq_edit_gen(void) { return edit_gen; }

SMALL int seq_undo_pop(uint8_t pat_idx)
{
    SeqPat *cur;
    if (!undo_valid || undo_idx != pat_idx || pat_idx >= SQ_NPAT) return 0;
    cur = seq_edit_pat(pat_idx);
    if (undo_is_mute) {
        int t;
        for (t = 0; t < SQ_NTRK; t++) {
            uint8_t m = cur->trk[t].mute, s = cur->trk[t].solo;
            cur->trk[t].mute = undo_trk.mutes[t];
            cur->trk[t].solo = undo_trk.solos[t];
            undo_trk.mutes[t] = m;
            undo_trk.solos[t] = s;
        }
    } else {
        undo_trk_swap(cur, undo_trk_id, 1);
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
#define SONG_TB3PO_V22 8          /* 1 TB-3PO config per track (11 B sparse) */
#define SONG_LOCK_BUDGET 560u     /* sparse lock payload budget per pattern */
#define SONG_MIDI_V24 10u         /* 8 B midi_cfg[8] + 2 B midi_g[2] */
#define SONG_FX_V25   8u          /* 4 B echo + 3 B chorus + 1 B flags */
#define SONG_PAT_V12_MAX (3u + SQ_NTRK * SONG_TRK_V12 + 1u + SONG_TB3PO_V22 * 11u + SQ_NTRK + SQ_NACTIVE * SONG_STEP_V12 + SONG_LOCK_BUDGET)
typedef char a_song_part_fits[SONG_HDR + SONG_TOP + SONG_TOP_V10_EXTRA + SONG_PAT_V12_MAX + 4u + RVB_SAVE_N + SONG_MIDI_V24 + SONG_FX_V25 <= SQ_PART_MAX ? 1 : -1];

static seq_read_fn song_rd;
static seq_write_fn song_wr;
static uint8_t *song_buf;

void seq_store_io(seq_read_fn rd, seq_write_fn wr, uint8_t *buf)
{
    song_rd = rd;
    song_wr = wr;
    song_buf = buf;
}

/* Compute 24-bit presence mask & count for an unpacked SeqLockEntry */
SMALL static uint32_t lock_mask_of(const SeqLockEntry *e, int *out_n)
{
    uint32_t m = 0u;
    int k, n = 0;
    for (k = 0; k < SQLP_COUNT; k++) {
        uint8_t v = e->v[k];
        if (k == SQLP_RETRIG ? (v != 0u) : (v != 0xFFu)) {
            m |= 1u << k;
            n++;
        }
    }
    if (out_n) *out_n = n;
    return m;
}

/* Song v26 compact variable-length pattern encoder (zero silent lock drops!):
 *   Step hdr: bits 0..3 = flags, bits 4..5 = note_code (0=lock-only 0B, 1=mono 3B, 2=2-note 4B, 3=4-note 6B),
 *             bit 6 = has micro/cond (2B), bit 7 = has locks.
 *   Lock block: n<=3 -> 1B count + n*(param,val); n>=4 -> 0x80 + 3B 24-bit mask + n vals. */
SMALL static uint8_t *enc_pat_v26(uint8_t *d, uint8_t *lim, int p)
{
    const SeqPat *pat = seq_live_pat((uint8_t)p);
    uint8_t *count;
    int t, s, n;

    if (d + 3 + SQ_NTRK * SONG_TRK_V12 + 1 > lim) return 0;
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
        const tb3po_cfg_t *g = &tb3po_ui[p][t];
        uint8_t sty = (uint8_t)(tb3po_style[p][t] % SQ_TB3PO_NSTYLES);
        if (g->density != 50u || g->accent != 38u || g->slide != 32u || g->oct_range != 2u ||
            sty != 0u || g->root != 0u || g->scale != 0u || g->base_oct != 1u || g->mutate_bars != 0u ||
            (g->seed & 0xFFFFu) != 0xBEEFu) {
            uint16_t sd = (uint16_t)((g->seed & 0xFFFFu) ? (g->seed & 0xFFFFu) : 0xBEEFu);
            if (d + 11 > lim) return 0;
            *d++ = (uint8_t)t;
            *d++ = g->density;     *d++ = g->accent;   *d++ = g->slide;
            *d++ = (uint8_t)((sty << 4) | (g->oct_range & 0x0Fu));
            *d++ = g->root;        *d++ = g->scale;    *d++ = g->base_oct; *d++ = g->mutate_bars;
            *d++ = (uint8_t)(sd & 0xFFu);
            *d++ = (uint8_t)(sd >> 8);
            n++;
        }
    }
    *count = (uint8_t)n;

    for (t = 0; t < SQ_NTRK; t++) {
        if (d + 1 > lim) return 0;
        count = d++;
        n = 0;
        for (s = 0; s < SQ_NSTEP; s++) {
            const SeqStep *stp = seq_step_get(pat, (uint8_t)t, (uint8_t)s);
            SeqLockEntry lk;
            uint32_t lm = 0u;
            int nlk = 0, nc = 0, nc_code, has_mc, need, k;
            if (!stp) continue;
            if (seq_step_lock_unpack(pat, stp, &lk))
                lm = lock_mask_of(&lk, &nlk);
            if (stp->flags & SQF_NOTE) {
                if (stp->notes[3]) nc = 4;
                else if (stp->notes[2]) nc = 3;
                else if (stp->notes[1]) nc = 2;
                else if (stp->notes[0]) nc = 1;
                else nc = 1;                     /* note step with vel/len */
            }
            nc_code = nc >= 3 ? 3 : nc;
            has_mc = (stp->micro != 0 || stp->cond != 0) ? 1 : 0;
            need = 2 + (nc_code == 0 ? 0 : nc_code == 1 ? 3 : nc_code == 2 ? 4 : 6) +
                   (has_mc ? 2 : 0) +
                   (nlk ? (nlk <= 3 ? (1 + 2 * nlk) : (4 + nlk)) : 0);
            if (d + need > lim) return 0;
            *d++ = (uint8_t)s;
            *d++ = (uint8_t)((stp->flags & 0x0Fu) | ((uint8_t)nc_code << 4) |
                             (has_mc ? 0x40u : 0u) | (nlk ? 0x80u : 0u));
            if (nc_code == 1) {
                *d++ = stp->notes[0];
                *d++ = stp->vel;
                *d++ = stp->len;
            } else if (nc_code == 2) {
                *d++ = stp->notes[0];
                *d++ = stp->notes[1];
                *d++ = stp->vel;
                *d++ = stp->len;
            } else if (nc_code == 3) {
                for (k = 0; k < SQ_NPOLY; k++) *d++ = stp->notes[k];
                *d++ = stp->vel;
                *d++ = stp->len;
            }
            if (has_mc) {
                *d++ = (uint8_t)stp->micro;
                *d++ = stp->cond;
            }
            if (nlk) {
                if (nlk <= 3) {
                    *d++ = (uint8_t)nlk;
                    for (k = 0; k < SQLP_COUNT; k++)
                        if (lm >> k & 1u) { *d++ = (uint8_t)k; *d++ = lk.v[k]; }
                } else {
                    *d++ = 0x80u;
                    *d++ = (uint8_t)(lm & 0xFFu);
                    *d++ = (uint8_t)((lm >> 8) & 0xFFu);
                    *d++ = (uint8_t)((lm >> 16) & 0xFFu);
                    for (k = 0; k < SQLP_COUNT; k++)
                        if (lm >> k & 1u) *d++ = lk.v[k];
                }
            }
            n++;
        }
        *count = (uint8_t)n;
    }
    return d;
}

/* Decode Song v26 compact variable-length pattern */
SMALL static const uint8_t *dec_pat_v26(const uint8_t *d, const uint8_t *end, int p, int apply)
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
            tb3po_defaults(&tb3po_ui[p][t], 0xBEEFu);
            tb3po_ui[p][t].density = 50u;
            tb3po_ui[p][t].accent  = 38u;
            tb3po_ui[p][t].slide   = 32u;
            tb3po_ui[p][t].root    = 0u;
            tb3po_style[p][t]      = TB3PO_STYLE_ACID;
            tb3po_rng[p][t]        = 0u;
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
    if (n > SONG_TB3PO_V22 || end - d < n * 11 + SQ_NTRK)
        return 0;
    for (i = 0; i < n; i++, d += 11) {
        uint8_t oct = d[4] & 0x0Fu, sty = (uint8_t)((d[4] >> 4) & 0x0Fu);
        if (d[0] >= SQ_NTRK || d[1] > 100 || d[2] > 100 || d[3] > 100 ||
            oct < 1 || oct > 3 || sty >= SQ_TB3PO_NSTYLES || d[5] >= 12 || d[6] >= TB3PO_NSCALES ||
            d[7] > 4 || d[8] > 16)
            return 0;
        if (apply) {
            tb3po_cfg_t *g = &tb3po_ui[p][d[0]];
            uint16_t sd = (uint16_t)((uint16_t)d[9] | ((uint16_t)d[10] << 8));
            g->density = d[1]; g->accent = d[2]; g->slide = d[3]; g->oct_range = oct;
            g->root = d[5]; g->scale = d[6]; g->base_oct = d[7]; g->mutate_bars = d[8];
            g->seed = sd ? (uint32_t)sd : 0xBEEFu;
            tb3po_style[p][d[0]] = sty;
            tb3po_rng[p][d[0]] = 0u;
        }
    }
    for (t = 0; t < SQ_NTRK; t++) {
        if (d >= end) return 0;
        n = *d++;
        total_steps += n;
        if (total_steps > SQ_NACTIVE) return 0;
        for (i = 0; i < n; i++) {
            uint8_t step, fl, nc_code, notes[SQ_NPOLY] = {0}, vel = 127u, len = 4u, cond = 0u;
            int8_t micro = 0;
            if (end - d < 2) return 0;
            step = d[0]; fl = d[1]; d += 2;
            if (step >= SQ_NSTEP) return 0;
            nc_code = (fl >> 4) & 3u;
            if (nc_code == 1u) {
                if (end - d < 3) return 0;
                notes[0] = d[0]; vel = d[1]; len = d[2]; d += 3;
            } else if (nc_code == 2u) {
                if (end - d < 4) return 0;
                notes[0] = d[0]; notes[1] = d[1]; vel = d[2]; len = d[3]; d += 4;
            } else if (nc_code == 3u) {
                if (end - d < 6) return 0;
                for (k = 0; k < SQ_NPOLY; k++) notes[k] = d[k];
                vel = d[4]; len = d[5]; d += 6;
            }
            if (fl & 0x40u) {
                if (end - d < 2) return 0;
                micro = (int8_t)d[0]; cond = d[1]; d += 2;
            }
            if (apply) {
                SeqStep *stp = seq_step_get_mut(pat, (uint8_t)t, step);
                if (!stp) return 0;
                stp->flags = (fl & 0x0Fu) & (uint8_t)~SQF_LOCK;
                for (k = 0; k < SQ_NPOLY; k++) stp->notes[k] = notes[k];
                stp->vel = vel;
                stp->len = (uint8_t)iclamp(len, 1, 64);
                stp->micro = micro;
                stp->cond = cond;
            }
            if (fl & 0x80u) {
                uint8_t tag;
                if (d >= end) return 0;
                tag = *d++;
                if (!(tag & 0x80u)) {
                    int nl = (int)tag;
                    if (nl > SQLP_COUNT || end - d < nl * 2) return 0;
                    for (k = 0; k < nl; k++, d += 2) {
                        if (d[0] >= SQLP_COUNT) return 0;
                        if (apply) (void)seq_lock_set(pat, (uint8_t)t, step, d[0], d[1]);
                    }
                } else {
                    uint32_t lm;
                    if (end - d < 3) return 0;
                    lm = (uint32_t)d[0] | ((uint32_t)d[1] << 8) | ((uint32_t)d[2] << 16);
                    d += 3;
                    for (k = 0; k < SQLP_COUNT; k++) {
                        if (lm >> k & 1u) {
                            if (d >= end) return 0;
                            if (apply) (void)seq_lock_set(pat, (uint8_t)t, step, (uint8_t)k, *d);
                            d++;
                        }
                    }
                }
            }
        }
    }
    if (apply) {
        seq_one_juno(pat);
        seq_commit_pat((uint8_t)p);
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
            tb3po_defaults(&tb3po_ui[p][t], 0xBEEFu);
            tb3po_ui[p][t].density = 50u;
            tb3po_ui[p][t].accent  = 38u;
            tb3po_ui[p][t].slide   = 32u;
            tb3po_ui[p][t].root    = 0u;
            tb3po_style[p][t]      = TB3PO_STYLE_ACID;
            tb3po_rng[p][t]        = 0u;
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
    if (n > SONG_TB3PO_V22 || end - d < n * 11 + SQ_NTRK)
        return 0;
    for (i = 0; i < n; i++, d += 11) {
        uint8_t oct = d[4] & 0x0Fu, sty = (uint8_t)((d[4] >> 4) & 0x0Fu);
        if (d[0] >= SQ_NTRK || d[1] > 100 || d[2] > 100 || d[3] > 100 ||
            oct < 1 || oct > 3 || sty >= SQ_TB3PO_NSTYLES || d[5] >= 12 || d[6] >= TB3PO_NSCALES ||
            d[7] > 4 || d[8] > 16)
            return 0;
        if (apply) {
            tb3po_cfg_t *g = &tb3po_ui[p][d[0]];
            uint16_t sd = (uint16_t)((uint16_t)d[9] | ((uint16_t)d[10] << 8));
            g->density = d[1]; g->accent = d[2]; g->slide = d[3]; g->oct_range = oct;
            g->root = d[5]; g->scale = d[6]; g->base_oct = d[7]; g->mutate_bars = d[8];
            g->seed = sd ? (uint32_t)sd : 0xBEEFu;
            tb3po_style[p][d[0]] = sty;
            tb3po_rng[p][d[0]] = 0u;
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
                stp->flags = (fl & 0x0Fu) & (uint8_t)~SQF_LOCK;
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
                for (k = 0; k < 12; k++) {
                    if (lm >> k & 1u) {
                        if (d >= end) return 0;
                        if (apply)
                            (void)seq_lock_set(pat, (uint8_t)t, step, (uint8_t)k, *d);
                        d++;
                    }
                }
            }
        }
    }
    if (apply) {
        seq_one_juno(pat);
        seq_commit_pat((uint8_t)p);
    }
    return d;
}

SMALL static int song_part(int len, int part, int apply)
{
    const uint8_t *b = song_buf, *d, *end;
    uint32_t n;
    int i;
    if (len < (int)SONG_HDR || len > (int)SQ_PART_MAX || get_u32(b) != SQ_SONG_MAGIC ||
        (b[4] != SQ_SONG_VER && b[4] != SQ_SONG_VER_V25 && b[4] != SQ_SONG_VER_V24 && b[4] != SQ_SONG_VER_V23) ||
        b[5] != part)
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
    d = (b[4] >= SQ_SONG_VER) ? dec_pat_v26(d, end, part, apply) : dec_pat_v12(d, end, part, apply);
    if (!d) return 0;
    if (part == 0) {
        int rem = (int)(end - d);
        int base_v24 = 4 + (int)RVB_SAVE_N + (int)SONG_MIDI_V24;
        if (rem == 4 || rem == 4 + (int)RVB_SAVE_N ||
            ((b[4] >= SQ_SONG_VER_V24) && rem == base_v24) ||
            ((b[4] >= SQ_SONG_VER_V25) && rem == base_v24 + (int)SONG_FX_V25)) {
            if (apply) {
                chain_work.master_glue = d[0];
                chain_work.rumble = d[1];
                chain_work.glue_hpf = d[2];
                chain_work.rumble_tail = d[3];
                rvb_get(rem > 4 ? d + 4 : 0);
                if (rem >= base_v24) {
                    const uint8_t *md = d + 4 + RVB_SAVE_N;
                    for (i = 0; i < SQ_NTRK; i++) chain_work.midi_cfg[i] = md[i];
                    chain_work.midi_g[0] = md[SQ_NTRK];
                    chain_work.midi_g[1] = md[SQ_NTRK + 1];
                } else {
                    for (i = 0; i < SQ_NTRK; i++) chain_work.midi_cfg[i] = MIDI_CFG_DEFAULT(i);
                    chain_work.midi_g[0] = 0u;
                    chain_work.midi_g[1] = MIDI_PORT_USB | MIDI_PORT_BLE;
                }
                if (rem == base_v24 + (int)SONG_FX_V25) {
                    const uint8_t *fx = d + base_v24;
                    chain_work.echo_time   = fx[0];
                    chain_work.echo_fb     = fx[1];
                    chain_work.echo_tone   = fx[2];
                    chain_work.echo_wow_pp = fx[3];
                    chain_work.chorus_mode = fx[4];
                    chain_work.chorus_amt  = fx[5];
                    chain_work.chorus_mask = fx[6];
                    chain_work.fx_flags    = fx[7];
                } else {
                    chain_work.echo_time   = 58u;
                    chain_work.echo_fb     = 68u;
                    chain_work.echo_tone   = 66u;
                    chain_work.echo_wow_pp = 34u;
                    chain_work.chorus_mode = 0u;
                    chain_work.chorus_amt  = 70u;
                    chain_work.chorus_mask = 0xE0u;
                    chain_work.fx_flags    = ECHO_RE_MULTI;
                }
                chain_sanitize(&chain_work);
                for (i = 0; i < SQ_NTRK; i++) st.midi_cfg[i] = chain_work.midi_cfg[i];
                st.midi_g[0] = chain_work.midi_g[0];
                st.midi_g[1] = chain_work.midi_g[1];
                seq_chain_commit();
            }
            d = end;
        }
    }
    return d == end;
}

SMALL static int song_read(int slot, int bank, int part)
{
    return song_rd ? song_rd((uint32_t)(slot * (int)(SQ_PARTS * 2u) + bank * (int)SQ_PARTS + part), song_buf, SQ_PART_MAX) : -1;
}

SMALL static uint32_t song_bank(int slot, int bank)
{
    uint32_t gen = 0;
    int part;
    for (part = 0; part < (int)SQ_PARTS; part++) {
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

typedef char a_slot_has_its_objects[SQ_STORE_OBJS == SQ_NSLOTS * 2u * SQ_PARTS ? 1 : -1];

SMALL int seq_song_save(int slot)
{
    uint32_t gen = 0, g;
    int i, bank, part;
    if (!song_wr || slot < 0 || slot >= (int)SQ_NSLOTS || playing)
        return -1;
    bank = song_best(slot, &g) == 0;
    for (i = 0; i < (int)SQ_STORE_OBJS; i++)
        if (song_part(song_rd((uint32_t)i, song_buf, SQ_PART_MAX), i & ((int)SQ_PARTS - 1), 0) && get_u32(song_buf + 8) > gen)
            gen = get_u32(song_buf + 8);
    gen++;
    for (part = 0; part < (int)SQ_PARTS; part++) {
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
        {
            uint32_t trailer = part == 0 ? (4u + RVB_SAVE_N + SONG_MIDI_V24 + SONG_FX_V25) : 0u;
            d = enc_pat_v26(d, song_buf + SQ_PART_MAX - trailer, part);
            if (!d) return -1;
        }
        if (part == 0) {
            const SeqChain *ch2 = seq_chain_live();
            *d++ = ch2->master_glue <= 100u ? ch2->master_glue : 0u;
            *d++ = ch2->rumble <= 100u ? ch2->rumble : 0u;
            *d++ = ch2->glue_hpf <= 4u ? ch2->glue_hpf : 2u;
            *d++ = ch2->rumble_tail <= 100u ? ch2->rumble_tail : 45u;
            rvb_put(d);
            d += RVB_SAVE_N;
            for (i = 0; i < SQ_NTRK; i++) *d++ = ch2->midi_cfg[i];
            *d++ = ch2->midi_g[0];
            *d++ = ch2->midi_g[1];
            *d++ = ch2->echo_time;
            *d++ = ch2->echo_fb;
            *d++ = ch2->echo_tone;
            *d++ = ch2->echo_wow_pp;
            *d++ = ch2->chorus_mode;
            *d++ = ch2->chorus_amt;
            *d++ = ch2->chorus_mask;
            *d++ = ch2->fx_flags;
        }
        n = (uint32_t)(d - song_buf) - SONG_HDR;
        put_u32(song_buf, SQ_SONG_MAGIC);
        song_buf[4] = SQ_SONG_VER;
        song_buf[5] = (uint8_t)part;
        song_buf[6] = (uint8_t)n;
        song_buf[7] = (uint8_t)(n >> 8);
        put_u32(song_buf + 8, gen);
        put_u32(song_buf + 12, ~seq_crc32(seq_crc32(~0u, song_buf, 12), song_buf + SONG_HDR, n));
        if (song_wr((uint32_t)(slot * (int)(SQ_PARTS * 2u) + bank * (int)SQ_PARTS + part), song_buf, SONG_HDR + n) != 0)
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
    for (part = 0; part < (int)SQ_PARTS; part++)
        if (!song_part(song_read(slot, bank, part), part, 1))
            return -1;
    cur_pat = chain_work.start_pat < SQ_NPAT ? chain_work.start_pat : 0u;
    undo_valid = 0;
    song_dirty = 0;
    st.trk_ov_mask = 0u;
    st.trk_ov_flags = 0u;
    ui_seq_sync_pat_from_song(cur_pat);
    return 0;
}

int seq_song_dirty(void) { return song_dirty != 0; }
void seq_song_mark_dirty(void) { song_dirty = 1; }

SMALL int seq_song_boot(void)
{
    uint32_t best = 0;
    int slot, at = -1, i;
    uint8_t keep_ov = st.trk_ov_mask;
    uint8_t keep_flags = (uint8_t)(st.trk_ov_flags & OV_MIDI_NEW);
    uint8_t keep_mcfg[SQ_NTRK], keep_mg[2];
    if (st.trk_ov_flags & 1u)                    /* ALL RESET requested clean V08 kit on boot */
        return -1;
    if (keep_flags) {
        for (i = 0; i < SQ_NTRK; i++) keep_mcfg[i] = st.midi_cfg[i];
        keep_mg[0] = st.midi_g[0];
        keep_mg[1] = st.midi_g[1];
    }
    for (slot = 0; slot < (int)SQ_NSLOTS; slot++) {
        uint32_t g = seq_song_gen(slot);
        if (g > best) best = g, at = slot;
    }
    if (at < 0 || seq_song_load(at) != 0)
        return -1;
    st.trk_ov_mask = keep_ov;
    st.trk_ov_flags = (uint8_t)((st.trk_ov_flags & (uint8_t)~OV_MIDI_NEW) | keep_flags);
    if (keep_flags) {
        for (i = 0; i < SQ_NTRK; i++) st.midi_cfg[i] = keep_mcfg[i];
        st.midi_g[0] = keep_mg[0];
        st.midi_g[1] = keep_mg[1];
    }
    h1_state_apply_ov();                         /* preserve newer HOME/MIDI edits over older Song */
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
    uint8_t base_vel = (stp->flags & SQF_ACC) ? 127u : (stp->vel ? stp->vel : 127u);
    uint8_t rb = 0u;
    uint8_t vcurve = 0u, rcnt = 1u;
    SeqFire ev;
    if (!eval_cond(stp->cond, trk_idx, loop_n))
        return;
    (void)seq_lock_get(pat, trk_idx, step_idx, SQLP_RETRIG, &rb);
    if ((stp->flags & SQF_NOTE) && rb != 0u) {
        uint8_t rate = rb & 7u;
        uint32_t per = RETRIG_TICKS[rate < 7u ? rate : 2u];
        rcnt = (uint8_t)(((rb >> 3) & 7u) + 1u);
        vcurve = (uint8_t)((rb >> 6) & 3u);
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

static seq_clk_fn clk_cb;
void seq_set_clk_fn(seq_clk_fn fn) { clk_cb = fn; }

static void tick_one(seq_fire_fn cb, void *ctx)
{
    const SeqPat *pat = seq_live_pat(cur_pat);
    const SeqChain *ch = seq_chain_live();
    uint32_t mlen_ticks = pat_ticks(pat), rem;
    uint8_t next_pat = queued;
    const int by_key = next_pat < SQ_NPAT;
    int switching;
    uint8_t t;

    if ((master_tick & 3u) == 0u && clk_cb)
        clk_cb(0xF8u);

    if (!by_key) next_pat = next_pattern_of(ch);
    switching = (next_pat != cur_pat);
    if (mlen_ticks == 0u) mlen_ticks = SQ_PPQ16;
    if (mpos >= mlen_ticks) mpos %= mlen_ticks;
    if (by_key) {                                /* a pattern picked by hand comes in at the next bar */
        const uint32_t bar = 16u * (uint32_t)SQ_PPQ16, end = mpos - mpos % bar + bar;
        if (end < mlen_ticks) mlen_ticks = end;
    }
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
            if (by_key && switching && s == s_cur + 1u && ft < (int32_t)(s * st_ticks) && st_ticks - tpos % st_ticks >= rem)
                continue;                        /* (an early note of the bar that is not played any more) */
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
        if (by_key) {
            if (queued == next_pat) queued = SQ_NPAT;    /* (another one picked meanwhile waits for its own bar) */
            cur_pat = next_pat; cur_chain_rep = 0u; pat_loop = 0u;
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

f32 seq_cycle_phase(f32 beats)
{
    uint32_t n = (uint32_t)((f32)(SQ_PPQ16 * 4u) * beats + 0.5f);
    f32 b = ((f32)(mpos % n) + tick_frac) / (f32)n;
    if (b < 0.0f) b = 0.0f;
    if (b >= 1.0f) b -= 1.0f;
    return b;
}

f32 seq_beat_phase(void) { return seq_cycle_phase(1.0f); }
#if defined(__clang__) && defined(H1_DEVICE) && !defined(PLAT_HOST) && __clang_major__ >= 5
#pragma clang attribute pop
#endif
