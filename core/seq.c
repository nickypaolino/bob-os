/* h1 - the pattern sequencer: see seq.h. Everything here runs in the audio interrupt, but for the
 * reading calls at the end (the screen) and the bank's save and load (the main loop, before or beside
 * the audio). */
#include "seq.h"

typedef char step_is_9_bytes[sizeof(SqStep) == 9 ? 1 : -1];
typedef char pattern_is_5950_bytes[sizeof(SqPattern) == 5950 ? 1 : -1];
typedef char song_is_68_bytes[sizeof(SqSong) == 68 ? 1 : -1];

typedef struct SqBank {
    uint8_t cur, sel;            /* the pattern playing, the track in hand */
    uint8_t rsv[2];
    SqPattern pat[SQ_PATTERNS];
    SqSong song;
} SqBank;
static SqBank bank H1_POOL;
static SqPattern undo_pat H1_POOL;           /* the pattern as it was at the last mark */
static int undo_of = -1, undo_redo;
static struct { uint8_t what, pat, trk; uint8_t at; } clip = {255, 0, 0, 0};
SqVoice sq_voice[NVOICE];
static volatile uint32_t gen;

#define PAT (&bank.pat[bank.cur & (SQ_PATTERNS - 1)])
static const f32 SPEED[SQ_NSPEED] = {0.125f, 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
static const uint8_t RETRIG_TICKS[SQ_NRETRIG] = {0, 24, 16, 12, 8, 6, 4};
static const uint8_t PROB[21] = {1, 2, 4, 6, 9, 13, 19, 25, 33, 41, 50, 59, 67, 75, 81, 87, 91, 94, 96, 98, 99};

/* ---- how a track is playing ------------------------------------------------------------- */
typedef struct Held {
    uint8_t note;
    f32 left;
    uint8_t retrig, vel;
    f32 next;
    uint8_t rat_n, rat_i, rat_cfg, rat_v0;
    f32 rat_t, rat_span;
} Held;
typedef struct Run {
    f32 pos;                     /* ticks into the track's cycle */
    int next;                    /* the step to fire next; len: step 0 of the next cycle */
    int at;                      /* the step sounding */
    uint32_t cycle;
    uint8_t pre;                 /* how the last conditional trig came out */
    uint32_t skip[2];            /* steps recorded ahead of the playhead: not to sound twice */
    Held held[SQ_HELD];
    SqVoice sv;                  /* the sound of the trig that is sounding (its retrigs too) */
    uint8_t fx_mask, fx[4];      /* FX this track's trig has locked */
    f32 fx_left;                 /* ticks remaining before FX lock releases */
} Run;
static Run run[SQ_TRACKS];
static uint8_t fx_hold;          /* bits 0..3: momentary FX knobs held by hand override locks */
static int playing, live, steprec, fill;
static int queued = -1;
static uint8_t song_row, song_rep, song_active_mute;
static int8_t song_queued = -1;
static SqSongRow song_clip;
static uint8_t song_clip_ok;

static SMALL int song_active(void) { return bank.song.mode != SQ_SONG_OFF && bank.song.len > 0; }
static SMALL int eff_fill(void)
{
    if (fill)
        return 1;
    if (playing && song_active() && song_row < bank.song.len) {
        const SqSongRow *sr = &bank.song.row[song_row];
        if (sr->flags == 2)
            return 1;
        if (sr->flags == 1 && (sr->reps == 0 || song_rep + 1 >= sr->reps))
            return 1;
    }
    return 0;
}
static SMALL int eff_muted(int t)
{
    if (PAT->trk[t].mute & 1)
        return 1;
    if (playing && song_active() && ((song_active_mute >> t) & 1))
        return 1;
    return 0;
}
static uint8_t chain[16];
static int chain_n, chain_at;
static f32 mpos;                 /* ticks into the pattern's master length */
static uint8_t serial = 32;      /* a locked trig's voices are a group of their own */
static uint32_t rnd = 0x5E9C0001u;

/* the last chord played by hand on each track: what a new trig there gets */
static uint8_t chord[SQ_TRACKS][SQ_NOTES];
static uint8_t solo;              /* bit t: only the soloed tracks play */
static uint8_t chord_vel[SQ_TRACKS];
static uint32_t hands[4];        /* notes down now */
static int nhands;
static int cursor, gesture;      /* step record */

/* live recording: where each held note went, and since when */
static struct { uint8_t on, pat, trk, step; f32 t; } rec_at[128];
static f32 rec_clock;            /* ticks since the recording began */
/* knobs turned while recording: written as locks while they move */
static struct { uint8_t val, have; f32 left; } autom[SQP_N];
static int auto_step = -1;
/* live erase (EDIT held while recording): notes and knobs whose trigs and locks the playhead wipes */
static uint32_t erase_notes[4];
static uint16_t erase_drums;
static uint32_t erase_mask;
static int erasing;

/* ---- small things ------------------------------------------------------------------------ */
static SMALL int track_len(int t) { int n = PAT->trk[t].len; return n >= 1 && n <= SQ_STEPS ? n : 16; }

static SMALL f32 step_time(int t, int k)           /* where in the cycle step k sounds: swing and micro timing */
{
    const SqStep *s = &PAT->step[t][k % track_len(t)];
    f32 sw = (k & 1) ? (f32)st.glo[1] * 0.01f * 0.34f * (f32)SQ_STEP_TICKS : 0.0f;
    return (f32)(k * SQ_STEP_TICKS) + sw + (f32)iclamp(s->micro, -23, 23);
}

static SMALL void changed(void) { gen++; }

/* ---- the lock pool ------------------------------------------------------------------------ */
static SMALL int lock_at(const SqPattern *p, int t, int s, int param)
{
    int i, n = p->nlock <= SQ_LOCKS ? p->nlock : SQ_LOCKS;
    for (i = 0; i < n; i++)
        if (p->lkey[i] == SQ_LKEY(t, s, param))
            return i;
    return -1;
}

static SMALL void lock_set(int t, int s, int param, int val)
{
    SqPattern *p = PAT;
    int i = lock_at(p, t, s, param);
    if (i < 0) {
        if (p->nlock >= SQ_LOCKS)
            return;                          /* (the screen says LOCKS FULL: sq_lock_get shows none) */
        i = p->nlock;
        p->lkey[i] = SQ_LKEY(t, s, param);
        p->lval[i] = (uint8_t)val;
        p->nlock = (uint16_t)(i + 1);
    } else
        p->lval[i] = (uint8_t)val;
    changed();
}

static SMALL void lock_del_where(SqPattern *p, int t, int s0, int s1, int param)
{
    int i = 0;
    while (i < p->nlock && i < SQ_LOCKS) {
        int k = p->lkey[i];
        if (SQ_LK_T(k) == t && SQ_LK_S(k) >= s0 && SQ_LK_S(k) < s1 && (param < 0 || SQ_LK_P(k) == param)) {
            p->lkey[i] = p->lkey[p->nlock - 1];
            p->lval[i] = p->lval[p->nlock - 1];
            p->nlock--;
            changed();
        } else
            i++;
    }
}

static SMALL uint32_t locks_of(const SqPattern *p, int t, int s, uint8_t val[SQP_N])
{
    uint32_t m = 0;
    int i, n = p->nlock <= SQ_LOCKS ? p->nlock : SQ_LOCKS;
    for (i = 0; i < n; i++)
        if ((p->lkey[i] >> 5) == (unsigned)(t << 6 | s) && SQ_LK_P(p->lkey[i]) < SQP_N) {
            m |= 1u << SQ_LK_P(p->lkey[i]);
            if (val)
                val[SQ_LK_P(p->lkey[i])] = p->lval[i];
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
    uint8_t bk[4], be[4], bl[4];
    int part = eng_live_part(), inst = PART_INST(part), algo = PART_ALGO(part), k, pchg, schg = 0;
    if (st.seq[0] != SEQ_STEP || panel_waits() || inst != (int)st.inst || inst >= NINST)
        return;
    tk = &PAT->trk[bank.sel];
    pchg = tk->part != (uint8_t)part;
    if (pchg) {
        if (PART_INST(tk->part) != inst) {
            tk->own = 0;
            if (sq_part_is_drum(tk->part) || PART_INST(tk->part) == 7 || sq_part_is_drum(part) || inst == 7) {
                int lp;
                for (lp = SQP_RATCHET0; lp < SQP_N; lp++)
                    lock_del_where(PAT, bank.sel, 0, SQ_STEPS, lp);
            }
        }
        tk->part = (uint8_t)part;
    }
    track_sound(tk, inst, algo, bk, be, bl);
    for (k = 0; k < 4; k++) {
        if (KNOBS_NOW(inst)[k] != bk[k] || st.ip[inst].env[k] != be[k] || st.ip[inst].lfo[k] != bl[k])
            schg = 1;
    }
    if (schg) {
        tk->own = 1;
        for (k = 0; k < 4; k++) {
            tk->knob[k] = KNOBS_NOW(inst)[k];
            tk->env[k] = st.ip[inst].env[k];
            tk->lfo[k] = st.ip[inst].lfo[k];
        }
    }
    if (pchg || schg)
        changed();
}

/* a track's sound onto the panel: the engine takes the instrument at once, the panel follows */
static SMALL void panel_load(int t)
{
    panel_asked++;
    eng_sq_select(PART_INST(track_part(t)));
}

SMALL SMALL void sq_panel_sync(void)                   /* the main loop's */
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
    __asm__ volatile("" ::: "memory");
    panel_loaded = want;                     /* (asked again meanwhile: once more next time) */
}

SMALL void sq_enter(void)
{
    bank.sel &= SQ_TRACKS - 1;                   /* (an empty pattern keeps its kit: track 1 the drums) */
    panel_load(bank.sel);
    sq_panel_sync();                             /* (at start or a load: the panel is the track's before any input) */
}

/* ---- an empty bank ------------------------------------------------------------------------ */
/* A drum step keeps a bit a drum in the first two note bytes, marked 0xC0 (a note is 1..128, so the two
 * are never mistaken; a pattern of plain notes reads as the drums those notes hit). */
#define DRUM_MARK 0xC0u

SMALL int sq_drum_bits(const SqStep *s)
{
    int j, m = 0;
    if (s->note[0] >= DRUM_MARK)
        return (s->note[0] & 63) | (s->note[1] & 63) << 6;
    for (j = 0; j < SQ_NOTES; j++)
        if (s->note[j])
            m |= 1 << ((s->note[j] - 1) % SQ_DRUMS);
    return m;
}

static SMALL void drum_write(SqStep *s, int m)
{
    s->note[0] = (uint8_t)(DRUM_MARK | (m & 63));
    s->note[1] = (uint8_t)(DRUM_MARK | (m >> 6 & 63));
    s->note[2] = s->note[3] = 0;
}

SMALL int sq_part_is_drum(int part)
{
    const InstDef *d = insts[PART_INST(part)];
    return d == &inst_bonk || d == &inst_tilt;
}

SMALL int sq_is_drum(int trk)
{
    return sq_part_is_drum(PAT->trk[trk & (SQ_TRACKS - 1)].part);
}

SMALL int sq_sel(void) { return bank.sel & (SQ_TRACKS - 1); }
SMALL int sq_tracks_active(void) { return opt[OPT_LAYOUT] ? 6 : SQ_TRACKS; }
SMALL int sq_track_part(int trk) { return track_part(trk & (SQ_TRACKS - 1)); }
SMALL void sq_midi_set_part(int trk, int inst, int algo)
{
    int t = trk & (SQ_TRACKS - 1);
    SqTrack *tk = &PAT->trk[t];
    int cur_p = track_part(t);
    int ni = inst >= 0 && inst < NINST ? inst : PART_INST(cur_p);
    int na = algo >= 0 && algo < NALGOS(ni) ? algo : (PART_ALGO(cur_p) < NALGOS(ni) ? PART_ALGO(cur_p) : 0);
    int np = PART(ni, na);
    if (PART_INST(cur_p) != ni &&
        (sq_part_is_drum(cur_p) || PART_INST(cur_p) == 7 || sq_part_is_drum(np) || ni == 7)) {
        int lp;
        for (lp = SQP_RATCHET0; lp < SQP_N; lp++)
            lock_del_where(PAT, t, 0, SQ_STEPS, lp);
    }
    tk->part = (uint8_t)np;
    if (t == bank.sel) {
        panel_load(t);
        if (ni == 7)
            urchin_load_preset(na);
        else if (ni == 15)
            bush_on_algo_change(na);
    }
    changed();
}
SMALL void sq_midi_set_knob(int trk, int k, int val)
{
    int t = trk & (SQ_TRACKS - 1);
    if (k < 0 || k > 3)
        return;
    PAT->trk[t].knob[k] = (uint8_t)iclamp(val, 0, 100);
    PAT->trk[t].own |= 1u;
    if (t == bank.sel) {
        KNOBS_NOW(st.inst)[k] = PAT->trk[t].knob[k];
        st.ip[st.inst].knob0[k] = PAT->trk[t].knob[k];
        if (st.inst == 15) {
            BushPatch *bp = bush_patch();
            if (k == 0) bp->osc[0].pos = PAT->trk[t].knob[k];
            else if (k == 1) bp->osc[0].warp_amt = PAT->trk[t].knob[k];
            else if (k == 2) bp->flt_cut = PAT->trk[t].knob[k];
            else if (k == 3) bp->sub_lvl = PAT->trk[t].knob[k];
        }
    }
    changed();
}
static SMALL void release_track(int t);
SMALL void sq_midi_set_track(int trk, int field, int val)
{
    int t = trk & (SQ_TRACKS - 1);
    SqTrack *tk = &PAT->trk[t];
    switch (field) {
    case SQT_LEVEL: tk->level = (uint8_t)iclamp(val, 0, 100); break;
    case SQT_PAN: tk->pan = (uint8_t)iclamp(val, 0, 100); break;
    case SQT_MUTE: tk->mute = (uint8_t)((tk->mute & ~1u) | (val ? 1u : 0u)); if (val) release_track(t); break;
    case SQT_SEND_ECHO: tk->send_echo = (uint8_t)iclamp(val, 0, 100); break;
    case SQT_SEND_SPACE: tk->send_space = (uint8_t)iclamp(val, 0, 100); break;
    default: return;
    }
    changed();
}
SMALL f32 sq_mpos(void) { return mpos; }
SMALL void sq_fx_hold_mask(uint8_t mask) { fx_hold = mask & 15u; }

SMALL int sq_drum_mutes(int trk)
{
    const SqTrack *tk = &PAT->trk[trk & (SQ_TRACKS - 1)];
    return tk->rsv | (tk->mute >> 1 & 15) << 8;
}

static SqEuclidReq euc_req[2];
static uint8_t euc_slot;

SMALL uint64_t sq_bjorklund_mask(int k, int n)
{
    uint64_t pa = 1ULL, pb = 0ULL, out = 0ULL;
    int ca, cb, la = 1, lb = 1, pos = 0, i;
    if (n < 1) n = 1;
    if (n > SQ_STEPS) n = SQ_STEPS;
    ca = iclamp(k, 0, n);
    cb = n - ca;
    if (ca <= 0) return 0ULL;
    if (cb <= 0) return n == 64 ? ~0ULL : ((1ULL << n) - 1ULL);
    while (cb > 1 && ca > 0) {
        if (ca >= cb) {
            uint64_t old_pa = pa;
            int old_la = la;
            pa = pa | (pb << la);
            la += lb;
            cb = ca - cb;
            ca = ca - cb;
            pb = old_pa;
            lb = old_la;
        } else {
            pa = pa | (pb << la);
            la += lb;
            cb -= ca;
        }
    }
    for (i = 0; i < ca && pos < 64; i++) { out |= pa << pos; pos += la; }
    for (i = 0; i < cb && pos < 64; i++) { out |= pb << pos; pos += lb; }
    return out;
}

SMALL void sq_euclid_submit(const SqEuclidReq *req, int first_write)
{
    int slot = euc_slot & 1;
    euc_slot ^= 1u;
    euc_req[slot] = *req;
    sq_post(SQ_EUCLID, slot, first_write ? 1 : 0, 0);
}

static SMALL uint8_t euc_prob_cond(int prob)
{
    int i, best = 0, bd = 1000;
    if (prob >= 100)
        return 0;
    if (prob <= 0)
        return 9;
    for (i = 0; i < 21; i++) {
        int d = prob - (int)PROB[i];
        if (d < 0) d = -d;
        if (d < bd) { bd = d; best = i; }
    }
    return (uint8_t)(9 + best);
}

static SMALL uint32_t euc_lcg(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return (*s >> 16) & 0x7FFFu;
}

/* What a step plays, as note + 1. Drums come the last first, so that the kick is struck last and is the
 * last whose voice is taken. */
static SMALL int step_notes(int t, int part, const SqStep *s, uint8_t out[SQ_HELD])
{
    int j, n = 0, m;
    if (sq_part_is_drum(part)) {
        m = sq_drum_bits(s) & ~sq_drum_mutes(t);
        for (j = 0; j < SQ_DRUMS && n < SQ_HELD; j++)
            if (m >> j & 1)
                out[n++] = (uint8_t)(61 + j);
        for (j = 0; j < n / 2; j++) {
            uint8_t tmp = out[j];
            out[j] = out[n - 1 - j];
            out[n - 1 - j] = tmp;
        }
    } else if (s->note[0] >= DRUM_MARK) {
        m = sq_drum_bits(s);
        for (j = 0; j < SQ_DRUMS; j++)
            if (m >> j & 1) {
                out[n++] = (uint8_t)(61 + j);
                break;
            }
    } else
        for (j = 0; j < SQ_NOTES; j++)
            if (s->note[j])
                out[n++] = s->note[j];
    for (j = n; j < SQ_HELD; j++)
        out[j] = 0;
    return n;
}

static SMALL void clear_step(SqStep *s)
{
    int j;
    s->flags = 0;
    for (j = 0; j < SQ_NOTES; j++)
        s->note[j] = 0;
    s->vel = 100;
    s->len = 4;
    s->micro = 0;
    s->cond = s->retrig = 0;
}

static SMALL void clear_pattern(SqPattern *p)
{
    /* the 8 default track instruments: Bonk, Bush, Elektrik Urchin, Lava, Tide, Haunt, Turbo, PIP */
    static const InstDef *const DEF[SQ_TRACKS] = {&inst_bonk, &inst_shrub, &inst_urchin, &inst_lava,
                                                  &inst_tide, &inst_haunt, &inst_turbo, &inst_pip};
    uint8_t *b = (uint8_t *)p;
    uint32_t n;
    int t, i, k;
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
        tk->send_echo = 100;
        tk->send_space = 100;
        for (k = 0; k < SQ_STEPS; k++)
            clear_step(&p->step[t][k]);
    }
    for (k = 0; k < 4; k++)
        p->fx[k] = insts[0]->def.fx[k];
    p->mlen = 16;
    p->comp[0] = 60;
    p->comp[1] = 0;
    p->comp[2] = 40;
    p->comp[3] = 0;
    p->comp[4] = 100;
    p->comp[5] = 0;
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
    solo = 0;
    int i;
    uint8_t *b = (uint8_t *)sq_voice;
    uint32_t n;
    for (i = 0; i < SQ_PATTERNS; i++)
        clear_pattern(&bank.pat[i]);
    bank.cur = bank.sel = 0;
    {
        uint8_t *sb = (uint8_t *)&bank.song;
        for (n = 0; n < sizeof bank.song; n++)
            sb[n] = 0;
    }
    song_row = song_rep = song_active_mute = 0;
    song_queued = -1;
    song_clip_ok = 0;
    bank.rsv[0] = bank.rsv[1] = 0;
    panel_asked = panel_loaded = 0;
    for (n = 0; n < sizeof sq_voice; n++)
        b[n] = 0;
    for (i = 0; i < 128; i++)
        rec_at[i].on = 0;
    for (i = 0; i < SQP_N; i++)
        autom[i].have = 0;
    runs_reset();
    playing = live = steprec = fill = 0;
    queued = -1;
    chain_n = chain_at = 0;
    undo_of = -1;
    undo_redo = 0;
    clip.what = 255;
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
            s = &p->step[t][i];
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
    for (j = 0; j < SQ_HELD; j++) {
        run[t].held[j].note = 0;
        run[t].held[j].rat_n = 0;
    }
    run[t].fx_mask = 0;
    eng_sq_off(t, -1);
}

static SMALL void mark(void);

static SMALL void live_begin(void)
{
    int i;
    mark();
    steprec = 0;
    live = 1;
    rec_clock = 0.0f;
    auto_step = -1;
    for (i = 0; i < SQP_N; i++)
        autom[i].have = 0;
}

SMALL void sq_play(void)
{
    int t;
    for (t = 0; t < SQ_TRACKS; t++)
        release_track(t);
    runs_reset();
    chain_at = 0;
    if (song_active()) {
        int r0 = bank.song.mode == SQ_SONG_LOOP_ROW ? iclamp(bank.song.cur, 0, bank.song.len - 1) : 0;
        song_row = (uint8_t)r0;
        song_rep = 0;
        song_queued = -1;
        song_active_mute = bank.song.row[r0].mute;
        if ((bank.song.row[r0].pat & 3) != bank.cur) {
            sq_capture();
            bank.cur = (uint8_t)(bank.song.row[r0].pat & 3);
            panel_load(bank.sel);
        }
    } else if (chain_n && chain[0] != bank.cur) {
        sq_capture();
        bank.cur = chain[0];
        panel_load(bank.sel);
    }
    playing = 1;
    eng_click_restart();
    if (live == 2)
        live_begin();
}

SMALL void sq_continue(void)
{
    if (playing)
        return;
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
    erasing = 0;
    for (i = 0; i < 128; i++)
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
    case 1: out = eff_fill(); break;
    case 2: out = !eff_fill(); break;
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

static SMALL int rat_count(int cnt)
{
    static const uint8_t N[8] = {0, 2, 2, 3, 4, 5, 6, 8};
    return N[cnt & 7];
}

static SMALL f32 rat_hit_time(int i, int n, int cnt_enum, int curve, f32 span)
{
    f32 u;
    if (i <= 0 || n <= 1)
        return 0.0f;
    if (cnt_enum == 1)
        return minf(3.0f, span * 0.25f);
    u = (f32)i / (f32)n;
    if (curve == 1)
        u = u * (1.5f - 0.5f * u);               /* ACCEL: wide at start, tighter at end */
    else if (curve == 2)
        u = u * (0.5f + 0.5f * u);               /* DECEL: tight at start, wider at end */
    else if (curve == 3 && (i & 1))
        u += 0.33f / (f32)n;                     /* SWING: delay odd sub-hits */
    return span * u;
}

static SMALL int rat_vel(int base, uint8_t cfg, int i, int n)
{
    int ramp = (int)SQR_RAMP(cfg), v;
    f32 f, sc = 1.0f;
    if (ramp == 1) {
        f = n > 1 ? (f32)i / (f32)(n - 1) : 1.0f;
        sc = 0.25f + 0.75f * f;                  /* RISE: 25% -> 100% */
    } else if (ramp == 2) {
        f = n > 1 ? (f32)i / (f32)(n - 1) : 0.0f;
        sc = 1.0f - 0.80f * f;                   /* FADE: 100% -> 20% */
    } else if (ramp == 3) {
        sc = 0.35f + 0.65f * rng_f(&rnd);        /* RAND: 35% .. 100% */
    }
    v = (int)((f32)base * sc + 0.5f);
    return iclamp(v, 1, 127);
}

static void clear_range(SqPattern *p, int t, int s0, int s1);
/* live erase: what CLEAR asks to go, off the step the playhead has come to */
static SMALL void erase_step(int t, int k)
{
    SqPattern *p = PAT;
    SqStep *s = &p->step[t][k];
    int j, n, gone = 0;
    if (erase_mask) {
        uint32_t m = locks_of(p, t, k, 0) & erase_mask;
        for (j = 0; m; j++, m >>= 1)
            if (m & 1u)
                lock_del_where(p, t, k, k + 1, j);
    }
    if (s->flags & SQF_TRIG) {
        if (sq_is_drum(t) || s->note[0] >= DRUM_MARK) {
            int d = sq_drum_bits(s);
            if (d & erase_drums) {
                if (d & ~erase_drums) {
                    int dr;
                    drum_write(s, d & ~erase_drums);
                    for (dr = 0; dr < SQ_DRUMS; dr++)
                        if ((d & erase_drums) >> dr & 1)
                            lock_del_where(p, t, k, k + 1, SQP_DRUM_RAT(dr));
                } else
                    clear_range(p, t, k, k + 1);   /* (no drum left: the trig goes, its locks with it) */
                changed();
            }
        } else {
            for (j = n = 0; j < SQ_NOTES; j++) {
                int v = s->note[j];
                if (v >= 1 && v <= 128 && !(erase_notes[(v - 1) >> 5] >> ((v - 1) & 31) & 1u))
                    s->note[n++] = (uint8_t)v;
                else if (v)
                    gone = 1;
            }
            for (j = n; j < SQ_NOTES; j++)
                s->note[j] = 0;
            if (gone && !n)
                clear_range(p, t, k, k + 1);     /* (no note left: the trig goes, its locks with it) */
            if (gone)
                changed();
        }
    } else if ((s->flags & SQF_LOCK) && !locks_of(p, t, k, 0))
        clear_step(s);                           /* (a lock trig left with no lock) */
}

/* aud: an audition (a trig held, PLAY, while stopped): it sounds as it would, whatever mutes, skips or
 * conditions say, and the playhead stays where it is */
static APART void fire_ex(int t, int k, int aud, f32 overshot)
{
    SqPattern *p = PAT;
    Run *r = &run[t];
    const SqStep *s = &p->step[t][k];
    uint8_t val[SQP_N], knob[4], env[4], lfo[4], note[SQ_HELD];
    uint32_t mask;
    SqVoice sv;
    int i, j, len = track_len(t);
    uint8_t *b = (uint8_t *)&sv;
    if (!aud)
        r->at = k;
    if (!aud && erasing && live && t == bank.sel)
        erase_step(t, k);
    if (!(s->flags & (SQF_TRIG | SQF_LOCK)) || (aud && !(s->flags & SQF_TRIG)))
        return;
    if (!aud && r->skip[k >> 5] >> (k & 31) & 1u) {                 /* (recorded just ahead: it is sounding already) */
        r->skip[k >> 5] &= ~(1u << (k & 31));
        return;
    }
    if (!aud && (eff_muted(t) || (solo && !(solo >> t & 1)) || !condition(t, s->cond)))
        return;
    mask = locks_of(p, t, k, val);
    for (i = 0; i < (int)sizeof sv; i++)
        b[i] = 0;
    sv.trk = (uint8_t)(t + 1);
    sv.mask = mask & ((1u << SQP_VOICE) - 1u);
    for (i = 0; i < SQP_VOICE; i++)
        sv.val[i] = sv.mask >> i & 1u ? val[i] : 0;
    {
        int rpart = (sv.mask >> SQP_SOUND & 1u && part_ok(sv.val[SQP_SOUND])) ? sv.val[SQP_SOUND] : track_part(t);
        if (PART_INST(rpart) == 7) {
            sv.urch_mask = (uint8_t)((mask >> SQP_RATCHET0) & 63u);
            for (i = 0; i < 6; i++)
                sv.urch[i] = (sv.urch_mask >> i & 1u) ? val[SQP_RATCHET0 + i] : 0;
        }
    }
    if (s->flags & SQF_SLIDE) {                             /* towards the next trig's locks, over the gap */
        uint8_t nv[SQP_N];
        uint32_t nm;
        int gap;
        for (gap = 1; gap < len && !(p->step[t][(k + gap) % len].flags & (SQF_TRIG | SQF_LOCK)); gap++)
            ;
        nm = locks_of(p, t, (k + gap) % len, nv);
        {
            int part = (sv.mask >> SQP_SOUND & 1u && part_ok(sv.val[SQP_SOUND])) ? sv.val[SQP_SOUND] : track_part(t);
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
    if (sv.mask || sv.urch_mask) {
        serial = serial >= 250 ? 32 : (uint8_t)(serial + 1);
        sv.grp = serial;
    } else
        sv.grp = (uint8_t)(NLAYER + 1 + t);
    r->sv = sv;
    r->fx_mask = (uint8_t)(mask >> SQP_ECHO & 15u);
    for (i = 0; i < 4; i++)
        r->fx[i] = r->fx_mask >> i & 1u ? val[SQP_ECHO + i] : 0;
    r->fx_left = r->fx_mask ? (f32)((s->flags & SQF_TRIG) ? (s->len ? s->len : 4) * (SQ_STEP_TICKS / 4) : SQ_STEP_TICKS) : 0.0f;

    if (!(s->flags & SQF_TRIG)) {                           /* a lock trig: onto what the track is sounding */
        for (i = 0; i < NVOICE; i++)
            if (voices[i].stage && voices[i].seq && sq_voice[i].trk == t + 1) {
                uint32_t keep = sq_voice[i].mask & ~sv.mask;
                int p2;
                for (p2 = 0; p2 < SQP_VOICE; p2++)
                    if (sv.mask >> p2 & 1u) {
                        sq_voice[i].val[p2] = sv.val[p2];
                        sq_voice[i].to[p2] = sv.to[p2];
                    }
                sq_voice[i].mask = keep | sv.mask;
                if (sv.urch_mask) {
                    for (p2 = 0; p2 < 6; p2++)
                        if (sv.urch_mask >> p2 & 1u)
                            sq_voice[i].urch[p2] = sv.urch[p2];
                    sq_voice[i].urch_mask |= sv.urch_mask;
                }
                if (sv.slide) {
                    sq_voice[i].slide = 1;
                    sq_voice[i].t = 0.0f;
                    sq_voice[i].dur = sv.dur;
                }
                if (sv.grp)
                    sq_voice[i].grp = sv.grp;
            }
        return;
    }
    {
        int rpart = (r->sv.mask >> SQP_SOUND & 1u && part_ok(r->sv.val[SQP_SOUND])) ? r->sv.val[SQP_SOUND] : track_part(t);
        int is_dr = sq_part_is_drum(rpart);
        int nn = step_notes(t, rpart, s, note);
        uint8_t hit_vel[SQ_HELD];
        int base_vel = s->vel ? s->vel : 100;
        f32 nleft = (f32)((s->len ? s->len : 1) * (SQ_STEP_TICKS / 4)) - 1.0f;
        uint8_t nretrig = s->retrig < SQ_NRETRIG ? RETRIG_TICKS[s->retrig] : 0;
        f32 sw = (f32)(st.glo[1] <= 100 ? st.glo[1] : 100) * 0.01f * 0.34f * (f32)SQ_STEP_TICKS;
        f32 span = (k & 1) ? ((f32)SQ_STEP_TICKS - sw) : ((f32)SQ_STEP_TICKS + sw);
        /* Polyphonic overlap: keep sustaining notes from earlier steps/bars alive; only choke
         * a held note if this step re-strikes the exact same pitch or all SQ_HELD slots are full. */
        for (i = 0; i < nn; i++) {
            int slot = -1, oldest = 0;
            int dr = note[i] - 61;
            uint8_t cfg = (is_dr && dr >= 0 && dr < SQ_DRUMS && (mask >> SQP_DRUM_RAT(dr) & 1u))
                        ? val[SQP_DRUM_RAT(dr)] : 0;
            int rn = rat_count((int)SQR_CNT(cfg));
            for (j = 0; j < SQ_HELD; j++) {
                if (r->held[j].note == note[i]) {
                    eng_sq_off(t, r->held[j].note - 1);
                    slot = j;
                    break;
                }
                if (!r->held[j].note && slot < 0)
                    slot = j;
                if (r->held[j].note && r->held[j].left < r->held[oldest].left)
                    oldest = j;
            }
            if (slot < 0) {
                slot = oldest;
                if (r->held[slot].note)
                    eng_sq_off(t, r->held[slot].note - 1);
            }
            r->held[slot].note = note[i];
            r->held[slot].vel = s->vel;
            r->held[slot].next = (f32)nretrig;
            if (rn > 0 && (!SQR_FILL(cfg) || eff_fill())) {
                r->held[slot].retrig = 0;
                r->held[slot].rat_n = (uint8_t)rn;
                r->held[slot].rat_i = 1;
                r->held[slot].rat_cfg = cfg;
                r->held[slot].rat_v0 = (uint8_t)base_vel;
                r->held[slot].rat_t = maxf(0.0f, overshot);
                r->held[slot].rat_span = span;
                r->held[slot].left = maxf(nleft, span - 0.5f);
                hit_vel[i] = (uint8_t)rat_vel(base_vel, cfg, 0, rn);
            } else {
                r->held[slot].retrig = nretrig;
                r->held[slot].rat_n = 0;
                r->held[slot].left = nleft;
                hit_vel[i] = (uint8_t)base_vel;
            }
        }
        for (i = 0; i < nn; i++)
            eng_sq_on(note[i] - 1, rpart, hit_vel[i], &r->sv);
    }
}

static SMALL void held_tick(int t, f32 dt)
{
    Run *r = &run[t];
    int j;
    for (j = 0; j < SQ_HELD; j++) {
        Held *h = &r->held[j];
        if (!h->note)
            continue;
        h->left -= dt;
        if (h->left <= 0.0f) {
            eng_sq_off(t, h->note - 1);
            h->note = 0;
            h->rat_n = 0;
            continue;
        }
        if (h->rat_n) {
            h->rat_t += dt;
            while (h->rat_i < h->rat_n) {
                f32 next_t = rat_hit_time(h->rat_i, h->rat_n, (int)SQR_CNT(h->rat_cfg),
                                          (int)SQR_CURVE(h->rat_cfg), h->rat_span);
                int part;
                if (h->rat_t < next_t)
                    break;
                part = track_part(t);
                if (r->sv.mask >> SQP_SOUND & 1u && part_ok(r->sv.val[SQP_SOUND]))
                    part = r->sv.val[SQP_SOUND];
                eng_sq_off(t, h->note - 1);
                eng_sq_on(h->note - 1, part,
                          rat_vel(h->rat_v0 ? h->rat_v0 : 100, h->rat_cfg, h->rat_i, h->rat_n), &r->sv);
                h->rat_i++;
            }
            if (h->rat_i >= h->rat_n)
                h->rat_n = 0;
        } else if (h->retrig) {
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
    int t, i;
    sq_capture();
    /* Snapshot active voices before switching patterns so ringing tails decay with old pattern's level/pan/knobs */
    for (i = 0; i < NVOICE; i++) {
        SqVoice *v = &sq_voice[i];
        if (v->trk && v->slide != 2) {
            int vt = (v->trk - 1) & (SQ_TRACKS - 1), k;
            const SqTrack *tk = &PAT->trk[vt];
            uint8_t kn[4], en[4], lf[4];
            int part = (v->mask >> SQP_SOUND & 1u && part_ok(v->val[SQP_SOUND])) ? v->val[SQP_SOUND] : track_part(vt);
            track_sound(tk, PART_INST(part), PART_ALGO(part), kn, en, lf);
            for (k = 0; k < 4; k++) {
                if (!(v->mask >> k & 1u)) v->val[k] = kn[k];
                if (!(v->mask >> (4 + k) & 1u)) v->val[4 + k] = en[k];
                if (!(v->mask >> (8 + k) & 1u)) v->val[8 + k] = lf[k];
            }
            if (!(v->mask >> SQP_LEVEL & 1u)) v->val[SQP_LEVEL] = tk->level;
            if (!(v->mask >> SQP_PAN & 1u)) v->val[SQP_PAN] = tk->pan;
            v->mask |= 0x3FFFu;
            v->slide = 2;                        /* 2 = frozen snapshot for smooth cross-pattern release */
        }
    }
    for (t = 0; t < SQ_TRACKS; t++)
        release_track(t);
    bank.cur = (uint8_t)(n & (SQ_PATTERNS - 1));
    runs_reset();
    panel_load(bank.sel);
    changed();
}

static SMALL void auto_write(void)                     /* the knobs being turned, onto the step the playhead is on */
{
    int t = bank.sel, k = run[t].at, i;
    SqStep *s = &PAT->step[t][k];
    for (i = 0; i < SQP_N; i++)
        if (autom[i].have && autom[i].left > 0.0f) {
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
    if (!playing) {                              /* stopped: a note heard while editing still ends */
        for (t = 0; t < SQ_TRACKS; t++)
            held_tick(t, dticks);
        return;
    }
    rec_clock += dticks;
    mpos += dticks;
    if (mpos >= (f32)(PAT->mlen * SQ_STEP_TICKS)) {
        int next = -1;
        mpos -= (f32)(PAT->mlen * SQ_STEP_TICKS);
        while (mpos >= (f32)(PAT->mlen * SQ_STEP_TICKS))   /* (MASTER made shorter: one change, not one a block) */
            mpos -= (f32)(PAT->mlen * SQ_STEP_TICKS);
        if (song_active()) {
            int nr = song_row;
            uint8_t old_m = song_active_mute, new_m;
            if (song_queued >= 0 && song_queued < bank.song.len) {
                nr = song_queued;
                song_queued = -1;
                song_rep = 0;
            } else if (bank.song.mode == SQ_SONG_LOOP_ROW) {
                nr = iclamp(bank.song.cur, 0, bank.song.len - 1);
                song_rep = 0;
            } else {
                uint8_t reps = bank.song.row[song_row].reps;
                if (reps == 0) {
                    if (song_rep < 254) song_rep++;
                } else if (song_rep + 1 < reps) {
                    song_rep++;
                } else {
                    nr = (song_row + 1) % bank.song.len;
                    song_rep = 0;
                }
            }
            song_row = (uint8_t)nr;
            new_m = bank.song.row[nr].mute;
            song_active_mute = new_m;
            next = bank.song.row[nr].pat & 3;
            if (next == bank.cur) {
                /* Same-pattern row transition: keep polyrhythms & ringing tails intact, only release newly muted tracks */
                for (t = 0; t < SQ_TRACKS; t++)
                    if (((new_m & ~old_m) >> t) & 1)
                        release_track(t);
                next = -1;
            }
        } else if (queued >= 0) {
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
    for (t = 0; t < sq_tracks_active(); t++) {
        Run *r = &run[t];
        int len = track_len(t), guard = 0;
        f32 dt = dticks * SPEED[PAT->trk[t].speed < SQ_NSPEED ? PAT->trk[t].speed : SQ_SPEED_1X];
        r->pos += dt;
        r->sv.t += dt;
        if (r->fx_mask) {
            r->fx_left -= dt;
            if (r->fx_left <= 0.0f) {
                r->fx_mask = 0;
                r->fx_left = 0.0f;
            }
        }
        held_tick(t, dt);
        for (i = 0; i < NVOICE; i++)
            if (sq_voice[i].trk == t + 1 && sq_voice[i].slide == 1)
                sq_voice[i].t += dt;
        if (r->next > len) {                     /* the track was made shorter than where it is: on from the same
                                                  * place in the shorter cycle, not every step it skipped at once */
            f32 wrap = (f32)(len * SQ_STEP_TICKS);
            while (r->pos >= wrap) {
                r->pos -= wrap;
                r->cycle++;
            }
            r->next = (int)(r->pos / (f32)SQ_STEP_TICKS) + 1;
            if (r->next > len)
                r->next = len;
        }
        while (guard++ < 4) {
            f32 wrap = (f32)(len * SQ_STEP_TICKS);
            f32 due = r->next >= len ? wrap + step_time(t, 0) : step_time(t, r->next);
            if (r->pos < due)
                break;
            if (r->next >= len) {
                r->pos -= wrap;
                r->cycle++;
                r->next = 0;
                due -= wrap;
            }
            fire_ex(t, r->next, 0, r->pos - due);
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
static SMALL void step_add(int t, int k, int note, int vel)
{
    SqStep *s = &PAT->step[t][k];
    int j;
    if (!(s->flags & SQF_TRIG)) {
        for (j = 0; j < SQ_NOTES; j++)
            s->note[j] = 0;
        s->flags = (uint8_t)((s->flags | SQF_TRIG) & ~SQF_LOCK);
    }
    if (sq_is_drum(t)) {
        drum_write(s, sq_drum_bits(s) | 1 << (note % SQ_DRUMS));
        s->vel = (uint8_t)iclamp(vel, 1, 127);
        changed();
        return;
    }
    if (s->note[0] >= DRUM_MARK)                 /* (lanes left from when the track was BONK) */
        s->note[0] = s->note[1] = 0;
    for (j = 0; j < SQ_NOTES && s->note[j] && s->note[j] != note + 1; j++)
        ;
    s->note[j < SQ_NOTES ? j : SQ_NOTES - 1] = (uint8_t)(note + 1);
    s->vel = (uint8_t)iclamp(vel, 1, 127);
    changed();
}

static SMALL void record_on(int note, int vel)
{
    int t = bank.sel, len = track_len(t), k;
    Run *r = &run[t];
    SqStep *s;
    f32 where = r->pos;
    if (st.seq[3] == 2)                                   /* QUANT 1/8: snap to nearest even step */
        k = ((int)((where + (f32)SQ_STEP_TICKS) / (f32)(2 * SQ_STEP_TICKS))) * 2;
    else
        k = (int)((where + (f32)(SQ_STEP_TICKS / 2)) / (f32)SQ_STEP_TICKS);
    if (k < 0)
        k = 0;
    if (k >= r->next && k < r->next + len)                /* ahead of the playhead (incl. wraparound): don't double-trigger */
        r->skip[(k % len) >> 5] |= 1u << ((k % len) & 31);
    {
        int raw = (int)(where - (f32)(k * SQ_STEP_TICKS));
        int had_trig;
        k %= len;
        s = &PAT->step[t][k];
        had_trig = (s->flags & SQF_TRIG) != 0;
        step_add(t, k, note, vel);
        if (!had_trig)
            s->len = 4;                                   /* preserve longer chord/overdub duration on existing steps */
        /* QUANT on (SEQ's SNAP other than FREE) puts it on the grid; off keeps how it was played */
        s->micro = (int8_t)(st.seq[3] ? 0 : iclamp(raw, -23, 23));
    }
    rec_at[note].on = 1;
    rec_at[note].pat = (uint8_t)(bank.cur & (SQ_PATTERNS - 1));
    rec_at[note].trk = (uint8_t)t;
    rec_at[note].step = (uint8_t)k;
    rec_at[note].t = rec_clock;
}

static SMALL void record_off(int note)
{
    int t = rec_at[note].trk, len, stp = rec_at[note].step, other_held = 0, i;
    SqPattern *p;
    uint8_t cur;
    if (!rec_at[note].on)
        return;
    rec_at[note].on = 0;
    p = &bank.pat[rec_at[note].pat & (SQ_PATTERNS - 1)];
    len = (int)((rec_clock - rec_at[note].t) * SPEED[p->trk[t].speed < SQ_NSPEED ? p->trk[t].speed : SQ_SPEED_1X]
                / (f32)(SQ_STEP_TICKS / 4) + 0.5f);
    if (sq_part_is_drum(p->trk[t].part) && len > 4)
        len = 4;                                          /* keep live drum gates short so voices stay reclaimable */
    len = iclamp(len, 1, 255);
    for (i = 0; i < 128; i++)
        if (rec_at[i].on && rec_at[i].pat == rec_at[note].pat && rec_at[i].trk == t && rec_at[i].step == stp) {
            other_held = 1;
            break;
        }
    cur = p->step[t][stp].len;
    if (other_held || cur <= 4 || (uint8_t)len > cur)
        p->step[t][stp].len = (uint8_t)(other_held && (uint8_t)len < cur ? cur : len);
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
    if (live == 2 && on)
        sq_play();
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
                clear_step(&PAT->step[t][cursor]);
                lock_del_where(PAT, t, cursor, cursor + 1, -1);
            }
            step_add(t, cursor, note, vel);
        } else if (gesture > 0 && --gesture == 0)
            cursor = (cursor + 1) % len;
    }
}

/* ---- what the panel asks ------------------------------------------------------------------ */

static SMALL void mark(void)
{
    const uint8_t *s = (const uint8_t *)PAT;
    uint8_t *d = (uint8_t *)&undo_pat;
    uint32_t n;
    for (n = 0; n < sizeof undo_pat; n++)
        d[n] = s[n];
    undo_of = bank.cur;
    undo_redo = 0;
}

static SMALL void clear_range(SqPattern *p, int t, int s0, int s1)
{
    int k;
    lock_del_where(p, t, s0, s1, -1);
    for (k = s0; k < s1 && k < SQ_STEPS; k++)
        clear_step(&p->step[t][k]);
    changed();
}

static SMALL void copy_step(int sp, int st0, int ss, int dt, int ds)     /* pattern, track, step to this pattern's */
{
    SqPattern *from = &bank.pat[sp], *to = PAT;
    uint8_t val[SQP_N];
    SqStep s = from->step[st0][ss];
    uint32_t m = locks_of(from, st0, ss, val);
    int i;
    lock_del_where(to, dt, ds, ds + 1, -1);
    to->step[dt][ds] = s;
    for (i = 0; i < SQP_N; i++)
        if (m >> i & 1u)
            lock_set(dt, ds, i, val[i]);
    changed();
}

static SMALL void paste(int what, int b)
{
    int k, t = bank.sel;
    if (clip.what != what)
        return;
    mark();
    if (what == SQC_STEP)
        copy_step(clip.pat, clip.trk, clip.at, t, b & (SQ_STEPS - 1));
    else if (what == SQC_PAGE)
        for (k = 0; k < 16; k++)
            copy_step(clip.pat, clip.trk, (clip.at & 3) * 16 + k, t, (b & 3) * 16 + k);
    else if (what == SQC_TRACK) {
        if (clip.pat == bank.cur && clip.trk == t)
            return;
        clear_range(PAT, t, 0, SQ_STEPS);
        PAT->trk[t] = bank.pat[clip.pat].trk[clip.trk];
        for (k = 0; k < SQ_STEPS; k++)
            copy_step(clip.pat, clip.trk, k, t, k);
        panel_load(t);
    } else if (what == SQC_PATTERN && (b & (SQ_PATTERNS - 1)) != clip.pat) {
        const uint8_t *s = (const uint8_t *)&bank.pat[clip.pat];
        uint8_t *d = (uint8_t *)&bank.pat[b & (SQ_PATTERNS - 1)];
        uint32_t n;
        for (n = 0; n < sizeof(SqPattern); n++)
            d[n] = s[n];
        if ((b & (SQ_PATTERNS - 1)) == bank.cur)
            panel_load(bank.sel);
        changed();
    }
}

SMALL void sq_handle(int op, int a, int b, int c)
{
    int t = bank.sel, k = a & (SQ_STEPS - 1);
    SqStep *s = &PAT->step[t][k];
    switch (op) {
    case SQ_SELECT: {
        int ri, nt = a & (SQ_TRACKS - 1);
        if (nt >= sq_tracks_active())
            nt = sq_tracks_active() - 1;
        if (nt == bank.sel)
            break;
        for (ri = 0; ri < 128; ri++)
            if (rec_at[ri].on && rec_at[ri].trk == bank.sel)
                record_off(ri);
        sq_capture();
        bank.sel = (uint8_t)nt;
        panel_load(bank.sel);
        gesture = 0;
        auto_step = -1;
        break;
    }
    case SQ_TOGGLE:
        if (s->flags & (SQF_TRIG | SQF_LOCK)) {
            if (locks_of(PAT, t, k, 0))
                mark();
            clear_range(PAT, t, k, k + 1);
        } else {
            int j;
            clear_step(s);
            s->flags = SQF_TRIG;
            for (j = 0; j < SQ_NOTES; j++)
                s->note[j] = chord[t][j];
            s->vel = chord_vel[t];
            changed();
        }
        break;
    case SQ_LOCKTRIG:
        if (s->flags & (SQF_TRIG | SQF_LOCK))
            clear_range(PAT, t, k, k + 1);
        else {
            s->flags = SQF_LOCK;
            changed();
        }
        break;
    case SQ_SET_LOCK:
        if (b < SQP_N) {
            if (!(s->flags & (SQF_TRIG | SQF_LOCK)))
                s->flags |= SQF_LOCK;
            lock_set(t, k, b, c);
        }
        break;
    case SQ_DEL_LOCK:
        lock_del_where(PAT, t, k, k + 1, b);
        if (!(s->flags & SQF_TRIG) && (s->flags & SQF_LOCK) && !locks_of(PAT, t, k, 0)) {
            clear_step(s);
            changed();
        }
        break;
    case SQ_FIELD:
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
        if (!(s->flags & SQF_TRIG) || sq_is_drum(t) || s->note[0] >= DRUM_MARK)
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
            for (j = 0; j < SQ_HELD; j++)
                run[t].held[j].note = 0;
            if (s->note[0]) {                            /* hear where it went */
                eng_sq_on(s->note[0] - 1, part, s->vel, &sv);
                run[t].held[0].note = s->note[0];
                run[t].held[0].left = 40.0f;
                run[t].held[0].retrig = 0;
                run[t].held[0].rat_n = 0;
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
        else if (b == SQT_SEND_ECHO) tk->send_echo = (uint8_t)iclamp(c, 0, 100);
        else if (b == SQT_SEND_SPACE) tk->send_space = (uint8_t)iclamp(c, 0, 100);
        else if (b == SQT_MUTE) {
            tk->mute = (uint8_t)((tk->mute & ~1) | (c != 0));
            if (tk->mute & 1)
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
        mark();
        if (a == SQC_STEP) clear_range(PAT, t, b & 63, (b & 63) + 1);
        else if (a == SQC_PAGE) clear_range(PAT, t, (b & 3) * 16, (b & 3) * 16 + 16);
        else if (a == SQC_TRACK) {
            release_track(t);
            clear_range(PAT, t, 0, SQ_STEPS);
        }
        else if (a == SQC_PATTERN) {
            int i;
            for (i = 0; i < SQ_TRACKS; i++)
                release_track(i);
            clear_pattern(&bank.pat[b & (SQ_PATTERNS - 1)]);
            if ((b & (SQ_PATTERNS - 1)) == bank.cur)
                panel_load(bank.sel);
            changed();
        }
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
        mark();
        break;
    case SQ_UNDO:
        if (undo_of == bank.cur && (a == 0 || (a == 1 && !undo_redo) || (a == 2 && undo_redo))) {
            uint8_t *x = (uint8_t *)&bank.pat[undo_of], *y = (uint8_t *)&undo_pat;
            uint32_t n;
            int ti;
            for (ti = 0; ti < SQ_TRACKS; ti++)
                release_track(ti);
            for (n = 0; n < sizeof undo_pat; n++) {
                uint8_t v = x[n];
                x[n] = y[n];
                y[n] = v;
            }
            undo_redo ^= 1;
            panel_load(bank.sel);
            changed();
        }
        break;
    case SQ_LIVE:
        if (a == 2 && !playing) {
            steprec = 0;
            live = 2;
            erasing = 0;
        } else if (a && live != 1) {
            if (!playing)
                sq_play();
            live_begin();
        } else if (!a) {
            live = 0;
            erasing = 0;
        }
        break;
    case SQ_STEPREC:
        if (a && !steprec)
            mark();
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
            clear_range(PAT, t, cursor, cursor + 1);
            cursor = (cursor + 1) % track_len(t);
        }
        break;
    case SQ_AUTO:
        if (live && a < SQP_N) {
            autom[a].val = (uint8_t)b;
            autom[a].have = 1;
            autom[a].left = (f32)SQ_STEP_TICKS * 0.65f;
            auto_write();
        }
        break;
    case SQ_TOUCH:
        changed();
        break;
    case SQ_FILL:
        fill = a != 0;
        break;
    case SQ_CLEAR_NOTE: {
        int dr = a % SQ_DRUMS;
        int i, bit = 1 << dr, had = 0;
        if (!sq_is_drum(t))
            break;
        for (i = 0; i < SQ_STEPS; i++)
            had |= (PAT->step[t][i].flags & SQF_TRIG) && (sq_drum_bits(&PAT->step[t][i]) & bit);
        if (!had)
            break;                               /* (undo keeps what it has) */
        mark();
        for (i = 0; i < SQ_STEPS; i++) {
            SqStep *q = &PAT->step[t][i];
            int m = sq_drum_bits(q);
            if (!(q->flags & SQF_TRIG) || !(m & bit))
                continue;
            if (m & ~bit) {
                drum_write(q, m & ~bit);
                lock_del_where(PAT, t, i, i + 1, SQP_DRUM_RAT(dr));
            } else
                clear_range(PAT, t, i, i + 1);   /* (a trig with no drum left goes, its locks with it) */
        }
        changed();
        break;
    }
    case SQ_DRUM: {
        int dr = b % SQ_DRUMS, bit = 1 << dr, m = (s->flags & SQF_TRIG) ? sq_drum_bits(s) : 0;
        if (c) {
            if (!(s->flags & SQF_TRIG)) {
                if (!(s->flags & SQF_LOCK))
                    clear_step(s);
                s->flags = (uint8_t)((s->flags & ~SQF_LOCK) | SQF_TRIG);
                s->vel = chord_vel[t] ? chord_vel[t] : 100;
            }
            drum_write(s, m | bit);
            changed();
        } else if (m & bit) {
            if (m & ~bit) {
                drum_write(s, m & ~bit);
                lock_del_where(PAT, t, k, k + 1, SQP_DRUM_RAT(dr));
            } else
                clear_range(PAT, t, k, k + 1);
            changed();
        }
        break;
    }
    case SQ_SOLO: {
        int i;
        if (a == 255)
            solo = 0;
        else
            solo ^= (uint8_t)(1u << (a & (SQ_TRACKS - 1)));
        for (i = 0; i < SQ_TRACKS; i++)
            if (solo && !(solo >> i & 1))
                release_track(i);
        break;
    }
    case SQ_DRUM_MUTE: {
        SqTrack *tk = &PAT->trk[t];
        int m = sq_drum_mutes(t) ^ 1 << (a % SQ_DRUMS);
        tk->rsv = (uint8_t)m;
        tk->mute = (uint8_t)((tk->mute & 1) | (m >> 8 & 15) << 1);
        changed();
        break;
    }
    case SQ_ERASE:
        if (a == SQE_END) {
            erasing = 0;
            erase_mask = 0;
            erase_drums = 0;
            erase_notes[0] = erase_notes[1] = erase_notes[2] = erase_notes[3] = 0;
            break;
        }
        if (!live)
            break;
        if (!erasing) {
            mark();                              /* (one undo takes back the whole erase) */
            erasing = 1;
        }
        if (a == SQE_NOTE_ON) {
            erase_notes[(b & 127) >> 5] |= 1u << (b & 31);
            erase_drums |= (uint16_t)(1u << ((b & 127) % SQ_DRUMS));
        } else if (a == SQE_NOTE_OFF) {
            erase_notes[(b & 127) >> 5] &= ~(1u << (b & 31));
            erase_drums &= (uint16_t)~(1u << ((b & 127) % SQ_DRUMS));
        } else if (a == SQE_PARAM && b >= 0 && b < SQP_N) {
            erase_mask |= 1u << b;
            autom[b].have = 0;                   /* (what it was recording stops) */
        }
        break;
    case SQ_AUDITION:
        if (!playing && a >= 0 && a < track_len(t))
            fire_ex(t, a, 1, 0.0f);              /* (its length ends it: held_tick runs while stopped) */
        break;
    case SQ_STEP_NOTE:
        if (sq_is_drum(t))
            break;
        if (c) {
            int j;
            if (!(s->flags & (SQF_TRIG | SQF_LOCK)))
                clear_step(s);
            for (j = 0; j < SQ_NOTES; j++)
                s->note[j] = 0;
            s->flags = (uint8_t)((s->flags & ~SQF_LOCK) | SQF_TRIG);
        }
        step_add(t, k, b & 127, chord_vel[t] ? chord_vel[t] : 100);
        break;
    case SQ_COMP: {
        static const uint8_t CMAX[6] = {100, 5, 100, 100, 100, SQ_TRACKS};
        if (a >= 0 && a < 6) {
            PAT->comp[a] = (uint8_t)iclamp(b, 0, CMAX[a]);
            changed();
        }
        break;
    }
    case SQ_EUCLID: {
        const SqEuclidReq *r = &euc_req[a & 1];
        int et = r->trk & (SQ_TRACKS - 1);
        int len = iclamp(r->len, 1, SQ_STEPS);
        int pulses = iclamp(r->pulses, 0, len);
        int rot = len > 0 ? ((int)r->rot % len + len) % len : 0;
        uint64_t mask = sq_bjorklund_mask(pulses, len);
        uint8_t pcond = euc_prob_cond(r->prob);
        uint32_t rng = (uint32_t)r->seed * 2654435761u + 17u;
        int i, pidx = 0;
        if (b)
            mark();
        PAT->trk[et].len = (uint8_t)len;
        if (r->is_drum) {
            int dr = r->drum_lane % SQ_DRUMS, bit = 1 << dr, rat_cnt = r->spice & 7, rat_val = r->spice & 0x1F;
            for (i = 0; i < len; i++) {
                int ri = (i - rot + len) % len;
                int hit = (int)((mask >> ri) & 1ULL);
                SqStep *st_i = &PAT->step[et][i];
                int m = (st_i->flags & SQF_TRIG) ? sq_drum_bits(st_i) : 0;
                if (hit) {
                    int is_acc = (pidx == 0) || (pidx % 3 == 0);
                    int vel = is_acc ? iclamp(96 + ((int)r->acc * 31) / 100, 1, 127)
                                     : iclamp(100 - ((int)r->acc * 36) / 100, 32, 127);
                    int had_other = (m & ~bit) != 0;
                    if (!(st_i->flags & SQF_TRIG)) {
                        if (!(st_i->flags & SQF_LOCK))
                            clear_step(st_i);
                        st_i->flags = (uint8_t)((st_i->flags & ~SQF_LOCK) | SQF_TRIG);
                    }
                    drum_write(st_i, m | bit);
                    if (!had_other) {
                        st_i->vel = (uint8_t)vel;
                        st_i->cond = pcond;
                    }
                    if (rat_cnt > 0)
                        lock_set(et, i, SQP_DRUM_RAT(dr), rat_val);
                    else
                        lock_del_where(PAT, et, i, i + 1, SQP_DRUM_RAT(dr));
                    pidx++;
                } else if (m & bit) {
                    if (m & ~bit) {
                        drum_write(st_i, m & ~bit);
                        lock_del_where(PAT, et, i, i + 1, SQP_DRUM_RAT(dr));
                    } else
                        clear_range(PAT, et, i, i + 1);
                }
            }
        } else {
            uint8_t sorted[16];
            int pn = iclamp(r->pool_n, 0, 16), j;
            if (pn == 0) {
                sorted[0] = 60;
                pn = 1;
            } else {
                for (j = 0; j < pn; j++)
                    sorted[j] = (uint8_t)iclamp(r->pool[j], 0, 127);
                if (r->order == SQ_EUC_UP || r->order == SQ_EUC_DOWN || r->order == SQ_EUC_PEND) {
                    for (j = 1; j < pn; j++) {
                        uint8_t key = sorted[j];
                        int q = j - 1;
                        while (q >= 0 && sorted[q] > key) {
                            sorted[q + 1] = sorted[q];
                            q--;
                        }
                        sorted[q + 1] = key;
                    }
                }
            }
            for (i = 0; i < len; i++) {
                int ri = (i - rot + len) % len;
                int hit = (int)((mask >> ri) & 1ULL);
                SqStep *st_i = &PAT->step[et][i];
                if (hit) {
                    int is_acc = (pidx == 0) || (pidx % 3 == 0);
                    int vel = is_acc ? iclamp(96 + ((int)r->acc * 31) / 100, 1, 127)
                                     : iclamp(100 - ((int)r->acc * 36) / 100, 32, 127);
                    clear_step(st_i);
                    st_i->flags = SQF_TRIG;
                    if (r->order == SQ_EUC_CHORD) {
                        int cn = pn < SQ_NOTES ? pn : SQ_NOTES;
                        for (j = 0; j < cn; j++)
                            st_i->note[j] = (uint8_t)((r->pool_n ? iclamp(r->pool[j], 0, 127) : 60) + 1);
                    } else {
                        int idx = 0;
                        if (r->order == SQ_EUC_PLAYED || r->order == SQ_EUC_UP)
                            idx = pidx % pn;
                        else if (r->order == SQ_EUC_DOWN)
                            idx = (pn - 1) - (pidx % pn);
                        else if (r->order == SQ_EUC_PEND) {
                            if (pn <= 1) idx = 0;
                            else {
                                int span = 2 * pn - 2;
                                int p = pidx % span;
                                idx = p < pn ? p : span - p;
                            }
                        } else
                            idx = (int)(euc_lcg(&rng) % (uint32_t)pn);
                        st_i->note[0] = (uint8_t)(sorted[idx] + 1);
                    }
                    st_i->vel = (uint8_t)vel;
                    st_i->len = (uint8_t)iclamp(r->gate, 1, 16);
                    st_i->cond = pcond;
                    if (r->spice > 0 && (int)(euc_lcg(&rng) % 100u) < (int)r->spice)
                        st_i->flags |= SQF_SLIDE;
                    pidx++;
                } else
                    clear_step(st_i);
            }
        }
        changed();
        break;
    }
    case SQ_SONG: {
        SqSong *sg = &bank.song;
        switch (a) {
        case SQG_MODE:
            sg->mode = (uint8_t)iclamp(b, 0, 2);
            if (sg->mode != SQ_SONG_OFF && sg->len > 0 && playing) {
                if (song_row >= sg->len) song_row = 0;
                song_active_mute = sg->row[song_row].mute;
            }
            changed();
            break;
        case SQG_CUR:
            if (sg->len > 0)
                sg->cur = (uint8_t)iclamp(b, 0, sg->len - 1);
            else
                sg->cur = 0;
            break;
        case SQG_ADD:
            if (sg->len < SQ_SONG_ROWS) {
                int ins = sg->len == 0 ? 0 : iclamp((int)sg->cur + 1, 0, (int)sg->len);
                int j;
                for (j = sg->len; j > ins; j--)
                    sg->row[j] = sg->row[j - 1];
                if (sg->len == 0) {
                    sg->row[0].pat = bank.cur & 3;
                    sg->row[0].reps = 2;
                    sg->row[0].mute = 0;
                    sg->row[0].flags = 0;
                    if (sg->mode == SQ_SONG_OFF)
                        sg->mode = SQ_SONG_PLAY;
                } else {
                    const SqSongRow *prev = &sg->row[ins - 1];
                    sg->row[ins].pat = (uint8_t)((prev->pat + 1) & 3);
                    sg->row[ins].reps = prev->reps ? prev->reps : 2;
                    sg->row[ins].mute = prev->mute;
                    sg->row[ins].flags = 0;
                }
                sg->len++;
                sg->cur = (uint8_t)ins;
                changed();
            }
            break;
        case SQG_DEL:
            if (sg->len > 0) {
                int del = iclamp(sg->cur, 0, sg->len - 1), j;
                for (j = del; j + 1 < sg->len; j++)
                    sg->row[j] = sg->row[j + 1];
                sg->len--;
                if (sg->len == 0) {
                    sg->cur = 0;
                    sg->mode = SQ_SONG_OFF;
                    song_queued = -1;
                } else if (sg->cur >= sg->len)
                    sg->cur = (uint8_t)(sg->len - 1);
                if (song_row >= sg->len) song_row = 0;
                if (song_queued >= sg->len) song_queued = -1;
                changed();
            }
            break;
        case SQG_PAT:
            if (sg->len > 0) {
                sg->row[iclamp(sg->cur, 0, sg->len - 1)].pat = (uint8_t)(b & 3);
                changed();
            }
            break;
        case SQG_REPS:
            if (sg->len > 0) {
                sg->row[iclamp(sg->cur, 0, sg->len - 1)].reps = (uint8_t)iclamp(b, 0, 16);
                changed();
            }
            break;
        case SQG_MUTE:
            if (sg->len > 0 && b >= 0 && b < SQ_TRACKS) {
                int r = iclamp(sg->cur, 0, sg->len - 1);
                sg->row[r].mute ^= (uint8_t)(1u << b);
                if (playing && song_active() && r == song_row) {
                    song_active_mute = sg->row[r].mute;
                    if ((song_active_mute >> b) & 1)
                        release_track(b);
                }
                changed();
            }
            break;
        case SQG_MUTE_ALL:
            if (sg->len > 0) {
                int r = iclamp(sg->cur, 0, sg->len - 1);
                sg->row[r].mute = 0;
                if (playing && song_active() && r == song_row)
                    song_active_mute = 0;
                changed();
            }
            break;
        case SQG_FILL:
            if (sg->len > 0) {
                sg->row[iclamp(sg->cur, 0, sg->len - 1)].flags = (uint8_t)iclamp(b, 0, 2);
                changed();
            }
            break;
        case SQG_QUEUE:
            if (sg->len > 0)
                song_queued = (int8_t)iclamp(b, 0, sg->len - 1);
            break;
        case SQG_COPY:
            if (sg->len > 0) {
                song_clip = sg->row[iclamp(sg->cur, 0, sg->len - 1)];
                song_clip_ok = 1;
            }
            break;
        case SQG_PASTE:
            if (sg->len > 0 && song_clip_ok) {
                int r = iclamp(sg->cur, 0, sg->len - 1);
                sg->row[r] = song_clip;
                if (playing && song_active() && r == song_row)
                    song_active_mute = sg->row[r].mute;
                changed();
            }
            break;
        default:
            break;
        }
        break;
    }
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
            if ((run[t].fx_mask & ~fx_hold) >> i & 1u)
                fx[i] = run[t].fx[i];
}

SMALL void sq_track_sends(int trk, f32 *echo, f32 *space)
{
    const SqTrack *tk = &PAT->trk[trk & (SQ_TRACKS - 1)];
    *echo = (f32)(tk->send_echo <= 100 ? tk->send_echo : 100) * 0.01f;
    *space = (f32)(tk->send_space <= 100 ? tk->send_space : 100) * 0.01f;
}

SMALL int sq_has_custom_sends(void)
{
    const SqPattern *p = PAT;
    int t;
    for (t = 0; t < SQ_TRACKS; t++)
        if (p->trk[t].send_echo < 100 || p->trk[t].send_space < 100)
            return 1;
    return 0;
}

SMALL const uint8_t *sq_comp(void) { return PAT->comp; }

SMALL void sq_resolve(int vi, int part, uint8_t knob[4], uint8_t env[4], uint8_t lfo[4], f32 *level, f32 *pan)
{
    const SqVoice *v = &sq_voice[vi];
    int t = (v->trk - 1) & (SQ_TRACKS - 1), i;
    const SqTrack *tk = &PAT->trk[t];
    int inst = PART_INST(part), algo = PART_ALGO(part);
    f32 f = 0.0f, lv, pn;
    if (v->slide == 2) {                         /* frozen cross-pattern snapshot: decay smoothly with old pattern */
        for (i = 0; i < 4; i++) {
            knob[i] = v->val[i];
            env[i] = v->val[4 + i];
            lfo[i] = v->val[8 + i];
        }
        lv = minf(100.0f, maxf(0.0f, (f32)v->val[SQP_LEVEL])) * 0.01f;
        *level = lv * lv;
        *pan = (minf(100.0f, maxf(0.0f, (f32)v->val[SQP_PAN])) - 50.0f) * 0.02f;
        return;
    }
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
    if (v->slide == 1 && v->dur > 0.0f)
        f = minf(1.0f, v->t / v->dur);
    for (i = 0; i < SQP_VOICE; i++) {
        int x;
        if (!(v->mask >> i & 1u) || i == SQP_SOUND)
            continue;
        x = v->val[i];
        if (v->slide == 1 && i != SQP_SHAPE && i != SQP_TO
            && !(i == SQP_RATE && (v->val[i] > 100 || v->to[i] > 100)))   /* (a synced rate is a step, not a glide) */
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
    si->solo = solo;
    si->playing = playing;
    si->live = live;
    si->steprec = steprec;
    si->fill = fill;
    si->erasing = erasing;
    si->pat = bank.cur;
    si->queued = queued;
    si->sel = bank.sel;
    si->len = track_len(bank.sel);
    si->at = imin(run[bank.sel].at, si->len - 1);
    si->cursor = imin(cursor, si->len - 1);
    si->chain_n = chain_n;
    si->chain_at = chain_at;
}

SMALL int sq_chain_get(int i) { return i >= 0 && i < chain_n && i < 16 ? chain[i] : -1; }
SMALL const SqPattern *sq_pattern(void) { return PAT; }
SMALL const SqSong *sq_song(void) { return &bank.song; }
SMALL void sq_song_state(int *row, int *rep, int *queued_row)
{
    if (row) *row = song_row;
    if (rep) *rep = song_rep;
    if (queued_row) *queued_row = song_queued;
}
SMALL const SqStep *sq_step(int trk, int step) { return &PAT->step[trk & (SQ_TRACKS - 1)][step & (SQ_STEPS - 1)]; }
SMALL int sq_lock_get(int trk, int step, int param)
{
    int i = lock_at(PAT, trk, step, param);
    return i < 0 ? -1 : PAT->lval[i];
}
SMALL uint32_t sq_locked_mask(int trk, int step) { return locks_of(PAT, trk, step, 0); }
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
    int t, k;
    for (t = 0; t < SQ_TRACKS; t++)
        for (k = 0; k < SQ_STEPS; k++)
            if (bank.pat[p].step[t][k].flags & (SQF_TRIG | SQF_LOCK))
                return 1;
    return 0;
}
SMALL int sq_auto_value(int param) { return live && param >= 0 && param < SQP_N && autom[param].have ? autom[param].val : -1; }
SMALL int sq_undo_state(void) { return undo_of == bank.cur ? (undo_redo ? 2 : 1) : 0; }
SMALL int sq_clip_kind(void) { return clip.what < 4 ? (int)clip.what : -1; }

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
    if (param >= SQP_ECHO && param <= SQP_TONE) return PAT->fx[param - SQP_ECHO];
    return 0;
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
 * "H1SQ", a version, the pattern and track in hand, which patterns follow (the ones with anything on
 * them, and always the one in hand), a layout check, then those patterns as they lie in RAM. */
#define BANK_HEAD 16u
#define BANK_MAGIC 0x51533148u

static SMALL uint32_t used_mask(void)
{
    uint32_t m = 1u << (bank.cur & (SQ_PATTERNS - 1));
    int i;
    for (i = 0; i < SQ_PATTERNS; i++)
        if (sq_pattern_used(i))
            m |= 1u << i;
    return m;
}

SMALL uint32_t sq_gen(void) { return gen; }
SMALL void sq_touch(void) { gen++; }

static SMALL uint32_t size_of_mask(uint32_t m)
{
    uint32_t n = BANK_HEAD;
    int i;
    for (i = 0; i < SQ_PATTERNS; i++)
        if (m >> i & 1u)
            n += (uint32_t)sizeof(SqPattern);
    return n;
}

#define SQ_EXTRA_SIZE ((uint32_t)sizeof(BushPatch) + 8u)
static uint8_t head[BANK_HEAD];
static uint8_t bank_extra[SQ_EXTRA_SIZE];

SMALL uint32_t sq_bank_size(void)                      /* (and the header is settled for the reads that follow) */
{
    uint32_t m = used_mask(), i;
    uint32_t trl = (uint32_t)sizeof(SqSong) + SQ_EXTRA_SIZE;
    for (i = 0; i < BANK_HEAD; i++)
        head[i] = 0;
    head[0] = 'H'; head[1] = '1'; head[2] = 'S'; head[3] = 'Q';
    head[4] = 6;                                 /* (5: + SqSong; 6: + 156 B per-slot BushPatch/URCHIN/LOFI trailer) */
    head[5] = bank.cur;
    head[6] = bank.sel;
    head[7] = (uint8_t)m;
    head[8] = (uint8_t)sizeof(SqPattern);
    head[9] = (uint8_t)(sizeof(SqPattern) >> 8);
    head[10] = (uint8_t)trl;
    head[11] = (uint8_t)(trl >> 8);
    bush_state_pack(&bank_extra[0]);
    urchin_state_pack(&bank_extra[sizeof(BushPatch)]);
    bank_extra[sizeof(BushPatch) + 7u] = (uint8_t)fx_echo_lofi_get();
    return size_of_mask(m) + trl;
}

SMALL void sq_bank_read(uint32_t off, uint8_t *dst, uint32_t n)
{
    uint32_t m = head[7], pat_end = size_of_mask(m), song_end = pat_end + (uint32_t)sizeof(SqSong);
    while (n--) {
        uint8_t v = 0;
        if (off < BANK_HEAD)
            v = head[off];
        else if (off < pat_end) {
            uint32_t o = off - BANK_HEAD, k = o / (uint32_t)sizeof(SqPattern), i;
            for (i = 0; i < SQ_PATTERNS; i++)
                if (m >> i & 1u) {
                    if (!k--) {
                        v = ((const uint8_t *)&bank.pat[i])[o % (uint32_t)sizeof(SqPattern)];
                        break;
                    }
                }
        } else if (off < song_end) {
            v = ((const uint8_t *)&bank.song)[off - pat_end];
        } else if (off - song_end < SQ_EXTRA_SIZE) {
            v = bank_extra[off - song_end];
        }
        *dst++ = v;
        off++;
    }
}

static SMALL void tidy(SqPattern *p)
{
    int t, k, i, j;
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
        if (tk->send_echo > 100) tk->send_echo = 100;
        if (tk->send_space > 100) tk->send_space = 100;
        tk->mute &= 31;                          /* bit 0 the track, 1..4 drums 9..12 */
        for (k = 0; k < SQ_STEPS; k++) {
            SqStep *s = &p->step[t][k];
            s->flags &= SQF_TRIG | SQF_LOCK | SQF_SLIDE;
            for (j = 0; j < SQ_NOTES; j++)
                if (s->note[j] > 128 && !(j < 2 && s->note[0] >= DRUM_MARK && s->note[j] >= DRUM_MARK)) s->note[j] = 0;
            if (s->vel < 1 || s->vel > 127) s->vel = 100;
            s->micro = (int8_t)iclamp(s->micro, -23, 23);
            if (s->cond >= SQ_NCOND) s->cond = 0;
            if (s->retrig >= SQ_NRETRIG) s->retrig = 0;
        }
    }
    if (p->nlock > SQ_LOCKS) p->nlock = 0;
    for (i = 0; i < p->nlock; ) {
        int pa = SQ_LK_P(p->lkey[i]), v = p->lval[i], ok = pa < SQP_N;
        if (ok) {
            if (pa == SQP_SOUND) ok = part_ok(v);
            else if (pa >= SQP_SHAPE && pa <= SQP_TO)
                ok = v <= page_param(PG_LFO, pa - SQP_SHAPE)->max;
            else if (pa == SQP_TIME) ok = v <= 7;
            else if (pa >= SQP_RATCHET0) ok = 1;
            else ok = v <= 100;
        }
        if (ok) i++;
        else { p->lkey[i] = p->lkey[p->nlock - 1]; p->lval[i] = p->lval[p->nlock - 1]; p->nlock--; }
    }
    {
        static const uint8_t CMAX[6] = {100, 5, 100, 100, 100, SQ_TRACKS};
        for (i = 0; i < 6; i++)
            if (p->comp[i] > CMAX[i]) p->comp[i] = i == 4 ? 100 : 0;
    }
}

typedef struct {
    uint8_t part, own, knob[4], env[4], lfo[4], level, pan, len, speed, mute, rsv;
} SqTrackV3;

typedef struct {
    SqTrackV3 trk[SQ_TRACKS];
    uint8_t fx[4], mlen, rsv;
    uint16_t nlock;
    SqStep step[SQ_TRACKS][SQ_STEPS];
    uint16_t lkey[SQ_LOCKS];
    uint8_t lval[SQ_LOCKS];
} SqPatternV3;

_Static_assert(sizeof(SqPatternV3) == 5928, "SqPatternV3 layout mismatch");

SMALL int sq_bank_load(const uint8_t *b, uint32_t n)
{
    uint32_t m, i, k, t, at = BANK_HEAD;
    int ver;
    if (!b || n < BANK_HEAD || b[0] != 'H' || b[1] != '1' || b[2] != 'S' || b[3] != 'Q')
        return -1;
    ver = b[4];
    m = b[7];
    if (m >> SQ_PATTERNS)
        return -1;
    if (ver == 6) {
        uint32_t trl = (uint32_t)sizeof(SqSong) + SQ_EXTRA_SIZE;
        if ((b[8] | (uint32_t)b[9] << 8) != sizeof(SqPattern) ||
            (b[10] | (uint32_t)b[11] << 8) != trl ||
            n != size_of_mask(m) + trl)
            return -1;
    } else if (ver == 5) {
        if ((b[8] | (uint32_t)b[9] << 8) != sizeof(SqPattern) ||
            (b[10] | (uint32_t)b[11] << 8) != sizeof(SqSong) ||
            n != size_of_mask(m) + (uint32_t)sizeof(SqSong))
            return -1;
    } else if (ver == 4) {
        if ((b[8] | (uint32_t)b[9] << 8) != sizeof(SqPattern) || n != size_of_mask(m))
            return -1;
    } else if (ver == 3) {
        uint32_t expect = BANK_HEAD;
        for (i = 0; i < SQ_PATTERNS; i++)
            if (m >> i & 1u)
                expect += (uint32_t)sizeof(SqPatternV3);
        if ((b[8] | (uint32_t)b[9] << 8) != sizeof(SqPatternV3) || n != expect)
            return -1;
    } else
        return -1;
    for (i = 0; i < SQ_PATTERNS; i++) {
        clear_pattern(&bank.pat[i]);
        if (!(m >> i & 1u))
            continue;
        if (ver >= 4) {
            uint8_t *d = (uint8_t *)&bank.pat[i];
            for (k = 0; k < sizeof(SqPattern); k++)
                d[k] = b[at + k];
            at += (uint32_t)sizeof(SqPattern);
        } else {
            const uint8_t *s = b + at;
            SqPattern *dst = &bank.pat[i];
            uint32_t off = (uint32_t)sizeof(SqTrackV3) * SQ_TRACKS;
            for (t = 0; t < SQ_TRACKS; t++) {
                const uint8_t *st3 = s + t * (uint32_t)sizeof(SqTrackV3);
                uint8_t *dt = (uint8_t *)&dst->trk[t];
                for (k = 0; k < (uint32_t)sizeof(SqTrackV3); k++)
                    dt[k] = st3[k];
            }
            for (k = 0; k < 4; k++) dst->fx[k] = s[off + k];
            dst->mlen = s[off + 4];
            dst->rsv = s[off + 5];
            dst->nlock = (uint16_t)(s[off + 6] | (uint16_t)s[off + 7] << 8);
            off += 8;
            {
                uint8_t *ds = (uint8_t *)dst->step;
                for (k = 0; k < (uint32_t)sizeof(dst->step); k++)
                    ds[k] = s[off + k];
                off += (uint32_t)sizeof(dst->step);
            }
            for (k = 0; k < SQ_LOCKS; k++) {
                dst->lkey[k] = (uint16_t)(s[off + 2 * k] | (uint16_t)s[off + 2 * k + 1] << 8);
            }
            off += 2u * SQ_LOCKS;
            for (k = 0; k < SQ_LOCKS; k++)
                dst->lval[k] = s[off + k];
            at += (uint32_t)sizeof(SqPatternV3);
        }
        tidy(&bank.pat[i]);
    }
    bank.cur = b[5] & (SQ_PATTERNS - 1);
    bank.sel = b[6] & (SQ_TRACKS - 1);
    {
        uint8_t *sb = (uint8_t *)&bank.song;
        for (k = 0; k < sizeof(SqSong); k++)
            sb[k] = (ver >= 5 && at + k < n) ? b[at + k] : 0;
        if (ver == 6 && at + (uint32_t)sizeof(SqSong) + SQ_EXTRA_SIZE <= n) {
            uint32_t ex = at + (uint32_t)sizeof(SqSong);
            bush_state_unpack(&b[ex]);
            urchin_state_unpack(&b[ex + (uint32_t)sizeof(BushPatch)], st.ip[7].algo);
            fx_echo_lofi_set(b[ex + (uint32_t)sizeof(BushPatch) + 7u] & 1u);
        }
        if (bank.song.mode > 2) bank.song.mode = 0;
        if (bank.song.len > SQ_SONG_ROWS) bank.song.len = 0;
        if (bank.song.len == 0) { bank.song.cur = 0; bank.song.mode = 0; }
        else if (bank.song.cur >= bank.song.len) bank.song.cur = (uint8_t)(bank.song.len - 1);
        for (k = 0; k < SQ_SONG_ROWS; k++) {
            bank.song.row[k].pat &= 3;
            if (bank.song.row[k].reps > 16) bank.song.row[k].reps = 2;
            if (bank.song.row[k].flags > 2) bank.song.row[k].flags = 0;
        }
    }
    song_row = song_rep = song_active_mute = 0;
    song_queued = -1;
    undo_of = -1;
    undo_redo = 0;
    runs_reset();
    if (st.seq[0] == SEQ_STEP)
        panel_load(bank.sel);
    return 0;
}

SMALL uint32_t h1_bank_size(void) { return sq_bank_size(); }
SMALL void h1_bank_read(uint32_t off, uint8_t *dst, uint32_t n) { sq_bank_read(off, dst, n); }
SMALL int h1_bank_load(const void *blob, uint32_t size) { return sq_bank_load((const uint8_t *)blob, size); }
SMALL uint32_t h1_bank_gen(void) { return sq_gen(); }
SMALL void h1_bank_clear(void)
{
    sq_reset();
    bush_load_init();
    urchin_load_preset(0);
    fx_echo_lofi_set(0);
    if (st.seq[0] == SEQ_STEP)
        sq_enter();
}
SMALL void h1_bank_clear_slot(int slot)
{
    /* 4 genre starter kits: T1=BONK(6), T2=BUSH(15), T3=ELEKTRIK URCHIN(7) on ALL 4 + all 16 instruments covered */
    static const uint8_t KIT[4][SQ_TRACKS] = {
        {6, 15, 7, 8, 14, 9, 3, 13},     /* TECHNO:    BONK, BUSH, ELEKTRIK URCHIN, ACID, STAB, LAVA, HAUNT, TILT */
        {6, 15, 7, 12, 5, 4, 8, 13},     /* RAVE:      BONK, BUSH, ELEKTRIK URCHIN, TURBO, PIP, TIDE, ACID, TILT */
        {6, 15, 7, 14, 0, 10, 1, 13},    /* DUB HYPNO: BONK, BUSH, ELEKTRIK URCHIN, STAB, COZY, KNOT, ORBIT, TILT */
        {6, 15, 7, 0, 9, 2, 11, 13}      /* HIP-HOP:   BONK, BUSH, ELEKTRIK URCHIN, COZY, LAVA, KOI, INK, TILT */
    };
    int s = slot & 3, p, t;
    sq_reset();
    bush_load_init();
    urchin_load_preset(0);
    fx_echo_lofi_set(0);
    for (p = 0; p < SQ_PATTERNS; p++)
        for (t = 0; t < SQ_TRACKS; t++)
            bank.pat[p].trk[t].part = (uint8_t)(KIT[s][t] * NALGO);
    if (st.seq[0] == SEQ_STEP)
        sq_enter();
}
SMALL void h1_bank_meta(uint8_t *bpm, uint8_t *pat_mask, uint8_t *trk_cnt)
{
    int i, pm = 0, tc = 0;
    for (i = 0; i < SQ_PATTERNS; i++)
        if (sq_pattern_used(i))
            pm |= 1 << i;
    for (i = 0; i < SQ_TRACKS; i++)
        if (sq_track_used(i))
            tc++;
    if (bpm) *bpm = (uint8_t)iclamp(st.glo[0], 20, 240);
    if (pat_mask) *pat_mask = (uint8_t)pm;
    if (trk_cnt) *trk_cnt = (uint8_t)tc;
}
