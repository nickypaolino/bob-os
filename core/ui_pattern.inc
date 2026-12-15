/* h1 - Digitakt-style pattern sequencer panel and screen (seq.c). Included by ui.c so it shares
 * ui.c's toasts, pages, encoder acceleration and button state.
 *
 *   PM_PLAY (default at boot):
 *     REC (tap)        arm live recording (starts on first note press); REC+PLAY = immediate live
 *     EDIT (tap)       toggle HUD strip on PLAY screen
 *     2x SEQ           enter/exit Step Sequencer (PM_GRID); single tap SEQ on drum tracks
 *     SEQ (long hold)  clear active track pattern; EDIT + OCT-/+ = Undo/Redo everywhere
 *     SEQ + W1-8/BK1-4 select track 1-8 / pattern 1-4; SEQ + SAVE = Temp Save
 *
 *   PM_GRID (SEQ on drum tracks, double-tap SEQ on melodic):
 *     White keys 1-16 = steps 1-16 (on BOTH melodic and drum tracks: tap toggle, hold P-lock).
 *     Black keys on drum tracks (BONK, TILT) = choose drum lane (EDIT+black = mute lane).
 *     EDIT (tap) cycles SYNTH -> TRIG/TRK 1 -> TRIG/TRK 2; HOME returns to PM_PLAY.
 *     SEQ + W1-8 (track), BK1-4 (pattern/chain), BK5 (FILL), BK6-8 (COPY/PASTE/CLEAR), BK9 (NOTE/PLAY), BK10 (TAP). */

static const uint8_t BLACK_KEY[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
enum { SF_FILL = 4, SF_COPY, SF_PASTE, SF_CLEAR, SF_NOTE, SF_TAP };
enum { PM_PLAY, PM_GRID, PM_NOTES, PM_EUCLID, PM_SONG };
#define PT_TAP_MS 350u

static int pt_mode, pt_strip, pt_page, pt_follow = 1;
static int pt_latch = -1, pt_lpage = 0, pt_latch_was = -1; /* Latched step (0..63) & P-lock page (Drum 0..7, Synth 0..7) */
static const char *const LPAGE_NAME[8] = {"SYN FX", "TRIG 1", "TRIG 2", "ENV", "LFO", "FX", "NOTE", "STEP"};
static const char *const DLPAGE_NAME[8] = {"SYN FX", "TRIG 1", "TRIG 2", "ENV", "LFO", "FX", "STEP", "RATCHET"};
static const char *const RAT_CNT[8] = {"OFF", "FLAM", "2X", "3X", "4X", "5X", "6X", "8X"};
static const char *const RAT_RAMP[4] = {"FLAT", "RISE", "FADE", "RAND"};
static const char *const RAT_CURVE[4] = {"EVEN", "ACCEL", "DECEL", "SWING"};
static const char *const RAT_MODE[2] = {"ALL", "FILL"};
static int mix_tab, mix_col;                              /* Master Mixer active tab (0..3) and focused knob col */
static uint16_t pt_held, pt_fresh, pt_edited, pt_down;   /* trigs held/pressed on current page */
static uint32_t pt_ms[16];
static uint16_t pt_seq_bk;                                /* black keys pressed while SEQ held */
static int pt_chain;                                      /* patterns tapped since SEQ went down */
static SqInfo sqi;
static int pt_inst = -1, pt_pat, pt_sel, pt_live_was;
static f32 pt_badge_t = 0.0f;                             /* seconds since track/pattern change (2s top-right badge) */
static int pt_erase;                                      /* EDIT held while live recording */
static int pt_clrlock;                                    /* EDIT tapped while holding trig: clear locks */
static uint32_t pt_ekeys;                                 /* keys held during live erase */
static uint8_t pt_enote[H1_NKEYS];                        /* note number captured on erase key-down */
static uint32_t pt_tap_ms[4];
static int pt_ntap;

/* Drum tracks (BONK, TILT): 12 lanes (BK1-11 + SELECT) */
static const uint8_t DRUM_OF[SQ_DRUMS] = {0, 2, 6, 10, 3, 1, 4, 5, 7, 8, 9, 11};
static const char *const DRUM_NAME[SQ_DRUMS] = {"KICK", "RIM", "SNARE", "CLAP", "LOW TOM", "MID TOM", "HAT", "HIGH TOM",
                                                "SHAKER", "COWBELL", "OPEN HAT", "CRASH"};
static const char *const DRUM_SHORT[SQ_DRUMS] = {"KIK", "RIM", "SNR", "CLP", "LT", "MT", "HAT", "HT", "SHK", "COW", "OHT", "CRS"};
static int pt_drum, pt_rat_drum;
static int pt_daud;
static uint32_t pt_daud_ms;
static uint16_t pt_has;
static uint16_t pt_nmask;                                 /* steps of current page targeted by PM_NOTES */
static uint16_t pt_wipe;                                  /* drums armed to clear on EDIT tap in PM_PLAY */

/* Euclidean Sequencer (PM_EUCLID): per-track generator state + live note pool */
typedef struct EucState {
    uint8_t len, pulses, rot, order;
    uint8_t prob, acc, spice, gate, rat_ramp;
    uint8_t pool_n, pool[16];
    uint16_t seed;
    uint8_t inited;
} EucState;
static EucState euc_st[SQ_PATTERNS][SQ_TRACKS];
static int euc_page;                                      /* 0 = CORE, 1 = SPICE */
static int euc_dirty;                                     /* 0 until first write in session -> triggers mark() once */
static int euc_live_seq;                                  /* 0 until first live note in session -> replaces seed pool */
static int song_mute_edit;                                /* 1 = locked per-row track mute editing in PM_SONG */
static int euc_col, song_col;                             /* last touched K1..K4 column in PM_EUCLID / PM_SONG */
static uint32_t euc_last_note_ms;                         /* <1200ms appends to pool; >=1200ms starts fresh */
static const char *const EUC_ORD_NAME[SQ_EUC_NORDER] = {"PLAYED", "UP", "DOWN", "PEND", "RAND", "CHORD"};

static SMALL int pt_drums(void);
static SMALL void pt_drop_holds(void);

static SMALL EucState *euc_ensure(int t)
{
    EucState *e = &euc_st[sqi.pat & (SQ_PATTERNS - 1)][t & (SQ_TRACKS - 1)];
    if (!e->inited) {
        const SqTrack *tk = &sq_pattern()->trk[t & (SQ_TRACKS - 1)];
        e->len = (uint8_t)iclamp(tk->len, 1, SQ_STEPS);
        e->pulses = (uint8_t)iclamp(5, 0, e->len);
        e->rot = 0;
        e->order = SQ_EUC_PLAYED;
        e->prob = 100;
        e->acc = 45;
        e->spice = 0;
        e->gate = 4;
        e->rat_ramp = 0;
        e->pool_n = 3;
        e->pool[0] = 60; e->pool[1] = 64; e->pool[2] = 67;
        e->seed = (uint16_t)(1 + (t & (SQ_TRACKS - 1)) * 37);
        e->inited = 1;
    }
    return e;
}

static SMALL void euc_apply(void)
{
    EucState *e = euc_ensure(sqi.sel);
    SqEuclidReq req;
    int j;
    req.trk = (uint8_t)sqi.sel;
    req.is_drum = (uint8_t)(pt_drums() ? 1 : 0);
    req.len = e->len;
    req.pulses = e->pulses;
    req.rot = e->rot;
    req.order = e->order;
    req.drum_lane = (uint8_t)pt_drum;
    req.prob = e->prob;
    req.acc = e->acc;
    req.spice = req.is_drum ? (uint8_t)((e->spice & 7) | ((e->rat_ramp & 3) << 3)) : e->spice;
    req.gate = e->gate;
    req.pool_n = e->pool_n;
    for (j = 0; j < 16; j++)
        req.pool[j] = e->pool[j];
    req.seed = e->seed;
    sq_euclid_submit(&req, !euc_dirty);
    euc_dirty = 1;
}

static SMALL void euc_enter(void)
{
    EucState *e = euc_ensure(sqi.sel);
    e->len = (uint8_t)iclamp(sq_pattern()->trk[sqi.sel].len, 1, SQ_STEPS);
    if (e->pulses > e->len)
        e->pulses = e->len;
    if (e->rot >= e->len)
        e->rot = (uint8_t)(e->len > 0 ? e->len - 1 : 0);
    euc_page = 0;
    euc_dirty = 0;
    euc_live_seq = 0;
    pt_drop_holds();
    pt_mode = PM_EUCLID;
    page = PG_HOME;
    pt_strip = 0;
    toast("EUCLID", 0, 0, 0, -1);
}

static SMALL int pt_drums(void)
{
    return (sqi.pat == pt_pat && sqi.sel == pt_sel)
        ? sq_part_is_drum(PART(st.inst, 0))
        : sq_is_drum(sqi.sel);
}
static SMALL int pt_step_drum(const SqStep *q)
{
    int bits, k;
    if (!(q->flags & SQF_TRIG))
        return -1;
    bits = sq_drum_bits(q);
    if (bits >> pt_drum & 1)
        return pt_drum;
    for (k = 0; k < SQ_DRUMS; k++)
        if (bits >> DRUM_OF[k] & 1)
            return DRUM_OF[k];
    return -1;
}
static SMALL int pt_rat_target(int s)
{
    const SqStep *q = sq_step(sqi.sel, s);
    int bits = (q->flags & SQF_TRIG) ? sq_drum_bits(q) : 0;
    if (pt_rat_drum >= 0 && pt_rat_drum < SQ_DRUMS && (bits >> pt_rat_drum & 1))
        return pt_rat_drum;
    return pt_step_drum(q);
}
static SMALL void pt_rat_cycle(int s, int dir)
{
    const SqStep *q = sq_step(sqi.sel, s);
    int bits = (q->flags & SQF_TRIG) ? sq_drum_bits(q) : 0;
    int list[SQ_DRUMS], n = 0, k, cur = 0, tgt = pt_rat_target(s);
    for (k = 0; k < SQ_DRUMS; k++)
        if (bits >> DRUM_OF[k] & 1)
            list[n++] = DRUM_OF[k];
    if (!n) {
        pt_rat_drum = -1;
        return;
    }
    for (k = 0; k < n; k++)
        if (list[k] == tgt)
            cur = k;
    pt_rat_drum = list[((cur + dir) % n + n) % n];
}
static SMALL void pt_rat_col(int col, int s, int *v, int *b, const char **nm, const char **tx, int *lk)
{
    int rdr = pt_rat_target(s);
    int raw = rdr >= 0 ? sq_lock_get(sqi.sel, s, SQP_DRUM_RAT(rdr)) : -1;
    uint8_t cfg = raw >= 0 ? (uint8_t)raw : 0;
    if (col == 0) {
        *v = (int)SQR_CNT(cfg); *b = 7; *nm = "COUNT";
        *tx = rdr >= 0 ? RAT_CNT[*v] : "-";
    } else if (col == 1) {
        *v = (int)SQR_RAMP(cfg); *b = 3; *nm = "RAMP"; *tx = RAT_RAMP[*v];
    } else if (col == 2) {
        *v = (int)SQR_CURVE(cfg); *b = 3; *nm = "CURVE"; *tx = RAT_CURVE[*v];
    } else {
        *v = (int)SQR_FILL(cfg); *b = 1; *nm = "MODE"; *tx = RAT_MODE[*v];
    }
    if (lk)
        *lk = raw >= 0 && *v > 0;
}
static SMALL void pt_rat_set(int s, int col, int val, int clear)
{
    int dr = pt_rat_target(s), cur, had, next;
    if (dr < 0)
        return;
    pt_rat_drum = dr;
    if (clear) {
        if (sq_lock_get(sqi.sel, s, SQP_DRUM_RAT(dr)) >= 0)
            sq_post(SQ_DEL_LOCK, s, SQP_DRUM_RAT(dr), 0);
        toast("LOCK OFF", 0, 0, 0, -1);
        return;
    }
    cur = sq_lock_get(sqi.sel, s, SQP_DRUM_RAT(dr));
    had = cur >= 0;
    if (!had)
        cur = 0;
    if (col == 0) {
        int c = iclamp(val, 0, 7);
        if (c == 0) {
            if (had)
                sq_post(SQ_DEL_LOCK, s, SQP_DRUM_RAT(dr), 0);
            return;
        }
        next = (cur & ~7) | c;
    } else if (col == 1) {
        next = (cur & ~(3 << 3)) | (iclamp(val, 0, 3) << 3);
    } else if (col == 2) {
        next = (cur & ~(3 << 5)) | (iclamp(val, 0, 3) << 5);
    } else {
        next = (cur & ~(1 << 7)) | (iclamp(val, 0, 1) << 7);
    }
    if (next == 0) {
        if (had)
            sq_post(SQ_DEL_LOCK, s, SQP_DRUM_RAT(dr), 0);
        return;
    }
    if (!had && sq_pattern()->nlock >= SQ_LOCKS) {
        toast("LOCKS FULL", 0, 0, 0, -1);
        return;
    }
    sq_post(SQ_SET_LOCK, s, SQP_DRUM_RAT(dr), next);
}
static SMALL void pt_rat_edit(int s, int col, int d, int clear)
{
    int v, b;
    const char *nm, *tx;
    if (clear) {
        pt_rat_set(s, col, 0, 1);
        return;
    }
    pt_rat_col(col, s, &v, &b, &nm, &tx, 0);
    pt_rat_set(s, col, v + d, 0);
}
static SMALL char *pt_tail(char *s) { while (*s) s++; return s; }
static SMALL int pat_grid_shown(void) { return pt_mode != PM_PLAY; }
static SMALL int pt_abs(int k) { return pt_page * 16 + k; }

static SMALL void pat_exit_notes(void)
{
    if (pt_mode == PM_NOTES) {
        pt_nmask = 0;
        pt_mode = PM_GRID;
    }
}

static SMALL void pat_cancel_erase(void)
{
    if (pt_erase) {
        pt_erase = 0;
        pt_ekeys = 0;
        sq_post(SQ_ERASE, SQE_END, 0, 0);
    }
}

static SMALL void pt_drop_holds(void)
{
    pt_held = pt_fresh = pt_edited = 0;
    pt_nmask = 0;
    pt_clrlock = 0;
}

static SMALL void pat_init(void)
{
    pt_mode = PM_PLAY;
    pt_strip = pt_page = 0;
    pt_latch = pt_latch_was = -1;
    pt_lpage = 0;
    pt_follow = 1;
    mix_open = mix_tab = mix_col = 0;
    pt_held = pt_fresh = pt_edited = pt_down = pt_seq_bk = 0;
    pt_chain = 0;
    pt_inst = -1;
    pt_live_was = 0;
    pt_drum = 0;
    pt_rat_drum = 0;
    pt_nmask = pt_wipe = pt_has = 0;
    pt_daud = 0;
    pt_erase = 0;
    pt_clrlock = 0;
    pt_ekeys = 0;
    pt_ntap = 0;
}

static SMALL void mix_enter(int on, int announce)
{
    if (pt_seq_bk >> SF_FILL & 1u)
        sq_post(SQ_FILL, 0, 0, 0);
    mix_open = on;
    if (on == 2)
        mix_tab = 0;
    mix_col = 0;
    pt_latch = -1;
    seq_tap_ms = 0;
    page = PG_HOME;
    pt_drop_holds();
    pt_seq_bk = 0;
    pt_down = 0;
    pt_wipe = 0;
    if (on) {
        ring_kind = 0;
        if (!announce)
            toast_t = 9.0f;                       /* clear stale overlays so Track Edit opens cleanly */
        fx_let_go();
        if (btn_held & (1u << H1_BTN_FX))
            btn_fired[H1_BTN_FX] = 1;
    }
    if (pt_mode == PM_NOTES)
        pt_mode = PM_GRID;
    if (announce)
        toast(on == 2 ? "MASTER MIXER" : on == 1 ? "TRACK MIX" : "MIXER OFF", 0, 0, 0, -1);
}

static SMALL void pt_toast_track(void)
{
    int t = sqi.sel;
    toast("TRACK ", t + 1, 1, 0, -1);
    put_s(put_s(pt_tail(toast_s), " "), insts[PART_INST(sq_pattern()->trk[t].part)]->name);
}

static SMALL void pt_set_mode(int m, int announce)
{
    if (pt_seq_bk >> SF_FILL & 1u)
        sq_post(SQ_FILL, 0, 0, 0);
    if (pt_mode == m && m != PM_NOTES) {
        if (m == PM_GRID)
            page = PG_HOME;
        return;
    }
    pt_mode = m;
    seq_tap_ms = 0;
    pt_seq_bk = 0;
    if (m != PM_NOTES) {
        pt_drop_holds();
        pt_strip = 0;
        pt_latch = -1;
    }
    if (m == PM_GRID) {
        sq_info(&sqi);
        if (sqi.live == 2)
            sq_post(SQ_LIVE, 0, 0, 0);            /* disarm REC ARMED so grid keys toggle steps */
        pt_follow = 1;
        page = PG_HOME;
    } else if (m == PM_PLAY) {
        if (pt_daud) {
            eng_post(EV_NOTE_OFF, pt_daud - 1);
            pt_daud = 0;
        }
        page = PG_HOME;
    }
    if (announce)
        toast(m == PM_GRID ? "STEP SEQ" : m == PM_NOTES ? "NOTE ENTRY" : "PLAY", 0, 0, 0, -1);
}

static SMALL void pat_frame(void)
{
    sq_info(&sqi);
    pt_badge_t += vis.dt;
    if (pt_inst < 0) {
        pt_inst = st.inst;
        pt_pat = sqi.pat;
        pt_sel = sqi.sel;
        pt_badge_t = 0.0f;
    }
    if (sqi.sel != pt_sel) {
        pt_sel = sqi.sel;
        pt_badge_t = 0.0f;
        pt_drop_holds();
        pt_latch = -1;
        euc_dirty = 0;
        euc_live_seq = 0;
        if (pt_mode == PM_NOTES)
            pt_mode = PM_GRID;
        if (pt_mode == PM_PLAY)
            name_t = 0.0f;
        pt_toast_track();
    }
    if (sqi.pat != pt_pat) {
        pt_pat = sqi.pat;
        pt_badge_t = 0.0f;
        pt_drop_holds();
        pt_latch = -1;
        euc_dirty = 0;
        euc_live_seq = 0;
        if (pt_mode == PM_NOTES)
            pt_mode = PM_GRID;
        toast("PATTERN ", sqi.pat + 1, 1, 0, -1);
    }
    if (st.inst != pt_inst) {
        pt_inst = st.inst;
        vis.fresh = 1;
        vis.enter = 0.0f;
        vis.algo = vis.algo_prev = st.ip[st.inst].algo;
        vis.algo_t = 1.0f;
        if (pt_mode == PM_NOTES && pt_drums())
            pat_exit_notes();
    }
    if (pt_daud && now - pt_daud_ms > 300u) {
        eng_post(EV_NOTE_OFF, pt_daud - 1);
        pt_daud = 0;
    }
    if (sqi.live != pt_live_was) {
        int prev = pt_live_was;
        pt_live_was = sqi.live;
        if (!sqi.live && pt_erase) {
            pt_erase = 0;
            pt_ekeys = 0;
            sq_post(SQ_ERASE, SQE_END, 0, 0);
        }
        if (sqi.live == 1)
            toast("LIVE REC", 0, 0, 0, -1);
        else if (sqi.live == 2 && !prev)
            toast("REC ARMED", 0, 0, 0, -1);
        else if (!sqi.live)
            toast(prev == 2 ? "REC OFF" : "LIVE REC OFF", 0, 0, 0, -1);
    }
    if (pt_mode == PM_NOTES) {
        /* hold page while entering notes */
    } else if (!pt_held && pt_follow && !opt[OPT_FX] && sqi.playing)
        pt_page = sqi.at / 16;
    if (pt_page * 16 >= sqi.len) {
        pt_page = 0;
        if (pt_mode == PM_NOTES) {
            pt_nmask = 0;
            pt_mode = PM_GRID;
        }
    }
}

/* ---- held trig & parameter locks ----------------------------------------------------------- */
static SMALL int pt_first(void)
{
    int k;
    for (k = 0; k < 16; k++)
        if (pt_held >> k & 1u)
            return pt_abs(k);
    return -1;
}

static SMALL int pt_param(int pg, int i)
{
    if (pg == PG_HOME) return SQP_K1 + i;
    if (pg == PG_ENV) return SQP_ATK + i;
    if (pg == PG_LFO) return SQP_SHAPE + i;
    if (pg == PG_FX) return SQP_ECHO + i;
    return -1;
}

static SMALL void pat_mark_held_page(int pg)
{
    if (pt_held && (pg == PG_HOME || pt_param(pg, 0) >= 0))
        pt_edited = pt_held;
}

static SMALL int pt_max(int param)
{
    if (param == SQP_SHAPE) return page_param(PG_LFO, 0)->max;
    if (param == SQP_RATE) return page_param(PG_LFO, 1)->max;
    if (param == SQP_TO) return page_param(PG_LFO, 3)->max;
    if (param == SQP_TIME) return 7;
    return 100;
}

static SMALL int pt_value(int step, int param)
{
    int v = sq_lock_get(sqi.sel, step, param);
    if (v >= 0)
        return v;
    if (param < SQP_LEVEL) {
        int snd = sq_lock_get(sqi.sel, step, SQP_SOUND);
        if (snd >= 0 && part_ok((uint32_t)snd) && snd != sq_pattern()->trk[sqi.sel].part) {
            int si = PART_INST(snd), sa = PART_ALGO(snd);
            if (param < 4) return KNOBS(si, sa)[param];
            if (param < 8) return st.ip[si].env[param - 4];
            return st.ip[si].lfo[param - 8];
        }
    }
    return sq_base_value(sqi.sel, param);
}

static SMALL int pat_shown(int pg, int i, int v, int *locked)
{
    int p = pt_param(pg, i), s;
    if (p < 0)
        return v;
    s = pt_first();
    if (s >= 0) {
        *locked = sq_lock_get(sqi.sel, s, p) >= 0;
        return pt_value(s, p);
    }
    if (sq_auto_value(p) >= 0) {
        *locked = 1;
        return sq_auto_value(p);
    }
    return v;
}

static SMALL uint16_t pt_target_mask(void)
{
    if (pt_held)
        return pt_held;
    if (pt_mode == PM_GRID && pt_latch >= pt_page * 16 && pt_latch < (pt_page + 1) * 16)
        return (uint16_t)(1u << (pt_latch - pt_page * 16));
    return 0;
}

static SMALL void pt_lock(int param, int d, int clear)
{
    uint16_t mask = pt_target_mask();
    int k, full = sq_pattern()->nlock >= SQ_LOCKS;
    for (k = 0; k < 16; k++) {
        int s = pt_abs(k), v;
        if (!(mask >> k & 1u))
            continue;
        if (clear) {
            sq_post(SQ_DEL_LOCK, s, param, 0);
            continue;
        }
        if (full && sq_lock_get(sqi.sel, s, param) < 0) {
            toast("LOCKS FULL", 0, 0, 0, -1);
            return;
        }
        v = iclamp(pt_value(s, param) + d, 0, pt_max(param));
        sq_post(SQ_SET_LOCK, s, param, v);
    }
    if (clear)
        toast("LOCK OFF", 0, 0, 0, -1);
}

static SMALL void pt_field(int field, int d)
{
    uint16_t mask = pt_target_mask();
    int k;
    for (k = 0; k < 16; k++) {
        const SqStep *s;
        int v;
        if (!(mask >> k & 1u))
            continue;
        s = sq_step(sqi.sel, pt_abs(k));
        v = field == SQS_VEL ? s->vel : field == SQS_LEN ? s->len : field == SQS_MICRO ? s->micro
          : field == SQS_COND ? s->cond : field == SQS_RETRIG ? s->retrig : (s->flags & SQF_SLIDE) != 0;
        v += d;
        if (field == SQS_MICRO)
            v = iclamp(v, -23, 23) + 128;
        else
            v = iclamp(v, field == SQS_VEL || field == SQS_LEN ? 1 : 0,
                       field == SQS_VEL ? 127 : field == SQS_LEN ? 255 : field == SQS_COND ? SQ_NCOND - 1
                       : field == SQS_RETRIG ? SQ_NRETRIG - 1 : 1);
        sq_post(SQ_FIELD, pt_abs(k), field, v);
    }
}

static SMALL void pt_move(int semis)
{
    uint16_t mask = pt_target_mask();
    int k;
    for (k = 0; k < 16; k++)
        if (mask >> k & 1u)
            sq_post(SQ_NOTES_MOVE, pt_abs(k), iclamp(semis, -100, 100) + 128, 0);
}

static SMALL void pt_sound_lock(int d)
{
    uint16_t mask = pt_target_mask();
    int k, base = PART_INST(sq_pattern()->trk[sqi.sel].part), shown = -1, cleared = 0;
    int full = sq_pattern()->nlock >= SQ_LOCKS;
    for (k = 0; k < 16; k++) {
        int s = pt_abs(k), v, i;
        if (!(mask >> k & 1u))
            continue;
        v = sq_lock_get(sqi.sel, s, SQP_SOUND);
        i = v >= 0 ? PART_INST(v) : base;
        i = ((i + d) % NINST + NINST) % NINST;
        if (i == base) {
            sq_post(SQ_DEL_LOCK, s, SQP_SOUND, 0);
            if (shown < 0)
                cleared = 1;
        } else {
            if (full && v < 0) {
                toast("LOCKS FULL", 0, 0, 0, -1);
                return;
            }
            sq_post(SQ_SET_LOCK, s, SQP_SOUND, PART(i, insts[i]->def.algo));
            if (shown < 0) {
                shown = i;
                cleared = 0;
            }
        }
    }
    if (shown >= 0) {
        toast("SOUND ", 0, 0, 0, -1);
        put_s(toast_s + 6, insts[shown]->name);
    } else if (cleared)
        toast("SOUND TRK", 0, 0, 0, -1);
}

static SMALL void pt_algo_lock(int d)
{
    uint16_t mask = pt_target_mask();
    int k, base = sq_pattern()->trk[sqi.sel].part, shown = -1, cleared = 0;
    int full = sq_pattern()->nlock >= SQ_LOCKS;
    if (!part_ok((uint32_t)base))
        base = PART(0, 0);
    for (k = 0; k < 16; k++) {
        int s = pt_abs(k), v, i, a, had;
        if (!(mask >> k & 1u))
            continue;
        v = sq_lock_get(sqi.sel, s, SQP_SOUND);
        had = v >= 0;
        if (v < 0 || !part_ok((uint32_t)v))
            v = base;
        i = PART_INST(v);
        a = iclamp(PART_ALGO(v) + d, 0, NALGOS(i) - 1);
        if (PART(i, a) == base) {
            sq_post(SQ_DEL_LOCK, s, SQP_SOUND, 0);
            if (shown < 0)
                cleared = 1;
        } else {
            if (full && !had) {
                toast("LOCKS FULL", 0, 0, 0, -1);
                return;
            }
            sq_post(SQ_SET_LOCK, s, SQP_SOUND, PART(i, a));
            if (shown < 0) {
                shown = PART(i, a);
                cleared = 0;
            }
        }
    }
    if (shown >= 0)
        toast("ALGO ", PART_ALGO(shown) + 1, 1, 0, -1);
    else if (cleared)
        toast("ALGO TRK", 0, 0, 0, -1);
}

static SMALL void pt_drum_pick(int dr)
{
    pt_drum = dr;
    if (pt_daud)
        eng_post(EV_NOTE_OFF, pt_daud - 1);
    pt_daud = 0;
    if (!sqi.playing) {
        eng_post_note(1, 60 + dr, KEYVEL[opt[OPT_KEYVEL]], 0);
        pt_daud = 60 + dr + 1;
        pt_daud_ms = now;
    }
    if (sq_drum_mutes(sqi.sel) >> dr & 1) {
        toast(DRUM_NAME[dr], 0, 0, " MUTED", -1);
    } else if (pt_mode != PM_GRID) {
        toast(DRUM_NAME[dr], 0, 0, 0, -1);
    }
}

static SMALL void pt_drum_step(int turn)
{
    int row;
    for (row = 0; row < SQ_DRUMS && DRUM_OF[row] != pt_drum; row++)
        ;
    row = iclamp(row + turn, 0, SQ_DRUMS - 1);
    pt_drum_pick(DRUM_OF[row]);
}

/* ---- encoders ------------------------------------------------------------------------------ */
static SMALL int pat_encoder(int enc, int d)
{
    int i = enc - H1_ENC_K1, edit = (btn_held >> H1_BTN_EDIT) & 1u, turn = d < 0 ? -1 : 1;
    sq_info(&sqi);
    if (pt_mode == PM_SONG && page == PG_HOME) {
        const SqSong *sg = sq_song();
        if (enc == H1_ENC_SELECT) {
            if (sg->len > 0)
                sq_post(SQ_SONG, SQG_CUR, iclamp((int)sg->cur + turn, 0, (int)sg->len - 1), 0);
            return 1;
        }
        if (i < 0)
            return 0;
        song_col = i;
        if (i == 0) {
            if (sg->len > 0)
                sq_post(SQ_SONG, SQG_PAT, ((int)sg->row[sg->cur].pat + turn + 4) & 3, 0);
        } else if (i == 1) {
            if (sg->len > 0)
                sq_post(SQ_SONG, SQG_REPS, iclamp((int)sg->row[sg->cur].reps + turn, 0, 16), 0);
        } else if (i == 2) {
            if (sg->len > 0)
                sq_post(SQ_SONG, SQG_FILL, iclamp((int)sg->row[sg->cur].flags + turn, 0, 2), 0);
        } else {
            sq_post(SQ_SONG, SQG_MODE, iclamp((int)sg->mode + turn, 0, 2), 0);
        }
        return 1;
    }
    if (pt_mode == PM_EUCLID && page == PG_HOME) {
        EucState *e = euc_ensure(sqi.sel);
        int dr = pt_drums();
        if (enc == H1_ENC_SELECT) {
            if (dr) {
                pt_drum_step(turn);
            } else {
                e->seed = (uint16_t)(e->seed + (turn > 0 ? 1 : 251));
                euc_apply();
                toast("RESEED", 0, 0, 0, -1);
            }
            return 1;
        }
        if (i < 0)
            return 0;
        euc_col = i;
        if (euc_page == 0) {                      /* CORE: LEN / PULSES / ROT / ORDER (or LANE) */
            if (i == 0) {
                e->len = (uint8_t)iclamp((int)e->len + accel(enc, d), 1, SQ_STEPS);
                if (e->pulses > e->len) e->pulses = e->len;
                if (e->rot >= e->len) e->rot = (uint8_t)(e->len - 1);
                euc_apply();
            } else if (i == 1) {
                e->pulses = (uint8_t)iclamp((int)e->pulses + accel(enc, d), 0, (int)e->len);
                euc_apply();
            } else if (i == 2) {
                int len = e->len > 0 ? (int)e->len : 1;
                e->rot = (uint8_t)(((int)e->rot + d) % len + len) % len;
                euc_apply();
            } else {
                if (dr) {
                    pt_drum_step(turn);
                } else {
                    e->order = (uint8_t)(((int)e->order + turn) % SQ_EUC_NORDER + SQ_EUC_NORDER) % SQ_EUC_NORDER;
                    euc_apply();
                }
            }
        } else {                                  /* SPICE: PROB / ACCENT / SLIDE(or RAT) / GATE */
            if (i == 0)
                e->prob = (uint8_t)iclamp((int)e->prob + accel(enc, d) * 2, 0, 100);
            else if (i == 1)
                e->acc = (uint8_t)iclamp((int)e->acc + accel(enc, d), 0, 100);
            else if (i == 2) {
                if (dr) e->spice = (uint8_t)iclamp((int)e->spice + turn, 0, 7);
                else e->spice = (uint8_t)iclamp((int)e->spice + accel(enc, d), 0, 100);
            } else {
                if (dr) e->rat_ramp = (uint8_t)iclamp((int)e->rat_ramp + turn, 0, 3);
                else e->gate = (uint8_t)iclamp((int)e->gate + turn, 1, 16);
            }
            euc_apply();
        }
        return 1;
    }
    if (pt_mode == PM_NOTES && enc == H1_ENC_SELECT) {
        int k;
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        k = iclamp(pt_abs(k) + turn, 0, sqi.len - 1);
        pt_page = k / 16;
        pt_nmask = (uint16_t)(1u << (k % 16));
        return 1;
    }
    if (enc == H1_ENC_SELECT && !pt_held && page == PG_HOME && pt_drums() && pt_mode == PM_GRID && pt_latch < 0) {
        if (edit) {
            btn_fired[H1_BTN_EDIT] = 1;
            sq_post(SQ_DRUM_MUTE, pt_drum, 0, 0);
            toast(DRUM_NAME[pt_drum], 0, 0, 0, -1);
            put_s(pt_tail(toast_s), sq_drum_mutes(sqi.sel) >> pt_drum & 1 ? " ON" : " MUTED");
        } else
            pt_drum_step(turn);
        return 1;
    }
    if (pt_held) {
        int clr = edit || pt_clrlock;
        if (edit)
            btn_fired[H1_BTN_EDIT] = 1;
        if (enc == H1_ENC_SELECT) {
            pt_edited = pt_held;
            pt_field(SQS_MICRO, d);
        } else if (enc == H1_ENC_ALGO) {
            pt_edited = pt_held;
            pt_algo_lock(turn);
        } else if (enc == H1_ENC_PRESET) {
            pt_edited = pt_held;
            pt_sound_lock(turn);
        } else if (i >= 0 && page == PG_HOME && pt_strip == 1) {
            if (i == 0) {
                if (!pt_drums()) {
                    pt_edited = pt_held;
                    pt_move(d);
                }
            } else {
                pt_edited = pt_held;
                if (i == 1) pt_field(SQS_VEL, accel(enc, d));
                else if (i == 2) pt_field(SQS_LEN, accel(enc, d));
                else pt_field(SQS_COND, d);
            }
        } else if (i >= 0 && page == PG_HOME && pt_strip == 2) {
            pt_edited = pt_held;
            if (i == 0) pt_field(SQS_RETRIG, turn);
            else if (i == 1) pt_field(SQS_SLIDE, turn);
            else pt_lock(i == 2 ? SQP_LEVEL : SQP_PAN, accel(enc, d), clr);
        } else if (i >= 0 && pt_param(page, i) >= 0) {
            int p = pt_param(page, i);
            int step = p == SQP_SHAPE || p == SQP_TO || p == SQP_TIME ? d : accel(enc, d);
            int k;
            pt_edited = pt_held;
            if (p == SQP_RATE)
                for (k = 0; k < 16; k++)
                    if (pt_held >> k & 1u) {
                        step = lfo_rate_step(pt_value(pt_abs(k), p), step, d);
                        break;
                    }
            pt_lock(p, step, clr);
        }
        return 1;
    }
    /* Hands-free latched Step Seq (both Drum 0..7 and Synth 0..7): SELECT sweeps pages, K1-K4 edit directly */
    if (!pt_held && page == PG_HOME && pt_mode == PM_GRID && pt_latch >= 0) {
        int clr = edit || pt_clrlock, dr = pt_drums(), np = 8;
        int lp = dr && pt_lpage == 6 ? 7 : dr && pt_lpage == 7 ? 8 : pt_lpage;
        if (enc == H1_ENC_SELECT) {
            if (dr && pt_lpage == 7 && edit) {
                int rdr;
                btn_fired[H1_BTN_EDIT] = 1;
                pt_rat_cycle(pt_latch, turn);
                rdr = pt_rat_target(pt_latch);
                toast(rdr >= 0 ? DRUM_NAME[rdr] : "NO DRUM", 0, 0, " RATCHET", -1);
                return 1;
            }
            pt_lpage = ((pt_lpage + turn) % np + np) % np;
            if (dr && pt_lpage == 7)
                pt_rat_drum = pt_rat_target(pt_latch);
            return 1;
        }
        if (i >= 0) {
            if (edit)
                btn_fired[H1_BTN_EDIT] = 1;
            if (lp == 0) {                       /* SYNTH: K1-K4 P-locks */
                pt_lock(i, accel(enc, d), clr);
            } else if (lp == 1) {                /* TRIG 1: NOTE/DRUM, VEL, GATE, COND */
                if (i == 0) {
                    if (!dr) pt_move(d);
                } else if (i == 1) pt_field(SQS_VEL, accel(enc, d));
                else if (i == 2) pt_field(SQS_LEN, accel(enc, d));
                else pt_field(SQS_COND, d);
            } else if (lp == 2) {                /* TRIG 2: RETRIG, SLIDE, LEVEL, PAN */
                if (i == 0) pt_field(SQS_RETRIG, turn);
                else if (i == 1) pt_field(SQS_SLIDE, turn);
                else pt_lock(i == 2 ? SQP_LEVEL : SQP_PAN, accel(enc, d), clr);
            } else if (lp == 3) {                /* ENV: ATTACK, DECAY, SUSTAIN, RELEASE */
                pt_lock(pt_param(PG_ENV, i), accel(enc, d), clr);
            } else if (lp == 4) {                /* LFO: SHAPE, RATE, DEPTH, TO */
                int p = pt_param(PG_LFO, i);
                int step = p == SQP_SHAPE || p == SQP_TO ? d
                         : p == SQP_RATE ? lfo_rate_step(pt_value(pt_latch, p), accel(enc, d), d)
                         : accel(enc, d);
                pt_lock(p, step, clr);
            } else if (lp == 5) {                /* FX: ECHO, TIME, SPACE, TONE */
                int p = pt_param(PG_FX, i);
                pt_lock(p, p == SQP_TIME ? d : accel(enc, d), clr);
            } else if (lp == 6) {                /* NOTE (synth): transpose step notes */
                pt_move(d);
            } else if (lp == 7) {                /* STEP: MICRO, SOUND, ALGO, CLR LOCKS */
                if (i == 0) pt_field(SQS_MICRO, d);
                else if (i == 1) pt_sound_lock(turn);
                else if (i == 2) pt_algo_lock(turn);
                else {
                    int p;
                    for (p = 0; p < SQP_N; p++)
                        if (sq_lock_get(sqi.sel, pt_latch, p) >= 0)
                            sq_post(SQ_DEL_LOCK, pt_latch, p, 0);
                    toast("LOCKS CLEARED", 0, 0, 0, -1);
                }
            } else {                             /* RATCHET (drum): COUNT, RAMP, CURVE, MODE */
                pt_rat_edit(pt_latch, i, d, clr);
            }
            return 1;
        }
    }
    /* PRESETS & ALGORITHM always change the track's instrument & algorithm when no trig is held. */
    if (i < 0)
        return 0;
    if (pt_mode == PM_GRID && pt_strip && page == PG_HOME) {
        const SqTrack *tk = &sq_pattern()->trk[sqi.sel];
        if (pt_strip == 1) {
            if (i == 0) sq_post(SQ_TRACK_SET, sqi.sel, SQT_LEN, iclamp(tk->len + accel(enc, d), 1, SQ_STEPS));
            else if (i == 1) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SPEED, iclamp(tk->speed + turn, 0, SQ_NSPEED - 1));
            else if (i == 2) { st.seq[2] = (uint8_t)iclamp((int)st.seq[2] + turn, 0, 4); mark_dirty(); }
            else sq_post(SQ_MLEN, iclamp(sq_pattern()->mlen + accel(enc, d), 1, SQ_STEPS), 0, 0);
        } else {
            if (i == 0) { st.seq[5] = (uint8_t)iclamp((int)st.seq[5] + turn, 0, 2); mark_dirty(); }
            else if (i == 1) { st.glo[1] = (uint8_t)iclamp(st.glo[1] + accel(enc, d), 0, 100); mark_dirty(); }
            else if (i == 2) { st.seq[3] = (uint8_t)iclamp(st.seq[3] + turn, 0, 2); mark_dirty(); }
            else set_tempo(st.glo[0] + accel(enc, d));
        }
        return 1;
    }
    if (sqi.live == 1 && pt_erase && pt_param(page, i) >= 0) {
        btn_fired[H1_BTN_EDIT] = 1;
        sq_post(SQ_ERASE, SQE_PARAM, pt_param(page, i), 0);
        toast("ERASE ", 0, 0, 0, -1);
        {
            const char *nm = page == PG_HOME ? insts[st.inst]->knob[i] : page_param(page, i)->name;
            put_s(toast_s + 6, nm ? nm : "LOCKS");
        }
        knob_touch[i] = 0.0f;
        return 1;
    }
    if (sqi.live == 1 && pt_param(page, i) >= 0) {
        int p = pt_param(page, i), v = sq_auto_value(p);
        if (v < 0)
            v = sq_base_value(sqi.sel, p);
        v = iclamp(v + (p == SQP_SHAPE || p == SQP_TO || p == SQP_TIME ? d
                        : p == SQP_RATE ? lfo_rate_step(v, accel(enc, d), d) : accel(enc, d)), 0, pt_max(p));
        sq_post(SQ_AUTO, p, v, 0);
        knob_touch[i] = 0.0f;
        return 1;
    }
    return 0;
}

static void pt_page_go(int d);

/* ---- buttons ------------------------------------------------------------------------------- */
static SMALL int pat_button(int btn, int down)
{
    sq_info(&sqi);
    if (down) {
        /* SEQ + REC (or REC + SEQ): zero-collision toggle into/out of Song Mode (PM_SONG) */
        if ((btn == H1_BTN_REC && (btn_held >> H1_BTN_SEQ & 1u) && btn_fired[H1_BTN_SEQ] != 2) ||
            (btn == H1_BTN_SEQ && (btn_held >> H1_BTN_REC & 1u))) {
            btn_held |= 1u << btn;
            btn_fired[H1_BTN_SEQ] = btn_fired[H1_BTN_REC] = 3;
            seq_tap_ms = 0;
            song_mute_edit = 0;
            if (pt_mode == PM_SONG) {
                pt_set_mode(PM_PLAY, 0);
            } else {
                pt_drop_holds();
                pt_mode = PM_SONG;
                page = PG_HOME;
                pt_strip = 0;
                toast("SONG MODE", 0, 0, 0, -1);
            }
            return 1;
        }
        if ((btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && pt_mode == PM_SONG && !(btn_held >> H1_BTN_EDIT & 1u)) {
            const SqSong *sg = sq_song();
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            if (sg->len > 0)
                sq_post(SQ_SONG, SQG_CUR, iclamp((int)sg->cur + (btn == H1_BTN_OCTUP ? 1 : -1), 0, (int)sg->len - 1), 0);
            return 1;
        }
        /* SEQ + ARP (or ARP + SEQ): zero-collision toggle into/out of Euclidean Sequencer (PM_EUCLID) */
        if ((btn == H1_BTN_ARP && (btn_held >> H1_BTN_SEQ & 1u) && btn_fired[H1_BTN_SEQ] != 2) ||
            (btn == H1_BTN_SEQ && (btn_held >> H1_BTN_ARP & 1u))) {
            btn_held |= 1u << btn;
            btn_fired[H1_BTN_SEQ] = btn_fired[H1_BTN_ARP] = 3;
            seq_tap_ms = 0;
            if (pt_mode == PM_EUCLID)
                pt_set_mode(PM_GRID, 1);
            else
                euc_enter();
            return 1;
        }
        if (btn == H1_BTN_SEQ) {
            pt_chain = 0;
            return 0;
        }
        /* EDIT held during live recording activates Live Erase (keys wipe notes, knobs wipe locks) */
        if (btn == H1_BTN_EDIT && sqi.live) {
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[btn] = 1;
            pt_erase = 1;
            pt_ekeys = 0;
            toast("LIVE ERASE", 0, 0, 0, -1);
            return 1;
        }
        /* Hold trig(s) + tap EDIT toggles clear-lock mode so one hand can turn knobs */
        if (btn == H1_BTN_EDIT && pt_held) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 1;
            pt_edited = pt_held;
            pt_clrlock = !pt_clrlock;
            toast(pt_clrlock ? "CLEAR LOCK: TURN" : "LOCK MODE", 0, 0, 0, -1);
            return 1;
        }
        if (pt_mode == PM_NOTES && (btn == H1_BTN_SEL || btn == H1_BTN_SEQ || btn == H1_BTN_REC)) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            seq_tap_ms = 0;
            pt_nmask = 0;
            pt_mode = PM_GRID;
            toast("NOTES SET", 0, 0, 0, -1);
            return 1;
        }
        if (btn == H1_BTN_SEL && (pt_held || (!pt_drums() && pt_latch >= 0)) && pt_mode == PM_GRID) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            if (pt_drums())
                toast("DRUMS: SELECT", 0, 0, 0, -1);
            else {
                uint16_t m = pt_target_mask();
                pt_drop_holds();
                pt_nmask = m;
                pt_mode = PM_NOTES;
                page = PG_HOME;
                pt_strip = 0;
                toast("PLAY NOTES", 0, 0, 0, -1);
            }
            return 1;
        }
        if (btn == H1_BTN_PLAY && pt_held && pt_mode == PM_GRID && !sqi.playing) {
            int k;
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            pt_edited = pt_held;
            for (k = 0; k < 16; k++)
                if (pt_held >> k & 1u)
                    sq_post(SQ_AUDITION, pt_abs(k), 0, 0);
            return 1;
        }
        /* Live recording: REC + PLAY or PLAY + REC from any mode (drops to PM_PLAY so all 27 keys play) */
        if ((btn == H1_BTN_PLAY && (btn_held & (1u << H1_BTN_REC))) ||
            (btn == H1_BTN_REC && (btn_held & (1u << H1_BTN_PLAY)))) {
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[H1_BTN_PLAY] = btn_fired[H1_BTN_REC] = 3;
            pt_set_mode(PM_PLAY, 0);
            sq_post(SQ_LIVE, 1, 0, 0);
            return 1;
        }
        if (btn == H1_BTN_PLAY) {
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[btn] = 0;
            if (!sqi.playing) {
                eng_post(EV_PLAY, 0);
                btn_fired[btn] = 1;
            }
            return 1;
        }
        if (btn == H1_BTN_SAVE && (btn_held >> H1_BTN_SEQ & 1u) && btn_fired[H1_BTN_SEQ] != 2) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            btn_fired[H1_BTN_SEQ] = 1;
            seq_tap_ms = 0;
            sq_post(SQ_MARK, 0, 0, 0);
            toast("TEMP SAVED", 0, 0, 0, -1);
            return 1;
        }
        if ((btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && pt_held) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            pt_edited = pt_held;
            pt_move(btn == H1_BTN_OCTUP ? 12 : -12);
            return 1;
        }
        if ((btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && pt_mode == PM_GRID) {
            int other = btn == H1_BTN_OCTUP ? H1_BTN_OCTDN : H1_BTN_OCTUP;
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[btn] = 0;                   /* (both held 1s still toggles USB host) */
            if (!(btn_held >> other & 1u))
                pt_page_go(btn == H1_BTN_OCTUP ? 1 : -1);
            return 1;
        }
        return 0;
    }
    /* Key-up */
    if (btn == H1_BTN_EDIT && pt_erase) {
        btn_held &= ~(1u << btn);
        pt_erase = 0;
        pt_ekeys = 0;
        sq_post(SQ_ERASE, SQE_END, 0, 0);
        return 1;
    }
    if (btn_fired[btn])
        return 0;
    if (btn == H1_BTN_PLAY) {
        btn_held &= ~(1u << btn);
        if (sqi.playing)
            eng_post(EV_PLAY, 0);
        return 1;
    }
    if (btn == H1_BTN_REC) {
        btn_held &= ~(1u << btn);
        seq_tap_ms = 0;
        if (sqi.live) {
            sq_post(SQ_LIVE, 0, 0, 0);
        } else {
            pt_set_mode(PM_PLAY, 0);
            sq_post(SQ_LIVE, 2, 0, 0);
            toast(sqi.playing ? "LIVE REC" : "REC ARMED", 0, 0, 0, -1);
        }
        return 1;
    }
    if (btn == H1_BTN_HOME && pt_mode != PM_PLAY) {
        btn_held &= ~(1u << btn);
        if (page != PG_HOME)
            page = PG_HOME;
        else if (pt_mode == PM_NOTES) {
            pt_nmask = 0;
            pt_mode = PM_GRID;
            toast("NOTES SET", 0, 0, 0, -1);
        } else if (pt_mode == PM_GRID && pt_latch >= 0)
            pt_latch = -1;                        /* first HOME unlatches Synth & Drum P-Lock back to Grid */
        else
            pt_set_mode(PM_PLAY, 1);
        return 1;
    }
    if (btn == H1_BTN_EDIT && pt_mode == PM_NOTES && pt_nmask) {
        int k;
        btn_held &= ~(1u << btn);
        for (k = 0; k < 16; k++)
            if (pt_nmask >> k & 1u)
                sq_post(SQ_CLEAR, SQC_STEP, pt_abs(k), 0);
        toast("STEP CLEARED", 0, 0, 0, -1);
        return 1;
    }
    if (btn == H1_BTN_EDIT && pt_mode == PM_SONG) {
        btn_held &= ~(1u << btn);
        if (sq_song()->len == 0) {
            song_mute_edit = 0;
            toast("ADD ROW FIRST", 0, 0, 0, -1);
        } else {
            song_mute_edit ^= 1;
            toast(song_mute_edit ? "MUTE EDIT ON" : "ROW MODE", 0, 0, 0, -1);
        }
        return 1;
    }
    if (btn == H1_BTN_EDIT && pt_mode == PM_EUCLID) {
        btn_held &= ~(1u << btn);
        euc_page ^= 1;
        toast(euc_page ? "EUCLID SPICE" : "EUCLID CORE", 0, 0, 0, -1);
        return 1;
    }
    if (btn == H1_BTN_EDIT && pt_mode == PM_GRID && !pt_held) {
        btn_held &= ~(1u << btn);
        pt_latch = -1;                            /* primary EXIT from Latched P-Lock back to Grid (no TRK/CLICK cycling!) */
        pt_strip = 0;
        page = PG_HOME;
        return 1;
    }
    return 0;
}

/* ---- keys ---------------------------------------------------------------------------------- */
static SMALL void pt_op(int op, int kind, int b)
{
    static const char *const KIND[4] = {"STEP", "PAGE", "TRACK", "PATTERN"};
    if (op == SQ_PASTE) {
        int ck = sq_clip_kind();
        if (ck < 0) {
            toast("CLIP EMPTY", 0, 0, 0, -1);
            return;
        }
        if (ck == SQC_PATTERN && kind == SQC_TRACK) {
            kind = SQC_PATTERN;                  /* Smart Paste: SEQ+BK7 in PM_PLAY pastes full Pattern */
            b = sqi.pat;
        } else if (ck != kind) {
            toast("WRONG CLIP", 0, 0, 0, -1);
            return;
        }
    }
    sq_post(op, kind, b, 0);
    toast(op == SQ_COPY ? "COPY " : op == SQ_PASTE ? "PASTE " : "CLEAR ", 0, 0, 0, -1);
    put_s(toast_s + (op == SQ_COPY ? 5 : 6), KIND[kind]);
}

static SMALL void pt_page_go(int d)
{
    int last = (sqi.len - 1) / 16, p = iclamp(pt_page + d, 0, last);
    if (p == pt_page) {
        toast(d < 0 ? "FIRST PAGE" : "LAST PAGE", 0, 0, 0, -1);
        return;
    }
    pt_page = p;
    pt_follow = !sqi.playing || p == sqi.at / 16;
    pt_drop_holds();
    toast("PAGE ", p + 1, 1, 0, -1);
    put_s(pt_tail(toast_s), p == 0 ? " 1-16" : p == 1 ? " 17-32" : p == 2 ? " 33-48" : " 49-64");
}

static SMALL void pt_tap(void)
{
    int i, n;
    uint32_t span;
    if (pt_ntap && now - pt_tap_ms[0] > 2000u)
        pt_ntap = 0;
    for (i = 3; i > 0; i--)
        pt_tap_ms[i] = pt_tap_ms[i - 1];
    pt_tap_ms[0] = now;
    if (pt_ntap < 4)
        pt_ntap++;
    n = pt_ntap - 1;
    if (n < 1) {
        toast("TAP", 0, 0, 0, -1);
        return;
    }
    span = pt_tap_ms[0] - pt_tap_ms[n];
    if (span)
        set_tempo(iclamp((int)((60000u * (uint32_t)n + span / 2u) / span), 40, 240));
}

static SMALL void pt_pattern_key(int w)
{
    sq_post(SQ_PATTERN, w, pt_chain > 0, 0);
    toast(pt_chain > 0 ? "CHAIN " : sqi.playing && w != sqi.pat ? "NEXT " : "PATTERN ", w + 1, 1, 0, -1);
    pt_chain++;
}

/* 1: the sequencer consumed the key (it plays no note) */
static SMALL int pat_key(int key, int down)
{
    int w, b, edit = (btn_held >> H1_BTN_EDIT) & 1u, seq_held = (btn_held >> H1_BTN_SEQ) & 1u;
    for (w = 0; w < 16 && WHITE_KEY[w] != key; w++)
        ;
    for (b = 0; b < 11 && BLACK_KEY[b] != key; b++)
        ;
    sq_info(&sqi);
    if (!down) {
        if (pt_ekeys >> key & 1u) {
            pt_ekeys &= ~(1u << key);
            sq_post(SQ_ERASE, SQE_NOTE_OFF, pt_enote[key], 0);
            return 1;
        }
        if (b < 11 && (pt_seq_bk >> b & 1u)) {
            pt_seq_bk &= (uint16_t)~(1u << b);
            if (b == SF_FILL)
                sq_post(SQ_FILL, 0, 0, 0);
            return 1;
        }
        if (b < 11 && pt_mode == PM_GRID && !sqi.live)
            return 1;
        if (w < 16 && (pt_down >> w & 1u)) {
            pt_down &= (uint16_t)~(1u << w);
            if (pt_held >> w & 1u) {
                if (!(pt_fresh >> w & 1u) && !(pt_edited >> w & 1u) && now - pt_ms[w] < PT_TAP_MS) {
                    if (pt_drums()) {
                        if (pt_abs(w) == pt_latch_was)
                            pt_latch = -1;        /* tapping the already-latched drum step exits P-Lock menu */
                        else if (pt_has >> w & 1u) {
                            if (pt_latch_was < 0)
                                pt_lpage = 0;
                            pt_latch = pt_abs(w); /* tapping an entered drum step opens/switches Latched P-Lock */
                            pt_rat_drum = pt_step_drum(sq_step(sqi.sel, pt_latch));
                        }
                    } else if (pt_abs(w) == pt_latch_was) {
                        sq_post(SQ_TOGGLE, pt_abs(w), 0, 0);
                        pt_latch = -1;
                    }
                }
                pt_held &= (uint16_t)~(1u << w);
                pt_fresh &= (uint16_t)~(1u << w);
                pt_edited &= (uint16_t)~(1u << w);
                if (!pt_held)
                    pt_clrlock = 0;
            }
            return 1;
        }
        return 0;
    }
    /* Live Erase: EDIT held during live recording wipes played notes/drums */
    if (sqi.live && pt_erase) {
        int note = key_note_of(key);
        pt_ekeys |= 1u << key;
        pt_enote[key] = (uint8_t)note;
        sq_post(SQ_ERASE, SQE_NOTE_ON, note, 0);
        return 1;
    }
    /* SEQ held in PLAY, GRID, or Live Rec: uniform sequencer functions across melodic and drum tracks */
    if (seq_held && btn_fired[H1_BTN_SEQ] != 2 && pt_mode != PM_NOTES) {
        btn_fired[H1_BTN_SEQ] = 1;
        seq_tap_ms = 0;
        if (b < 11) {
            pt_seq_bk |= (uint16_t)(1u << b);
            if (pt_mode == PM_GRID && pt_held) {
                int k;
                if (b == SF_COPY || b == SF_PASTE || b == SF_CLEAR) {
                    int op = b == SF_COPY ? SQ_COPY : b == SF_PASTE ? SQ_PASTE : SQ_CLEAR;
                    for (k = 0; k < 16; k++)
                        if (pt_held >> k & 1u)
                            pt_op(op, SQC_STEP, pt_abs(k));
                    pt_edited = pt_held;
                } else if (b == SF_NOTE) {
                    if (pt_drums())
                        toast("DRUMS: BLACK KEYS", 0, 0, 0, -1);
                    else {
                        uint16_t m = pt_held;
                        pt_drop_holds();
                        pt_nmask = m;
                        pt_mode = PM_NOTES;
                        page = PG_HOME;
                        pt_strip = 0;
                        toast("PLAY NOTES", 0, 0, 0, -1);
                    }
                }
            } else if (b < SQ_PATTERNS) {
                pt_pattern_key(b);
            } else if (b == SF_FILL) {
                sq_post(SQ_FILL, 1, 0, 0);
                toast("FILL", 0, 0, 0, -1);
            } else if (b == SF_TAP) {
                pt_tap();
            } else if (b == SF_COPY || b == SF_PASTE || b == SF_CLEAR) {
                int op = b == SF_COPY ? SQ_COPY : b == SF_PASTE ? SQ_PASTE : SQ_CLEAR;
                if (edit) {
                    btn_fired[H1_BTN_EDIT] = 1;
                    pt_op(op, SQC_PATTERN, sqi.pat);
                } else if (pt_mode == PM_PLAY || pt_strip > 0)
                    pt_op(op, SQC_TRACK, sqi.sel);
                else
                    pt_op(op, SQC_PAGE, pt_page);
            } else if (b == SF_NOTE && pt_mode == PM_GRID) {
                pt_set_mode(PM_PLAY, 1);
            }
            return 1;
        }
        if (w < sq_tracks_active())
            sq_post(SQ_SELECT, w, 0, 0);
        return 1;
    }
    /* Live Rec and Note Entry: all 27 keys are a chromatic keyboard */
    if (sqi.live == 1 || (sqi.live == 2 && pt_mode != PM_GRID) || pt_mode == PM_NOTES) {
        if (pt_mode == PM_NOTES && b == SF_NOTE && edit) {
            btn_fired[H1_BTN_EDIT] = 1;
            pt_nmask = 0;
            pt_mode = PM_GRID;
            toast("NOTES SET", 0, 0, 0, -1);
            return 1;
        }
        return 0;
    }
    /* PM_PLAY: all 27 keys play */
    if (pt_mode == PM_PLAY)
        return 0;
    /* PM_SONG: W1..16 select/queue/add rows (or toggle track mutes when EDIT held/locked); BK1..10 edit row */
    if (pt_mode == PM_SONG) {
        const SqSong *sg = sq_song();
        if (edit || song_mute_edit) {
            if (edit)
                btn_fired[H1_BTN_EDIT] = 1;
            if (w < sq_tracks_active()) {
                sq_post(SQ_SONG, SQG_MUTE, w, 0);
                return 1;
            }
            if (w == 15) {
                sq_post(SQ_SONG, SQG_MUTE_ALL, 0, 0);
                toast("ALL UNMUTED", 0, 0, 0, -1);
                return 1;
            }
            return 1;
        }
        if (b < 11) {
            if (b < 4) {
                sq_post(SQ_SONG, SQG_PAT, b, 0);
            } else if (b == 4) {                  /* BK5: +ADD */
                sq_post(SQ_SONG, SQG_ADD, 0, 0);
                toast("ROW ADDED", 0, 0, 0, -1);
            } else if (b == 5) {                  /* BK6: COPY */
                sq_post(SQ_SONG, SQG_COPY, 0, 0);
                toast("ROW COPIED", 0, 0, 0, -1);
            } else if (b == 6) {                  /* BK7: PASTE */
                sq_post(SQ_SONG, SQG_PASTE, 0, 0);
                toast("ROW PASTED", 0, 0, 0, -1);
            } else if (b == 7) {                  /* BK8: DEL */
                if (sg->len <= 1) song_mute_edit = 0;
                sq_post(SQ_SONG, SQG_DEL, 0, 0);
                toast("ROW DELETED", 0, 0, 0, -1);
            } else if (b == 8) {                  /* BK9: SONG <-> ROW loop */
                sq_post(SQ_SONG, SQG_MODE, sg->mode == SQ_SONG_LOOP_ROW ? SQ_SONG_PLAY : SQ_SONG_LOOP_ROW, 0);
                toast(sg->mode == SQ_SONG_LOOP_ROW ? "SONG MODE" : "LOOP ROW", 0, 0, 0, -1);
            } else if (b == 9 && sg->len > 0) {   /* BK10: cycle FILL */
                int nf = (sg->row[sg->cur].flags + 1) % 3;
                sq_post(SQ_SONG, SQG_FILL, nf, 0);
                toast(nf == 1 ? "FILL LAST" : nf == 2 ? "FILL ALL" : "FILL OFF", 0, 0, 0, -1);
            }
            return 1;
        }
        if (w < 16) {
            if (w < sg->len) {
                if (sqi.playing && sg->mode == SQ_SONG_PLAY) {
                    char msg[16], *d;
                    sq_post(SQ_SONG, SQG_QUEUE, w, 0);
                    d = put_s(msg, "QUEUE ROW ");
                    if (w < 9) d = put_s(d, "0");
                    put_i(d, w + 1);
                    toast(msg, 0, 0, 0, -1);
                } else {
                    sq_post(SQ_SONG, SQG_CUR, w, 0);
                }
            } else if (sg->len < SQ_SONG_ROWS) {
                sq_post(SQ_SONG, SQG_ADD, 0, 0);
                toast("ROW ADDED", 0, 0, 0, -1);
            }
            return 1;
        }
        return 1;
    }
    /* PM_EUCLID: synth tracks play chromatic keys into live note pool; drum tracks pick lane (BK) or rotation (W) */
    if (pt_mode == PM_EUCLID) {
        if (!pt_drums())
            return 0;
        if (b < 11) {
            pt_drum_pick(DRUM_OF[b]);
            return 1;
        }
        if (w < 16) {
            EucState *e = euc_ensure(sqi.sel);
            int len = e->len > 0 ? (int)e->len : 1;
            e->rot = (uint8_t)(w % len);
            euc_apply();
            return 1;
        }
        return 1;
    }
    /* Non-lockable settings pages (KEYS, ARP, GLO, SEQ, MIDI, SETUP, PLAY): keys play to audition */
    if (page != PG_HOME && pt_param(page, 0) < 0)
        return 0;
    /* PM_GRID: black keys select drum lanes (or P-lock pages when latched!) */
    if (b < 11) {
        if (pt_drums()) {
            if (pt_latch >= 0) {
                /* Inside Drum Latched P-Lock Menu: BK1..BK8 latch P-Lock page, BK9 cycles drum on RATCHET, BK10 auditions, BK11 clears & exits */
                if (b < 8) {
                    pt_lpage = b;
                    if (b == 7)
                        pt_rat_drum = pt_rat_target(pt_latch);
                } else if (b == 8 && pt_lpage == 7) {
                    int rdr;
                    pt_rat_cycle(pt_latch, 1);
                    rdr = pt_rat_target(pt_latch);
                    toast(rdr >= 0 ? DRUM_NAME[rdr] : "NO DRUM", 0, 0, " RATCHET", -1);
                } else if (b == 9 && !sqi.playing) {
                    sq_post(SQ_AUDITION, pt_latch, 0, 0);
                } else if (b == 10) {
                    sq_post(SQ_DRUM, pt_latch, pt_drum, 0);
                    pt_latch = -1;
                    toast("STEP CLEARED", 0, 0, 0, -1);
                }
            } else {
                int dr = DRUM_OF[b];
                if (edit) {
                    btn_fired[H1_BTN_EDIT] = 1;
                    sq_post(SQ_DRUM_MUTE, dr, 0, 0);
                    toast(DRUM_NAME[dr], 0, 0, 0, -1);
                    put_s(pt_tail(toast_s), sq_drum_mutes(sqi.sel) >> dr & 1 ? " ON" : " MUTED");
                } else {
                    if (pt_held)
                        pt_edited = pt_held;
                    pt_drum_pick(dr);
                }
            }
        } else {
            if (b < 8) {
                if (pt_latch >= 0) {
                    if (b == 6 && pt_lpage == 6) {
                        uint16_t m = pt_target_mask();
                        pt_drop_holds();
                        pt_nmask = m;
                        pt_mode = PM_NOTES;
                        page = PG_HOME;
                        toast("PLAY NOTES", 0, 0, 0, -1);
                    } else
                        pt_lpage = b;
                }
            } else if (b == 8) {                 /* BK9: COPY latched step (or page) */
                if (pt_latch >= 0) { sq_post(SQ_COPY, SQC_STEP, pt_latch, 0); toast("STEP COPIED", 0, 0, 0, -1); }
                else { sq_post(SQ_COPY, SQC_PAGE, pt_page, 0); toast("PAGE COPIED", 0, 0, 0, -1); }
            } else if (b == 9) {                 /* BK10: PASTE into latched step (or page) */
                if (pt_latch >= 0) { sq_post(SQ_PASTE, SQC_STEP, pt_latch, 0); toast("STEP PASTED", 0, 0, 0, -1); }
                else { sq_post(SQ_PASTE, SQC_PAGE, pt_page, 0); toast("PAGE PASTED", 0, 0, 0, -1); }
            } else if (b == 10) {                /* BK11: CLEAR latched step (or EDIT: clear locks) */
                if (pt_latch >= 0) {
                    if (edit) {
                        int p;
                        btn_fired[H1_BTN_EDIT] = 1;
                        for (p = 0; p < SQP_N; p++)
                            if (sq_lock_get(sqi.sel, pt_latch, p) >= 0)
                                sq_post(SQ_DEL_LOCK, pt_latch, p, 0);
                        toast("LOCKS CLEARED", 0, 0, 0, -1);
                    } else {
                        sq_post(SQ_CLEAR, SQC_STEP, pt_latch, 0);
                        pt_latch = -1;
                        toast("STEP CLEARED", 0, 0, 0, -1);
                    }
                } else if (edit) {
                    btn_fired[H1_BTN_EDIT] = 1;
                    sq_post(SQ_CLEAR, SQC_PAGE, pt_page, 0);
                    toast("PAGE CLEARED", 0, 0, 0, -1);
                } else {
                    toast("EDIT+BK11: CLR PAGE", 0, 0, 0, -1);
                }
            }
        }
        return 1;
    }
    pt_down |= (uint16_t)(1u << w);
    if (pt_abs(w) >= sqi.len)
        toast("PAST END", 0, 0, 0, -1);
    else if (edit) {
        btn_fired[H1_BTN_EDIT] = 1;
        if (pt_drums()) {
            const SqStep *q = sq_step(sqi.sel, pt_abs(w));
            if ((q->flags & SQF_TRIG) && (sq_drum_bits(q) >> pt_drum & 1)) {
                sq_post(SQ_DRUM, pt_abs(w), pt_drum, 0);
                if (pt_latch == pt_abs(w))
                    pt_latch = -1;
            } else
                sq_post(SQ_LOCKTRIG, pt_abs(w), 0, 0);
        } else {
            sq_post(SQ_LOCKTRIG, pt_abs(w), 0, 0);
            pt_latch = pt_abs(w);
        }
    } else {
        pt_held |= (uint16_t)(1u << w);
        pt_ms[w] = now;
        pt_has &= (uint16_t)~(1u << w);
        if (pt_drums()) {
            const SqStep *q = sq_step(sqi.sel, pt_abs(w));
            pt_latch_was = pt_latch;
            if (((q->flags & SQF_TRIG) && (sq_drum_bits(q) >> pt_drum & 1)) || (q->flags & SQF_LOCK))
                pt_has |= (uint16_t)(1u << w);
            else if (pt_latch < 0) {
                pt_fresh |= (uint16_t)(1u << w);
                sq_post(SQ_DRUM, pt_abs(w), pt_drum, 1);
            } else {
                pt_fresh |= (uint16_t)(1u << w);  /* in P-lock menu, tapping empty step doesn't accidentally place */
                toast("EMPTY STEP", 0, 0, 0, -1);
            }
        } else {
            pt_latch_was = pt_latch;
            pt_latch = pt_abs(w);
            if (!sq_step_used(sqi.sel, pt_abs(w))) {
                pt_fresh |= (uint16_t)(1u << w);
                sq_post(SQ_TOGGLE, pt_abs(w), 0, 0);
            }
        }
    }
    return 1;
}

/* Note entry: notes played together form one chord on the targeted step(s), or feed PM_EUCLID live pool */
static SMALL void pt_entry(int key, int note)
{
    int k, first = 1;
    if (pt_mode == PM_EUCLID && !pt_drums() && page == PG_HOME) {
        EucState *e = euc_ensure(sqi.sel);
        int held_other = 0;
        if (key >= 0) {
            for (k = 0; k < H1_NKEYS; k++)
                if (k != key && key_down[k])
                    held_other = 1;
        }
        if (!euc_live_seq || (!held_other && (now - euc_last_note_ms) >= 1200u)) {
            e->pool_n = 0;
            euc_live_seq = 1;
        }
        if (e->pool_n < 16)
            e->pool[e->pool_n++] = (uint8_t)(note & 127);
        euc_last_note_ms = now;
        euc_apply();
        return;
    }
    if (pt_mode != PM_NOTES || !pt_nmask || page != PG_HOME)
        return;
    if (key >= 0) {
        for (k = 0; k < H1_NKEYS; k++)
            if (k != key && key_down[k])
                first = 0;
    }
    for (k = 0; k < 16; k++)
        if (pt_nmask >> k & 1u)
            sq_post(SQ_STEP_NOTE, pt_abs(k), note, first);
}

/* External MIDI CC 20-23: honors held trig P-locks, Live Erase, and Live Rec automation */
static SMALL int pat_midi_cc(int i, int v)
{
    sq_info(&sqi);
    if (pt_held && pt_mode == PM_GRID && page == PG_HOME && !pt_strip) {
        int s = pt_first(), edit = (btn_held >> H1_BTN_EDIT) & 1u;
        if (s >= 0) {
            pt_edited = pt_held;
            pt_lock(SQP_K1 + i, iclamp(v, 0, 100) - pt_value(s, SQP_K1 + i), edit || pt_clrlock);
            return 1;
        }
    }
    if (sqi.live == 1 && pt_erase) {
        sq_post(SQ_ERASE, SQE_PARAM, SQP_K1 + i, 0);
        knob_touch[i] = 0.0f;
        return 1;
    }
    if (sqi.live == 1) {
        sq_post(SQ_AUTO, SQP_K1 + i, iclamp(v, 0, 100), 0);
        knob_touch[i] = 0.0f;
        return 1;
    }
    return 0;
}

/* ---- key LEDs ------------------------------------------------------------------------------ */
static SMALL int pat_key_leds(uint32_t *out)
{
    uint32_t m = 0;
    int i, slow = fractf(tsec * 2.2f) < 0.6f, fast = fractf(tsec * 6.0f) < 0.5f;
    if (!sqi.live && (btn_held >> H1_BTN_SEQ & 1u) && btn_fired[H1_BTN_SEQ] != 2) {
        int nt = sq_tracks_active();
        for (i = 0; i < nt; i++)
            if (i == sqi.sel ? slow : sq_track_used(i))
                m |= 1u << WHITE_KEY[i];
        for (i = 0; i < SQ_PATTERNS; i++)
            if (i == sqi.pat ? slow : i == sqi.queued ? fast : sq_pattern_used(i))
                m |= 1u << BLACK_KEY[i];
        if (pt_mode == PM_GRID)
            for (i = 4; i < 11; i++)
                if (pt_seq_bk >> i & 1u)
                    m |= 1u << BLACK_KEY[i];
        *out = m;
        return 1;
    }
    if (pt_mode == PM_NOTES && pt_nmask) {
        int k, j;
        const SqStep *q;
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        q = sq_step(sqi.sel, pt_abs(k));
        if (q->flags & SQF_TRIG)
            for (i = 0; i < H1_NKEYS; i++) {
                int kn = key_note_of(i) + 1;
                for (j = 0; j < SQ_NOTES; j++)
                    if (q->note[j] == kn)
                        m |= 1u << i;
            }
        *out = m;
        return 1;
    }
    if (pt_mode == PM_SONG) {
        const SqSong *sg = sq_song();
        int prow = 0, prep = 0, pq = -1;
        sq_song_state(&prow, &prep, &pq);
        if (song_mute_edit || (btn_held >> H1_BTN_EDIT & 1u)) {
            int nt = sq_tracks_active();
            uint8_t mut = sg->len > 0 ? sg->row[sg->cur].mute : 0;
            for (i = 0; i < nt; i++)
                if (!((mut >> i) & 1))
                    m |= 1u << WHITE_KEY[i];
        } else {
            for (i = 0; i < sg->len && i < 16; i++) {
                int on = 1;
                if (i == pq) on = fast;
                else if (i == sg->cur) on = slow;
                else if (sqi.playing && sg->mode != SQ_SONG_OFF && i == prow) on = fast;
                if (on) m |= 1u << WHITE_KEY[i];
            }
            if (sg->len > 0)
                m |= 1u << BLACK_KEY[sg->row[sg->cur].pat & 3];
        }
        *out = m;
        return 1;
    }
    if (pt_mode != PM_GRID || sqi.live == 1 || (sqi.live == 2 && pt_mode != PM_GRID) || sqi.steprec ||
        (page != PG_HOME && pt_param(page, 0) < 0))
        return 0;
    for (i = 0; i < 16; i++) {
        int s = pt_abs(i), f, on;
        if (s >= sqi.len)
            continue;
        f = sq_step(sqi.sel, s)->flags;
        on = (f & SQF_TRIG) || ((f & SQF_LOCK) && slow);
        if (pt_drums())
            on = ((f & SQF_TRIG) && (sq_drum_bits(sq_step(sqi.sel, s)) >> pt_drum & 1)) || ((f & SQF_LOCK) && slow);
        if ((pt_held >> i & 1u) || pt_latch == s)
            on = fast;
        if (sqi.playing && s == sqi.at)
            on = !on;
        if (on)
            m |= 1u << WHITE_KEY[i];
    }
    if (pt_drums()) {
        if (pt_latch >= 0) {
            if (pt_lpage >= 0 && pt_lpage < 8)
                m |= 1u << BLACK_KEY[pt_lpage];
        } else {
            int muted = (sq_drum_mutes(sqi.sel) >> pt_drum) & 1;
            for (i = 0; i < 11; i++)
                if (DRUM_OF[i] == pt_drum && (!muted || slow))
                    m |= 1u << BLACK_KEY[i];
        }
    } else if (pt_latch >= 0 && pt_lpage >= 0 && pt_lpage < 8) {
        m |= 1u << BLACK_KEY[pt_lpage];
    }
    *out = m;
    return 1;
}

/* ---- 240x240 Elektron-style screen (the 16 white keys + LEDs are the step grid) ---------------- */
static SMALL void pt_note_name(int n, char *out)
{
    out = put_s(out, O_ROOT[n % 12]);
    put_i(out, n / 12 - 1);
}

static SMALL int pt_held_count(void)
{
    int k, n = 0;
    for (k = 0; k < 16; k++)
        n += (pt_held >> k & 1u);
    return n;
}

static SMALL void draw_big_notes(int step)
{
    static const char *const NL[4] = {"N1", "N2", "N3", "N4"};
    static const uint8_t BK_AFTER[15] = {1, 1, 1, 0, 1, 1, 0, 1, 1, 1, 0, 1, 1, 0, 1}; /* F..G 16 whites */
    const SqStep *q = sq_step(sqi.sel, step);
    int j, base = 53 + st.octave * 12;
    uint32_t km = 0;
    char buf[12];
    for (j = 0; j < SQ_NOTES; j++) {
        f32 cx = 30.0f + (f32)j * 60.0f;
        int has = (q->flags & SQF_TRIG) && q->note[j] && q->note[j] <= 128;
        if (has) {
            int n = q->note[j] - 1;
            pt_note_name(n, buf);
            if (n >= base && n < base + H1_NKEYS)
                km |= 1u << (n - base);
        } else
            put_s(buf, "-");
        fit_text(cx, 74.0f, buf, 22.0f, 54.0f, has ? 1.0f : 0.45f);
        fit_text(cx, 196.0f, NL[j], 10.0f, 50.0f, 0.75f);
        g_line(cx - 5.0f, 214.0f, cx + 5.0f, 214.0f, 2.0f, has ? 1.0f : 0.35f);
    }
    /* Crisp 27-key vector chord silhouette matching hardware key LEDs (y=118..172) */
    for (j = 0; j < 16; j++) {
        f32 wx = 12.0f + (f32)j * 13.5f;
        int lit = (km >> WHITE_KEY[j]) & 1u;
        g_rect(wx, 128.0f, 11.5f, 44.0f, lit ? 0.95f : 0.16f);
        if (lit) {
            g_mode(G_PAINT);
            g_disc(wx + 5.75f, 162.0f, 2.2f, 0.0f);
            g_mode(G_MAX);
        }
    }
    {
        int bi = 0;
        for (j = 0; j < 15; j++)
            if (BK_AFTER[j] && bi < 11) {
                f32 bx = 12.0f + (f32)j * 13.5f + 8.5f;
                int lit = (km >> BLACK_KEY[bi]) & 1u;
                g_mode(G_PAINT);
                g_rect(bx - 1.0f, 118.0f, 10.0f, 28.0f, 0.0f);
                g_mode(G_MAX);
                g_rect(bx, 118.0f, 8.0f, 26.0f, lit ? 1.0f : 0.28f);
                bi++;
            }
    }
}

static SMALL void mix_pan_text(int pan, char *out);

/* Native draw_page()-grade column for Drum Step Seq: full-screen stretch (y=68..214),
 * PK_ENUM step dashes, vertical bipolar (PAN), and clear P-lock focus + inverted label pills. */
static SMALL void pt_drum_col(int i, const char *name, const char *value, f32 frac, int mode, int n_enum,
                              int locked, int step_held)
{
    f32 cx = 30.0f + (f32)i * 60.0f, top = 68.0f, bot = 158.0f, h = bot - top;
    f32 col_a = step_held ? (locked ? 1.0f : 0.50f) : 0.88f;
    int j;
    g_dim(col_a);
    if (locked)
        g_disc(cx, 60.0f, 2.5f, 1.0f);
    if (mode == 2) {                             /* PK_ENUM: horizontal dashes, chosen wide */
        int n = imax(2, n_enum);
        f32 gap = h / (f32)(n - 1), sel = bot - sat(frac) * h;
        for (j = 0; j < n; j++) {
            f32 y = bot - (f32)j * gap;
            g_line(cx - 5.0f, y, cx + 5.0f, y, 2.0f, 0.4f);
        }
        g_line(cx - 15.0f, sel, cx + 15.0f, sel, 5.0f, 1.0f);
    } else if (mode == 1) {                      /* bipolar vertical (like TUNE on PG_GLOBAL) */
        f32 mid = (top + bot) * 0.5f, y = bot - sat(frac) * h;
        g_line(cx, top, cx, bot, 2.0f, 0.3f);
        g_line(cx - 9.0f, mid, cx + 9.0f, mid, 2.0f, 0.5f);
        g_line(cx, mid, cx, y, 9.0f, 1.0f);
        g_line(cx - 13.0f, y, cx + 13.0f, y, 3.0f, 1.0f);
    } else {                                     /* unipolar fill */
        f32 y = bot - sat(frac) * h;
        g_line(cx, top, cx, bot, 2.0f, 0.3f);
        g_line(cx, bot, cx, y, 9.0f, 1.0f);
        g_line(cx - 13.0f, y, cx + 13.0f, y, 3.0f, 1.0f);
    }
    fit_text(cx, 172.0f, value, 16.0f, 52.0f, 1.0f);
    if (locked) {
        f32 lw = minf(g_text_w(name, 10.0f), 48.0f);
        g_rect(cx - lw * 0.5f - 4.0f, 195.0f, lw + 8.0f, 13.0f, 1.0f);
        g_mode(G_PAINT);
        fit_text(cx, 196.0f, name, 10.0f, 48.0f, 0.0f);
        g_mode(G_MAX);
    } else {
        fit_text(cx, 196.0f, name, 10.0f, 50.0f, 0.75f);
    }
    g_line(cx - 5.0f, 214.0f, cx + 5.0f, 214.0f, 2.0f, locked ? 1.0f : 0.35f);
    g_dim(1.0f);
}

static SMALL void draw_drum_columns(void)
{
    const SqTrack *tk = &sq_pattern()->trk[sqi.sel];
    int s = pt_first(), i;
    char buf[24];
    if (pt_strip && s < 0) {
        if (pt_strip == 1) {
            put_i(buf, tk->len);
            pt_drum_col(0, "TRK LEN", buf, (f32)(tk->len - 1) / 63.0f, 0, 0, 0, 0);
            pt_drum_col(1, "SPEED", sq_speed_name(tk->speed), (f32)tk->speed / (f32)(SQ_NSPEED - 1), 2, SQ_NSPEED, 0, 0);
            pt_drum_col(2, "METER", O_METER[st.seq[2] < 5 ? st.seq[2] : 0], (f32)(st.seq[2] < 5 ? st.seq[2] : 0) * 0.25f, 2, 5, 0, 0);
            put_i(buf, sq_pattern()->mlen);
            pt_drum_col(3, "MASTER", buf, (f32)(sq_pattern()->mlen - 1) / 63.0f, 0, 0, 0, 0);
        } else {
            pt_drum_col(0, "CLICK", O_CLICK[st.seq[5] < 3 ? st.seq[5] : 0], (f32)(st.seq[5] < 3 ? st.seq[5] : 0) * 0.5f, 2, 3, 0, 0);
            put_i(buf, st.glo[1]);
            pt_drum_col(1, "SWING", buf, (f32)st.glo[1] * 0.01f, 0, 0, 0, 0);
            pt_drum_col(2, "QUANT", O_QUANT[st.seq[3] < 3 ? st.seq[3] : 0], (f32)(st.seq[3] < 3 ? st.seq[3] : 0) * 0.5f, 2, 3, 0, 0);
            put_i(buf, st.glo[0]);
            pt_drum_col(3, "TEMPO", buf, (f32)(st.glo[0] - 40) / 200.0f, 0, 0, 0, 0);
        }
        return;
    }
    if (pt_strip) {
        const SqStep *q = sq_step(sqi.sel, s);
        if (pt_strip == 1) {
            int dr = pt_step_drum(q), row = 0;
            if (dr >= 0) {
                for (row = 0; row < SQ_DRUMS && DRUM_OF[row] != dr; row++)
                    ;
            }
            put_s(buf, dr >= 0 ? DRUM_SHORT[dr] : "-");
            pt_drum_col(0, "DRUM", buf, (f32)row / (f32)(SQ_DRUMS - 1), 2, 7, 0, 0);
            put_i(buf, q->vel);
            pt_drum_col(1, "VEL", buf, (f32)q->vel / 127.0f, 0, 0, q->vel != 100, 0);
            put_i(buf, q->len / 4);
            if (q->len % 4) {
                static const char *const F[4] = {"", ".25", ".5", ".75"};
                put_s(pt_tail(buf), F[q->len % 4]);
            }
            pt_drum_col(2, "GATE", buf, minf((f32)q->len / 64.0f, 1.0f), 0, 0, 0, 0);
            sq_cond_name(q->cond, buf);
            pt_drum_col(3, "COND", buf, minf((f32)q->cond / 48.0f, 1.0f), 2, 7, q->cond != 0, 0);
        } else {
            pt_drum_col(0, "RETRIG", sq_retrig_name(q->retrig), (f32)q->retrig / 7.0f, 2, 7, q->retrig != 0, 0);
            pt_drum_col(1, "SLIDE", q->flags & SQF_SLIDE ? "ON" : "OFF", q->flags & SQF_SLIDE ? 1.0f : 0.0f, 2, 2, (q->flags & SQF_SLIDE) != 0, 0);
            i = pt_value(s, SQP_LEVEL);
            put_i(buf, i);
            pt_drum_col(2, "LEVEL", buf, (f32)i * 0.01f, 0, 0, sq_lock_get(sqi.sel, s, SQP_LEVEL) >= 0, 1);
            i = pt_value(s, SQP_PAN);
            mix_pan_text(i, buf);
            pt_drum_col(3, "PAN", buf, (f32)i * 0.01f, 1, 0, sq_lock_get(sqi.sel, s, SQP_PAN) >= 0, 1);
        }
        return;
    }
    for (i = 0; i < 4; i++) {
        int v = s >= 0 ? pt_value(s, i) : sq_auto_value(i) >= 0 ? sq_auto_value(i) : KNOBS_NOW(st.inst)[i];
        int snd = s >= 0 ? sq_lock_get(sqi.sel, s, SQP_SOUND) : -1;
        int lk = s >= 0 && sq_lock_get(sqi.sel, s, i) >= 0;
        put_i(buf, v);
        pt_drum_col(i, insts[snd >= 0 ? PART_INST(snd) : st.inst]->knob[i], buf,
                    (f32)v * 0.01f, 0, 0, lk, s >= 0);
    }
}

static SMALL void draw_synth_columns(int s)
{
    const SqTrack *tk = &sq_pattern()->trk[sqi.sel];
    int dr = pt_drums();
    int i, lp = s >= 0 ? (pt_held ? pt_strip : (dr && pt_lpage == 6 ? 7 : dr && pt_lpage == 7 ? 8 : pt_lpage)) : -1;
    char buf[24];
    if (s < 0) {
        if (pt_strip == 1) {
            put_i(buf, tk->len);
            pt_drum_col(0, "TRK LEN", buf, (f32)(tk->len - 1) / 63.0f, 0, 0, 0, 0);
            pt_drum_col(1, "SPEED", sq_speed_name(tk->speed), (f32)tk->speed / (f32)(SQ_NSPEED - 1), 2, SQ_NSPEED, 0, 0);
            pt_drum_col(2, "METER", O_METER[st.seq[2] < 5 ? st.seq[2] : 0], (f32)(st.seq[2] < 5 ? st.seq[2] : 0) * 0.25f, 2, 5, 0, 0);
            put_i(buf, sq_pattern()->mlen);
            pt_drum_col(3, "MASTER", buf, (f32)(sq_pattern()->mlen - 1) / 63.0f, 0, 0, 0, 0);
        } else if (pt_strip == 2) {
            pt_drum_col(0, "CLICK", O_CLICK[st.seq[5] < 3 ? st.seq[5] : 0], (f32)(st.seq[5] < 3 ? st.seq[5] : 0) * 0.5f, 2, 3, 0, 0);
            put_i(buf, st.glo[1]);
            pt_drum_col(1, "SWING", buf, (f32)st.glo[1] * 0.01f, 0, 0, 0, 0);
            pt_drum_col(2, "QUANT", O_QUANT[st.seq[3] < 3 ? st.seq[3] : 0], (f32)(st.seq[3] < 3 ? st.seq[3] : 0) * 0.5f, 2, 3, 0, 0);
            put_i(buf, st.glo[0]);
            pt_drum_col(3, "TEMPO", buf, (f32)(st.glo[0] - 40) / 200.0f, 0, 0, 0, 0);
        } else {
            for (i = 0; i < 4; i++) {
                int v = sq_auto_value(i) >= 0 ? sq_auto_value(i) : KNOBS_NOW(st.inst)[i];
                put_i(buf, v);
                pt_drum_col(i, insts[st.inst]->knob[i], buf, (f32)v * 0.01f, 0, 0, 0, 0);
            }
        }
        return;
    }
    if (lp == 6) {
        draw_big_notes(s);
        return;
    }
    if (lp == 1) {                               /* TRIG 1 */
        const SqStep *q = sq_step(sqi.sel, s);
        if (pt_drums()) {
            int dr = pt_step_drum(q), row = 0;
            if (dr >= 0) {
                for (row = 0; row < SQ_DRUMS && DRUM_OF[row] != dr; row++)
                    ;
            }
            put_s(buf, dr >= 0 ? DRUM_SHORT[dr] : "-");
            pt_drum_col(0, "DRUM", buf, (f32)row / (f32)(SQ_DRUMS - 1), 2, 7, 0, 0);
        } else {
            if (q->note[0] && q->note[0] <= 128) pt_note_name(q->note[0] - 1, buf);
            else put_s(buf, "-");
            pt_drum_col(0, "NOTE", buf, q->note[0] ? (f32)(q->note[0] % 12) / 11.0f : 0.0f, 2, 7, 0, 0);
        }
        put_i(buf, q->vel);
        pt_drum_col(1, "VEL", buf, (f32)q->vel / 127.0f, 0, 0, q->vel != 100, 0);
        put_i(buf, q->len / 4);
        if (q->len % 4) {
            static const char *const F[4] = {"", ".25", ".5", ".75"};
            put_s(pt_tail(buf), F[q->len % 4]);
        }
        pt_drum_col(2, "GATE", buf, minf((f32)q->len / 64.0f, 1.0f), 0, 0, 0, 0);
        sq_cond_name(q->cond, buf);
        pt_drum_col(3, "COND", buf, minf((f32)q->cond / 48.0f, 1.0f), 2, 7, q->cond != 0, 0);
    } else if (lp == 2) {                        /* TRIG 2 */
        const SqStep *q = sq_step(sqi.sel, s);
        pt_drum_col(0, "RETRIG", sq_retrig_name(q->retrig), (f32)q->retrig / 7.0f, 2, 7, q->retrig != 0, 0);
        pt_drum_col(1, "SLIDE", q->flags & SQF_SLIDE ? "ON" : "OFF", q->flags & SQF_SLIDE ? 1.0f : 0.0f, 2, 2, (q->flags & SQF_SLIDE) != 0, 0);
        i = pt_value(s, SQP_LEVEL);
        put_i(buf, i);
        pt_drum_col(2, "LEVEL", buf, (f32)i * 0.01f, 0, 0, sq_lock_get(sqi.sel, s, SQP_LEVEL) >= 0, 1);
        i = pt_value(s, SQP_PAN);
        mix_pan_text(i, buf);
        pt_drum_col(3, "PAN", buf, (f32)i * 0.01f, 1, 0, sq_lock_get(sqi.sel, s, SQP_PAN) >= 0, 1);
    } else if (lp >= 3 && lp <= 5) {             /* ENV / LFO / FX P-lock pages */
        int pg = lp == 3 ? PG_ENV : lp == 4 ? PG_LFO : PG_FX;
        for (i = 0; i < 4; i++) {
            const ParamDef *pd = page_param(pg, i);
            int p = pt_param(pg, i), v = pt_value(s, p), lk = sq_lock_get(sqi.sel, s, p) >= 0;
            int mode = pd->kind == PK_ENUM ? 2 : pd->show_off < 0 ? 1 : 0;
            value_text_of(pg, i, v, buf);
            pt_drum_col(i, pd->name, buf, pd->max > pd->min ? (f32)(v - pd->min) / (f32)(pd->max - pd->min) : 0.0f,
                        mode, pd->kind == PK_ENUM ? pd->max + 1 : 0, lk, 1);
        }
    } else if (lp == 7) {                        /* STEP: MICRO, SOUND, ALGO, CLR LOCKS */
        const SqStep *q = sq_step(sqi.sel, s);
        int snd = sq_lock_get(sqi.sel, s, SQP_SOUND), lc = 0, p;
        for (p = 0; p < SQP_N; p++)
            if (sq_lock_get(sqi.sel, s, p) >= 0)
                lc++;
        if (q->micro > 0) { buf[0] = '+'; put_i(buf + 1, q->micro); }
        else put_i(buf, q->micro);
        pt_drum_col(0, "MICRO", buf, (f32)(q->micro + 23) / 46.0f, 1, 0, q->micro != 0, 0);
        put_s(buf, snd >= 0 && part_ok((uint32_t)snd) ? insts[PART_INST(snd)]->name : "TRK");
        pt_drum_col(1, "SOUND", buf, snd >= 0 ? (f32)PART_INST(snd) / (f32)(NINST - 1) : 0.0f, 2, 7, snd >= 0, 0);
        if (snd >= 0 && part_ok((uint32_t)snd)) put_i(buf, PART_ALGO(snd) + 1);
        else put_s(buf, "TRK");
        pt_drum_col(2, "ALGO", buf, snd >= 0 ? (f32)PART_ALGO(snd) / 5.0f : 0.0f, 2, 6, snd >= 0, 0);
        put_i(buf, lc);
        pt_drum_col(3, "CLR LCK", buf, minf((f32)lc / 8.0f, 1.0f), 0, 0, lc > 0, 0);
    } else if (lp == 8) {                        /* RATCHET (drum): COUNT, RAMP, CURVE, MODE */
        for (i = 0; i < 4; i++) {
            int v, b, lk;
            const char *nm, *tx;
            pt_rat_col(i, s, &v, &b, &nm, &tx, &lk);
            pt_drum_col(i, nm, tx, b > 0 ? (f32)v / (f32)b : 0.0f, 2, b + 1, lk, 1);
        }
    } else {                                     /* 0: SYNTH K1-K4 P-locks */
        for (i = 0; i < 4; i++) {
            int v = pt_value(s, i), snd = sq_lock_get(sqi.sel, s, SQP_SOUND);
            int lk = sq_lock_get(sqi.sel, s, i) >= 0;
            put_i(buf, v);
            pt_drum_col(i, insts[snd >= 0 && part_ok((uint32_t)snd) ? PART_INST(snd) : st.inst]->knob[i], buf,
                        (f32)v * 0.01f, 0, 0, lk, 1);
        }
    }
}

static SMALL void pt_header(char *left, char *right)
{
    char *d;
    int s = pt_first(), i, nh = pt_held_count();
    if (pt_mode == PM_NOTES) {
        int k;
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        s = pt_abs(k);
        d = put_s(left, s < 9 ? "S0" : "S");
        d = put_i(d, s + 1);
        put_s(d, " NOTE");
    } else if (s >= 0) {
        d = put_s(left, s < 9 ? "S0" : "S");
        d = put_i(d, s + 1);
        if (nh > 1) {
            d = put_s(d, "+");
            d = put_i(d, nh - 1);
        }
        put_s(d, " TRIG");
    } else {
        d = put_s(left, sqi.sel < 9 ? "T0" : "T");
        d = put_i(d, sqi.sel + 1);
        put_s(d, pt_strip && pt_mode == PM_GRID ? " TRACK" : " GRID");
    }
    if (sqi.queued >= 0 && sqi.queued != sqi.pat) {
        d = put_s(right, "P");
        d = put_i(d, sqi.pat + 1);
        d = put_s(d, ">");
        put_i(d, sqi.queued + 1);
    } else if (sqi.chain_n > 1) {
        d = put_s(right, "CH ");
        for (i = 0; i < sqi.chain_n && i < 4; i++) {
            if (i)
                d = put_s(d, "-");
            d = put_i(d, sq_chain_get(i) + 1);
        }
        if (sqi.chain_n > 4)
            put_s(d, "+");
    } else {
        d = put_s(right, "P");
        d = put_i(d, sqi.pat + 1);
        put_s(d, sqi.live == 1 ? " LIVE" : sqi.live == 2 ? " ARM" : sqi.playing ? " PLAY" : "");
    }
}

static SMALL void pat_draw_play_status(void)
{
    sq_info(&sqi);
    if (sqi.live || sqi.playing || st.hud) {
        char b[24], *d;
        f32 w;
        if (pt_erase) {
            /* Top-left step counter + inverted ERASE pill + bottom cue */
            d = put_s(b, sqi.at < 9 ? "S0" : "S");
            d = put_i(d, sqi.at + 1);
            d = put_s(d, "/");
            put_i(d, sqi.len);
            g_text(12.0f, 34.0f, b, 10.0f, 1.4f, 0.8f, 0);
            g_rect(176.0f, 32.0f, 52.0f, 14.0f, 1.0f);
            g_mode(G_PAINT);
            g_text(202.0f, 33.0f, "ERASE", 10.0f, 1.4f, 0.0f, 1);
            g_mode(G_MAX);
            if (toast_t >= 1.25f) {
                w = g_text_w("HOLD KEY OR KNOB", 10.0f);
                g_mode(G_PAINT);
                g_rect(120.0f - w * 0.5f - 8.0f, 204.0f, w + 16.0f, 16.0f, 0.0f);
                g_mode(G_MAX);
                g_text(120.0f, 206.0f, "HOLD KEY OR KNOB", 10.0f, 1.4f, 0.85f, 1);
            }
            return;
        }
        if (sqi.live == 1) {
            /* Live Recording: step counter top-left + bold inverted REC pill + live chord readout */
            int k, cnt = 0;
            d = put_s(b, sqi.at < 9 ? "S0" : "S");
            d = put_i(d, sqi.at + 1);
            d = put_s(d, "/");
            put_i(d, sqi.len);
            g_text(12.0f, 34.0f, b, 10.0f, 1.4f, 0.85f, 0);
            g_rect(180.0f, 32.0f, 48.0f, 14.0f, fractf(tsec * 2.5f) < 0.7f ? 1.0f : 0.45f);
            g_mode(G_PAINT);
            g_disc(190.0f, 39.0f, 2.6f, 0.0f);
            g_text(209.0f, 33.0f, "REC", 10.0f, 1.4f, 0.0f, 1);
            g_mode(G_MAX);
            if (toast_t >= 1.25f) {
                d = b; b[0] = 0;
                for (k = 0; k < H1_NKEYS && cnt < 4; k++)
                    if (key_down[k]) {
                        if (cnt++) d = put_s(d, " ");
                        pt_note_name(53 + st.octave * 12 + k, d);
                        d = pt_tail(d);
                    }
                if (cnt) {
                    w = minf(g_text_w(b, 16.0f), 200.0f);
                    g_mode(G_PAINT);
                    g_rect(120.0f - w * 0.5f - 10.0f, 198.0f, w + 20.0f, 22.0f, 0.0f);
                    g_mode(G_MAX);
                    fit_text(120.0f, 201.0f, b, 16.0f, 200.0f, 1.0f);
                }
            }
            return;
        }
        if (sqi.live == 2) {
            /* Armed Live Recording: severed-arm outline housing ARM + Q:1/16 16 STEPS bottom bar */
            static const f32 ARM_BODY[16] = {
                162.0f, 31.0f,  188.0f, 32.0f,  210.0f, 33.0f,  218.0f, 33.0f,
                218.0f, 45.0f,  210.0f, 45.0f,  188.0f, 46.0f,  162.0f, 47.0f
            };
            static const f32 STUMP[10] = {
                162.0f, 31.0f,  159.0f, 35.0f,  163.0f, 39.0f,  159.0f, 43.0f,  162.0f, 47.0f
            };
            g_mode(G_PAINT);
            g_rect(162.0f, 32.0f, 52.0f, 14.0f, 0.0f);
            g_mode(G_MAX);
            /* Protruding severed bone end on left */
            g_line(150.0f, 37.0f, 161.0f, 37.0f, 1.2f, 0.92f);
            g_line(150.0f, 41.0f, 161.0f, 41.0f, 1.2f, 0.92f);
            g_disc(149.0f, 36.0f, 2.0f, 0.92f);
            g_disc(149.0f, 42.0f, 2.0f, 0.92f);
            /* Jagged severed stump + blood drips */
            g_poly(STUMP, 5, 0, 1.3f, 0.95f);
            g_disc(160.0f, 51.0f, 1.3f, fractf(tsec * 2.0f) < 0.7f ? 0.85f : 0.35f);
            g_disc(164.0f, 54.0f, 1.0f, fractf(tsec * 2.0f + 0.35f) < 0.7f ? 0.75f : 0.25f);
            /* Forearm silhouette */
            g_poly(ARM_BODY, 8, 0, 1.3f, 0.92f);
            /* Clawed hand (thumb + 4 fingers) on right */
            g_line(214.0f, 33.0f, 220.0f, 26.0f, 1.3f, 0.92f);  /* thumb */
            g_line(220.0f, 26.0f, 224.0f, 28.0f, 1.2f, 0.85f);
            g_line(218.0f, 34.0f, 233.0f, 31.0f, 1.2f, 0.92f);  /* index */
            g_line(218.0f, 37.5f, 235.0f, 36.5f, 1.2f, 0.95f);  /* middle */
            g_line(218.0f, 41.0f, 234.0f, 42.0f, 1.2f, 0.92f);  /* ring */
            g_line(217.0f, 44.5f, 230.0f, 47.0f, 1.2f, 0.88f);  /* pinky */
            /* Blinking REC dot + ARM label inside forearm */
            g_disc(171.0f, 39.0f, 2.6f, fractf(tsec * 2.5f) < 0.5f ? 1.0f : 0.35f);
            g_mode(G_PAINT);
            g_disc(171.0f, 39.0f, 1.2f, 0.0f);
            g_mode(G_MAX);
            g_text(194.0f, 34.0f, "ARM", 10.0f, 1.4f, 0.98f, 1);
            if (toast_t >= 1.25f) {
                d = put_s(b, "Q:");
                d = put_s(d, O_QUANT[st.seq[3] < 3 ? st.seq[3] : 0]);
                d = put_s(d, "  ");
                d = put_i(d, sqi.len);
                put_s(d, " STEPS");
                w = g_text_w(b, 10.0f);
                g_mode(G_PAINT);
                g_rect(120.0f - w * 0.5f - 8.0f, 204.0f, w + 16.0f, 16.0f, 0.0f);
                g_mode(G_MAX);
                g_text(120.0f, 206.0f, b, 10.0f, 1.4f, 0.85f, 1);
            }
            return;
        }
        {
            int qd = (sqi.queued >= 0 && sqi.queued != sqi.pat);
            f32 ba = qd ? 1.0f : (1.0f - smooth01((pt_badge_t - 2.0f) / 0.4f));
            if (ba > 0.02f) {
                d = put_s(b, "T");
                d = put_i(d, sqi.sel + 1);
                d = put_s(d, " P");
                d = put_i(d, sqi.pat + 1);
                if (qd) {
                    d = put_s(d, ">");
                    put_i(d, sqi.queued + 1);
                }
                w = g_text_w(b, 10.0f);
                g_mode(G_PAINT);
                g_rect(224.0f - w, 32.0f, w + 8.0f, 14.0f, 0.0f);
                g_mode(G_MAX);
                g_text(228.0f, 33.0f, b, 10.0f, 1.4f, 0.85f * ba, 2);
            }
        }
    }
    {
        const SqSong *sg = sq_song();
        if (sqi.playing && !pt_erase && sg->mode != SQ_SONG_OFF && sg->len > 0) {
            int prow = 0, prep = 0, pq = -1, reps;
            char sb[20], *d;
            sq_song_state(&prow, &prep, &pq);
            if (prow >= sg->len) prow = 0;
            reps = sg->row[prow].reps;
            d = put_s(sb, prow < 9 ? "S0" : "S");
            d = put_i(d, prow + 1);
            d = put_s(d, " P");
            d = put_i(d, (sg->row[prow].pat & 3) + 1);
            d = put_s(d, " ");
            d = put_i(d, prep + 1);
            if (reps > 0) {
                d = put_s(d, "/");
                put_i(d, reps);
            }
            {
                f32 sy = sqi.live ? 50.0f : 32.0f;
                g_rect(144.0f, sy, 84.0f, 16.0f, 1.0f);
                g_mode(G_PAINT);
                fit_text(186.0f, sy + 3.0f, sb, 9.0f, 78.0f, 0.0f);
                g_mode(G_MAX);
            }
        }
    }
}

static SMALL void pat_draw_page_lock(int pg)
{
    int s, nh;
    char b[20], *d;
    if (!pt_held || pt_param(pg, 0) < 0)
        return;
    sq_info(&sqi);
    s = pt_first();
    if (s < 0)
        return;
    nh = pt_held_count();
    d = put_s(b, s < 9 ? "LOCK S0" : "LOCK S");
    d = put_i(d, s + 1);
    if (nh > 1) {
        d = put_s(d, "+");
        put_i(d, nh - 1);
    }
    g_text(13.0f, 43.0f, b, 8.0f, 1.0f, 0.75f, 0);
}

/* Public simulator/test helpers */
SMALL void h1_keys_mode(int on)
{
    pt_set_mode(on ? PM_PLAY : PM_GRID, 0);
}

SMALL const char *h1_grid_header(int side)
{
    static char left[32], right[24];
    sq_info(&sqi);
    pt_header(left, right);
    return side ? right : left;
}

static SMALL void pt_title_fit(const char *s)
{
    f32 sz = 22.0f, w = g_text_w(s, sz);
    if (w > 148.0f)
        sz *= 148.0f / w;
    g_text(12.0f, 12.0f + (22.0f - sz) * 0.5f, s, sz, maxf(1.8f, sz * 0.135f), 1.0f, 0);
}

static SMALL void song_box(f32 x, f32 y, f32 w, f32 h, f32 lw, f32 a)
{
    g_rect(x, y, w, lw, a);
    g_rect(x, y + h - lw, w, lw, a);
    g_rect(x, y, lw, h, a);
    g_rect(x + w - lw, y, lw, h, a);
}

static SMALL void pat_draw_hcol(int i, const char *name, const char *val, f32 frac, int is_enum, int n_enum,
                                f32 val_y, f32 rail_y, f32 lbl_y, f32 und_y,
                                f32 val_sz, f32 lbl_sz, int active, f32 col_a)
{
    f32 cx = 30.0f + (f32)i * 60.0f;
    f32 x0 = cx - 15.0f, x1 = cx + 15.0f, rw = x1 - x0;
    f32 px = x0 + sat(frac) * rw;
    int j;

    g_dim(col_a);
    g_line(x0, rail_y, x1, rail_y, 1.5f, 0.24f);
    if (is_enum && n_enum > 1) {
        for (j = 0; j < n_enum; j++) {
            f32 tx = x0 + (f32)j * (rw / (f32)(n_enum - 1));
            g_line(tx, rail_y - 2.5f, tx, rail_y + 2.5f, 1.2f, 0.32f);
        }
        g_line(px, rail_y - 4.5f, px, rail_y + 4.5f, 3.5f, 1.0f);
    } else {
        if (frac > 0.01f)
            g_line(x0, rail_y, px, rail_y, 2.5f, 0.92f);
        g_line(px, rail_y - 4.0f, px, rail_y + 4.0f, 2.6f, 1.0f);
    }
    fit_text(cx, val_y, val, val_sz, 44.0f, 1.0f);
    fit_text(cx, lbl_y, name, lbl_sz, 44.0f, 0.68f);
    g_line(cx - 5.0f, und_y, cx + 5.0f, und_y, 2.0f, active ? 1.0f : 0.30f);
    g_dim(1.0f);
}

static SMALL void draw_euclid_ring(f32 cx, f32 cy, f32 r, int len, uint64_t mask, int rot, int play_step, f32 a, int is_main)
{
    int i, first = -1, prev = -1;
    f32 fx = 0.0f, fy = 0.0f, px = 0.0f, py = 0.0f;
    if (len < 1) len = 1;
    g_ring(cx, cy, r, is_main ? 1.4f : 1.0f, a * 0.34f);
    for (i = 0; i < len; i++) {
        int ri = (i - rot + len) % len;
        int hit = (int)((mask >> ri) & 1ULL);
        f32 t = -0.25f + (f32)i / (f32)len;
        f32 nx = cx + r * cos_turns(t);
        f32 ny = cy + r * sin_turns(t);
        if (is_main && len <= 32)
            g_disc(nx, ny, hit ? 2.5f : 1.0f, hit ? a : a * 0.28f);
        else if (hit)
            g_disc(nx, ny, is_main ? 2.0f : 1.6f, a * 0.90f);
        if (hit && is_main) {
            if (first < 0) { first = i; fx = nx; fy = ny; }
            else g_line(px, py, nx, ny, 1.5f, a * 0.72f);
            px = nx; py = ny; prev = i;
        }
        if (sqi.playing && i == play_step)
            g_ring(nx, ny, is_main ? 4.4f : 3.2f, 1.4f, 1.0f);
    }
    if (is_main && first >= 0 && prev != first)
        g_line(px, py, fx, fy, 1.5f, a * 0.72f);
}

static SMALL APART void draw_euclid(void)
{
    const SqPattern *p = sq_pattern();
    EucState *e = euc_ensure(sqi.sel);
    int dr = pt_drums(), i, j;
    int len = iclamp(e->len, 1, SQ_STEPS);
    uint64_t mask = sq_bjorklund_mask(e->pulses, len);
    char buf[40], *d;

    g_mode(G_MAX);
    g_dim(1.0f);

    /* Chunky 22px EUCLID header matching T8 PIP / MASTER + CORE/SPICE pill + stacked T<n>/POOL */
    g_text(10.0f, 8.0f, "EUCLID", 22.0f, 3.0f, 1.0f, 0);
    {
        const char *pill = euc_page ? "SPICE" : "CORE";
        f32 pw = euc_page ? 38.0f : 34.0f;
        song_box(142.0f, 12.0f, pw, 14.0f, 1.0f, 0.72f);
        fit_text(142.0f + pw * 0.5f, 15.0f, pill, 8.0f, pw - 6.0f, 0.95f);
    }
    d = put_s(buf, "T"); d = put_i(d, sqi.sel + 1); d = put_s(d, " ");
    put_s(d, insts[PART_INST(p->trk[sqi.sel].part)]->name);
    g_text(10.0f, 35.0f, buf, 9.0f, 1.25f, 0.88f, 0);

    if (dr) {
        d = put_s(buf, "LANE "); d = put_s(d, DRUM_NAME[pt_drum]);
        if (e->spice > 0) { d = put_s(d, "  RAT "); put_s(d, RAT_CNT[e->spice & 7]); }
    } else {
        d = put_s(buf, "POOL ");
        if (e->pool_n == 0) put_s(d, "PLAY KEYS");
        else {
            int show = e->pool_n < 4 ? e->pool_n : 4;
            for (i = 0; i < show; i++) {
                if (i) d = put_s(d, " ");
                pt_note_name(e->pool[i], d);
                d = pt_tail(d);
            }
            if (e->pool_n > 4) { d = put_s(d, "+"); put_i(d, e->pool_n - 4); }
        }
    }
    {
        f32 bw = g_text_w(buf, 9.0f);
        f32 bs = bw > 140.0f ? 9.0f * (140.0f / bw) : 9.0f;
        g_text(230.0f, 35.0f + (9.0f - bs) * 0.5f, buf, bs, 1.2f, 0.72f, 2);
    }
    g_line(12.0f, 50.0f, 228.0f, 50.0f, 1.0f, 0.18f);

    /* Left: Expanded 3 Concentric Rings + Single Outer Polygon + Black Center Knockout (y=56..164) */
    {
        f32 cx = 56.0f, cy = 110.0f;
        draw_euclid_ring(cx, cy, 46.0f, len, mask, e->rot, sqi.playing ? sqi.at : -1, 1.0f, 1);
        for (j = 0; j < 2; j++) {
            uint64_t nm = 0ULL;
            int nlen = 16;
            if (dr) {
                int dpos = 0, k, sdr;
                for (k = 0; k < SQ_DRUMS; k++)
                    if (DRUM_OF[k] == pt_drum) { dpos = k; break; }
                sdr = DRUM_OF[(dpos + (j == 0 ? 1 : 2)) % SQ_DRUMS];
                nlen = iclamp(p->trk[sqi.sel].len, 1, SQ_STEPS);
                for (i = 0; i < nlen && i < 64; i++) {
                    const SqStep *st_i = sq_step(sqi.sel, i);
                    if ((st_i->flags & SQF_TRIG) && (sq_drum_bits(st_i) >> sdr & 1))
                        nm |= 1ULL << i;
                }
            } else {
                int nt = (sqi.sel + j + 1) % sq_tracks_active();
                nlen = iclamp(p->trk[nt].len, 1, SQ_STEPS);
                for (i = 0; i < nlen && i < 64; i++)
                    if (sq_step(nt, i)->flags & SQF_TRIG)
                        nm |= 1ULL << i;
            }
            draw_euclid_ring(cx, cy, j == 0 ? 33.0f : 21.0f, nlen, nm, 0, -1, j == 0 ? 0.56f : 0.38f, 0);
        }
        g_mode(G_PAINT);
        g_disc(cx, cy, 16.5f, 0.0f);
        g_mode(G_MAX);
        g_ring(cx, cy, 16.5f, 1.0f, 0.18f);
        d = put_i(buf, e->pulses); d = put_s(d, "/"); put_i(d, len);
        fit_text(cx, cy - 4.5f, buf, 9.5f, 28.0f, 0.95f);
    }

    /* Right: Track-Aware 16-Step Bar Chart (y=58..152) + Integrated 16-Step Strip (y=155..164) */
    {
        f32 bx0 = 114.0f, pitch = 7.25f, by_bot = 152.0f, maxh = 72.0f;
        const char *cap = euc_page ? "VEL + PROB" : (dr ? "VEL + RATCHET" : "PITCH + GATE");
        g_text(172.0f, 58.0f, cap, 8.5f, 1.2f, 0.68f, 1);
        g_line(bx0, by_bot, 229.0f, by_bot, 1.0f, 0.28f);
        for (i = 0; i < 16; i++) {
            int s = pt_page * 16 + i;
            f32 x = bx0 + (f32)i * pitch + 1.3f;
            f32 cx_col = x + 2.25f;
            int active = s < len;
            const SqStep *q = active ? sq_step(sqi.sel, s) : 0;
            int hit = 0;
            int at = sqi.playing && s == sqi.at;
            int acc = (i % 4 == 0) ? ((i == 0) ? 2 : 1) : 0;
            if (active && (q->flags & SQF_TRIG))
                hit = dr ? ((sq_drum_bits(q) >> pt_drum) & 1) : (q->note[0] != 0);
            if (!active)
                continue;

            if (hit) {
                int prob_lt = q->cond >= 9 && q->cond < 30;
                int rat = dr ? sq_lock_get(sqi.sel, s, SQP_DRUM_RAT(pt_drum)) : -1;
                f32 ba = at ? 1.0f : (prob_lt && euc_page ? 0.45f : 0.82f);
                f32 bh;
                if (!euc_page && !dr) {
                    int n = (q->note[0] > 0 && q->note[0] <= 128) ? (q->note[0] - 1) : 60;
                    bh = 14.0f + sat((f32)(n - 36) / 48.0f) * (maxh - 16.0f);
                } else {
                    bh = 12.0f + sat((f32)q->vel / 127.0f) * (maxh - 14.0f);
                }
                if (prob_lt && euc_page) {
                    g_rect(x, by_bot - bh, 4.5f, 1.2f, ba);
                    g_rect(x, by_bot - bh, 1.2f, bh, ba);
                    g_rect(x + 3.3f, by_bot - bh, 1.2f, bh, ba);
                } else {
                    g_rect(x, by_bot - bh, 4.5f, bh, ba);
                }
                if (!dr && (q->flags & SQF_SLIDE))
                    g_line(x, by_bot - bh - 3.0f, x + 4.5f, by_bot - bh - 6.0f, 1.3f, 1.0f);
                else if (!dr && !euc_page && q->len > 4)
                    g_line(x, by_bot - bh - 2.0f, x + 4.5f, by_bot - bh - 2.0f, 1.2f, at ? 0.95f : 0.65f);
                if (dr && rat > 0) {
                    int rc = (rat & 7);
                    int np = rc > 3 ? 3 : rc;
                    for (j = 0; j < np; j++)
                        g_disc(cx_col, by_bot - bh - 4.0f - (f32)j * 3.5f, 1.2f, 1.0f);
                }
            }

            /* Integrated 16-step sequence strip directly under baseline (y=155..164) */
            {
                f32 sh = at ? 9.0f : (hit ? 6.5f : (acc == 2 ? 4.0f : (acc ? 3.5f : 2.0f)));
                f32 sa = at ? 1.0f : (hit ? 0.85f : (acc ? 0.50f : 0.28f));
                f32 sw = at ? 3.5f : 3.0f;
                g_rect(cx_col - sw * 0.5f, 164.0f - sh, sw, sh, sa);
                if (at)
                    g_disc(cx_col, 167.2f, 1.3f, 1.0f);
            }
        }
    }

    /* Hairline + Bottom K1-K4 Strip landing cleanly at y=229 */
    g_line(12.0f, 171.0f, 228.0f, 171.0f, 1.0f, 0.18f);
    for (i = 0; i < 4; i++) {
        const char *lbl = "";
        f32 frac = 0.0f;
        int is_enum = 0, n_enum = 0;
        buf[0] = 0;
        if (euc_page == 0) {
            if (i == 0) { lbl = "LEN"; put_i(buf, len); frac = (f32)(len - 1) / 63.0f; }
            else if (i == 1) { lbl = "PULSES"; put_i(buf, e->pulses); frac = len > 0 ? (f32)e->pulses / (f32)len : 0.0f; }
            else if (i == 2) { lbl = "ROT"; put_i(buf, e->rot); frac = len > 1 ? (f32)e->rot / (f32)(len - 1) : 0.0f; }
            else if (dr) {
                int dpos = 0, k;
                for (k = 0; k < SQ_DRUMS; k++)
                    if (DRUM_OF[k] == pt_drum) { dpos = k; break; }
                lbl = "LANE"; put_s(buf, DRUM_SHORT[pt_drum]); frac = (f32)dpos / 11.0f; is_enum = 1; n_enum = 12;
            }
            else { lbl = "ORDER"; put_s(buf, EUC_ORD_NAME[e->order % SQ_EUC_NORDER]); frac = (f32)e->order / (f32)(SQ_EUC_NORDER - 1); is_enum = 1; n_enum = SQ_EUC_NORDER; }
        } else {
            if (i == 0) { lbl = "PROB"; d = put_i(buf, e->prob); put_s(d, "%"); frac = (f32)e->prob * 0.01f; }
            else if (i == 1) { lbl = "ACCENT"; put_i(buf, e->acc); frac = (f32)e->acc * 0.01f; }
            else if (i == 2) {
                if (dr) { lbl = "RATCHET"; put_s(buf, RAT_CNT[e->spice & 7]); frac = (f32)(e->spice & 7) / 7.0f; is_enum = 1; n_enum = 8; }
                else { lbl = "SLIDE"; d = put_i(buf, e->spice); put_s(d, "%"); frac = (f32)e->spice * 0.01f; }
            } else if (dr) {
                lbl = "RAMP"; put_s(buf, RAT_RAMP[e->rat_ramp & 3]); frac = (f32)(e->rat_ramp & 3) / 3.0f; is_enum = 1; n_enum = 4;
            } else { lbl = "GATE"; put_i(buf, e->gate); frac = (f32)(e->gate - 1) / 15.0f; }
        }
        pat_draw_hcol(i, lbl, buf, frac, is_enum, n_enum, 178.0f, 199.0f, 212.0f, 229.0f,
                      11.2f, 9.5f, i == euc_col, i == euc_col ? 1.0f : 0.72f);
    }
}

static SMALL APART void draw_song(void)
{
    static const char *const K_LBL[4] = {"PAT", "REPS", "FILL", "MODE"};
    const SqSong *sg = sq_song();
    int prow = 0, prep = 0, pq = -1, nt = sq_tracks_active();
    int mute_ed = song_mute_edit || ((btn_held >> H1_BTN_EDIT & 1u) != 0);
    int top = 0, r, i, t;
    char buf[40], *d;

    sq_song_state(&prow, &prep, &pq);
    g_mode(G_MAX);
    g_dim(1.0f);

    /* Chunky 22px SONG header matching T8 PIP / MASTER + Mode Pill + MUTE badge + 00/16 */
    g_text(10.0f, 8.0f, "SONG", 22.0f, 3.0f, 1.0f, 0);
    {
        const char *pill = (sqi.playing && sg->mode != SQ_SONG_OFF && sg->len > 0) ? "PLAY"
                         : sg->mode == SQ_SONG_PLAY ? "SONG"
                         : sg->mode == SQ_SONG_LOOP_ROW ? "LOOP" : "OFF";
        if (sg->mode != SQ_SONG_OFF) {
            g_rect(100.0f, 12.0f, 36.0f, 14.0f, 1.0f);
            g_mode(G_PAINT);
            fit_text(118.0f, 15.0f, pill, 8.0f, 30.0f, 0.0f);
            g_mode(G_MAX);
        } else {
            song_box(100.0f, 12.0f, 36.0f, 14.0f, 1.0f, 0.42f);
            fit_text(118.0f, 15.0f, pill, 8.0f, 30.0f, 0.78f);
        }
    }
    if (mute_ed) {
        g_rect(140.0f, 12.0f, 32.0f, 14.0f, 1.0f);
        g_mode(G_PAINT);
        fit_text(156.0f, 15.0f, "MUTE", 8.0f, 26.0f, 0.0f);
        g_mode(G_MAX);
    }
    if (sqi.playing && sg->mode != SQ_SONG_OFF && sg->len > 0 && prow < sg->len) {
        d = put_s(buf, prow < 9 ? "R0" : "R"); d = put_i(d, prow + 1);
        if (pq >= 0 && pq < sg->len) { d = put_s(d, pq < 9 ? ">0" : ">"); d = put_i(d, pq + 1); }
        else { d = put_s(d, sg->len < 10 ? "/0" : "/"); d = put_i(d, sg->len); }
        d = put_s(d, " "); d = put_i(d, prep + 1);
        if (sg->row[prow].reps > 0) { d = put_s(d, "/"); put_i(d, sg->row[prow].reps); }
    } else {
        d = put_s(buf, sg->len < 10 ? "0" : ""); d = put_i(d, sg->len); put_s(d, "/16");
    }
    {
        f32 mw = mute_ed ? 52.0f : 88.0f;
        f32 bw = g_text_w(buf, 10.0f);
        f32 bs = bw > mw ? 10.0f * (mw / bw) : 10.0f;
        g_text(230.0f, 14.0f + (10.0f - bs) * 0.5f, buf, bs, 1.35f, 0.88f, 2);
    }
    g_line(12.0f, 36.0f, 228.0f, 36.0f, 1.0f, 0.18f);

    /* Open Boxless Center Canvas (y=42..160) */
    if (sg->len == 0) {
        g_text(120.0f, 76.0f, "NO SONG ROWS", 15.0f, 2.0f, 0.90f, 1);
        fit_text(120.0f, 108.0f, "W1 OR BK5: +ADD", 10.0f, 208.0f, 0.68f);
        fit_text(120.0f, 128.0f, "BK1-4: PAT P1-P4", 10.0f, 208.0f, 0.48f);
    } else {
        int focus = (sqi.playing && sg->mode == SQ_SONG_PLAY) ? prow : (int)sg->cur;
        if (sg->len > 4) {
            top = focus - 1;
            if (top < 0) top = 0;
            if (top > (int)sg->len - 4) top = (int)sg->len - 4;
        }
        for (i = 0; i < 4 && top + i < sg->len; i++) {
            const SqSongRow *sr = &sg->row[top + i];
            f32 ry = 42.0f + (f32)i * 30.0f;
            int is_cur = (top + i == sg->cur);
            int is_play = (sqi.playing && sg->mode != SQ_SONG_OFF && top + i == prow);
            if (is_cur) {
                g_rect(12.0f, ry, 212.0f, 26.0f, 0.08f);
                g_rect(12.0f, ry, 2.5f, 26.0f, 1.0f);
            }
            if (is_play) {
                f32 bar_ticks = (f32)(sq_pattern()->mlen * SQ_STEP_TICKS);
                f32 bar_p = bar_ticks > 1.0f ? sat(sq_mpos() / bar_ticks) : 0.0f;
                f32 prg = sr->reps > 0 ? sat(((f32)prep + bar_p) / (f32)sr->reps) : bar_p;
                g_rect(14.5f, ry + 24.0f, 209.5f * prg, 2.0f, 0.85f);
            }
            r = top + i;
            d = put_s(buf, r < 9 ? "0" : ""); d = put_i(d, r + 1);
            g_text(20.0f, ry + 7.5f, buf, 10.0f, 1.35f, is_cur ? 1.0f : 0.58f, 0);
            d = put_s(buf, "P"); put_i(d, (sr->pat & 3) + 1);
            g_text(52.0f, ry + 7.5f, buf, 11.0f, 1.5f, is_cur ? 1.0f : 0.85f, 0);
            if (sr->reps == 0) put_s(buf, "INF");
            else { d = put_i(buf, sr->reps); put_s(d, "X"); }
            g_text(88.0f, ry + 8.0f, buf, 9.5f, 1.3f, 0.72f, 0);
            for (t = 0; t < nt; t++) {
                int m = (sr->mute >> t) & 1;
                g_rect(128.0f + (f32)t * 10.0f, ry + 9.0f, 7.0f, 8.0f, m ? 0.14f : (is_cur ? 0.85f : 0.48f));
            }
            if (mute_ed && is_cur)
                g_line(127.0f, ry + 20.5f, 128.0f + (f32)nt * 10.0f - 2.0f, ry + 20.5f, 1.6f, 1.0f);
            if (r == pq) g_text(220.0f, ry + 8.0f, "Q>", 9.0f, 1.25f, 1.0f, 2);
            else if (sr->flags == 1) g_text(220.0f, ry + 8.0f, "F!", 9.0f, 1.25f, 0.92f, 2);
            else if (sr->flags == 2) g_text(220.0f, ry + 8.0f, "FA", 9.0f, 1.25f, 0.92f, 2);
        }
        if (sg->len > 4) {
            f32 sh = 116.0f * (4.0f / (f32)sg->len);
            f32 sy = 42.0f + (116.0f - sh) * ((f32)top / (f32)(sg->len - 4));
            g_rect(227.0f, 42.0f, 2.0f, 116.0f, 0.16f);
            g_rect(227.0f, sy, 2.0f, sh, 0.85f);
        }
    }

    /* Hairline + Bottom K1-K4 Strip landing cleanly at y=229 */
    g_line(12.0f, 166.0f, 228.0f, 166.0f, 1.0f, 0.18f);
    for (i = 0; i < 4; i++) {
        f32 frac = 0.0f;
        int is_enum = 0, n_enum = 0;
        buf[0] = 0;
        if (i == 0) {
            if (sg->len > 0) { d = put_s(buf, "P"); put_i(d, (sg->row[sg->cur].pat & 3) + 1); frac = (f32)(sg->row[sg->cur].pat & 3) / 3.0f; is_enum = 1; n_enum = 4; }
            else put_s(buf, "--");
        } else if (i == 1) {
            if (sg->len > 0) {
                if (sg->row[sg->cur].reps == 0) { put_s(buf, "INF"); frac = 1.0f; }
                else { d = put_i(buf, sg->row[sg->cur].reps); put_s(d, "X"); frac = (f32)sg->row[sg->cur].reps / 16.0f; }
            } else put_s(buf, "--");
        } else if (i == 2) {
            int fl = sg->len > 0 ? sg->row[sg->cur].flags : 0;
            put_s(buf, fl == 1 ? "LAST" : fl == 2 ? "ALL" : "OFF");
            frac = (f32)fl * 0.5f; is_enum = 1; n_enum = 3;
        } else {
            put_s(buf, sg->mode == SQ_SONG_PLAY ? "SONG" : sg->mode == SQ_SONG_LOOP_ROW ? "ROW" : "OFF");
            frac = (f32)sg->mode * 0.5f; is_enum = 1; n_enum = 3;
        }
        pat_draw_hcol(i, K_LBL[i], buf, frac, is_enum, n_enum, 175.0f, 197.0f, 211.0f, 229.0f,
                      12.2f, 9.5f, i == song_col, i == song_col ? 1.0f : 0.72f);
    }
}

static SMALL APART void draw_grid(void)
{
    if (pt_mode == PM_EUCLID) {
        draw_euclid();
        return;
    }
    if (pt_mode == PM_SONG) {
        draw_song();
        return;
    }
    const SqPattern *p = sq_pattern();
    char title[28], sub[56], right[24];
    char *d;
    int s = pt_first(), nh = pt_held_count(), k;
    int ms = (s < 0 && pt_latch >= 0) ? pt_latch : s;
    g_mode(G_MAX);
    g_dim(1.0f);
    pt_header(title, right);

    /* Big 22px title (Elektron style) */
    if (pt_mode == PM_NOTES) {
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        d = put_s(title, pt_abs(k) < 9 ? "S0" : "S");
        put_i(d, pt_abs(k) + 1);
    } else if (ms >= 0) {
        d = put_s(title, ms < 9 ? "S0" : "S");
        d = put_i(d, ms + 1);
        if (nh > 1) {
            d = put_s(d, "+");
            put_i(d, nh - 1);
        }
    } else if (pt_drums()) {
        put_s(title, DRUM_NAME[pt_drum]);
    } else {
        d = put_s(title, "T");
        d = put_i(d, sqi.sel + 1);
        put_s(put_s(d, " "), insts[st.inst]->name);
    }
    pt_title_fit(title);
    {
        char tr[28], pr[24];
        int npg = (sqi.len + 15) / 16;
        d = put_s(tr, "T");
        d = put_i(d, sqi.sel + 1);
        put_s(put_s(d, " "), insts[st.inst]->name);
        if (pt_drums() || pt_mode == PM_NOTES || ms >= 0) {
            g_text(228.0f, 12.0f, tr, 10.0f, 1.5f, 0.85f, 2);
            d = put_s(pr, "P");
            d = put_i(d, sqi.pat + 1);
            if (sqi.live)
                put_s(d, sqi.live == 1 ? " LIVE" : " ARM");
            else {
                d = put_s(d, " PG ");
                d = put_i(d, pt_page + 1);
                d = put_s(d, "/");
                put_i(d, npg);
            }
            g_text(228.0f, 25.0f, pr, 10.0f, 1.4f, sqi.live ? 1.0f : 0.65f, 2);
        } else {
            d = put_s(pr, "P");
            d = put_i(d, sqi.pat + 1);
            d = put_s(d, " PG ");
            d = put_i(d, pt_page + 1);
            d = put_s(d, "/");
            put_i(d, npg);
            g_text(228.0f, 16.0f, pr, 10.0f, 1.4f, 0.72f, 2);
        }
        if (pt_mode == PM_NOTES || ms >= 0) {
            const char *badge = pt_mode == PM_NOTES ? "NOTE"
                              : pt_held ? (pt_strip == 1 ? "TRIG 1" : pt_strip == 2 ? "TRIG 2" : "LOCK")
                              : pt_drums() ? DLPAGE_NAME[pt_lpage & 7]
                              : LPAGE_NAME[pt_lpage & 7];
            f32 tw = minf(g_text_w(title, 22.0f), 146.0f);
            f32 bw = g_text_w(badge, 10.0f) + 10.0f;
            f32 bx = 12.0f + tw + 8.0f;
            if (bx + bw < 164.0f) {
                g_rect(bx, 18.0f, bw, 14.0f, 1.0f);
                g_mode(G_PAINT);
                g_text(bx + bw * 0.5f, 19.0f, badge, 10.0f, 1.4f, 0.0f, 1);
                g_mode(G_MAX);
            }
        }
    }

    /* Readable 10px subtitle (with 3-2-3-2-1 black-key lane strip on Drum Step Seq) */
    sub[0] = 0;
    if (pt_mode == PM_NOTES) {
        const SqStep *q;
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        q = sq_step(sqi.sel, pt_abs(k));
        d = put_s(sub, "CHORD ");
        if ((q->flags & SQF_TRIG) && q->note[0] && q->note[0] <= 128) {
            for (k = 0; k < SQ_NOTES && q->note[k] && q->note[k] <= 128; k++) {
                if (k) d = put_s(d, " ");
                pt_note_name(q->note[k] - 1, d);
                d = pt_tail(d);
            }
        } else
            put_s(d, "PLAY KEYS");
    } else if (ms >= 0) {
        if (pt_clrlock)
            put_s(sub, "CLEAR LOCK: TURN KNOB");
        else {
            const SqStep *q = sq_step(sqi.sel, ms);
            d = sub;
            if (pt_drums() && (q->flags & SQF_TRIG)) {
                int bits = sq_drum_bits(q), cnt = 0, seen_rdr = 0;
                int rdr = (!pt_held && pt_latch >= 0 && pt_lpage == 7) ? pt_rat_target(ms) : -1;
                for (k = 0; k < SQ_DRUMS && cnt < (rdr >= 0 && !seen_rdr ? 3 : 4); k++)
                    if (bits >> DRUM_OF[k] & 1) {
                        if (cnt++) d = put_s(d, " ");
                        if (DRUM_OF[k] == rdr) {
                            d = put_s(d, "*");
                            seen_rdr = 1;
                        }
                        d = put_s(d, DRUM_SHORT[DRUM_OF[k]]);
                    }
                if (rdr >= 0 && !seen_rdr && (bits >> rdr & 1)) {
                    if (cnt++) d = put_s(d, " ");
                    d = put_s(d, "*");
                    d = put_s(d, DRUM_SHORT[rdr]);
                }
            } else if ((q->flags & SQF_TRIG) && q->note[0]) {
                if (q->note[0] >= 0xC0u) {
                    int bits = sq_drum_bits(q);
                    for (k = 0; k < SQ_DRUMS; k++)
                        if (bits >> k & 1) {
                            pt_note_name(60 + k, d);
                            d = pt_tail(d);
                            break;
                        }
                } else {
                    for (k = 0; k < SQ_NOTES && q->note[k] && q->note[k] <= 128; k++) {
                        if (k) d = put_s(d, " ");
                        pt_note_name(q->note[k] - 1, d);
                        d = pt_tail(d);
                    }
                }
            } else if (q->flags & SQF_LOCK)
                d = put_s(d, "LOCK TRIG");
            else
                d = put_s(d, "EMPTY");
            if (q->micro) {
                d = put_s(d, q->micro > 0 ? " +" : " ");
                d = put_i(d, q->micro);
            }
            k = sq_lock_get(sqi.sel, ms, SQP_SOUND);
            if (k >= 0 && part_ok((uint32_t)k))
                d = put_s(put_s(d, " "), insts[PART_INST(k)]->name);
            if (q->flags & SQF_SLIDE)
                put_s(d, " SLD");
        }
    } else if (pt_drums()) {
        int row = 0;
        f32 kx = 12.0f;
        for (k = 0; k < SQ_DRUMS && DRUM_OF[k] != pt_drum; k++)
            ;
        row = k < SQ_DRUMS ? k : 0;
        for (k = 0; k < 11; k++) {               /* 3-2-3-2-1 black-key visual lane strip */
            int act = (k == row);
            g_rect(kx, act ? 42.0f : 44.0f, act ? 4.0f : 3.0f, act ? 9.0f : 6.0f, act ? 1.0f : 0.30f);
            kx += (k == 2 || k == 4 || k == 7 || k == 9) ? 9.0f : 6.0f;
        }
        d = sub;
        if (row < 11) {
            d = put_s(d, "BK");
            d = put_i(d, row + 1);
        } else
            d = put_s(d, "CRS");
        if (sq_drum_mutes(sqi.sel) >> pt_drum & 1)
            d = put_s(d, " MUTED");
        put_s(d, pt_strip == 1 ? "  TRK 1" : pt_strip == 2 ? "  TRK 2" : "  SYNTH");
        g_text(kx + 8.0f, 41.0f, sub, 10.0f, 1.4f, 0.72f, 0);
    } else {
        d = sub;
        if ((p->trk[sqi.sel].mute & 1) || (sqi.solo && !(sqi.solo >> sqi.sel & 1)))
            d = put_s(d, "MUTED  ");
        d = put_s(d, O_ROOT[st.keys[0] < 12 ? st.keys[0] : 0]);
        d = put_i(d, 4 + st.octave);
        d = put_s(d, " ");
        d = put_s(d, O_SCALE[st.keys[1] < 8 ? st.keys[1] : 0]);
        put_s(d, pt_strip == 1 ? "  TRK 1" : pt_strip == 2 ? "  TRK 2" : "  SYNTH");
    }
    if (!(pt_drums() && ms < 0 && pt_mode != PM_NOTES))
        fit_text(12.0f + minf(g_text_w(sub, 10.0f), 216.0f) * 0.5f, 41.0f, sub, 10.0f, 216.0f, 0.72f);

    /* Main content: big note slots or 4 native PG_GLOBAL V3 parameter columns */
    if (pt_mode == PM_NOTES) {
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        draw_big_notes(pt_abs(k));
    } else if (pt_drums() && ms < 0)
        draw_drum_columns();
    else if (pt_drums() && pt_held)
        draw_drum_columns();
    else
        draw_synth_columns(ms);
}

/* ---- Track Mix (1x GLO) & Master Mixer (hold GLO: 5 tabs starting on MASTER) -------------- */
static const char *const COMP_RAT[6] = {"OFF", "2:1", "4:1", "8:1", "16:1", "LIM"};
static const char *const MIX_TABS[4] = {"MASTER", "MIX 1-4", "MIX 5-8", "COMP"};

static SMALL void mix_pan_text(int pan, char *out)
{
    if (pan == 50)
        put_s(out, "C");
    else if (pan < 50) {
        out[0] = 'L';
        put_i(out + 1, 50 - pan);
    } else {
        out[0] = 'R';
        put_i(out + 1, pan - 50);
    }
}

static SMALL void pt_do_undo(int redo)
{
    int us = sq_undo_state();
    if (redo) {
        if (us != 2)
            toast("NOTHING TO REDO", 0, 0, 0, -1);
        else {
            sq_post(SQ_UNDO, 2, 0, 0);
            toast("REDO", 0, 0, 0, -1);
        }
    } else {
        if (us != 1)
            toast("NOTHING TO UNDO", 0, 0, 0, -1);
        else {
            sq_post(SQ_UNDO, 1, 0, 0);
            toast("UNDO", 0, 0, 0, -1);
        }
    }
}

static uint8_t mix_trk_page;                              /* Track Mix page: 0=P1 (LEVEL/PAN), 1=P2 (DRIVE/FILT), 2=P3 (PATTERN) */

static SMALL void mix_swap_inst(int d)
{
    int ni = ((st.inst + d) % NINST + NINST) % NINST;
    char hdr[28], *q;
    set_instrument(ni);
    sq_info(&sqi);
    q = put_s(hdr, "T");
    q = put_i(q, sqi.sel + 1);
    put_s(q, " ");
    toast(hdr, 0, 0, insts[ni]->name, -1);
}

static SMALL int mix_button(int btn, int down)
{
    if (!mix_open)
        return 0;
    sq_info(&sqi);
    if (down) {
        if (btn == H1_BTN_GLO || btn == H1_BTN_HOME || btn == H1_BTN_EDIT) {
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[btn] = 0;
            return 1;
        }
        if (mix_open == 2 && (btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP)) {
            int other = btn == H1_BTN_OCTUP ? H1_BTN_OCTDN : H1_BTN_OCTUP;
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[btn] = 0;
            if (!(btn_held >> other & 1u))
                mix_tab = iclamp(mix_tab + (btn == H1_BTN_OCTUP ? 1 : -1), 0, 3);
            return 1;
        }
        if (mix_open == 1 && (btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP))
            return 0;                             /* live octave while tweaking Track Mix */
        if (btn == H1_BTN_PLAY) {
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[btn] = 0;
            if (!sqi.playing) {
                eng_post(EV_PLAY, 0);
                btn_fired[btn] = 1;
            }
            return 1;
        }
        if (btn == H1_BTN_SAVE)
            return 0;                             /* SAVE works right inside Mixer */
        mix_enter(0, 0);                          /* FX, SEL, ENV, LFO, ARP, SEQ, REC exit Mixer first */
        return 0;
    }
    if (btn == H1_BTN_GLO || btn == H1_BTN_HOME || btn == H1_BTN_PLAY || btn == H1_BTN_EDIT ||
        (mix_open == 2 && (btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP))) {
        btn_held &= ~(1u << btn);
        if (btn_fired[btn])
            return 1;
        if (btn == H1_BTN_GLO) {
            if (mix_open == 1) {
                mix_enter(0, 0);
                open_page(PG_GLO);                /* GLO from Track Mix jumps to GLOBAL */
            } else if (mix_tab < 3) {
                mix_tab++;                        /* multi-click GLO: GLOBAL -> MASTER -> MIX 1-4 -> MIX 5-8 -> COMP -> HOME */
            } else {
                mix_tab = 0;
                mix_enter(0, 0);
            }
            return 1;
        }
        if (btn == H1_BTN_HOME) {
            mix_trk_page = 0;
            mix_enter(0, mix_open == 2);
            return 1;
        }
        if (btn == H1_BTN_PLAY) {
            if (sqi.playing)
                eng_post(EV_PLAY, 0);
            return 1;
        }
        if (btn == H1_BTN_EDIT) {
            if (mix_open == 1) {
                if (mix_trk_page < 2) {
                    mix_trk_page++;               /* EDIT tap cycle: P1 (MIX) -> P2 (DRIVE/FILT) -> P3 (PATTERN) */
                } else if (st.inst == 15) {
                    mix_trk_page = 0;             /* BUSH: flow seamlessly from Track Mix P3 -> ENV 1 -> ENV 2 -> LFO 1 -> LFO 2 -> LFO CFG -> FX -> HOME */
                    mix_enter(0, 0);
                    open_page(PG_ENV);
                } else {
                    mix_trk_page = 0;             /* 4th EDIT tap -> back to Instrument */
                    mix_enter(0, 0);
                }
                return 1;
            }
            {
                const SqPattern *p = sq_pattern();
                int t, muted = 0;
                if (now - btn_ms[H1_BTN_EDIT] >= 350u)
                    return 1;                     /* hold EDIT to inspect COMP ALT without wiping solos/mutes */
                if (sqi.solo) {
                    sq_post(SQ_SOLO, 255, 0, 0);
                    toast("SOLOS OFF", 0, 0, 0, -1);
                } else {
                    for (t = 0; t < SQ_TRACKS; t++)
                        if (p->trk[t].mute & 1) {
                            sq_post(SQ_TRACK_SET, t, SQT_MUTE, 0);
                            muted = 1;
                        }
                    toast(muted ? "ALL TRACKS ON" : "NO MUTE OR SOLO", 0, 0, 0, -1);
                }
            }
            return 1;
        }
        return 1;
    }
    return 0;
}

static SMALL int mix_encoder(int enc, int d)
{
    int i = enc - H1_ENC_K1, turn = d < 0 ? -1 : 1;
    const SqPattern *p;
    if (!mix_open)
        return 0;
    sq_info(&sqi);
    p = sq_pattern();
    if (enc == H1_ENC_SELECT) {
        if (mix_open == 2)
            mix_tab = ((mix_tab + turn) % 4 + 4) % 4;
        else {
            int t = iclamp(sqi.sel + turn, 0, sq_tracks_active() - 1);
            if (t != sqi.sel)
                sq_post(SQ_SELECT, t, 0, 0);
        }
        return 1;
    }
    if (enc == H1_ENC_PRESET) {
        int edit = (btn_held >> H1_BTN_EDIT) & 1u;
        if (edit) {
            mix_swap_inst(d);
            btn_fired[H1_BTN_EDIT] = 2;
        } else if (mix_open == 1) {
            mix_swap_inst(d);                     /* 1-handed Track Mix: PRESETS swaps track instrument (1..15) */
        } else if (mix_tab == 1 || mix_tab == 2) {
            int t = iclamp(sqi.sel + turn, 0, sq_tracks_active() - 1);
            if (t != sqi.sel)
                sq_post(SQ_SELECT, t, 0, 0);
        }
        return 1;
    }
    if (enc == H1_ENC_ALGO) {
        if (mix_open == 1)
            set_algo(st.ip[st.inst].algo + d);    /* 1-handed Track Mix: ALGORITHM swaps algorithm */
        return 1;
    }
    if (i < 0)
        return 1;
    mix_col = i;
    if (mix_open == 1) {
        const SqTrack *tk = &p->trk[sqi.sel];
        if (mix_trk_page == 2) {                  /* Track Mix P3: TRK LEN, SPEED, METER, MASTER */
            if (i == 0) sq_post(SQ_TRACK_SET, sqi.sel, SQT_LEN, iclamp(tk->len + accel(enc, d), 1, SQ_STEPS));
            else if (i == 1) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SPEED, iclamp(tk->speed + turn, 0, SQ_NSPEED - 1));
            else if (i == 2) { st.seq[2] = (uint8_t)iclamp((int)st.seq[2] + turn, 0, 4); mark_dirty(); }
            else sq_post(SQ_MLEN, iclamp(p->mlen + accel(enc, d), 1, SQ_STEPS), 0, 0);
        } else if (mix_trk_page == 1) {
            uint8_t td, tf;
            btn_fired[H1_BTN_EDIT] = 1;
            eng_trk_fx_get(sqi.sel, &td, &tf);
            if (i == 0) eng_trk_fx_set(sqi.sel, (int)td + accel(enc, d), -1);
            else if (i == 1) eng_trk_fx_set(sqi.sel, -1, (int)tf + accel(enc, d));
            else if (i == 2) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_ECHO, iclamp(tk->send_echo + accel(enc, d), 0, 100));
            else sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_SPACE, iclamp(tk->send_space + accel(enc, d), 0, 100));
        } else {
            if (i == 0) sq_post(SQ_TRACK_SET, sqi.sel, SQT_LEVEL, iclamp(tk->level + accel(enc, d), 0, 100));
            else if (i == 1) sq_post(SQ_TRACK_SET, sqi.sel, SQT_PAN, iclamp(tk->pan + accel(enc, d), 0, 100));
            else if (i == 2) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_ECHO, iclamp(tk->send_echo + accel(enc, d), 0, 100));
            else sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_SPACE, iclamp(tk->send_space + accel(enc, d), 0, 100));
        }
    } else if (mix_tab == 0) {                   /* Tab 0 MASTER: ECHO, TIME, SPACE, FILTER (ALT: GLUE, WIDTH, BRIGHT, TUNE) */
        uint8_t *fx = (uint8_t *)p->fx;
        int edit = (btn_held >> H1_BTN_EDIT) & 1u;
        if (edit) {
            uint8_t mg, mw;
            btn_fired[H1_BTN_EDIT] = 1;
            eng_master_fx_get(&mg, &mw);
            if (i == 0) eng_master_fx_set((int)mg + accel(enc, d), -1);
            else if (i == 1) eng_master_fx_set(-1, (int)mw + accel(enc, d));
            else if (i == 2) { st.glo[3] = (uint8_t)iclamp((int)st.glo[3] + accel(enc, d), 20, 100); mark_dirty(); }
            else { st.glo[2] = (uint8_t)iclamp((int)st.glo[2] + accel(enc, d), 0, 100); mark_dirty(); }
        } else {
            if (i == 0) { fx[0] = (uint8_t)iclamp((int)fx[0] + accel(enc, d), 0, 100); sq_post(SQ_TOUCH, 0, 0, 0); }
            else if (i == 1) { fx[1] = (uint8_t)iclamp((int)fx[1] + turn, 0, 7); sq_post(SQ_TOUCH, 0, 0, 0); }
            else if (i == 2) { fx[2] = (uint8_t)iclamp((int)fx[2] + accel(enc, d), 0, 100); sq_post(SQ_TOUCH, 0, 0, 0); }
            else { fx[3] = (uint8_t)iclamp((int)fx[3] + accel(enc, d), 0, 100); sq_post(SQ_TOUCH, 0, 0, 0); }
        }
    } else if (mix_tab == 1 || mix_tab == 2) {   /* Tab 1 MIX 1-4 / Tab 2 MIX 5-8 */
        int t = (mix_tab == 2 ? 4 : 0) + i;
        sq_post(SQ_TRACK_SET, t, SQT_LEVEL, iclamp(p->trk[t].level + accel(enc, d), 0, 100));
    } else {                                     /* Tab 3 COMP */
        int edit = (btn_held >> H1_BTN_EDIT) & 1u;
        const uint8_t *cp = sq_comp();
        if (edit)
            btn_fired[H1_BTN_EDIT] = 1;
        if (i == 0) {
            int idx = edit ? 2 : 0;
            sq_post(SQ_COMP, idx, iclamp((int)cp[idx] + accel(enc, d), 0, 100), 0);
        } else if (i == 1)
            sq_post(SQ_COMP, 1, iclamp((int)cp[1] + turn, 0, 5), 0);
        else if (i == 2)
            sq_post(SQ_COMP, 5, iclamp((int)cp[5] + turn, 0, SQ_TRACKS), 0);
        else {
            int idx = edit ? 3 : 4;
            sq_post(SQ_COMP, idx, iclamp((int)cp[idx] + accel(enc, d), 0, 100), 0);
        }
    }
    return 1;
}

static SMALL void pt_mute_key(int w)
{
    int m = !(sq_pattern()->trk[w].mute & 1);
    sq_post(SQ_TRACK_SET, w, SQT_MUTE, m);
    toast("TRACK ", w + 1, 1, m ? " MUTED" : " ON", -1);
}

static SMALL void pt_solo_key(int w)
{
    sq_post(SQ_SOLO, w, 0, 0);
    toast("TRACK ", w + 1, 1, sqi.solo >> w & 1 ? " UNSOLO" : " SOLO", -1);
}

static SMALL int mix_key(int key, int down)
{
    int w, b;
    if (mix_open != 2)
        return 0;
    if (!down)
        return 1;
    sq_info(&sqi);
    for (b = 0; b < 4 && BLACK_KEY[b] != key; b++)
        ;
    if (b < 4) {
        mix_tab = b;
        return 1;
    }
    for (w = 0; w < 16 && WHITE_KEY[w] != key; w++)
        ;
    if (w < sq_tracks_active()) {
        if ((mix_tab == 1 || mix_tab == 2) && (btn_held >> H1_BTN_EDIT & 1u)) {
            btn_fired[H1_BTN_EDIT] = 1;
            sq_post(SQ_SELECT, w, 0, 0);
        } else
            pt_mute_key(w);
    } else if (w >= SQ_TRACKS && w - SQ_TRACKS < sq_tracks_active()) {
        pt_solo_key(w - SQ_TRACKS);
    }
    return 1;
}

static SMALL int mix_key_leds(uint32_t *out)
{
    uint32_t m = 0;
    int i;
    const SqPattern *p;
    if (mix_open != 2)
        return 0;
    sq_info(&sqi);
    p = sq_pattern();
    for (i = 0; i < SQ_TRACKS; i++)
        if (!(p->trk[i].mute & 1))
            m |= 1u << WHITE_KEY[i];
    for (i = 0; i < SQ_TRACKS; i++)
        if (sqi.solo >> i & 1)
            m |= 1u << WHITE_KEY[SQ_TRACKS + i];
    m |= 1u << BLACK_KEY[mix_tab & 3];
    *out = m;
    return 1;
}

static SMALL int pat_control(int enc, int *v, int *a, int *b, const char **nm, char *d, const char **tx)
{
    int i = enc - H1_ENC_K1;
    if (pt_held && pt_mode == PM_GRID) {
        int s = pt_first();
        if (s < 0)
            return 0;
        if (enc == H1_ENC_SELECT) {
            *v = sq_step(sqi.sel, s)->micro;
            *a = -23; *b = 23; *nm = "MICRO";
            if (*v > 0) { d[0] = '+'; put_i(d + 1, *v); }
            else put_i(d, *v);
            return 1;
        }
        if (enc == H1_ENC_PRESET) {
            int l = sq_lock_get(sqi.sel, s, SQP_SOUND);
            int cur = l >= 0 ? PART_INST(l) : PART_INST(sq_pattern()->trk[sqi.sel].part);
            *v = cur; *a = 0; *b = NINST - 1; *nm = "SOUND"; *tx = insts[cur]->name;
            return 1;
        }
        if (enc == H1_ENC_ALGO) {
            int l = sq_lock_get(sqi.sel, s, SQP_SOUND);
            int p = l >= 0 && part_ok((uint32_t)l) ? l : sq_pattern()->trk[sqi.sel].part;
            int inst = PART_INST(p), cur = PART_ALGO(p);
            *v = cur; *a = 0; *b = NALGOS(inst) - 1; *nm = "ALGO"; *tx = insts[inst]->algo[cur];
            return 1;
        }
        if (i >= 0 && page == PG_HOME && pt_strip == 1) {
            const SqStep *q = sq_step(sqi.sel, s);
            if (i == 0) {
                if (pt_drums()) {
                    int dr = pt_step_drum(q);
                    *v = dr >= 0 ? dr : pt_drum;
                    *a = 0; *b = SQ_DRUMS - 1; *nm = "DRUM";
                    *tx = dr >= 0 ? DRUM_NAME[dr] : "-";
                } else {
                    *v = q->note[0] && q->note[0] <= 128 ? q->note[0] - 1 : 60;
                    *a = 0; *b = 127; *nm = "NOTE";
                    pt_note_name(*v, d);
                }
            } else if (i == 1) { *v = q->vel; *a = 1; *b = 127; *nm = "VEL"; put_i(d, *v); }
            else if (i == 2) { *v = q->len; *a = 1; *b = 255; *nm = "LENGTH"; put_i(d, *v); }
            else { *v = q->cond; *a = 0; *b = SQ_NCOND - 1; *nm = "COND"; sq_cond_name(*v, d); }
            return 1;
        }
        if (i >= 0 && page == PG_HOME && pt_strip == 2) {
            const SqStep *q = sq_step(sqi.sel, s);
            if (i == 0) { *v = q->retrig; *a = 0; *b = SQ_NRETRIG - 1; *nm = "RETRIG"; *tx = sq_retrig_name(*v); }
            else if (i == 1) { *v = (q->flags & SQF_SLIDE) != 0; *a = 0; *b = 1; *nm = "SLIDE"; *tx = *v ? "ON" : "OFF"; }
            else if (i == 2) { *v = pt_value(s, SQP_LEVEL); *a = 0; *b = 100; *nm = "LEVEL"; put_i(d, *v); }
            else { *v = pt_value(s, SQP_PAN); *a = 0; *b = 100; *nm = "PAN"; mix_pan_text(*v, d); }
            return 1;
        }
        if (i >= 0 && pt_param(page, i) >= 0) {
            int p = pt_param(page, i);
            int snd = page == PG_HOME ? sq_lock_get(sqi.sel, s, SQP_SOUND) : -1;
            *v = pt_value(s, p); *a = 0; *b = pt_max(p);
            *nm = page == PG_HOME ? insts[snd >= 0 && part_ok((uint32_t)snd) ? PART_INST(snd) : st.inst]->knob[i]
                                  : page_param(page, i)->name;
            if (page == PG_HOME) put_i(d, *v);
            else value_text_of(page, i, *v, d);
            return 1;
        }
        return 0;
    }
    if (pt_mode == PM_NOTES && enc == H1_ENC_SELECT) {
        int k;
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        *v = pt_abs(k) + 1; *a = 1; *b = sqi.len; *nm = "STEP"; put_i(d, *v);
        return 1;
    }
    if (enc == H1_ENC_SELECT && !pt_held && page == PG_HOME && pt_drums() && pt_mode == PM_GRID && pt_latch < 0) {
        *v = pt_drum; *a = 0; *b = SQ_DRUMS - 1; *nm = "DRUM"; *tx = DRUM_NAME[pt_drum];
        return 1;
    }
    if (enc == H1_ENC_SELECT && !pt_held && page == PG_HOME && pt_mode == PM_GRID && pt_latch >= 0) {
        if (pt_drums()) {
            *v = pt_lpage; *a = 0; *b = 7; *nm = "STEP PAGE"; *tx = DLPAGE_NAME[pt_lpage & 7];
        } else {
            *v = pt_lpage; *a = 0; *b = 7; *nm = "STEP PAGE"; *tx = LPAGE_NAME[pt_lpage & 7];
        }
        return 1;
    }
    if (i >= 0 && !pt_held && page == PG_HOME && pt_mode == PM_GRID && pt_latch >= 0 && pt_drums() && pt_lpage == 7) {
        pt_rat_col(i, pt_latch, v, b, nm, tx, 0);
        *a = 0;
        return 1;
    }
    if (i >= 0 && page == PG_HOME && pt_mode == PM_GRID && !pt_held && pt_strip) {
        const SqTrack *tk = &sq_pattern()->trk[sqi.sel];
        if (pt_strip == 1) {
            if (i == 0) { *v = tk->len; *a = 1; *b = SQ_STEPS; *nm = "LENGTH"; put_i(d, *v); }
            else if (i == 1) { *v = tk->speed; *a = 0; *b = SQ_NSPEED - 1; *nm = "SPEED"; *tx = sq_speed_name(*v); }
            else if (i == 2) { *v = st.seq[2] < 5 ? st.seq[2] : 0; *a = 0; *b = 4; *nm = "METER"; *tx = O_METER[*v]; }
            else { *v = sq_pattern()->mlen; *a = 1; *b = SQ_STEPS; *nm = "MASTER"; put_i(d, *v); }
        } else {
            if (i == 0) { *v = st.seq[5] < 3 ? st.seq[5] : 0; *a = 0; *b = 2; *nm = "CLICK"; *tx = O_CLICK[*v]; }
            else if (i == 1) { *v = st.glo[1]; *a = 0; *b = 100; *nm = "SWING"; put_i(d, *v); }
            else if (i == 2) { *v = st.seq[3] < 3 ? st.seq[3] : 0; *a = 0; *b = 2; *nm = "QUANT"; *tx = O_QUANT[*v]; }
            else { *v = st.glo[0]; *a = 40; *b = 240; *nm = "BPM"; put_i(d, *v); }
        }
        return 1;
    }
    return 0;
}

static SMALL int pat_control_set(int enc, int v)
{
    int i = enc - H1_ENC_K1;
    sq_info(&sqi);
    if (pt_held && pt_mode == PM_GRID) {
        int s = pt_first(), edit = (btn_held >> H1_BTN_EDIT) & 1u, clr = edit || pt_clrlock;
        if (s < 0)
            return 0;
        if (edit)
            btn_fired[H1_BTN_EDIT] = 1;
        if (enc == H1_ENC_SELECT) {
            pt_edited = pt_held;
            pt_field(SQS_MICRO, iclamp(v, -23, 23) - sq_step(sqi.sel, s)->micro);
            return 1;
        }
        if (enc == H1_ENC_PRESET) {
            int l = sq_lock_get(sqi.sel, s, SQP_SOUND);
            int cur = l >= 0 ? PART_INST(l) : PART_INST(sq_pattern()->trk[sqi.sel].part);
            pt_edited = pt_held;
            pt_sound_lock(iclamp(v, 0, NINST - 1) - cur);
            return 1;
        }
        if (enc == H1_ENC_ALGO) {
            int l = sq_lock_get(sqi.sel, s, SQP_SOUND);
            int p = l >= 0 && part_ok((uint32_t)l) ? l : sq_pattern()->trk[sqi.sel].part;
            int inst = PART_INST(p), cur = PART_ALGO(p);
            pt_edited = pt_held;
            pt_algo_lock(iclamp(v, 0, NALGOS(inst) - 1) - cur);
            return 1;
        }
        if (i >= 0 && page == PG_HOME && pt_strip == 1) {
            const SqStep *q = sq_step(sqi.sel, s);
            if (i == 0) {
                if (!pt_drums()) {
                    pt_edited = pt_held;
                    pt_move(iclamp(v, 0, 127) - (q->note[0] && q->note[0] <= 128 ? q->note[0] - 1 : 60));
                }
            } else {
                pt_edited = pt_held;
                if (i == 1) pt_field(SQS_VEL, iclamp(v, 1, 127) - q->vel);
                else if (i == 2) pt_field(SQS_LEN, iclamp(v, 1, 255) - q->len);
                else pt_field(SQS_COND, iclamp(v, 0, SQ_NCOND - 1) - q->cond);
            }
            return 1;
        }
        if (i >= 0 && page == PG_HOME && pt_strip == 2) {
            const SqStep *q = sq_step(sqi.sel, s);
            pt_edited = pt_held;
            if (i == 0) pt_field(SQS_RETRIG, iclamp(v, 0, SQ_NRETRIG - 1) - q->retrig);
            else if (i == 1) pt_field(SQS_SLIDE, (v ? 1 : 0) - ((q->flags & SQF_SLIDE) != 0));
            else pt_lock(i == 2 ? SQP_LEVEL : SQP_PAN, iclamp(v, 0, 100) - pt_value(s, i == 2 ? SQP_LEVEL : SQP_PAN), clr);
            return 1;
        }
        if (i >= 0 && pt_param(page, i) >= 0) {
            int p = pt_param(page, i);
            pt_edited = pt_held;
            pt_lock(p, iclamp(v, 0, pt_max(p)) - pt_value(s, p), clr);
            return 1;
        }
        return 0;
    }
    if (pt_mode == PM_NOTES && enc == H1_ENC_SELECT) {
        int k = iclamp(v - 1, 0, sqi.len - 1);
        pt_page = k / 16;
        pt_nmask = (uint16_t)(1u << (k % 16));
        return 1;
    }
    if (enc == H1_ENC_SELECT && !pt_held && page == PG_HOME && pt_mode == PM_GRID && pt_latch >= 0) {
        pt_lpage = iclamp(v, 0, 7);
        if (pt_drums() && pt_lpage == 7)
            pt_rat_drum = pt_rat_target(pt_latch);
        return 1;
    }
    if (i >= 0 && !pt_held && page == PG_HOME && pt_mode == PM_GRID && pt_latch >= 0 && pt_drums() && pt_lpage == 7) {
        int edit = (btn_held >> H1_BTN_EDIT) & 1u;
        if (edit)
            btn_fired[H1_BTN_EDIT] = 1;
        pt_rat_set(pt_latch, i, v, edit || pt_clrlock);
        return 1;
    }
    if (enc == H1_ENC_SELECT && !pt_held && page == PG_HOME && pt_drums() && pt_mode == PM_GRID && pt_latch < 0) {
        pt_drum_pick(iclamp(v, 0, SQ_DRUMS - 1));
        return 1;
    }
    if (i >= 0 && page == PG_HOME && pt_mode == PM_GRID && pt_strip) {
        if (pt_strip == 1) {
            if (i == 0) sq_post(SQ_TRACK_SET, sqi.sel, SQT_LEN, iclamp(v, 1, SQ_STEPS));
            else if (i == 1) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SPEED, iclamp(v, 0, SQ_NSPEED - 1));
            else if (i == 2) { st.seq[2] = (uint8_t)iclamp(v, 0, 4); mark_dirty(); }
            else sq_post(SQ_MLEN, iclamp(v, 1, SQ_STEPS), 0, 0);
        } else {
            if (i == 0) { st.seq[5] = (uint8_t)iclamp(v, 0, 2); mark_dirty(); }
            else if (i == 1) { st.glo[1] = (uint8_t)iclamp(v, 0, 100); mark_dirty(); }
            else if (i == 2) { st.seq[3] = (uint8_t)iclamp(v, 0, 2); mark_dirty(); }
            else set_tempo(v);
        }
        return 1;
    }
    return 0;
}

/* Full-screen 240x240 v3 column for Track Mix & Master Mixer (y=8..229, max_w=44px) */
static SMALL void mix_col_draw(int i, const char *name, const char *val, f32 frac, int mode, int n_enum,
                               f32 top, f32 bot, f32 val_sz, f32 col_a, f32 vu)
{
    f32 cx = 30.0f + (f32)i * 60.0f, h = bot - top;
    f32 val_y = val_sz > 14.0f ? 186.0f : 187.0f;
    int j;
    g_dim(col_a);
    if (mode == 2) {                             /* PK_ENUM: horizontal dashes, chosen wide */
        int n = imax(2, n_enum);
        f32 gap = h / (f32)(n - 1), sel = bot - sat(frac) * h;
        for (j = 0; j < n; j++) {
            f32 y = bot - (f32)j * gap;
            g_line(cx - 5.0f, y, cx + 5.0f, y, 2.0f, 0.38f);
        }
        g_line(cx - 15.0f, sel, cx + 15.0f, sel, 5.0f, 1.0f);
    } else if (mode == 1) {                      /* vertical bipolar */
        f32 mid = (top + bot) * 0.5f, y = bot - sat(frac) * h;
        g_line(cx, top, cx, bot, 2.0f, 0.28f);
        g_line(cx - 9.0f, mid, cx + 9.0f, mid, 2.0f, 0.50f);
        g_line(cx, mid, cx, y, 9.0f, 1.0f);
        g_line(cx - 13.0f, y, cx + 13.0f, y, 3.0f, 1.0f);
    } else {                                     /* unipolar fill */
        f32 y = bot - sat(frac) * h;
        g_line(cx, top, cx, bot, 2.0f, 0.28f);
        g_line(cx, bot, cx, y, 9.0f, 1.0f);
        g_line(cx - 13.0f, y, cx + 13.0f, y, 3.0f, 1.0f);
    }
    if (vu >= 0.0f) {                            /* subtle 8-dot VU ladder tucked clear of +-13 cap */
        int lit = (int)(sat(vu) * 8.0f + 0.35f);
        for (j = 0; j < 8; j++) {
            f32 dy = bot - (f32)j * (h / 7.0f);
            g_disc(cx + 19.0f, dy, j < lit ? 1.8f : 1.1f, j < lit ? 0.95f : 0.18f);
        }
    }
    fit_text(cx, val_y, val, val_sz, 44.0f, 1.0f);
    fit_text(cx, 210.0f, name, 10.0f, 44.0f, 0.68f);
    g_line(cx - 5.0f, 229.0f, cx + 5.0f, 229.0f, 2.0f, i == mix_col ? 1.0f : 0.30f);
    g_dim(1.0f);
}

static SMALL void mix_track_strip(const SqPattern *p)
{
    int i, nt = sq_tracks_active();
    for (i = 0; i < nt; i++) {
        f32 cx = 19.0f + (f32)i * 28.8f;
        int muted = (p->trk[i].mute & 1) || (sqi.solo && !(sqi.solo >> i & 1));
        int solo = (sqi.solo >> i) & 1;
        int sel = i == sqi.sel;
        char tb[2];
        tb[0] = (char)('1' + i); tb[1] = 0;
        if (solo) {
            g_rect(cx - 7.0f, 40.0f, 14.0f, 13.0f, 1.0f);
            g_mode(G_PAINT);
            g_text(cx, 41.0f, tb, 10.0f, 1.4f, 0.0f, 1);
            g_mode(G_MAX);
        } else {
            g_text(cx, 41.0f, tb, 10.0f, 1.4f, muted ? 0.28f : sel ? 1.0f : 0.50f, 1);
            if (muted)
                g_line(cx - 5.0f, 46.0f, cx + 5.0f, 46.0f, 1.5f, 0.55f);
        }
        if (sel)
            g_line(cx - 6.0f, 54.0f, cx + 6.0f, 54.0f, 2.0f, 1.0f);
    }
}

static SMALL APART void draw_mixer(void)
{
    const SqPattern *p = sq_pattern();
    f32 trk_m[SQ_TRACKS], comp_gr = 0.0f;
    char title[28], right[28], buf[16];
    char *d;
    int i, nt = sq_tracks_active();
    sq_info(&sqi);
    eng_mix_meters(trk_m, &comp_gr);
    g_mode(G_MAX);
    g_dim(1.0f);

    if (mix_open == 1) {
        /* Track Mix (full-screen 240x240; 1st EDIT = P1 MIX, 2nd EDIT = P2 DRIVE/FILT, 3rd EDIT = P3 PATTERN, 4th = exit) */
        const SqTrack *tk = &p->trk[sqi.sel];
        f32 tw, sz, lw;
        d = put_s(title, "T");
        d = put_i(d, sqi.sel + 1);
        put_s(put_s(d, " "), insts[PART_INST(tk->part)]->name);
        tw = g_text_w(title, 22.0f);
        sz = tw > 130.0f ? 22.0f * (130.0f / tw) : 22.0f;
        lw = clampf(sz * (3.0f / 22.0f), 1.8f, 3.0f);
        g_text(10.0f, 8.0f + (22.0f - sz) * 0.4f, title, sz, lw, 1.0f, 0);
        for (i = 0; i < nt; i++)
            rsquare(148.0f + (f32)i * 10.2f, 14.0f, 7.0f, i == sqi.sel ? 1.0f : 0.28f);
        if (mix_trk_page == 1)
            g_text(230.0f, 24.0f, "P2", 9.0f, 1.25f, 0.90f, 2);
        else if (mix_trk_page == 2)
            g_text(230.0f, 24.0f, "P3", 9.0f, 1.25f, 0.90f, 2);
        if (mix_trk_page == 2) {
            put_i(buf, tk->len);
            mix_col_draw(0, "TRK LEN", buf, (f32)(tk->len - 1) / 63.0f, 0, 0, 50.0f, 176.0f, 16.0f, mix_col == 0 ? 1.0f : 0.62f, -1.0f);
            mix_col_draw(1, "SPEED", sq_speed_name(tk->speed), (f32)tk->speed / (f32)(SQ_NSPEED - 1), 2, SQ_NSPEED,
                         50.0f, 176.0f, 16.0f, mix_col == 1 ? 1.0f : 0.62f, -1.0f);
            mix_col_draw(2, "METER", O_METER[st.seq[2] < 5 ? st.seq[2] : 0], (f32)(st.seq[2] < 5 ? st.seq[2] : 0) * 0.25f,
                         2, 5, 50.0f, 176.0f, 16.0f, mix_col == 2 ? 1.0f : 0.62f, -1.0f);
            put_i(buf, p->mlen);
            mix_col_draw(3, "MASTER", buf, (f32)(p->mlen - 1) / 63.0f, 0, 0, 50.0f, 176.0f, 16.0f, mix_col == 3 ? 1.0f : 0.62f, -1.0f);
            return;
        }
        if (mix_trk_page == 1) {
            uint8_t td, tf;
            eng_trk_fx_get(sqi.sel, &td, &tf);
            put_i(buf, td);
            mix_col_draw(0, "DRIVE", buf, (f32)td * 0.01f, 0, 0, 50.0f, 176.0f, 16.0f, mix_col == 0 ? 1.0f : 0.62f, -1.0f);
            if (tf >= 48 && tf <= 52) put_s(buf, "OFF");
            else if (tf < 48) put_i(put_s(buf, "LP"), 48 - tf);
            else put_i(put_s(buf, "HP"), tf - 52);
            mix_col_draw(1, "FILT", buf, (f32)tf * 0.01f, 1, 0, 50.0f, 176.0f, 16.0f, mix_col == 1 ? 1.0f : 0.62f, -1.0f);
        } else {
            put_i(buf, tk->level);
            mix_col_draw(0, "LEVEL", buf, (f32)tk->level * 0.01f, 0, 0, 50.0f, 176.0f, 16.0f, mix_col == 0 ? 1.0f : 0.62f, -1.0f);
            mix_pan_text(tk->pan, buf);
            mix_col_draw(1, "PAN", buf, (f32)tk->pan * 0.01f, 1, 0, 50.0f, 176.0f, 16.0f, mix_col == 1 ? 1.0f : 0.62f, -1.0f);
        }
        put_i(buf, tk->send_echo);
        mix_col_draw(2, "ECHO", buf, (f32)tk->send_echo * 0.01f, 0, 0, 50.0f, 176.0f, 16.0f, mix_col == 2 ? 1.0f : 0.62f, -1.0f);
        put_i(buf, tk->send_space);
        mix_col_draw(3, "SPACE", buf, (f32)tk->send_space * 0.01f, 0, 0, 50.0f, 176.0f, 16.0f, mix_col == 3 ? 1.0f : 0.62f, -1.0f);
        return;
    }

    /* GLO multi-click: Master Mixer (4 tabs: MASTER, MIX 1-4, MIX 5-8, COMP) */
    {
        f32 tw, sz, lw;
        put_s(title, MIX_TABS[mix_tab & 3]);
        tw = g_text_w(title, 22.0f);
        sz = tw > 156.0f ? 22.0f * (156.0f / tw) : 22.0f;
        lw = clampf(sz * (3.0f / 22.0f), 1.8f, 3.0f);
        g_text(10.0f, 8.0f + (22.0f - sz) * 0.4f, title, sz, lw, 1.0f, 0);
    }
    for (i = 0; i < 4; i++)
        rsquare(185.0f + (f32)i * 11.0f, 9.0f, 8.0f, i == mix_tab ? 1.0f : 0.28f);
    d = put_s(right, "T");
    d = put_i(d, sqi.sel + 1);
    put_s(put_s(d, " "), insts[PART_INST(p->trk[sqi.sel].part)]->name);
    g_text(230.0f, 22.0f, right, 9.0f, 1.25f, 0.65f, 2);

    if (mix_tab == 0) {                          /* Tab 0 MASTER: ECHO, TIME, SPACE, FILTER (ALT: GLUE, WIDTH, BRIGHT, TUNE) */
        int edit = (btn_held >> H1_BTN_EDIT) & 1u;
        f32 bus_pk = 0.0f;
        for (i = 0; i < nt; i++)
            if (trk_m[i] > bus_pk)
                bus_pk = trk_m[i];
        if (edit)
            g_text(166.0f, 12.0f, "ALT", 9.0f, 1.25f, 0.92f, 2);
        mix_track_strip(p);
        g_line(12.0f, 61.0f, 228.0f, 61.0f, 1.2f, 0.20f);
        if (bus_pk > 0.01f)
            g_line(12.0f, 61.0f, 12.0f + sat(bus_pk * 1.4f) * 216.0f, 61.0f, 2.6f, 0.92f);
        if (edit) {
            uint8_t mg, mw;
            int tn = (int)st.glo[2] - 50;
            eng_master_fx_get(&mg, &mw);
            put_i(buf, mg);
            mix_col_draw(0, "GLUE", buf, (f32)mg * 0.01f, 0, 0, 72.0f, 176.0f, 12.8f, mix_col == 0 ? 1.0f : 0.65f, -1.0f);
            put_i(buf, mw);
            mix_col_draw(1, "WIDTH", buf, (f32)mw * 0.01f, 0, 0, 72.0f, 176.0f, 12.8f, mix_col == 1 ? 1.0f : 0.65f, -1.0f);
            put_i(buf, st.glo[3]);
            mix_col_draw(2, "BRIGHT", buf, (f32)(st.glo[3] - 20) / 80.0f, 0, 0, 72.0f, 176.0f, 12.8f, mix_col == 2 ? 1.0f : 0.65f, -1.0f);
            if (tn > 0) { buf[0] = '+'; put_i(buf + 1, tn); }
            else put_i(buf, tn);
            mix_col_draw(3, "TUNE", buf, (f32)st.glo[2] * 0.01f, 1, 0, 72.0f, 176.0f, 12.8f, mix_col == 3 ? 1.0f : 0.65f, -1.0f);
        } else {
            uint8_t fv = p->fx[3];
            put_i(buf, p->fx[0]);
            mix_col_draw(0, "ECHO", buf, (f32)p->fx[0] * 0.01f, 0, 0, 72.0f, 176.0f, 12.8f, mix_col == 0 ? 1.0f : 0.65f, -1.0f);
            mix_col_draw(1, "TIME", O_TIME[p->fx[1] < 8 ? p->fx[1] : 0], (f32)(p->fx[1] < 8 ? p->fx[1] : 0) / 7.0f,
                         2, 8, 72.0f, 176.0f, 12.8f, mix_col == 1 ? 1.0f : 0.65f, -1.0f);
            put_i(buf, p->fx[2]);
            mix_col_draw(2, "SPACE", buf, (f32)p->fx[2] * 0.01f, 0, 0, 72.0f, 176.0f, 12.8f, mix_col == 2 ? 1.0f : 0.65f, -1.0f);
            if (fv >= 47 && fv <= 53) put_s(buf, "OFF");
            else if (fv < 47) put_i(put_s(buf, "LP"), 47 - fv);
            else put_i(put_s(buf, "HP"), fv - 53);
            mix_col_draw(3, "FILTER", buf, (f32)fv * 0.01f, 1, 0, 72.0f, 176.0f, 12.8f, mix_col == 3 ? 1.0f : 0.65f, -1.0f);
        }
    } else if (mix_tab == 1 || mix_tab == 2) {   /* Tab 1 MIX 1-4 / Tab 2 MIX 5-8 */
        int base = mix_tab == 2 ? 4 : 0;
        mix_track_strip(p);
        for (i = 0; i < 4; i++) {
            int t = base + i;
            const SqTrack *tk = &p->trk[t];
            int off = t >= nt;
            int muted = (tk->mute & 1) || (sqi.solo && !(sqi.solo >> t & 1));
            int solo = (sqi.solo >> t) & 1;
            f32 cx = 30.0f + (f32)i * 60.0f;
            f32 col_a = off ? 0.18f : (muted ? 0.32f : (solo || i == mix_col) ? 1.0f : 0.65f);
            buf[0] = 'T'; buf[1] = (char)('1' + t); buf[2] = 0;
            g_text(cx - 12.0f, 61.0f, buf, 9.5f, 1.3f, col_a, 0);
            if (!off && solo) {
                g_rect(cx + 6.0f, 60.0f, 12.0f, 12.0f, 1.0f);
                g_mode(G_PAINT);
                g_text(cx + 12.0f, 61.0f, "S", 9.5f, 1.3f, 0.0f, 1);
                g_mode(G_MAX);
            } else if (!off && muted) {
                g_text(cx + 12.0f, 61.0f, "M", 9.5f, 1.3f, 0.55f, 1);
            }
            if (off) put_s(buf, "--");
            else if (muted) put_s(buf, "MUTE");
            else put_i(buf, tk->level);
            mix_col_draw(i, insts[PART_INST(tk->part)]->name, buf, (f32)tk->level * 0.01f, 0, 0,
                         78.0f, 176.0f, 12.8f, col_a, off ? -1.0f : sat(trk_m[t] * 1.4f));
        }
    } else if (mix_tab == 3) {                   /* Tab 3 COMP */
        const uint8_t *cp = sq_comp();
        int edit = (btn_held >> H1_BTN_EDIT) & 1u;
        f32 gx = 36.0f, gw = 132.0f, fill = sat(comp_gr) * gw;
        int gr_db = (int)(sat(comp_gr) * 18.0f + 0.5f);
        g_text(12.0f, 45.0f, edit ? "ALT" : "GR", 9.5f, 1.35f, edit ? 1.0f : 0.78f, 0);
        g_line(gx, 50.0f, gx + gw, 50.0f, 1.5f, 0.24f);
        g_line(gx + gw * 0.5f, 46.0f, gx + gw * 0.5f, 54.0f, 1.2f, 0.45f);
        if (fill > 0.5f)
            g_line(gx + gw - fill, 50.0f, gx + gw, 50.0f, 4.5f, 1.0f);
        if (gr_db > 0) {
            d = put_s(buf, "-");
            d = put_i(d, gr_db);
            put_s(d, "DB");
        } else
            put_s(buf, "0DB");
        g_text(228.0f, 45.0f, buf, 9.5f, 1.35f, gr_db > 0 ? 1.0f : 0.55f, 2);

        if (edit) {
            put_i(buf, cp[2]);
            mix_col_draw(0, "REL", buf, (f32)cp[2] * 0.01f, 0, 0, 72.0f, 176.0f, 12.8f, mix_col == 0 ? 1.0f : 0.65f, -1.0f);
        } else {
            int db = (int)(-36.0f + (f32)cp[0] * 0.36f + (cp[0] >= 100 ? 0.0f : -0.5f));
            put_i(buf, db);
            mix_col_draw(0, "THRESH", buf, (f32)cp[0] * 0.01f, 0, 0, 72.0f, 176.0f, 12.8f, mix_col == 0 ? 1.0f : 0.65f, -1.0f);
        }
        mix_col_draw(1, "RATIO", COMP_RAT[cp[1] < 6 ? cp[1] : 0], (f32)cp[1] * 0.2f, 2, 6, 72.0f, 176.0f, 12.8f, mix_col == 1 ? 1.0f : 0.65f, -1.0f);
        if (cp[5] == 0)
            put_s(buf, "MAIN");
        else {
            buf[0] = 'T'; buf[1] = (char)('0' + cp[5]); buf[2] = 0;
        }
        mix_col_draw(2, "SC SRC", buf, (f32)cp[5] / (f32)SQ_TRACKS, 2, SQ_TRACKS + 1, 72.0f, 176.0f, 12.8f, mix_col == 2 ? 1.0f : 0.65f, -1.0f);
        if (edit) {
            put_i(buf, cp[3]);
            mix_col_draw(3, "MAKEUP", buf, (f32)cp[3] * 0.01f, 0, 0, 72.0f, 176.0f, 12.8f, mix_col == 3 ? 1.0f : 0.65f, -1.0f);
        } else {
            put_i(buf, cp[4]);
            mix_col_draw(3, "MIX", buf, (f32)cp[4] * 0.01f, 0, 0, 72.0f, 176.0f, 12.8f, mix_col == 3 ? 1.0f : 0.65f, -1.0f);
        }
    }
}
