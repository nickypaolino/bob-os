/* h1 - the pattern sequencer: see seq.h. Everything here runs in the audio interrupt, but for the
 * reading calls at the end (the screen) and the bank's save and load (the main loop, before or beside
 * the audio). */
#include "seq.h"

/* a trig or a lock in the pools. own: 0 free, else (slot + 1) << 3 | track; the slots are the patterns
 * and, after them, the copy kept for undo */
typedef struct SqTrig { uint8_t own, step; SqStep s; } SqTrig;
typedef struct SqLockE { uint8_t own, step, param, val; } SqLockE;
#define UNDO_SLOT SQ_PATTERNS
#define OWN(slot, t) ((uint8_t)(((slot) + 1) << 3 | (t)))
#define OWN_SLOT(o) (((o) >> 3) - 1)
#define OWN_TRK(o) ((o) & 7)

typedef struct SqBank {
    uint8_t cur, sel;            /* the pattern playing, the track in hand */
    uint8_t rsv[2];
    SqPattern pat[SQ_PATTERNS + 1];                  /* (the last: undo's) */
    uint16_t idx[SQ_TRACKS][SQ_STEPS];               /* the pattern playing: 1 + the step's trig, 0 none */
    SqTrig trig[SQ_TRIGS];
    SqLockE lock[SQ_LOCKS];
} SqBank;
static SqBank bank H1_POOL;
static const SqStep BLANK = {0, 0, {0, 0, 0, 0}, 100, 4, 0, 0};
static int undo_of = -1;                             /* which pattern the undo copy is of */
static uint32_t trig_next, lock_next;                /* where the search for a free one goes on */
SqVoice sq_voice[NVOICE];
static volatile uint32_t gen;

#define PAT (&bank.pat[bank.cur & (SQ_PATTERNS - 1)])
static const f32 SPEED[SQ_NSPEED] = {0.125f, 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
static const uint8_t RETRIG_TICKS[SQ_NRETRIG] = {0, 24, 16, 12, 8, 6, 4};
static const uint8_t PROB[21] = {1, 2, 4, 6, 9, 13, 19, 25, 33, 41, 50, 59, 67, 75, 81, 87, 91, 94, 96, 98, 99};

/* ---- how a track is playing ------------------------------------------------------------- */
typedef struct Held { uint8_t note; f32 left; uint8_t retrig, vel; f32 next; } Held;
typedef struct Run {
    f32 pos;                     /* ticks into the track's cycle */
    int next;                    /* the step to fire next; len: step 0 of the next cycle */
    int at;                      /* the step sounding */
    uint32_t cycle;
    uint8_t pre;                 /* how the last conditional trig came out */
    uint32_t skip[2];            /* steps recorded ahead of the playhead: not to sound twice */
    Held held[SQ_NOTES];
    SqVoice sv;                  /* the sound of the trig that is sounding (its retrigs too) */
    uint8_t fx_mask, fx[4];      /* FX this track's trig has locked */
} Run;
static Run run[SQ_TRACKS];
static int playing, live, steprec, fill;
static int queued = -1;
static uint8_t chain[16];
static int chain_n, chain_at;
static f32 mpos;                 /* ticks into the pattern's master length */
static uint8_t serial = 32;      /* a locked trig's voices are a group of their own */
static uint32_t rnd = 0x5E9C0001u;

/* the last chord played by hand on each track: what a new trig there gets */
static uint8_t chord[SQ_TRACKS][SQ_NOTES];
static uint8_t chord_vel[SQ_TRACKS];
static uint32_t hands[4];        /* notes down now */
static int nhands;
static int cursor, gesture;      /* step record */

/* live recording: where each held note went, and since when */
#define NREC 16                  /* notes held at once while recording */
static struct { uint8_t note, on, trk, step; f32 t; } rec_at[NREC];
static f32 rec_clock;            /* ticks since the recording began */
/* knobs turned while recording: written as locks while they move */
static struct { uint8_t val, have; f32 left; } autom[SQP_N];
static int auto_step = -1;

/* ---- small things ------------------------------------------------------------------------ */
static SMALL int track_len(int t) { int n = PAT->trk[t].len; return n >= 1 && n <= SQ_STEPS ? n : 16; }

static SMALL void changed(void) { gen++; }

/* ---- the pools ----------------------------------------------------------------------------- */
static uint32_t locked[SQ_TRACKS][2];        /* the pattern playing: the steps that may have locks, so that */
                                             /* a step without any costs no search of the pool */
static SMALL void may_lock(int t, int s) { locked[t & (SQ_TRACKS - 1)][(s >> 5) & 1] |= 1u << (s & 31); }
static SMALL int no_lock(int slot, int t, int s)
{
    return slot == bank.cur && !(locked[t & (SQ_TRACKS - 1)][(s >> 5) & 1] >> (s & 31) & 1u);
}

static SMALL void reindex(void)                    /* another pattern is the one playing, or its trigs moved */
{
    int t, k;
    uint32_t i;
    for (t = 0; t < SQ_TRACKS; t++) {
        for (k = 0; k < SQ_STEPS; k++)
            bank.idx[t][k] = 0;
        locked[t][0] = locked[t][1] = 0;
    }
    for (i = 0; i < SQ_LOCKS; i++)
        if (bank.lock[i].own && OWN_SLOT(bank.lock[i].own) == bank.cur)
            may_lock(OWN_TRK(bank.lock[i].own), bank.lock[i].step);
    for (i = 0; i < SQ_TRIGS; i++) {
        const SqTrig *e = &bank.trig[i];
        if (e->own && OWN_SLOT(e->own) == bank.cur)
            bank.idx[OWN_TRK(e->own)][e->step & (SQ_STEPS - 1)] = (uint16_t)(i + 1u);
    }
}

static SMALL void slot_free(int slot)              /* every trig and lock of a slot */
{
    uint32_t i;
    for (i = 0; i < SQ_TRIGS; i++)
        if (bank.trig[i].own && OWN_SLOT(bank.trig[i].own) == slot)
            bank.trig[i].own = 0;
    for (i = 0; i < SQ_LOCKS; i++)
        if (bank.lock[i].own && OWN_SLOT(bank.lock[i].own) == slot)
            bank.lock[i].own = 0;
    if (slot == bank.cur)
        reindex();
}

static SMALL void undo_drop(void)
{
    undo_of = -1;
    slot_free(UNDO_SLOT);
}

static SMALL SqTrig *trig_alloc(void)              /* (undo's copy is given up before a new trig is refused) */
{
    uint32_t i, j;
    for (;;) {
        for (i = 0; i < SQ_TRIGS; i++) {
            j = (trig_next + i) % SQ_TRIGS;
            if (!bank.trig[j].own) {
                trig_next = j + 1u;
                return &bank.trig[j];
            }
        }
        if (undo_of < 0)
            return 0;
        undo_drop();
    }
}

static SMALL SqLockE *lock_alloc(void)
{
    uint32_t i, j;
    for (;;) {
        for (i = 0; i < SQ_LOCKS; i++) {
            j = (lock_next + i) % SQ_LOCKS;
            if (!bank.lock[j].own) {
                lock_next = j + 1u;
                return &bank.lock[j];
            }
        }
        if (undo_of < 0)
            return 0;
        undo_drop();
    }
}

static SMALL SqTrig *trig_find(int slot, int t, int k)
{
    uint32_t i;
    uint8_t own = OWN(slot, t);
    if (slot == bank.cur) {
        i = bank.idx[t][k];
        return i ? &bank.trig[i - 1u] : 0;
    }
    for (i = 0; i < SQ_TRIGS; i++)
        if (bank.trig[i].own == own && bank.trig[i].step == k)
            return &bank.trig[i];
    return 0;
}

/* the step to write on: what is there, or a new blank one. 0: the pool is full */
static SMALL SqStep *step_new(int slot, int t, int k)
{
    SqTrig *e = trig_find(slot, t, k);
    if (!e) {
        e = trig_alloc();
        if (!e)
            return 0;
        e->s = BLANK;
        e->step = (uint8_t)k;
        e->own = OWN(slot, t);
        if (slot == bank.cur)
            bank.idx[t][k] = (uint16_t)(e - bank.trig + 1);
    }
    return &e->s;
}

static SMALL void step_free(int slot, int t, int k)
{
    SqTrig *e = trig_find(slot, t, k);
    if (!e)
        return;
    e->own = 0;
    if (slot == bank.cur)
        bank.idx[t][k] = 0;
}

/* a step of the pattern playing, to read */
static SMALL const SqStep *step_at(int t, int k)
{
    uint32_t i = bank.idx[t][k];
    return i ? &bank.trig[(i - 1u) % SQ_TRIGS].s : &BLANK;
}
static SMALL SqStep *step_has(int t, int k) { uint32_t i = bank.idx[t][k]; return i ? &bank.trig[(i - 1u) % SQ_TRIGS].s : 0; }

static SMALL f32 step_time(int t, int k)           /* where in the cycle step k sounds: swing and micro timing */
{
    const SqStep *s = step_at(t, k % track_len(t));
    f32 sw = (k & 1) ? (f32)st.glo[1] * 0.01f * 0.34f * (f32)SQ_STEP_TICKS : 0.0f;
    return (f32)(k * SQ_STEP_TICKS) + sw + (f32)iclamp(s->micro, -23, 23);
}

/* ---- the locks ----------------------------------------------------------------------------- */
static SMALL SqLockE *lock_find(int slot, int t, int s, int param)
{
    uint8_t own = OWN(slot, t);
    uint32_t i;
    if (no_lock(slot, t, s))
        return 0;
    for (i = 0; i < SQ_LOCKS; i++)
        if (bank.lock[i].own == own && bank.lock[i].step == s && bank.lock[i].param == param)
            return &bank.lock[i];
    return 0;
}

static SMALL void lock_add(int t, int s, int param, int val)   /* one the step is known not to have yet */
{
    SqLockE *l = lock_alloc();
    if (!l)
        return;                              /* (the screen says LOCKS FULL) */
    l->step = (uint8_t)s;
    l->param = (uint8_t)param;
    l->val = (uint8_t)val;
    l->own = OWN(bank.cur, t);
    may_lock(t, s);
    changed();
}

static SMALL void lock_set(int t, int s, int param, int val)
{
    SqLockE *l = lock_find(bank.cur, t, s, param);
    if (!l) {
        lock_add(t, s, param, val);
        return;
    }
    l->val = (uint8_t)val;
    changed();
}

static SMALL void lock_del_where(int t, int s0, int s1, int param)
{
    uint8_t own = OWN(bank.cur, t);
    uint32_t i;
    for (i = 0; i < SQ_LOCKS; i++) {
        SqLockE *l = &bank.lock[i];
        if (l->own == own && l->step >= s0 && l->step < s1 && (param < 0 || l->param == param)) {
            l->own = 0;
            changed();
        }
    }
}

static SMALL uint32_t locks_of(int slot, int t, int s, uint8_t val[SQP_N])
{
    uint8_t own = OWN(slot, t);
    uint32_t m = 0, i;
    if (no_lock(slot, t, s))
        return 0;
    for (i = 0; i < SQ_LOCKS; i++) {
        const SqLockE *l = &bank.lock[i];
        if (l->own == own && l->step == s && l->param < SQP_N) {
            m |= 1u << l->param;
            if (val)
                val[l->param] = l->val;
        }
    }
    return m;
}

/* ---- a track's sound ---------------------------------------------------------------------- */
static SMALL void track_sound(const SqTrack *tk, int inst, int algo, uint8_t knob[4], uint8_t env[4], uint8_t lfo[4])
{
    int k;
    /* the track's own, unless it follows the instrument (it is new), or the sound asked for is another
     * instrument's (a sound lock) */
    int own = tk->own && PART_INST(tk->part) == inst && PART_ALGO(tk->part) == algo;
    for (k = 0; k < 4; k++) {
        knob[k] = own ? tk->knob[k] : KNOBS(inst, algo)[k];
        env[k] = own ? tk->env[k] : st.ip[inst].env[k];
        lfo[k] = own ? tk->lfo[k] : st.ip[inst].lfo[k];
    }
}

static SMALL int track_part(int t)
{
    int p = PAT->trk[t].part;
    return part_ok((uint32_t)p) ? p : PART(0, 0);
}

/* The panel (st.inst and that instrument's algorithm, knobs, ENV and LFO) is the main loop's to write: the
 * screen reads it in the middle of a frame. The sequencer, in the audio interrupt, only asks for the track in
 * hand's sound; sq_panel_sync puts it there before the next frame or input. Until then the panel still shows
 * another sound, which is not to be taken for this track's. */
static volatile uint32_t panel_asked, panel_loaded;
static SMALL int panel_waits(void) { return panel_asked != panel_loaded; }

/* The panel holds the sound of the track in hand: what is on it goes into the track, every block. */
SMALL void sq_capture(void)
{
    SqTrack *tk;
    uint8_t now[14];
    const uint8_t *was;
    int inst = st.inst < NINST ? st.inst : 0, k, diff;
    if (st.seq[0] != SEQ_STEP || panel_waits())
        return;
    tk = &PAT->trk[bank.sel];
    now[0] = (uint8_t)eng_live_part();
    now[1] = 1;
    for (k = 0; k < 4; k++) {
        now[2 + k] = KNOBS_NOW(inst)[k];
        now[6 + k] = st.ip[inst].env[k];
        now[10 + k] = st.ip[inst].lfo[k];
    }
    was = (const uint8_t *)tk;
    for (k = diff = 0; k < 14; k++)
        diff |= was[k] != now[k];
    if (diff) {
        uint8_t *d = (uint8_t *)tk;
        for (k = 0; k < 14; k++)
            d[k] = now[k];
        changed();
    }
}

/* a track's sound onto the panel: the engine takes the instrument at once, the panel follows */
static SMALL void panel_load(int t)
{
    panel_asked++;
    eng_sq_select(PART_INST(track_part(t)));
}

SMALL void sq_panel_sync(void)                     /* the main loop's */
{
    uint32_t want = panel_asked;
    const SqTrack *tk;
    int t, part, inst, algo, k;
    if (want == panel_loaded)
        return;
    t = bank.sel & (SQ_TRACKS - 1);
    tk = &PAT->trk[t];
    part = track_part(t);
    inst = PART_INST(part);
    algo = PART_ALGO(part);
    st.inst = (uint8_t)inst;
    st.ip[inst].algo = (uint8_t)algo;
    if (tk->own)
        for (k = 0; k < 4; k++) {
            KNOBS(inst, algo)[k] = tk->knob[k];
            st.ip[inst].env[k] = tk->env[k];
            st.ip[inst].lfo[k] = tk->lfo[k];
        }
    panel_loaded = want;                     /* (asked again meanwhile: once more next time) */
}

SMALL void sq_enter(void)
{
    int t, any = 0;
    bank.sel &= SQ_TRACKS - 1;
    for (t = 0; t < SQ_TRACKS; t++)
        any |= sq_track_used(t);
    if (!any) {                                  /* an empty pattern takes the sound being played, not its own */
        PAT->trk[bank.sel].part = (uint8_t)PART(st.inst, st.ip[st.inst].algo);
        PAT->trk[bank.sel].own = 0;
    }
    panel_load(bank.sel);
}

/* ---- an empty bank ------------------------------------------------------------------------ */
static SMALL void clear_pattern(int slot)
{
    /* the machines the tracks come with: drums, bass, keys, pad, lead, bells, FM, strings */
    static const InstDef *const DEF[SQ_TRACKS] = {&inst_bonk, &inst_lava, &inst_cozy, &inst_tide,
                                                  &inst_pip, &inst_knot, &inst_urchin, &inst_twang};
    SqPattern *p = &bank.pat[slot];
    uint8_t *b = (uint8_t *)p;
    uint32_t n;
    int t, i, k;
    slot_free(slot);
    for (n = 0; n < sizeof *p; n++)
        b[n] = 0;
    for (t = 0; t < SQ_TRACKS; t++) {
        SqTrack *tk = &p->trk[t];
        for (i = 0; i < NINST && insts[i] != DEF[t]; i++)
            ;
        i = i < NINST ? i : 0;
        tk->part = PART(i, insts[i]->def.algo);
        tk->level = 100;
        tk->pan = 50;
        tk->len = 16;
        tk->speed = SQ_SPEED_1X;
    }
    for (k = 0; k < 4; k++)
        p->fx[k] = insts[0]->def.fx[k];
    p->mlen = 16;
}

static SMALL void pools_clear(void)
{
    uint32_t i;
    for (i = 0; i < SQ_TRIGS; i++)
        bank.trig[i].own = 0;
    for (i = 0; i < SQ_LOCKS; i++)
        bank.lock[i].own = 0;
    trig_next = lock_next = 0;
    undo_of = -1;
    reindex();
}

static SMALL void runs_reset(void)
{
    uint8_t *b = (uint8_t *)run;
    uint32_t n;
    for (n = 0; n < sizeof run; n++)
        b[n] = 0;
    mpos = 0.0f;
}

SMALL void sq_reset(void)
{
    int i;
    uint8_t *b = (uint8_t *)sq_voice;
    uint32_t n;
    bank.cur = bank.sel = 0;
    bank.rsv[0] = bank.rsv[1] = 0;
    panel_asked = panel_loaded = 0;
    pools_clear();
    for (i = 0; i <= SQ_PATTERNS; i++)
        clear_pattern(i);
    for (n = 0; n < sizeof sq_voice; n++)
        b[n] = 0;
    for (i = 0; i < NREC; i++)
        rec_at[i].on = 0;
    for (i = 0; i < SQP_N; i++)
        autom[i].have = 0;
    runs_reset();
    playing = live = steprec = fill = 0;
    queued = -1;
    chain_n = chain_at = 0;
    cursor = gesture = 0;
    auto_step = -1;
    hands[0] = hands[1] = hands[2] = hands[3] = 0;
    nhands = 0;
    for (i = 0; i < SQ_TRACKS; i++) {
        chord[i][0] = 61;
        chord[i][1] = chord[i][2] = chord[i][3] = 0;
        chord_vel[i] = 100;
    }
}

SMALL void sq_import_old(void)
{
    static const uint8_t SPD[3] = {2, SQ_SPEED_1X, 6};           /* 1/8 1/16 1/32 */
    uint8_t parts[SQ_TRACKS];
    int i, j, t, np = 0, any = 0, len;
    SqPattern *p = &bank.pat[0];
    for (i = 0; i < NSTEP; i++)
        any |= st.steps[i][0];
    if (!any)
        return;
    /* the old pattern's length: its bars, on its grid, in 64 steps */
    {
        int bars = 1 << (st.seq[1] < 8 ? st.seq[1] : 1), pb = seq_bar_ticks() / seq_grid_ticks();
        while (bars > 1 && bars * pb > NSTEP)
            bars >>= 1;
        len = imin(NSTEP, bars * pb);
    }
    for (i = 0; i < len; i++)
        for (j = 0; j < NSNOTE; j++) {
            int part, n;
            SqStep *s;
            if (!st.steps[i][j])
                continue;
            part = part_ok(st.step_part[i][j]) ? st.step_part[i][j] : PART(st.inst, st.ip[st.inst].algo);
            for (t = 0; t < np && parts[t] != part; t++)
                ;
            if (t == np) {
                if (np == SQ_TRACKS)
                    continue;
                parts[np++] = (uint8_t)part;
                p->trk[t].part = (uint8_t)part;
                p->trk[t].own = 0;
            }
            s = step_new(0, t, i);
            if (!s)
                continue;
            for (n = 0; n < SQ_NOTES && s->note[n]; n++)
                ;
            if (n == SQ_NOTES)
                continue;
            s->flags = SQF_TRIG;
            s->note[n] = st.steps[i][j];
            s->vel = (uint8_t)(st.step_vel[i][j] ? st.step_vel[i][j] : 127);
        }
    for (t = 0; t < SQ_TRACKS; t++) {
        p->trk[t].len = (uint8_t)len;
        p->trk[t].speed = SPD[st.seq[4] < 3 ? st.seq[4] : 1];
    }
    p->mlen = (uint8_t)len;
    changed();
}

/* ---- the transport ------------------------------------------------------------------------ */
static SMALL void release_track(int t)
{
    int j;
    for (j = 0; j < SQ_NOTES; j++)
        run[t].held[j].note = 0;
    run[t].fx_mask = 0;
    eng_sq_off(t, -1);
}

SMALL void sq_play(void)
{
    int t;
    for (t = 0; t < SQ_TRACKS; t++)
        release_track(t);
    runs_reset();
    chain_at = 0;
    if (chain_n && chain[0] != bank.cur) {
        sq_capture();
        bank.cur = chain[0];
        reindex();
        panel_load(bank.sel);
    }
    playing = 1;
    eng_click_restart();
}

SMALL void sq_stop(void)
{
    int t, i;
    for (t = 0; t < SQ_TRACKS; t++)
        release_track(t);
    runs_reset();
    playing = live = 0;
    fill = 0;
    for (i = 0; i < NREC; i++)
        rec_at[i].on = 0;
    for (i = 0; i < SQP_N; i++)
        autom[i].have = 0;
}

SMALL int sq_playing(void) { return playing; }
SMALL int sq_recording(void) { return live; }
SMALL int sq_click_tick(void) { return (int)mpos % seq_bar_ticks(); }

/* ---- trigs -------------------------------------------------------------------------------- */
static SMALL int condition(int t, int c)
{
    Run *r = &run[t];
    int out, b, a, i;
    if (c <= 0 || c >= SQ_NCOND)
        return 1;
    switch (c) {
    case 1: out = fill; break;
    case 2: out = !fill; break;
    case 3: return r->pre;                                 /* (PRE and NEI read the last one, and leave it) */
    case 4: return !r->pre;
    case 5: return t ? run[t - 1].pre : 0;
    case 6: return t ? !run[t - 1].pre : 1;
    case 7: out = r->cycle == 0; break;
    case 8: out = r->cycle != 0; break;
    default:
        if (c < 9 + 21)
            out = rng_next(&rnd) % 100u < PROB[c - 9];
        else {
            i = c - 30;
            for (b = 2; i >= b; b++)
                i -= b;
            a = i;
            out = r->cycle % (uint32_t)b == (uint32_t)a;
        }
        break;
    }
    r->pre = (uint8_t)out;
    return out;
}

static SMALL void sound(int t, const SqStep *s, int vel)         /* a trig's notes, on the track's voice settings */
{
    Run *r = &run[t];
    int part = track_part(t), j;
    if (r->sv.mask >> SQP_SOUND & 1u && part_ok(r->sv.val[SQP_SOUND]))
        part = r->sv.val[SQP_SOUND];
    for (j = 0; j < SQ_NOTES; j++)
        if (s->note[j])
            eng_sq_on(s->note[j] - 1, part, vel, &r->sv);
}

static APART void fire(int t, int k)
{
    SqPattern *p = PAT;
    Run *r = &run[t];
    const SqStep *s = step_at(t, k);
    uint8_t val[SQP_N], knob[4], env[4], lfo[4];
    uint32_t mask;
    SqVoice sv;
    int i, j, len = track_len(t);
    uint8_t *b = (uint8_t *)&sv;
    r->at = k;
    if (!(s->flags & (SQF_TRIG | SQF_LOCK)))
        return;
    if (r->skip[k >> 5] >> (k & 31) & 1u) {                 /* (recorded just ahead: it is sounding already) */
        r->skip[k >> 5] &= ~(1u << (k & 31));
        return;
    }
    if (p->trk[t].mute || !condition(t, s->cond))
        return;
    mask = locks_of(bank.cur, t, k, val);
    for (i = 0; i < (int)sizeof sv; i++)
        b[i] = 0;
    sv.trk = (uint8_t)(t + 1);
    sv.mask = mask & ((1u << SQP_VOICE) - 1u);
    for (i = 0; i < SQP_VOICE; i++)
        sv.val[i] = sv.mask >> i & 1u ? val[i] : 0;
    if (s->flags & SQF_SLIDE) {                             /* towards the next trig's locks, over the gap */
        uint8_t nv[SQP_N];
        uint32_t nm;
        int gap;
        for (gap = 1; gap < len && !(step_at(t, (k + gap) % len)->flags & (SQF_TRIG | SQF_LOCK)); gap++)
            ;
        nm = locks_of(bank.cur, t, (k + gap) % len, nv);
        {
            int part = track_part(t);
            track_sound(&p->trk[t], PART_INST(part), PART_ALGO(part), knob, env, lfo);
        }
        for (i = 0; i <= SQP_PAN; i++) {
            int base = i < 4 ? knob[i] : i < 8 ? env[i - 4] : i < 12 ? lfo[i - 8]
                     : i == SQP_LEVEL ? p->trk[t].level : p->trk[t].pan;
            if (i == SQP_SHAPE || i == SQP_TO || !((sv.mask | nm) >> i & 1u))
                continue;
            if (!(sv.mask >> i & 1u))
                sv.val[i] = (uint8_t)base;
            sv.to[i] = (uint8_t)(nm >> i & 1u ? nv[i] : base);
            sv.mask |= 1u << i;
            sv.slide = 1;
        }
        sv.dur = (f32)(gap * SQ_STEP_TICKS);
    }
    if (sv.mask) {
        serial = serial >= 250 ? 32 : (uint8_t)(serial + 1);
        sv.grp = serial;
    } else
        sv.grp = (uint8_t)(NLAYER + 1 + t);
    r->sv = sv;
    r->fx_mask = (uint8_t)(mask >> SQP_ECHO & 15u);
    for (i = 0; i < 4; i++)
        r->fx[i] = r->fx_mask >> i & 1u ? val[SQP_ECHO + i] : 0;

    if (!(s->flags & SQF_TRIG)) {                           /* a lock trig: onto what the track is sounding */
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && sq_voice[i].trk == t + 1)
                sq_voice[i] = sv;
        return;
    }
    for (j = 0; j < SQ_NOTES; j++)
        if (r->held[j].note)
            eng_sq_off(t, r->held[j].note - 1);
    for (j = 0; j < SQ_NOTES; j++) {
        Held *h = &r->held[j];
        h->note = s->note[j];
        h->vel = s->vel;
        h->retrig = s->retrig < SQ_NRETRIG ? RETRIG_TICKS[s->retrig] : 0;
        h->left = (f32)((s->len ? s->len : 1) * (SQ_STEP_TICKS / 4)) - 1.0f;
        h->next = (f32)h->retrig;
    }
    sound(t, s, s->vel ? s->vel : 100);
}

static SMALL void held_tick(int t, f32 dt)
{
    Run *r = &run[t];
    int j;
    for (j = 0; j < SQ_NOTES; j++) {
        Held *h = &r->held[j];
        if (!h->note)
            continue;
        h->left -= dt;
        if (h->left <= 0.0f) {
            eng_sq_off(t, h->note - 1);
            h->note = 0;
            continue;
        }
        if (h->retrig) {
            h->next -= dt;
            if (h->next <= 0.0f) {
                int part = track_part(t);
                if (r->sv.mask >> SQP_SOUND & 1u && part_ok(r->sv.val[SQP_SOUND]))
                    part = r->sv.val[SQP_SOUND];
                h->next += (f32)h->retrig;
                eng_sq_off(t, h->note - 1);
                eng_sq_on(h->note - 1, part, h->vel ? h->vel : 100, &r->sv);
            }
        }
    }
}

static SMALL void pattern_go(int n)
{
    int t;
    sq_capture();
    for (t = 0; t < SQ_TRACKS; t++)
        release_track(t);
    bank.cur = (uint8_t)(n & (SQ_PATTERNS - 1));
    reindex();
    runs_reset();
    panel_load(bank.sel);
    changed();
}

static SMALL void auto_write(void)                     /* the knobs being turned, onto the step the playhead is on */
{
    int t = bank.sel, k = run[t].at, i;
    for (i = 0; i < SQP_N; i++)
        if (autom[i].have && autom[i].left > 0.0f) {
            SqStep *s = step_new(bank.cur, t, k);
            if (!s)
                return;
            if (!(s->flags & (SQF_TRIG | SQF_LOCK))) {
                s->flags |= SQF_LOCK;
                changed();
            }
            lock_set(t, k, i, autom[i].val);
        }
}

SMALL void sq_tick(f32 dticks)
{
    int t, i;
    if (!playing)
        return;
    rec_clock += dticks;
    mpos += dticks;
    if (mpos >= (f32)(PAT->mlen * SQ_STEP_TICKS)) {
        int next = -1;
        mpos -= (f32)(PAT->mlen * SQ_STEP_TICKS);
        if (queued >= 0) {
            next = queued;
            queued = -1;
        } else if (chain_n > 1) {
            chain_at = (chain_at + 1) % chain_n;
            next = chain[chain_at];
        }
        if (next >= 0 && next != bank.cur) {
            f32 over = mpos;
            pattern_go(next);
            mpos = over;
        }
    }
    for (t = 0; t < SQ_TRACKS; t++) {
        Run *r = &run[t];
        int len = track_len(t), guard = 0;
        f32 dt = dticks * SPEED[PAT->trk[t].speed < SQ_NSPEED ? PAT->trk[t].speed : SQ_SPEED_1X];
        r->pos += dt;
        r->sv.t += dt;
        held_tick(t, dt);
        for (i = 0; i < NVOICE; i++)
            if (sq_voice[i].trk == t + 1 && sq_voice[i].slide)
                sq_voice[i].t += dt;
        if (r->next > len)
            r->next = len;                       /* (the track was made shorter) */
        while (guard++ < 4) {
            f32 wrap = (f32)(len * SQ_STEP_TICKS);
            f32 due = r->next >= len ? wrap + step_time(t, 0) : step_time(t, r->next);
            if (r->pos < due)
                break;
            if (r->next >= len) {
                r->pos -= wrap;
                r->cycle++;
                r->next = 0;
            }
            fire(t, r->next);
            r->next++;
        }
    }
    if (live) {
        int k = run[bank.sel].at, any = 0;
        for (i = 0; i < SQP_N; i++)
            if (autom[i].have && autom[i].left > 0.0f) {
                autom[i].left -= dticks;
                any = 1;
            }
        if (any && k != auto_step) {
            auto_step = k;
            auto_write();
        }
    }
}

/* ---- notes played by hand ----------------------------------------------------------------- */
static SMALL SqStep *step_add(int t, int k, int note, int vel)      /* 0: no room */
{
    SqStep *s = step_new(bank.cur, t, k);
    int j;
    if (!s)
        return 0;
    if (!(s->flags & SQF_TRIG)) {
        for (j = 0; j < SQ_NOTES; j++)
            s->note[j] = 0;
        s->flags = (uint8_t)((s->flags | SQF_TRIG) & ~SQF_LOCK);
    }
    for (j = 0; j < SQ_NOTES && s->note[j] && s->note[j] != note + 1; j++)
        ;
    s->note[j < SQ_NOTES ? j : SQ_NOTES - 1] = (uint8_t)(note + 1);
    s->vel = (uint8_t)iclamp(vel, 1, 127);
    changed();
    return s;
}

static SMALL void record_on(int note, int vel)
{
    int t = bank.sel, len = track_len(t), k, raw, i, free = 0;
    Run *r = &run[t];
    SqStep *s;
    f32 where = r->pos;
    k = (int)((where + (f32)(SQ_STEP_TICKS / 2)) / (f32)SQ_STEP_TICKS);
    if (k < 0)
        k = 0;
    if (k % len >= r->next % len && k >= r->next)        /* ahead of the playhead: not to sound a second time */
        r->skip[(k % len) >> 5] |= 1u << ((k % len) & 31);
    raw = (int)(where - (f32)(k * SQ_STEP_TICKS));
    k %= len;
    s = step_add(t, k, note, vel);
    if (!s)
        return;
    s->len = 4;
    /* QUANT on (SEQ's SNAP other than FREE) puts it on the grid; off keeps how it was played */
    s->micro = (int8_t)(st.seq[3] ? 0 : iclamp(raw, -23, 23));
    for (i = NREC - 1; i >= 0; i--)                      /* (the note's own place, else a free one) */
        if (!rec_at[i].on)
            free = i;
    for (i = 0; i < NREC; i++)
        if (rec_at[i].on && rec_at[i].note == note)
            free = i;
    rec_at[free].note = (uint8_t)note;
    rec_at[free].on = 1;
    rec_at[free].trk = (uint8_t)t;
    rec_at[free].step = (uint8_t)k;
    rec_at[free].t = rec_clock;
}

static SMALL void record_off(int note)
{
    int i, t, len;
    SqStep *s;
    for (i = 0; i < NREC && !(rec_at[i].on && rec_at[i].note == note); i++)
        ;
    if (i == NREC)
        return;
    rec_at[i].on = 0;
    t = rec_at[i].trk;
    s = step_has(t, rec_at[i].step);
    if (!s)
        return;
    len = (int)((rec_clock - rec_at[i].t) * SPEED[PAT->trk[t].speed < SQ_NSPEED ? PAT->trk[t].speed : SQ_SPEED_1X]
                / (f32)(SQ_STEP_TICKS / 4) + 0.5f);
    s->len = (uint8_t)iclamp(len, 1, 255);
    changed();
}

SMALL void sq_note(int note, int on, int vel)
{
    uint32_t bit;
    note &= 127;
    bit = 1u << (note & 31);
    if (on) {                                            /* the chord a new trig will get */
        uint8_t *ch = chord[bank.sel];
        int j;
        if (!nhands) {
            for (j = 1; j < SQ_NOTES; j++)
                ch[j] = 0;
            ch[0] = (uint8_t)(note + 1);
        } else {
            for (j = 0; j < SQ_NOTES && ch[j] && ch[j] != note + 1; j++)
                ;
            if (j < SQ_NOTES)
                ch[j] = (uint8_t)(note + 1);
        }
        chord_vel[bank.sel] = (uint8_t)iclamp(vel, 1, 127);
        if (!(hands[note >> 5] & bit)) {
            hands[note >> 5] |= bit;
            nhands++;
        }
    } else if (hands[note >> 5] & bit) {
        hands[note >> 5] &= ~bit;
        nhands--;
    }
    if (live && playing) {
        if (on)
            record_on(note, vel);
        else
            record_off(note);
        return;
    }
    if (steprec) {
        int t = bank.sel, len = track_len(t);
        if (cursor >= len)
            cursor = 0;
        if (on) {
            if (gesture++ == 0) {                        /* a new chord takes the step over */
                step_free(bank.cur, t, cursor);
                lock_del_where(t, cursor, cursor + 1, -1);
            }
            step_add(t, cursor, note, vel);
        } else if (gesture > 0 && --gesture == 0)
            cursor = (cursor + 1) % len;
    }
}

/* ---- what the panel asks ------------------------------------------------------------------ */
static struct { uint8_t what, pat, trk; uint8_t at; } clip = {255, 0, 0, 0};

static SMALL void header_copy(int from, int to)
{
    const uint8_t *s = (const uint8_t *)&bank.pat[from];
    uint8_t *d = (uint8_t *)&bank.pat[to];
    uint32_t n;
    for (n = 0; n < sizeof(SqPattern); n++)
        d[n] = s[n];
}

/* does slot "to", emptied, have room for a copy of slot "from"? (undo's copy counts as room) */
static SMALL int room_for(int from, int to)
{
    uint32_t i, need = 0, have = 0, lneed = 0, lhave = 0;
    for (i = 0; i < SQ_TRIGS; i++) {
        int o = bank.trig[i].own, sl = OWN_SLOT(o);
        need += o && sl == from;
        have += !o || sl == to || (sl == UNDO_SLOT && to != UNDO_SLOT);
    }
    for (i = 0; i < SQ_LOCKS; i++) {
        int o = bank.lock[i].own, sl = OWN_SLOT(o);
        lneed += o && sl == from;
        lhave += !o || sl == to || (sl == UNDO_SLOT && to != UNDO_SLOT);
    }
    return need <= have && lneed <= lhave;
}

static SMALL void pattern_copy(int from, int to)           /* (room_for has said yes) */
{
    uint32_t i;
    slot_free(to);
    header_copy(from, to);
    for (i = 0; i < SQ_TRIGS; i++) {
        const SqTrig *e = &bank.trig[i];
        if (e->own && OWN_SLOT(e->own) == from) {
            SqTrig *d = trig_alloc();
            if (!d)
                break;
            d->s = e->s;
            d->step = e->step;
            d->own = OWN(to, OWN_TRK(e->own));
        }
    }
    for (i = 0; i < SQ_LOCKS; i++) {
        const SqLockE *l = &bank.lock[i];
        if (l->own && OWN_SLOT(l->own) == from) {
            SqLockE *d = lock_alloc();
            if (!d)
                break;
            d->step = l->step;
            d->param = l->param;
            d->val = l->val;
            d->own = OWN(to, OWN_TRK(l->own));
        }
    }
    if (to == bank.cur)
        reindex();
}

static SMALL void mark(int slot)                           /* what undo will bring back; none if it does not fit */
{
    undo_drop();
    if (!room_for(slot, UNDO_SLOT))
        return;
    pattern_copy(slot, UNDO_SLOT);
    undo_of = slot;
}

static SMALL void undo_swap(void)                          /* (a swap, so a second undo brings it back) */
{
    uint8_t *x, *y;
    uint32_t n;
    int a = undo_of;
    if (a < 0)
        return;
    for (n = 0; n < SQ_TRIGS; n++) {
        SqTrig *e = &bank.trig[n];
        if (e->own && (OWN_SLOT(e->own) == a || OWN_SLOT(e->own) == UNDO_SLOT))
            e->own = OWN(OWN_SLOT(e->own) == a ? UNDO_SLOT : a, OWN_TRK(e->own));
    }
    for (n = 0; n < SQ_LOCKS; n++) {
        SqLockE *l = &bank.lock[n];
        if (l->own && (OWN_SLOT(l->own) == a || OWN_SLOT(l->own) == UNDO_SLOT))
            l->own = OWN(OWN_SLOT(l->own) == a ? UNDO_SLOT : a, OWN_TRK(l->own));
    }
    x = (uint8_t *)&bank.pat[a];
    y = (uint8_t *)&bank.pat[UNDO_SLOT];
    for (n = 0; n < sizeof(SqPattern); n++) {
        uint8_t v = x[n];
        x[n] = y[n];
        y[n] = v;
    }
    if (a == bank.cur) {
        reindex();
        panel_load(bank.sel);
    }
    changed();
}

static SMALL void clear_range(int t, int s0, int s1)
{
    int k;
    lock_del_where(t, s0, s1, -1);
    for (k = s0; k < s1 && k < SQ_STEPS; k++)
        step_free(bank.cur, t, k);
    changed();
}

static SMALL void copy_step(int sp, int st0, int ss, int dt, int ds)     /* pattern, track, step to this pattern's */
{
    const SqTrig *e = trig_find(sp, st0, ss);
    SqStep s = e ? e->s : BLANK, *to;
    uint8_t val[SQP_N];
    uint32_t m = locks_of(sp, st0, ss, val);
    int i;
    lock_del_where(dt, ds, ds + 1, -1);
    if (s.flags) {
        to = step_new(bank.cur, dt, ds);
        if (to)
            *to = s;
        else
            m = 0;
    } else
        step_free(bank.cur, dt, ds);
    for (i = 0; i < SQP_N; i++)
        if (m >> i & 1u)
            lock_add(dt, ds, i, val[i]);     /* (the step has just been emptied of them) */
    changed();
}

static SMALL void paste(int what, int b)
{
    int k, t = bank.sel, to = b & (SQ_PATTERNS - 1);
    if (clip.what != what)
        return;
    if (what == SQC_PATTERN) {
        if (to == clip.pat)
            return;
        mark(to);
        if (!room_for(clip.pat, to))
            return;                                  /* (not half a pattern) */
        pattern_copy(clip.pat, to);
        if (to == bank.cur)
            panel_load(bank.sel);
        changed();
        return;
    }
    mark(bank.cur);
    if (what == SQC_STEP)
        copy_step(clip.pat, clip.trk, clip.at, t, b & (SQ_STEPS - 1));
    else if (what == SQC_PAGE)
        for (k = 0; k < 16; k++)
            copy_step(clip.pat, clip.trk, (clip.at & 3) * 16 + k, t, (b & 3) * 16 + k);
    else if (what == SQC_TRACK) {
        if (clip.pat == bank.cur && clip.trk == t)
            return;
        clear_range(t, 0, SQ_STEPS);
        PAT->trk[t] = bank.pat[clip.pat].trk[clip.trk];
        for (k = 0; k < SQ_STEPS; k++)
            copy_step(clip.pat, clip.trk, k, t, k);
        panel_load(t);
    }
}

SMALL void sq_handle(int op, int a, int b, int c)
{
    int t = bank.sel, k = a & (SQ_STEPS - 1);
    SqStep *s = step_has(t, k);              /* (0: nothing on it) */
    switch (op) {
    case SQ_SELECT:
        if ((a & (SQ_TRACKS - 1)) == bank.sel)
            break;
        sq_capture();
        bank.sel = (uint8_t)(a & (SQ_TRACKS - 1));
        panel_load(bank.sel);
        gesture = 0;
        auto_step = -1;
        break;
    case SQ_TOGGLE:
        if (s && (s->flags & (SQF_TRIG | SQF_LOCK))) {
            clear_range(t, k, k + 1);
        } else {
            int j;
            s = step_new(bank.cur, t, k);
            if (!s)
                break;
            s->flags = SQF_TRIG;
            for (j = 0; j < SQ_NOTES; j++)
                s->note[j] = chord[t][j];
            s->vel = chord_vel[t];
            changed();
        }
        break;
    case SQ_LOCKTRIG:
        if (s && (s->flags & (SQF_TRIG | SQF_LOCK)))
            clear_range(t, k, k + 1);
        else {
            s = step_new(bank.cur, t, k);
            if (!s)
                break;
            s->flags = SQF_LOCK;
            changed();
        }
        break;
    case SQ_SET_LOCK:
        if (b < SQP_N) {
            s = step_new(bank.cur, t, k);
            if (!s)
                break;
            if (!(s->flags & (SQF_TRIG | SQF_LOCK)))
                s->flags |= SQF_LOCK;
            lock_set(t, k, b, c);
        }
        break;
    case SQ_DEL_LOCK:
        lock_del_where(t, k, k + 1, b);
        break;
    case SQ_FIELD:
        if (!s)
            break;
        if (b == SQS_VEL) s->vel = (uint8_t)iclamp(c, 1, 127);
        else if (b == SQS_LEN) s->len = (uint8_t)iclamp(c, 1, 255);
        else if (b == SQS_MICRO) s->micro = (int8_t)iclamp(c - 128, -23, 23);
        else if (b == SQS_COND) s->cond = (uint8_t)iclamp(c, 0, SQ_NCOND - 1);
        else if (b == SQS_RETRIG) s->retrig = (uint8_t)iclamp(c, 0, SQ_NRETRIG - 1);
        else if (b == SQS_SLIDE) s->flags = (uint8_t)(c ? s->flags | SQF_SLIDE : s->flags & ~SQF_SLIDE);
        changed();
        break;
    case SQ_NOTES_MOVE: {
        int j, d = b - 128;
        if (!s || !(s->flags & SQF_TRIG))
            break;
        for (j = 0; j < SQ_NOTES; j++)
            if (s->note[j] && (s->note[j] - 1 + d < 0 || s->note[j] - 1 + d > 127))
                return;
        for (j = 0; j < SQ_NOTES; j++)
            if (s->note[j])
                s->note[j] = (uint8_t)(s->note[j] + d);
        if (!playing) {
            int part = track_part(t);
            SqVoice sv = {0};
            sv.trk = (uint8_t)(t + 1);
            sv.grp = (uint8_t)(NLAYER + 1 + t);
            eng_sq_off(t, -1);
            for (j = 0; j < SQ_NOTES; j++)
                run[t].held[j].note = 0;
            if (s->note[0]) {                            /* hear where it went */
                eng_sq_on(s->note[0] - 1, part, s->vel, &sv);
                run[t].held[0].note = s->note[0];
                run[t].held[0].left = 40.0f;
                run[t].held[0].retrig = 0;
            }
        }
        changed();
        break;
    }
    case SQ_TRACK_SET: {
        SqTrack *tk = &PAT->trk[a & (SQ_TRACKS - 1)];
        if (b == SQT_LEN) tk->len = (uint8_t)iclamp(c, 1, SQ_STEPS);
        else if (b == SQT_SPEED) tk->speed = (uint8_t)iclamp(c, 0, SQ_NSPEED - 1);
        else if (b == SQT_LEVEL) tk->level = (uint8_t)iclamp(c, 0, 100);
        else if (b == SQT_PAN) tk->pan = (uint8_t)iclamp(c, 0, 100);
        else if (b == SQT_MUTE) {
            tk->mute = c != 0;
            if (tk->mute)
                release_track(a & (SQ_TRACKS - 1));
        }
        changed();
        break;
    }
    case SQ_MLEN:
        PAT->mlen = (uint8_t)iclamp(a, 1, SQ_STEPS);
        changed();
        break;
    case SQ_PATTERN:
        a &= SQ_PATTERNS - 1;
        if (b) {                                          /* a chain, in the order they are tapped */
            if (chain_n < 16)
                chain[chain_n++] = (uint8_t)a;
            break;
        }
        chain_n = 1;
        chain[0] = (uint8_t)a;
        chain_at = 0;
        if (playing)
            queued = a == bank.cur ? -1 : a;
        else if (a != bank.cur)
            pattern_go(a);
        break;
    case SQ_CLEAR:
        if (a == SQC_PATTERN) {
            int i, p = b & (SQ_PATTERNS - 1);
            mark(p);
            for (i = 0; i < SQ_TRACKS; i++)
                release_track(i);
            clear_pattern(p);
            if (p == bank.cur)
                panel_load(bank.sel);
            changed();
            break;
        }
        mark(bank.cur);
        if (a == SQC_STEP) clear_range(t, b & 63, (b & 63) + 1);
        else if (a == SQC_PAGE) clear_range(t, (b & 3) * 16, (b & 3) * 16 + 16);
        else if (a == SQC_TRACK) clear_range(t, 0, SQ_STEPS);
        break;
    case SQ_COPY:
        clip.what = (uint8_t)a;
        clip.pat = (uint8_t)(a == SQC_PATTERN ? b & (SQ_PATTERNS - 1) : bank.cur);
        clip.trk = bank.sel;
        clip.at = (uint8_t)b;
        break;
    case SQ_PASTE:
        paste(a, b);
        break;
    case SQ_MARK:
        mark(bank.cur);
        break;
    case SQ_UNDO:
        undo_swap();
        break;
    case SQ_LIVE:
        if (a && !live) {
            int i;
            mark(bank.cur);
            steprec = 0;
            if (!playing)
                sq_play();
            live = 1;
            rec_clock = 0.0f;
            auto_step = -1;
            for (i = 0; i < SQP_N; i++)
                autom[i].have = 0;
        } else if (!a) {
            live = 0;
        }
        break;
    case SQ_STEPREC:
        if (a && !steprec)
            mark(bank.cur);
        steprec = a != 0;
        if (steprec)
            live = 0;
        gesture = 0;
        break;
    case SQ_CURSOR: {
        int len = track_len(t);
        cursor = ((cursor + a - 128) % len + len) % len;
        gesture = 0;
        break;
    }
    case SQ_REST:
        if (steprec) {
            clear_range(t, cursor, cursor + 1);
            cursor = (cursor + 1) % track_len(t);
        }
        break;
    case SQ_AUTO:
        if (live && a < SQP_N) {
            autom[a].val = (uint8_t)b;
            autom[a].have = 1;
            autom[a].left = (f32)(SQ_STEP_TICKS * 2);
            auto_write();
        }
        break;
    case SQ_TOUCH:
        changed();
        break;
    case SQ_FILL:
        fill = a != 0;
        break;
    default:
        break;
    }
}

/* ---- what the engine reads to make the sound ---------------------------------------------- */
SMALL void sq_fx(uint8_t fx[4])
{
    int t, i;
    for (i = 0; i < 4; i++)
        fx[i] = PAT->fx[i];
    for (t = 0; t < SQ_TRACKS; t++)
        for (i = 0; i < 4; i++)
            if (run[t].fx_mask >> i & 1u)
                fx[i] = run[t].fx[i];
}

SMALL void sq_resolve(int vi, int part, uint8_t knob[4], uint8_t env[4], uint8_t lfo[4], f32 *level, f32 *pan)
{
    const SqVoice *v = &sq_voice[vi];
    int t = (v->trk - 1) & (SQ_TRACKS - 1), i;
    const SqTrack *tk = &PAT->trk[t];
    int inst = PART_INST(part), algo = PART_ALGO(part);
    f32 f = 0.0f, lv, pn;
    if (t == bank.sel && !panel_waits() && inst == st.inst && algo == st.ip[inst].algo) {   /* the panel's, as turned */
        for (i = 0; i < 4; i++) {
            knob[i] = KNOBS(inst, algo)[i];
            env[i] = st.ip[inst].env[i];
            lfo[i] = st.ip[inst].lfo[i];
        }
    } else
        track_sound(tk, inst, algo, knob, env, lfo);
    lv = (f32)tk->level;
    pn = (f32)tk->pan;
    if (v->slide && v->dur > 0.0f)
        f = minf(1.0f, v->t / v->dur);
    for (i = 0; i < SQP_VOICE; i++) {
        int x;
        if (!(v->mask >> i & 1u) || i == SQP_SOUND)
            continue;
        x = v->val[i];
        if (v->slide && i != SQP_SHAPE && i != SQP_TO)
            x = (int)((f32)v->val[i] + ((f32)v->to[i] - (f32)v->val[i]) * f + 0.5f);
        if (i < 4) knob[i] = (uint8_t)iclamp(x, 0, 100);
        else if (i < 8) env[i - 4] = (uint8_t)iclamp(x, 0, 100);
        else if (i < 12) lfo[i - 8] = (uint8_t)x;
        else if (i == SQP_LEVEL) lv = (f32)x;
        else pn = (f32)x;
    }
    if (live && t == bank.sel)                                  /* a knob being recorded is heard at once */
        for (i = 0; i < SQP_VOICE; i++)
            if (autom[i].have && autom[i].left > 0.0f) {
                int x = autom[i].val;
                if (i < 4) knob[i] = (uint8_t)x;
                else if (i < 8) env[i - 4] = (uint8_t)x;
                else if (i < 12) lfo[i - 8] = (uint8_t)x;
                else if (i == SQP_LEVEL) lv = (f32)x;
                else if (i == SQP_PAN) pn = (f32)x;
            }
    lv = minf(100.0f, maxf(0.0f, lv)) * 0.01f;
    *level = lv * lv;
    *pan = (minf(100.0f, maxf(0.0f, pn)) - 50.0f) * 0.02f;
}

/* ---- what the screen reads ---------------------------------------------------------------- */
SMALL void sq_info(SqInfo *si)
{
    si->playing = playing;
    si->live = live;
    si->steprec = steprec;
    si->fill = fill;
    si->pat = bank.cur;
    si->queued = queued;
    si->sel = bank.sel;
    si->len = track_len(bank.sel);
    si->at = imin(run[bank.sel].at, si->len - 1);
    si->cursor = imin(cursor, si->len - 1);
    si->chain_n = chain_n;
    si->chain_at = chain_at;
}

SMALL const SqPattern *sq_pattern(void) { return PAT; }
SMALL const SqStep *sq_step(int trk, int step) { return step_at(trk & (SQ_TRACKS - 1), step & (SQ_STEPS - 1)); }
SMALL int sq_lock_get(int trk, int step, int param)
{
    const SqLockE *l = lock_find(bank.cur, trk & (SQ_TRACKS - 1), step, param);
    return l ? l->val : -1;
}
SMALL uint32_t sq_locked_mask(int trk, int step) { return locks_of(bank.cur, trk & (SQ_TRACKS - 1), step, 0); }
SMALL int sq_step_used(int trk, int step) { return sq_step(trk, step)->flags & (SQF_TRIG | SQF_LOCK); }
SMALL int sq_track_used(int trk)
{
    int k;
    for (k = 0; k < SQ_STEPS; k++)
        if (sq_step_used(trk, k))
            return 1;
    return 0;
}
SMALL int sq_pattern_used(int p)
{
    uint32_t i;
    for (i = 0; i < SQ_TRIGS; i++)
        if (bank.trig[i].own && OWN_SLOT(bank.trig[i].own) == p)
            return 1;
    return 0;
}
SMALL int sq_can_undo(void) { return undo_of >= 0; }
SMALL int sq_paste_fits(int to)                        /* the pattern on the clipboard, over pattern "to" */
{
    return clip.what != SQC_PATTERN || to == clip.pat || room_for(clip.pat, to & (SQ_PATTERNS - 1));
}
SMALL int sq_trigs_full(void)
{
    uint32_t i;
    for (i = 0; i < SQ_TRIGS; i++)
        if (!bank.trig[i].own || OWN_SLOT(bank.trig[i].own) == UNDO_SLOT)
            return 0;
    return 1;
}
SMALL int sq_locks_full(void)
{
    uint32_t i;
    for (i = 0; i < SQ_LOCKS; i++)
        if (!bank.lock[i].own || OWN_SLOT(bank.lock[i].own) == UNDO_SLOT)
            return 0;
    return 1;
}
SMALL int sq_lock_count(void)
{
    uint32_t i;
    int n = 0;
    for (i = 0; i < SQ_LOCKS; i++)
        n += bank.lock[i].own != 0;
    return n;
}
SMALL int sq_auto_value(int param) { return live && param >= 0 && param < SQP_N && autom[param].have ? autom[param].val : -1; }

SMALL int sq_base_value(int trk, int param)
{
    const SqTrack *tk = &PAT->trk[trk & (SQ_TRACKS - 1)];
    uint8_t knob[4], env[4], lfo[4];
    int part = track_part(trk & (SQ_TRACKS - 1));
    track_sound(tk, PART_INST(part), PART_ALGO(part), knob, env, lfo);
    if (param < 4) return knob[param];
    if (param < 8) return env[param - 4];
    if (param < 12) return lfo[param - 8];
    if (param == SQP_LEVEL) return tk->level;
    if (param == SQP_PAN) return tk->pan;
    if (param == SQP_SOUND) return part;
    return param < SQP_N ? PAT->fx[param - SQP_ECHO] : 0;
}

static SMALL char *cat(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }
static SMALL char *num(char *d, int v)
{
    if (v >= 10) *d++ = (char)('0' + v / 10);
    *d++ = (char)('0' + v % 10);
    *d = 0;
    return d;
}

SMALL void sq_cond_name(int c, char *out)
{
    static const char *const N[9] = {"-", "FILL", "NO FILL", "PRE", "NOT PRE", "NEI", "NOT NEI", "1ST", "NOT 1ST"};
    if (c < 0 || c >= SQ_NCOND)
        c = 0;
    if (c < 9)
        cat(out, N[c]);
    else if (c < 30)
        cat(num(out, PROB[c - 9]), " PC");
    else {
        int i = c - 30, b;
        for (b = 2; i >= b; b++)
            i -= b;
        num(cat(num(out, i + 1), " OF "), b);
    }
}

SMALL const char *sq_speed_name(int s)
{
    static const char *const N[SQ_NSPEED] = {"1/8X", "1/4X", "1/2X", "3/4X", "1X", "3/2X", "2X"};
    return N[s >= 0 && s < SQ_NSPEED ? s : SQ_SPEED_1X];
}

SMALL const char *sq_retrig_name(int r)
{
    static const char *const N[SQ_NRETRIG] = {"OFF", "1/16", "1/24", "1/32", "1/48", "1/64", "1/96"};
    return N[r >= 0 && r < SQ_NRETRIG ? r : 0];
}

/* ---- the bank, saved apart ----------------------------------------------------------------
 * "H1SQ", a version, the pattern and track in hand, a layout check, how many trigs and locks follow;
 * the four patterns' own settings; then the trigs and locks in use, as they lie in the pools (undo's
 * are not saved). A bank changed while it is being read out may come out short or with a trig twice:
 * the load takes what is sound of it, and the saver, seeing gen move, writes it again. */
#define BANK_HEAD 16u
#define BANK_PATS (BANK_HEAD + SQ_PATTERNS * (uint32_t)sizeof(SqPattern))

static SMALL int saved_own(uint8_t own) { return own >= OWN(0, 0) && OWN_SLOT(own) < SQ_PATTERNS; }

SMALL uint32_t sq_gen(void) { return gen; }

static uint8_t head[BANK_HEAD];
static struct { uint32_t k, i; } rd_t, rd_l;     /* the read so far: the k-th in use is at pool index i or later */

SMALL uint32_t sq_bank_size(void)                      /* (and the header is settled for the reads that follow) */
{
    uint32_t i, nt = 0, nl = 0;
    for (i = 0; i < SQ_TRIGS; i++)
        nt += saved_own(bank.trig[i].own);
    for (i = 0; i < SQ_LOCKS; i++)
        nl += saved_own(bank.lock[i].own);
    for (i = 0; i < BANK_HEAD; i++)
        head[i] = 0;
    head[0] = 'H'; head[1] = '1'; head[2] = 'S'; head[3] = 'Q';
    head[4] = 2;
    head[5] = bank.cur;
    head[6] = bank.sel;
    head[7] = (uint8_t)sizeof(SqTrig);
    head[8] = (uint8_t)sizeof(SqPattern);
    head[10] = (uint8_t)nt;
    head[11] = (uint8_t)(nt >> 8);
    head[12] = (uint8_t)nl;
    head[13] = (uint8_t)(nl >> 8);
    rd_t.k = rd_t.i = rd_l.k = rd_l.i = 0;
    return BANK_PATS + nt * (uint32_t)sizeof(SqTrig) + nl * (uint32_t)sizeof(SqLockE);
}

static SMALL const uint8_t *nth_trig(uint32_t k)
{
    if (k < rd_t.k)
        rd_t.k = rd_t.i = 0;
    for (; rd_t.i < SQ_TRIGS; rd_t.i++)
        if (saved_own(bank.trig[rd_t.i].own)) {
            if (rd_t.k == k)
                return (const uint8_t *)&bank.trig[rd_t.i];
            rd_t.k++;
        }
    return 0;
}

static SMALL const uint8_t *nth_lock(uint32_t k)
{
    if (k < rd_l.k)
        rd_l.k = rd_l.i = 0;
    for (; rd_l.i < SQ_LOCKS; rd_l.i++)
        if (saved_own(bank.lock[rd_l.i].own)) {
            if (rd_l.k == k)
                return (const uint8_t *)&bank.lock[rd_l.i];
            rd_l.k++;
        }
    return 0;
}

SMALL void sq_bank_read(uint32_t off, uint8_t *dst, uint32_t n)
{
    uint32_t nt = head[10] | (uint32_t)head[11] << 8, trigs = nt * (uint32_t)sizeof(SqTrig);
    for (; n--; off++) {
        const uint8_t *e;
        uint8_t v = 0;
        if (off < BANK_HEAD)
            v = head[off];
        else if (off < BANK_PATS)
            v = ((const uint8_t *)bank.pat)[off - BANK_HEAD];
        else if (off - BANK_PATS < trigs) {
            uint32_t o = off - BANK_PATS;
            e = nth_trig(o / (uint32_t)sizeof(SqTrig));
            if (e)
                v = e[o % (uint32_t)sizeof(SqTrig)];
        } else {
            uint32_t o = off - BANK_PATS - trigs;
            e = nth_lock(o / (uint32_t)sizeof(SqLockE));
            if (e)
                v = e[o % (uint32_t)sizeof(SqLockE)];
        }
        *dst++ = v;
    }
}

static SMALL void tidy(SqPattern *p)
{
    int t, i;
    if (p->mlen < 1 || p->mlen > SQ_STEPS) p->mlen = 16;
    for (i = 0; i < 4; i++)
        if (p->fx[i] > (i == 1 ? 7 : 100)) p->fx[i] = 0;
    for (t = 0; t < SQ_TRACKS; t++) {
        SqTrack *tk = &p->trk[t];
        if (!part_ok(tk->part)) { tk->part = PART(0, 0); tk->own = 0; }
        tk->own = tk->own != 0;
        for (i = 0; i < 4; i++) {
            if (tk->knob[i] > 100) tk->knob[i] = 100;
            if (tk->env[i] > 100) tk->env[i] = 100;
            tk->lfo[i] = (uint8_t)iclamp(tk->lfo[i], page_param(PG_LFO, i)->min, page_param(PG_LFO, i)->max);
        }
        if (tk->level > 100) tk->level = 100;
        if (tk->pan > 100) tk->pan = 50;
        if (tk->len < 1 || tk->len > SQ_STEPS) tk->len = 16;
        if (tk->speed >= SQ_NSPEED) tk->speed = SQ_SPEED_1X;
        tk->mute = tk->mute != 0;
    }
}

static SMALL void load_trig(const uint8_t *b, uint32_t *at, uint32_t seen[SQ_PATTERNS][SQ_TRACKS][2])
{
    SqTrig *e = &bank.trig[*at];
    uint8_t *d = (uint8_t *)e;
    uint32_t i;
    int slot, t, j;
    for (i = 0; i < sizeof *e; i++)
        d[i] = b[i];
    slot = OWN_SLOT(e->own);
    t = OWN_TRK(e->own);
    e->s.flags &= SQF_TRIG | SQF_LOCK | SQF_SLIDE;
    if (!saved_own(e->own) || e->step >= SQ_STEPS || !(e->s.flags & (SQF_TRIG | SQF_LOCK))
        || (seen[slot][t][e->step >> 5] >> (e->step & 31) & 1u)) {
        e->own = 0;
        return;
    }
    seen[slot][t][e->step >> 5] |= 1u << (e->step & 31);
    for (j = 0; j < SQ_NOTES; j++)
        if (e->s.note[j] > 128) e->s.note[j] = 0;
    if (e->s.vel < 1 || e->s.vel > 127) e->s.vel = 100;
    e->s.micro = (int8_t)iclamp(e->s.micro, -23, 23);
    if (e->s.cond >= SQ_NCOND) e->s.cond = 0;
    if (e->s.retrig >= SQ_NRETRIG) e->s.retrig = 0;
    (*at)++;
}

static SMALL int lock_ok(const SqLockE *l)
{
    if (!saved_own(l->own) || l->step >= SQ_STEPS || l->param >= SQP_N)
        return 0;
    if (l->param == SQP_SOUND)
        return part_ok(l->val);
    if (l->param >= SQP_SHAPE && l->param <= SQP_TO)
        return l->val <= page_param(PG_LFO, l->param - SQP_SHAPE)->max;
    return l->val <= (l->param == SQP_TIME ? 7 : 100);
}

SMALL int sq_bank_load(const uint8_t *b, uint32_t n)
{
    uint32_t seen[SQ_PATTERNS][SQ_TRACKS][2];
    uint32_t i, k, nt, nl, at = 0, atl = 0;
    int p, t;
    if (!b || n < BANK_HEAD || b[0] != 'H' || b[1] != '1' || b[2] != 'S' || b[3] != 'Q' || b[4] != 2)
        return -1;
    nt = b[10] | (uint32_t)b[11] << 8;
    nl = b[12] | (uint32_t)b[13] << 8;
    if (b[7] != sizeof(SqTrig) || b[8] != sizeof(SqPattern) || nt > SQ_TRIGS || nl > SQ_LOCKS
        || n != BANK_PATS + nt * (uint32_t)sizeof(SqTrig) + nl * (uint32_t)sizeof(SqLockE))
        return -1;
    bank.cur = b[5] & (SQ_PATTERNS - 1);
    bank.sel = b[6] & (SQ_TRACKS - 1);
    pools_clear();
    for (i = 0; i < BANK_PATS - BANK_HEAD; i++)
        ((uint8_t *)bank.pat)[i] = b[BANK_HEAD + i];
    for (p = 0; p < SQ_PATTERNS; p++) {
        tidy(&bank.pat[p]);
        for (t = 0; t < SQ_TRACKS; t++)
            seen[p][t][0] = seen[p][t][1] = 0;
    }
    b += BANK_PATS;
    for (k = 0; k < nt; k++, b += sizeof(SqTrig))
        load_trig(b, &at, seen);
    for (k = 0; k < nl; k++, b += sizeof(SqLockE)) {
        SqLockE *l = &bank.lock[atl];
        l->own = b[0];
        l->step = b[1];
        l->param = b[2];
        l->val = b[3];
        if (lock_ok(l)) {
            for (i = 0; i < atl; i++)                /* (once each) */
                if (bank.lock[i].own == l->own && bank.lock[i].step == l->step && bank.lock[i].param == l->param)
                    break;
        }
        if (lock_ok(l) && i == atl)
            atl++;
        else
            l->own = 0;
    }
    reindex();
    runs_reset();
    if (st.seq[0] == SEQ_STEP)
        panel_load(bank.sel);
    return 0;
}

SMALL uint32_t h1_bank_size(void) { return sq_bank_size(); }
SMALL void h1_bank_read(uint32_t off, uint8_t *dst, uint32_t n) { sq_bank_read(off, dst, n); }
SMALL int h1_bank_load(const void *blob, uint32_t size) { return sq_bank_load((const uint8_t *)blob, size); }
SMALL uint32_t h1_bank_gen(void) { return sq_gen(); }
