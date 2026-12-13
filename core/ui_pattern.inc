/* h1 - the pattern sequencer's panel and screen (seq.c). A part of ui.c, included there: it shares
 * ui.c's toasts, pages and button state.
 *
 * REC is grid recording: the sixteen white keys are the trigs of a page of the track in hand.
 *   tap a trig        put one there (the track's last chord), or take it away
 *   hold a trig       the knobs lock that step (the home knobs, or the ENV, LFO or FX page's);
 *                     ALGORITHM: its pitch, OCT: an octave, SELECT: micro timing, PRESETS: a sound lock;
 *                     EDIT held as well: a knob takes its lock away. Several trigs may be held.
 *   SEQ               TRIG pages: NOTE VEL LEN COND, then RETRIG SLIDE LEVEL PAN. With no trig held:
 *                     the track's LEN SPEED LEVEL MASTER, then PAN
 *   EDIT + trig       a lock trig (no note)
 *   SEQ held + keys   play, without leaving the grid
 * The black keys: PAGE 1-4, FILL, MUTE, TRK, PTN, COPY, PASTE, CLEAR.
 * PLAY + REC held: live recording; knobs turned then are recorded as locks. SEQ + REC: step recording. */

static const uint8_t BLACK_KEY[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
enum { BK_PAGE1, BK_PAGE2, BK_PAGE3, BK_PAGE4, BK_FILL, BK_MUTE, BK_TRK, BK_PTN, BK_COPY, BK_PASTE, BK_CLEAR };
#define PT_TAP_MS 350u

static int pt_grid, pt_trig, pt_page, pt_follow = 1;
static uint16_t pt_held, pt_fresh, pt_edited, pt_down;   /* trigs, by key of the page */
static uint32_t pt_ms[16];
static uint16_t pt_mods;                                  /* black keys down, by BK_* */
static int pt_chain;                                      /* patterns tapped since PTN went down */
static SqInfo sqi;
static int pt_inst = -1, pt_pat, pt_sel, pt_live_was;

static SMALL void pat_init(void)
{
    pt_grid = pt_trig = pt_page = 0;
    pt_follow = 1;
    pt_held = pt_fresh = pt_edited = pt_down = pt_mods = 0;
    pt_chain = 0;
    pt_inst = -1;
    pt_live_was = 0;
}

static SMALL int pat_grid_shown(void) { return pat_mode() && (pt_grid || sqi.steprec); }
static SMALL int pt_abs(int k) { return pt_page * 16 + k; }

static SMALL void pt_drop_holds(void)
{
    pt_held = pt_fresh = pt_edited = 0;
}

static SMALL void pt_toast_track(void)
{
    int t = sqi.sel;
    toast("TRACK ", t + 1, 1, 0, -1);
    put_s(put_s(toast_s + 7, " "), insts[PART_INST(sq_pattern()->trk[t].part)]->name);
}

static SMALL void pat_frame(void)
{
    if (!pat_mode()) {
        if (pt_grid || pt_held)
            pat_init();
        return;
    }
    sq_info(&sqi);
    if (pt_inst < 0) {
        pt_inst = st.inst;
        pt_pat = sqi.pat;
        pt_sel = sqi.sel;
    }
    if (sqi.sel != pt_sel) {
        pt_sel = sqi.sel;
        pt_drop_holds();
        pt_toast_track();
    }
    if (sqi.pat != pt_pat) {
        pt_pat = sqi.pat;
        pt_drop_holds();
        toast("PATTERN ", sqi.pat + 1, 1, 0, -1);
    }
    if (st.inst != pt_inst) {                        /* the engine brought another track's sound to the panel */
        pt_inst = st.inst;
        vis.fresh = 1;
        vis.enter = 0.0f;
        vis.algo = vis.algo_prev = st.ip[st.inst].algo;
        vis.algo_t = 1.0f;
    }
    if (sqi.live != pt_live_was) {
        pt_live_was = sqi.live;
        toast(sqi.live ? "LIVE REC" : "LIVE REC OFF", 0, 0, 0, -1);
    }
    {
        static uint8_t said;                         /* recording into a full pool: say so, once */
        int full = (sqi.live || sqi.steprec) && sq_trigs_full();
        if (full && !said)
            toast("TRIGS FULL", 0, 0, 0, -1);
        said = (uint8_t)full;
    }
    if (!pt_held && pt_follow && sqi.playing)
        pt_page = sqi.at / 16;
    else if (!pt_held && sqi.steprec)
        pt_page = sqi.cursor / 16;
    if (pt_page * 16 >= sqi.len)
        pt_page = 0;
}

/* ---- the trig held, and what a knob means then --------------------------------------------- */
static SMALL int pt_first(void)
{
    int k;
    for (k = 0; k < 16; k++)
        if (pt_held >> k & 1u)
            return pt_abs(k);
    return -1;
}

static SMALL int pt_param(int pg, int i)           /* the lockable param a page's knob is, -1 none */
{
    if (pg == PG_HOME) return SQP_K1 + i;
    if (pg == PG_ENV) return SQP_ATK + i;
    if (pg == PG_LFO) return SQP_SHAPE + i;
    if (pg == PG_FX) return SQP_ECHO + i;
    return -1;
}

static SMALL int pt_max(int param)
{
    if (param == SQP_SHAPE) return page_param(PG_LFO, 0)->max;
    if (param == SQP_TO) return page_param(PG_LFO, 3)->max;
    if (param == SQP_TIME) return 7;
    return 100;
}

static SMALL int pt_value(int step, int param)     /* what that step sounds with: its lock, else the track's */
{
    int v = sq_lock_get(sqi.sel, step, param);
    return v >= 0 ? v : sq_base_value(sqi.sel, param);
}

/* what a page shows: a held trig's value, or while recording the knob as it is being turned */
static SMALL int pat_shown(int pg, int i, int v, int *locked)
{
    int p = pt_param(pg, i), s;
    if (!pat_mode() || p < 0)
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

static SMALL void pt_lock(int param, int d, int clear)
{
    int k, full = sq_locks_full();
    for (k = 0; k < 16; k++) {
        int s = pt_abs(k), v;
        if (!(pt_held >> k & 1u))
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
    int k;
    for (k = 0; k < 16; k++) {
        const SqStep *s;
        int v;
        if (!(pt_held >> k & 1u))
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
    int k;
    for (k = 0; k < 16; k++)
        if (pt_held >> k & 1u)
            sq_post(SQ_NOTES_MOVE, pt_abs(k), iclamp(semis, -100, 100) + 128, 0);
}

static SMALL void pt_sound(int d)                  /* a sound lock: another instrument for this trig */
{
    int k, base = PART_INST(sq_pattern()->trk[sqi.sel].part);
    for (k = 0; k < 16; k++) {
        int s = pt_abs(k), v, i;
        if (!(pt_held >> k & 1u))
            continue;
        v = sq_lock_get(sqi.sel, s, SQP_SOUND);
        i = v >= 0 ? PART_INST(v) : base;
        i = ((i + d) % NINST + NINST) % NINST;
        if (i == base)
            sq_post(SQ_DEL_LOCK, s, SQP_SOUND, 0);
        else
            sq_post(SQ_SET_LOCK, s, SQP_SOUND, PART(i, insts[i]->def.algo));
    }
    k = pt_first();
    if (k >= 0) {
        int v = sq_lock_get(sqi.sel, k, SQP_SOUND), i = ((v >= 0 ? PART_INST(v) : base) + d + 2 * NINST) % NINST;
        toast("SOUND ", 0, 0, 0, -1);
        put_s(toast_s + 6, insts[i]->name);
    }
}

/* 1: the sequencer took the turn */
static SMALL int pat_encoder(int enc, int d)
{
    int i = enc - H1_ENC_K1, clear = (btn_held >> H1_BTN_EDIT) & 1u, turn = d < 0 ? -1 : 1;
    sq_info(&sqi);
    if (pt_held) {
        pt_edited = pt_held;
        if (clear)
            btn_fired[H1_BTN_EDIT] = 1;
        if (enc == H1_ENC_SELECT)
            pt_field(SQS_MICRO, d);
        else if (enc == H1_ENC_ALGO)
            pt_move(d);
        else if (enc == H1_ENC_PRESET)
            pt_sound(turn);
        else if (pt_trig == 1) {
            if (i == 0) pt_move(d);
            else if (i == 1) pt_field(SQS_VEL, accel(enc, d));
            else if (i == 2) pt_field(SQS_LEN, accel(enc, d));
            else pt_field(SQS_COND, d);
        } else if (pt_trig == 2) {
            if (i == 0) pt_field(SQS_RETRIG, turn);
            else if (i == 1) pt_field(SQS_SLIDE, turn);
            else pt_lock(i == 2 ? SQP_LEVEL : SQP_PAN, accel(enc, d), clear);
        } else if (pt_param(page, i) >= 0) {
            int p = pt_param(page, i);
            pt_lock(p, p == SQP_SHAPE || p == SQP_TO || p == SQP_TIME ? d : accel(enc, d), clear);
        }
        return 1;
    }
    if (i < 0)
        return 0;
    if (pt_trig && pt_grid && page == PG_HOME) {     /* the track's settings */
        const SqTrack *tk = &sq_pattern()->trk[sqi.sel];
        if (pt_trig == 1) {
            if (i == 0) sq_post(SQ_TRACK_SET, sqi.sel, SQT_LEN, iclamp(tk->len + accel(enc, d), 1, SQ_STEPS));
            else if (i == 1) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SPEED, iclamp(tk->speed + turn, 0, SQ_NSPEED - 1));
            else if (i == 2) sq_post(SQ_TRACK_SET, sqi.sel, SQT_LEVEL, iclamp(tk->level + accel(enc, d), 0, 100));
            else sq_post(SQ_MLEN, iclamp(sq_pattern()->mlen + accel(enc, d), 1, SQ_STEPS), 0, 0);
        } else if (i == 0)
            sq_post(SQ_TRACK_SET, sqi.sel, SQT_PAN, iclamp(tk->pan + accel(enc, d), 0, 100));
        return 1;
    }
    if (sqi.live && pt_param(page, i) >= 0) {        /* live recording: the turn is written, the sound's own left */
        int p = pt_param(page, i), v = sq_auto_value(p);
        if (v < 0)
            v = sq_base_value(sqi.sel, p);
        v = iclamp(v + (p == SQP_SHAPE || p == SQP_TO || p == SQP_TIME ? d : accel(enc, d)), 0, pt_max(p));
        sq_post(SQ_AUTO, p, v, 0);
        knob_touch[i] = 0.0f;
        return 1;
    }
    return 0;
}

/* ---- buttons ------------------------------------------------------------------------------- */
static SMALL void pt_grid_set(int on)
{
    pt_grid = on;
    pt_trig = 0;
    pt_drop_holds();
    pt_follow = 1;
    if (on)
        page = PG_HOME;
    toast(on ? "GRID" : "GRID OFF", 0, 0, 0, -1);
}

/* 1: the sequencer took the button (and the usual handling is not to see it) */
static SMALL int pat_button(int btn, int down)
{
    sq_info(&sqi);
    if (down) {
        if (btn == H1_BTN_PLAY && (btn_held & (1u << H1_BTN_REC))) {      /* REC + PLAY: live recording */
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            btn_fired[H1_BTN_REC] = 3;
            if (pt_grid)
                pt_grid_set(0);
            sq_post(SQ_LIVE, 1, 0, 0);
            return 1;
        }
        if ((btn == H1_BTN_SEQ && (btn_held & (1u << H1_BTN_REC))) || (btn == H1_BTN_REC && (btn_held & (1u << H1_BTN_SEQ)))) {
            int other = btn == H1_BTN_SEQ ? H1_BTN_REC : H1_BTN_SEQ;
            btn_held |= 1u << btn;
            if (!btn_fired[other]) {
                sq_post(SQ_STEPREC, !sqi.steprec, 0, 0);
                if (!sqi.steprec)
                    page = PG_HOME;
            }
            btn_fired[btn] = btn_fired[other] = 3;
            return 1;
        }
        if (btn == H1_BTN_SAVE && (btn_held & (1u << H1_BTN_EDIT))) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            btn_fired[H1_BTN_EDIT] = 1;
            sq_post(SQ_UNDO, 0, 0, 0);
            toast(sq_can_undo() ? "UNDO" : "NO UNDO", 0, 0, 0, -1);
            return 1;
        }
        if ((btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && pt_held) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            pt_edited = pt_held;
            pt_move(btn == H1_BTN_OCTUP ? 12 : -12);
            return 1;
        }
        return 0;
    }
    if (btn_fired[btn])
        return 0;
    if (btn == H1_BTN_REC) {
        btn_held &= ~(1u << btn);
        if (sqi.live)
            sq_post(SQ_LIVE, 0, 0, 0);
        else if (sqi.steprec)
            sq_post(SQ_STEPREC, 0, 0, 0);
        else
            pt_grid_set(!pt_grid);
        return 1;
    }
    if (btn == H1_BTN_SEQ && pt_grid) {
        btn_held &= ~(1u << btn);
        pt_trig = page == PG_HOME ? (pt_trig + 1) % 3 : 1;
        page = PG_HOME;
        return 1;
    }
    if (btn == H1_BTN_EDIT && sqi.steprec && page == PG_HOME) {
        btn_held &= ~(1u << btn);
        sq_post(SQ_REST, 0, 0, 0);
        return 1;
    }
    if (btn == H1_BTN_HOME)
        pt_trig = 0;
    return 0;
}

/* ---- keys ---------------------------------------------------------------------------------- */
static SMALL int pt_what(void)                     /* the step, page, track or pattern op the keys held ask for */
{
    return (pt_mods >> BK_COPY & 1u) ? SQ_COPY : (pt_mods >> BK_PASTE & 1u) ? SQ_PASTE : (pt_mods >> BK_CLEAR & 1u) ? SQ_CLEAR : 0;
}

static SMALL void pt_op(int op, int kind, int b)
{
    static const char *const KIND[4] = {"STEP", "PAGE", "TRACK", "PATTERN"};
    if (op == SQ_PASTE && kind == SQC_PATTERN && !sq_paste_fits(b)) {
        toast("NO ROOM", 0, 0, 0, -1);
        return;
    }
    sq_post(op, kind, b, 0);
    toast(op == SQ_COPY ? "COPY " : op == SQ_PASTE ? "PASTE " : "CLEAR ", 0, 0, 0, -1);
    put_s(toast_s + (op == SQ_COPY ? 5 : 6), KIND[kind]);
}

static SMALL void pt_black(int b, int down)
{
    int op = pt_what();
    if (!down) {
        pt_mods &= (uint16_t)~(1u << b);
        if (b == BK_FILL)
            sq_post(SQ_FILL, 0, 0, 0);
        return;
    }
    pt_mods |= (uint16_t)(1u << b);
    if (b <= BK_PAGE4) {
        if (op)
            pt_op(op, SQC_PAGE, b);
        else if (b * 16 >= sqi.len)
            toast("PAST END", 0, 0, 0, -1);
        else {
            pt_follow = !pt_follow && b == pt_page;  /* the page shown again: follow the playhead */
            pt_page = b;
            pt_drop_holds();
            toast("PAGE ", b + 1, 1, pt_follow ? " FOLLOW" : 0, -1);
        }
    } else if (b == BK_FILL) {
        sq_post(SQ_FILL, 1, 0, 0);
        toast("FILL", 0, 0, 0, -1);
    } else if (b == BK_MUTE)
        toast("MUTE: 1-8", 0, 0, 0, -1);
    else if (b == BK_TRK) {
        if (op)
            pt_op(op, SQC_TRACK, 0);
        else
            toast("TRACK: 1-8", 0, 0, 0, -1);
    } else if (b == BK_PTN) {
        pt_chain = 0;
        toast("PATTERN: 1-4", 0, 0, 0, -1);
    }
}

static SMALL void pt_track_key(int w)
{
    sq_post(SQ_SELECT, w, 0, 0);
}

static SMALL void pt_mute_key(int w)
{
    int m = !sq_pattern()->trk[w].mute;
    sq_post(SQ_TRACK_SET, w, SQT_MUTE, m);
    toast("TRACK ", w + 1, 1, m ? " MUTED" : " ON", -1);
}

static SMALL void pt_pattern_key(int w)
{
    int op = pt_what();
    if (op) {
        pt_op(op, SQC_PATTERN, w);
        return;
    }
    sq_post(SQ_PATTERN, w, pt_chain > 0, 0);
    toast(pt_chain > 0 ? "CHAIN " : sqi.playing && w != sqi.pat ? "NEXT " : "PATTERN ", w + 1, 1, 0, -1);
    pt_chain++;
}

/* 1: the key was the sequencer's (it plays no note) */
static SMALL int pat_key(int key, int down)
{
    int w, b, edit = (btn_held >> H1_BTN_EDIT) & 1u;
    for (w = 0; w < 16 && WHITE_KEY[w] != key; w++)
        ;
    for (b = 0; b < 11 && BLACK_KEY[b] != key; b++)
        ;
    sq_info(&sqi);
    if (!down) {                                  /* what was taken on the way down ends here */
        if (b < 11 && (pt_mods >> b & 1u)) {
            pt_black(b, 0);
            return 1;
        }
        if (w < 16 && (pt_down >> w & 1u)) {
            pt_down &= (uint16_t)~(1u << w);
            if (pt_held >> w & 1u) {
                if (!(pt_fresh >> w & 1u) && !(pt_edited >> w & 1u) && now - pt_ms[w] < PT_TAP_MS)
                    sq_post(SQ_TOGGLE, pt_abs(w), 0, 0);
                pt_held &= (uint16_t)~(1u << w);
                pt_fresh &= (uint16_t)~(1u << w);
                pt_edited &= (uint16_t)~(1u << w);
            }
            return 1;
        }
        return 0;
    }
    if (!pt_grid) {                               /* EDIT held: tracks, mutes and patterns, from anywhere */
        if (!edit || sqi.steprec)
            return 0;
        btn_fired[H1_BTN_EDIT] = 1;
        if (w < 16) {
            pt_down |= (uint16_t)(1u << w);
            if (w < 8) pt_track_key(w);
            else pt_mute_key(w - 8);
        } else if (b < SQ_PATTERNS) {
            pt_chain = 0;
            pt_pattern_key(b);
        }
        return 1;
    }
    if (btn_held & (1u << H1_BTN_SEQ)) {          /* SEQ held: the keys play */
        btn_fired[H1_BTN_SEQ] = 1;
        return 0;
    }
    if (b < 11) {
        pt_black(b, 1);
        return 1;
    }
    pt_down |= (uint16_t)(1u << w);
    if (pt_mods >> BK_PTN & 1u) {
        if (w < SQ_PATTERNS)
            pt_pattern_key(w);
    } else if (pt_mods >> BK_TRK & 1u) {
        if (w < SQ_TRACKS)
            pt_track_key(w);
    } else if (pt_mods >> BK_MUTE & 1u) {
        if (w < SQ_TRACKS)
            pt_mute_key(w);
    } else if (pt_abs(w) >= sqi.len)
        toast("PAST END", 0, 0, 0, -1);
    else if (pt_what())
        pt_op(pt_what(), SQC_STEP, pt_abs(w));
    else if (edit) {
        btn_fired[H1_BTN_EDIT] = 1;
        sq_post(SQ_LOCKTRIG, pt_abs(w), 0, 0);
    } else if (!sq_step_used(sqi.sel, pt_abs(w)) && sq_trigs_full())
        toast("TRIGS FULL", 0, 0, 0, -1);
    else {
        pt_held |= (uint16_t)(1u << w);
        pt_ms[w] = now;
        if (!sq_step_used(sqi.sel, pt_abs(w))) {
            pt_fresh |= (uint16_t)(1u << w);
            sq_post(SQ_TOGGLE, pt_abs(w), 0, 0);
        }
    }
    return 1;
}

/* ---- lights --------------------------------------------------------------------------------- */
static SMALL int pat_key_leds(uint32_t *out)
{
    uint32_t m = 0;
    int i, slow = fractf(tsec * 2.2f) < 0.6f, fast = fractf(tsec * 6.0f) < 0.5f;
    int edit = (btn_held >> H1_BTN_EDIT) & 1u;
    if (!pt_grid && !(edit && !sqi.steprec))
        return 0;
    if (!pt_grid || (pt_mods >> BK_TRK & 1u)) {
        for (i = 0; i < SQ_TRACKS; i++)
            if (i == sqi.sel ? slow : sq_track_used(i))
                m |= 1u << WHITE_KEY[i];
        if (!pt_grid)
            for (i = 0; i < SQ_TRACKS; i++)
                if (!sq_pattern()->trk[i].mute)
                    m |= 1u << WHITE_KEY[8 + i];
    } else if (pt_mods >> BK_MUTE & 1u) {
        for (i = 0; i < SQ_TRACKS; i++)
            if (!sq_pattern()->trk[i].mute)
                m |= 1u << WHITE_KEY[i];
    } else if (pt_mods >> BK_PTN & 1u) {
        for (i = 0; i < SQ_PATTERNS; i++)
            if (i == sqi.pat ? slow : i == sqi.queued ? fast : sq_pattern_used(i))
                m |= 1u << WHITE_KEY[i];
    } else {
        for (i = 0; i < 16; i++) {
            int s = pt_abs(i), f;
            int on;
            if (s >= sqi.len)
                continue;
            f = sq_step(sqi.sel, s)->flags;
            on = (f & SQF_TRIG) || ((f & SQF_LOCK) && fast);
            if (pt_held >> i & 1u)
                on = 1;
            if ((sqi.playing && s == sqi.at) || (sqi.steprec && s == sqi.cursor && slow))
                on = !on;
            if (on)
                m |= 1u << WHITE_KEY[i];
        }
    }
    for (i = 0; i < 4; i++)                        /* the page keys: the one shown, the one playing blinks */
        if (i * 16 < sqi.len && (i == pt_page || (sqi.playing && i == sqi.at / 16 && slow)))
            m |= 1u << BLACK_KEY[i];
    for (i = BK_FILL; i < 11; i++)
        if (pt_mods >> i & 1u)
            m |= 1u << BLACK_KEY[i];
    *out = m;
    return 1;
}

/* ---- the screen ----------------------------------------------------------------------------- */
static SMALL void pt_note_name(int n, char *out)
{
    out = put_s(out, O_ROOT[n % 12]);
    put_i(out, n / 12 - 1);
}

static SMALL void pt_column(int i, const char *name, const char *value, int lit)
{
    f32 x = 30.0f + (f32)i * 60.0f;
    fit_text(x, 29.0f, name, 8.0f, 54.0f, 0.55f);
    fit_text(x, 43.0f, value, 14.0f, 54.0f, 1.0f);
    if (lit)
        g_line(x - 14.0f, 61.0f, x + 14.0f, 61.0f, 3.0f, 1.0f);
}

static SMALL void draw_columns(void)
{
    const SqTrack *tk = &sq_pattern()->trk[sqi.sel];
    int s = pt_first(), i;
    char buf[16];
    if (pt_trig && s < 0) {                        /* the track's */
        if (pt_trig == 1) {
            put_i(buf, tk->len);
            pt_column(0, "LENGTH", buf, 0);
            pt_column(1, "SPEED", sq_speed_name(tk->speed), 0);
            put_i(buf, tk->level);
            pt_column(2, "LEVEL", buf, 0);
            put_i(buf, sq_pattern()->mlen);
            pt_column(3, "MASTER", buf, 0);
        } else {
            put_i(buf, tk->pan);
            pt_column(0, "PAN", buf, 0);
        }
        return;
    }
    if (pt_trig) {
        const SqStep *q = sq_step(sqi.sel, s);
        if (pt_trig == 1) {
            if (q->note[0])
                pt_note_name(q->note[0] - 1, buf);
            else
                put_s(buf, "-");
            pt_column(0, "NOTE", buf, 0);
            put_i(buf, q->vel);
            pt_column(1, "VEL", buf, 0);
            put_i(buf, q->len / 4);                /* in steps and quarters of one */
            if (q->len % 4) {
                static const char *const F[4] = {"", ".25", ".5", ".75"};
                for (i = 0; buf[i]; i++)
                    ;
                put_s(buf + i, F[q->len % 4]);
            }
            pt_column(2, "LENGTH", buf, 0);
            sq_cond_name(q->cond, buf);
            pt_column(3, "COND", buf, q->cond != 0);
        } else {
            pt_column(0, "RETRIG", sq_retrig_name(q->retrig), q->retrig != 0);
            pt_column(1, "SLIDE", q->flags & SQF_SLIDE ? "ON" : "OFF", (q->flags & SQF_SLIDE) != 0);
            put_i(buf, pt_value(s, SQP_LEVEL));
            pt_column(2, "LEVEL", buf, sq_lock_get(sqi.sel, s, SQP_LEVEL) >= 0);
            put_i(buf, pt_value(s, SQP_PAN));
            pt_column(3, "PAN", buf, sq_lock_get(sqi.sel, s, SQP_PAN) >= 0);
        }
        return;
    }
    for (i = 0; i < 4; i++) {                      /* the four knobs: a held trig's locks underlined */
        int v = s >= 0 ? pt_value(s, i) : sq_auto_value(i) >= 0 ? sq_auto_value(i) : KNOBS_NOW(st.inst)[i];
        int snd = s >= 0 ? sq_lock_get(sqi.sel, s, SQP_SOUND) : -1;
        put_i(buf, v);
        pt_column(i, insts[snd >= 0 ? PART_INST(snd) : st.inst]->knob[i], buf,
                  s >= 0 && sq_lock_get(sqi.sel, s, i) >= 0);
    }
}

static SMALL APART void draw_grid(void)
{
    const SqPattern *p = sq_pattern();
    char buf[24], *d;
    int i;
    g_mode(G_MAX);
    g_dim(1.0f);
    d = put_s(buf, "P");
    d = put_i(d, sqi.pat + 1);
    d = put_s(d, "  T");
    d = put_i(d, sqi.sel + 1);
    d = put_s(d, " ");
    put_s(d, insts[st.inst]->name);
    g_text(8.0f, 6.0f, buf, 11.0f, 1.6f, 1.0f, 0);
    g_text(200.0f, 6.0f, sqi.steprec ? "STEP" : sqi.playing ? "PLAY" : "GRID", 11.0f, 1.6f, 0.7f, 0);
    draw_columns();
    for (i = 0; i < 16; i++) {
        int s = pt_abs(i), col = i & 7, f, locked;
        f32 x = 6.0f + (f32)col * 29.0f, y = i < 8 ? 68.0f : 118.0f;
        const SqStep *q;
        if (s >= sqi.len) {
            g_disc(x + 13.0f, y + 22.0f, 1.0f, 0.3f);
            continue;
        }
        q = sq_step(sqi.sel, s);
        f = q->flags;
        locked = sq_locked_mask(sqi.sel, s) != 0;
        if (f & SQF_TRIG) {
            g_rect(x + 2.0f, y + 2.0f, 23.0f, 40.0f, 0.3f);
            if (q->note[0]) {
                pt_note_name(q->note[0] - 1, buf);
                fit_text(x + 13.5f, y + 16.0f, buf, 9.0f, 22.0f, 1.0f);
            }
        } else if (f & SQF_LOCK) {
            g_line(x + 6.0f, y + 22.0f, x + 21.0f, y + 22.0f, 2.0f, 0.8f);
        }
        {                                          /* the frame: bright on a beat, heavy when held */
            f32 a = pt_held >> i & 1u ? 1.0f : (s & 3) == 0 ? 0.6f : 0.25f, w = pt_held >> i & 1u ? 3.0f : 1.2f;
            g_line(x + 1.0f, y, x + 26.0f, y, w, a);
            g_line(x + 1.0f, y + 44.0f, x + 26.0f, y + 44.0f, w, a);
            g_line(x + 1.0f, y, x + 1.0f, y + 44.0f, w, a);
            g_line(x + 26.0f, y, x + 26.0f, y + 44.0f, w, a);
        }
        if (locked)
            g_disc(x + 13.5f, y + 8.0f, 2.5f, 1.0f);
        if (q->cond && (f & (SQF_TRIG | SQF_LOCK)))
            g_text(x + 13.5f, y + 31.0f, "?", 8.0f, 1.2f, 1.0f, 1);
        if (q->retrig && (f & SQF_TRIG)) {
            g_disc(x + 7.0f, y + 37.0f, 1.3f, 1.0f);
            g_disc(x + 13.5f, y + 37.0f, 1.3f, 1.0f);
            g_disc(x + 20.0f, y + 37.0f, 1.3f, 1.0f);
        }
        if (q->micro && (f & SQF_TRIG)) {
            f32 mx = x + 13.5f + (f32)q->micro * 0.45f;
            g_line(mx, y + 40.0f, mx, y + 43.0f, 2.0f, 1.0f);
        }
        if ((sqi.playing && s == sqi.at) || (sqi.steprec && s == sqi.cursor))
            g_line(x + 3.0f, y + 47.0f, x + 24.0f, y + 47.0f, 3.0f, 1.0f);
    }
    for (i = 0; i < 4; i++) {                      /* pages */
        f32 x = 96.0f + (f32)i * 16.0f;
        if (i * 16 >= sqi.len)
            g_disc(x, 175.0f, 1.0f, 0.3f);
        else
            g_disc(x, 175.0f, i == pt_page ? 4.0f : 2.0f, sqi.playing && i == sqi.at / 16 ? 1.0f : 0.55f);
    }
    for (i = 0; i < SQ_TRACKS; i++) {              /* tracks: lit with trigs, barred when muted */
        f32 x = 14.0f + (f32)i * 27.0f;
        buf[0] = (char)('1' + i);
        buf[1] = 0;
        g_text(x + 9.0f, 186.0f, buf, 10.0f, 1.4f, i == sqi.sel ? 1.0f : sq_track_used(i) ? 0.65f : 0.3f, 1);
        if (i == sqi.sel)
            g_line(x + 3.0f, 201.0f, x + 15.0f, 201.0f, 2.5f, 1.0f);
        if (p->trk[i].mute)
            g_line(x + 2.0f, 191.0f, x + 16.0f, 191.0f, 1.5f, 1.0f);
    }
    if (toast_t > 1.25f || !toast_s[0])           /* (a toast has the foot while it shows) */
        g_text(120.0f, 226.0f, "PG1 2 3 4  FIL MUT TRK PTN  CPY PST CLR", 7.0f, 1.0f, 0.45f, 1);
}
