/* h1 - the pattern sequencer's panel and screen (seq.c). A part of ui.c, included there: it shares
 * ui.c's toasts, pages and button state.
 *
 * REC is grid recording: the sixteen white keys are the trigs of a page of the track in hand.
 *   tap a trig        put one there (the track's last chord), or take it away
 *   hold a trig       the knobs lock that step (the home knobs, or the ENV, LFO or FX page's);
 *                     ALGORITHM: an algorithm lock, OCT: an octave, SELECT: micro timing, PRESETS: a sound
 *                     lock; PLAY (stopped): hear it; pitch is on the TRIG page's first knob;
 *                     EDIT held as well: a knob takes its lock away. Several trigs may be held.
 *   SEQ               TRIG pages: NOTE VEL LEN COND, then RETRIG SLIDE LEVEL PAN. With no trig held:
 *                     the track's LEN SPEED LEVEL MASTER, then PAN
 *   EDIT + trig       a lock trig (no note)
 *   SEQ held + keys   play, without leaving the grid
 * The black keys: PAGE 1-4, FILL, MUTE, TRK, PTN, COPY, PASTE, CLEAR.
 * REC held + PLAY, or PLAY held + REC: live recording (the keys play; knobs turned are recorded as locks).
 *   CLEAR (top black key) held then: live erase. A key held wipes its note, a knob touched wipes its
 *   locks, from every step the playhead passes until CLEAR goes up.
 * While running, PLAY stops on the way up (so PLAY then REC goes into live recording without a stop).
 * SEQ + REC: step recording. */

static const uint8_t BLACK_KEY[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
/* the black keys, F#3 up (the proposal's map): groups of 3, 2, 3, 2 and 1 */
enum { BK_TRK, BK_PTN, BK_BANK, BK_MUTE, BK_FILL, BK_COPY, BK_CLEAR, BK_PASTE, BK_KEYS, BK_SOUND, BK_TAP };
#define PT_TAP_MS 350u

static int pt_grid, pt_trig, pt_page, pt_follow = 1;
static uint16_t pt_held, pt_fresh, pt_edited, pt_down;   /* trigs, by key of the page */
static uint32_t pt_ms[16];
static uint16_t pt_mods;                                  /* black keys down, by BK_* */
static int pt_chain;                                      /* patterns tapped since PTN went down */
static SqInfo sqi;
static int pt_inst = -1, pt_pat, pt_sel, pt_live_was;
static int pt_erase;                                      /* CLEAR held while recording live: live erase */
static int pt_keys;                                       /* KEYS mode: the 27 keys a keyboard for the track */
static int pt_mute;                                       /* mute mode: white keys 1-8 mute, EDIT + key solos */
static int pt_opused;                                     /* COPY/CLEAR/PASTE did something while held */
static uint32_t pt_tap_ms[4];                             /* TAP: the last taps */
static int pt_ntap;
static uint32_t pt_ekeys;                                 /* keys down in live erase, by key */

/* A drum track: SELECT chooses the drum (its lane, heard when nothing runs), the white keys are its
 * steps. The drums, in the lanes' order. */
static const uint8_t DRUM_OF[SQ_DRUMS] = {0, 2, 6, 10, 3, 1, 4, 5, 7, 8, 9, 11};
static const char *const DRUM_NAME[SQ_DRUMS] = {"KICK", "RIM", "SNARE", "CLAP", "LOW TOM", "MID TOM", "HAT", "HIGH TOM",
                                                "SHAKER", "COWBELL", "OPEN HAT", "CRASH"};
static const char *const DRUM_SHORT[SQ_DRUMS] = {"KIK", "RIM", "SNR", "CLP", "LT", "MT", "HAT", "HT", "SHK", "COW", "OHT", "CRS"};
static int pt_drum;                                       /* the drum chosen */
static int pt_daud;                                       /* the drum SELECT struck (note + 1), 0 none */
static uint32_t pt_daud_ms;
static uint16_t pt_has;                                   /* trigs of the page that had the drum as they went down */
static uint16_t pt_nmask;                                 /* note entry: the steps of the page being given notes */
static uint16_t pt_wipe;                                  /* drums to clear when EDIT goes up, bit d */

static SMALL int pt_drums(void) { return sq_is_drum(sqi.sel); }
static SMALL char *pt_tail(char *s) { while (*s) s++; return s; }

static SMALL void pat_init(void)
{
    pt_grid = pt_trig = pt_page = 0;
    pt_follow = 1;
    pt_held = pt_fresh = pt_edited = pt_down = pt_mods = 0;
    pt_chain = 0;
    pt_inst = -1;
    pt_live_was = 0;
    pt_drum = 0;
    pt_nmask = pt_wipe = pt_has = 0;
    pt_daud = 0;
    pt_erase = 0;
    pt_ekeys = 0;
    pt_keys = pt_mute = pt_opused = pt_ntap = 0;
}

static SMALL int pat_grid_shown(void) { return !pt_keys || sqi.steprec; }
static SMALL int pt_abs(int k) { return pt_page * 16 + k; }

static SMALL void pt_drop_holds(void)
{
    pt_held = pt_fresh = pt_edited = 0;
    pt_nmask = 0;
}

static SMALL void pt_toast_track(void)
{
    int t = sqi.sel;
    toast("TRACK ", t + 1, 1, 0, -1);
    put_s(put_s(toast_s + 7, " "), insts[PART_INST(sq_pattern()->trk[t].part)]->name);
}

static SMALL void pat_frame(void)
{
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
    if (pt_daud && now - pt_daud_ms > 300u) {    /* SELECT's drum lets go */
        eng_post(EV_NOTE_OFF, pt_daud - 1);
        pt_daud = 0;
    }
    if (sqi.live != pt_live_was) {
        pt_live_was = sqi.live;
        toast(sqi.live ? "LIVE REC" : "LIVE REC OFF", 0, 0, 0, -1);
    }
    if (pt_nmask) {
        /* (note entry holds its page) */
    } else if (!pt_held && pt_follow && sqi.playing)
        pt_page = sqi.at / 16;
    else if (!pt_held && sqi.steprec)
        pt_page = sqi.cursor / 16;
    if (pt_page * 16 >= sqi.len) {
        pt_page = 0;
        pt_nmask = 0;
    }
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
    if (param == SQP_RATE) return page_param(PG_LFO, 1)->max;   /* (past 100: the synced rates) */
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

static SMALL void pt_lock(int param, int d, int clear)
{
    int k, full = sq_pattern()->nlock >= SQ_LOCKS;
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

/* an algorithm lock: the trig's sound, on another algorithm of the instrument it plays (its PRESETS sound
 * lock's, if it has one, else the track's). The track's own part again: no lock. */
static SMALL void pt_algo_lock(int d)
{
    int k, base = sq_pattern()->trk[sqi.sel].part, shown = -1;
    if (!part_ok((uint32_t)base))
        base = PART(0, 0);
    for (k = 0; k < 16; k++) {
        int s = pt_abs(k), v, i, a;
        if (!(pt_held >> k & 1u))
            continue;
        v = sq_lock_get(sqi.sel, s, SQP_SOUND);
        if (v < 0 || !part_ok((uint32_t)v))
            v = base;
        i = PART_INST(v);
        a = iclamp(PART_ALGO(v) + d, 0, NALGOS(i) - 1);
        if (PART(i, a) == base)
            sq_post(SQ_DEL_LOCK, s, SQP_SOUND, 0);
        else
            sq_post(SQ_SET_LOCK, s, SQP_SOUND, PART(i, a));
        if (shown < 0)
            shown = PART(i, a);
    }
    if (shown >= 0)
        toast("ALGO ", PART_ALGO(shown) + 1, 1, 0, -1);
}

/* 1: the sequencer took the turn */
static SMALL int pat_encoder(int enc, int d)
{
    int i = enc - H1_ENC_K1, clear = (btn_held >> H1_BTN_EDIT) & 1u, turn = d < 0 ? -1 : 1;
    sq_info(&sqi);
    if (pt_nmask && enc == H1_ENC_SELECT) {
        int k;
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        k = iclamp(pt_abs(k) + turn, 0, sqi.len - 1);
        pt_page = k / 16;
        pt_nmask = (uint16_t)(1u << (k % 16));
        return 1;
    }
    if (enc == H1_ENC_SELECT && !pt_held && !clear && page == PG_HOME && pt_drums() && pat_grid_shown() && !sqi.steprec) {
        int row, d;
        for (row = 0; row < SQ_DRUMS && DRUM_OF[row] != pt_drum; row++)
            ;
        row = iclamp(row + turn, 0, SQ_DRUMS - 1);
        d = pt_drum = DRUM_OF[row];
        if (pt_daud)                             /* (the last one struck lets go first) */
            eng_post(EV_NOTE_OFF, pt_daud - 1);
        pt_daud = 0;
        if (!sqi.playing) {                      /* stopped: the drum is struck, as a key held a moment */
            eng_post_note(1, 60 + d, KEYVEL[opt[OPT_KEYVEL]], 0);
            pt_daud = 60 + d + 1;
            pt_daud_ms = now;
        }
        toast(DRUM_NAME[d], 0, 0, 0, -1);
        if (sq_drum_mutes(sqi.sel) >> d & 1)
            put_s(pt_tail(toast_s), " MUTED");
        return 1;
    }
    if (pt_held) {
        pt_edited = pt_held;
        if (clear)
            btn_fired[H1_BTN_EDIT] = 1;
        if (enc == H1_ENC_SELECT)
            pt_field(SQS_MICRO, d);
        else if (enc == H1_ENC_ALGO)
            pt_algo_lock(turn);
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
            int step = p == SQP_SHAPE || p == SQP_TO || p == SQP_TIME ? d : accel(enc, d);
            int k;
            if (p == SQP_RATE)                       /* (from the first trig held) */
                for (k = 0; k < 16; k++)
                    if (pt_held >> k & 1u) {
                        step = lfo_rate_step(pt_value(pt_abs(k), p), step, d);
                        break;
                    }
            pt_lock(p, step, clear);
        }
        return 1;
    }
    if (enc == H1_ENC_ALGO && !pt_keys && !clear) {   /* ALGORITHM: the pattern, queued while playing */
        int from = sqi.queued >= 0 ? sqi.queued : sqi.pat, to = iclamp(from + turn, 0, SQ_PATTERNS - 1);
        if (to != from) {
            sq_post(SQ_PATTERN, to, 0, 0);
            toast(sqi.playing && to != sqi.pat ? "NEXT " : "PATTERN ", to + 1, 1, 0, -1);
        }
        return 1;
    }
    if (enc == H1_ENC_ALGO && clear)             /* (EDIT + ALGORITHM: the track's algorithm) */
        btn_fired[H1_BTN_EDIT] = 1;
    if (enc == H1_ENC_PRESET && !pt_keys) {      /* PRESET: the track (EDIT held, or KEYS: its instrument) */
        if (clear) {
            btn_fired[H1_BTN_EDIT] = 1;
            return 0;
        }
        if (iclamp(sqi.sel + turn, 0, SQ_TRACKS - 1) != sqi.sel)
            sq_post(SQ_SELECT, iclamp(sqi.sel + turn, 0, SQ_TRACKS - 1), 0, 0);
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
    if (sqi.live && pt_erase && pt_param(page, i) >= 0) {   /* live erase: its locks go as the playhead passes */
        sq_post(SQ_ERASE, SQE_PARAM, pt_param(page, i), 0);
        toast("ERASE ", 0, 0, 0, -1);
        {
            const char *nm = page == PG_HOME ? insts[st.inst]->knob[i] : page_param(page, i)->name;
            put_s(toast_s + 6, nm ? nm : "LOCKS");
        }
        knob_touch[i] = 0.0f;
        return 1;
    }
    if (sqi.live && pt_param(page, i) >= 0) {        /* live recording: the turn is written, the sound's own left */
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
static void pt_keys_set(int on);
/* ---- buttons ------------------------------------------------------------------------------- */
static SMALL void pt_grid_set(int on)
{
    pt_grid = on;
    pt_trig = 0;
    pt_drop_holds();
    pt_follow = 1;
    if (on)
        page = PG_HOME;
    if (on && pt_keys)
        pt_keys = 0;                              /* (REC from KEYS: the grid, recording) */
    toast(on ? "GRID REC" : "GRID REC OFF", 0, 0, 0, -1);
}

/* 1: the sequencer took the button (and the usual handling is not to see it) */
static SMALL int pat_button(int btn, int down)
{
    sq_info(&sqi);
    if (down) {
        if (pt_nmask && (btn == H1_BTN_SEL || btn == H1_BTN_SEQ || btn == H1_BTN_HOME || btn == H1_BTN_REC)) {
            btn_held |= 1u << btn;                /* note entry done */
            btn_fired[btn] = 3;
            pt_nmask = 0;
            toast("NOTES SET", 0, 0, 0, -1);
            return 1;
        }
        if (btn == H1_BTN_SEL && pt_held && pt_grid) {    /* a trig held: SEL, and play its notes */
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            if (pt_drums())
                toast("DRUMS: SELECT", 0, 0, 0, -1);
            else {
                uint16_t m = pt_held;
                pt_drop_holds();
                pt_nmask = m;
                page = PG_HOME;
                pt_trig = 0;
            }
            return 1;
        }
        if (btn == H1_BTN_PLAY && pt_held && pt_grid && !sqi.playing) {  /* a trig held, stopped: hear it */
            int k;
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            pt_edited = pt_held;                  /* (its key going up does not take it away) */
            for (k = 0; k < 16; k++)
                if (pt_held >> k & 1u)
                    sq_post(SQ_AUDITION, pt_abs(k), 0, 0);
            return 1;
        }
        /* Live recording: REC held and PLAY, or PLAY held and REC. Stopped, PLAY starts at once; running,
         * it stops on the way up, unless REC went down meanwhile. The grid stays as it was. */
        if ((btn == H1_BTN_PLAY && (btn_held & (1u << H1_BTN_REC))) ||
            (btn == H1_BTN_REC && (btn_held & (1u << H1_BTN_PLAY)))) {
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[H1_BTN_PLAY] = btn_fired[H1_BTN_REC] = 3;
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
            toast("UNDO", 0, 0, 0, -1);
            return 1;
        }
        if ((btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && !pt_held && !pt_keys && !pt_nmask) {
            int other = btn == H1_BTN_OCTUP ? H1_BTN_OCTDN : H1_BTN_OCTUP;
            btn_held |= 1u << btn;                /* the grid: OCT - / OCT + turn the page of steps */
            btn_ms[btn] = now;
            btn_fired[btn] = 0;                   /* (both held a second is still the USB host) */
            if (!(btn_held >> other & 1u))
                pt_page_go(btn == H1_BTN_OCTUP ? 1 : -1);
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
    if (btn == H1_BTN_PLAY) {                     /* running, and PLAY only: it stops */
        btn_held &= ~(1u << btn);
        if (sqi.playing)
            eng_post(EV_PLAY, 0);
        return 1;
    }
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
    if (btn == H1_BTN_SEQ && now - btn_ms[btn] > 550u) {
        btn_held &= ~(1u << btn);                 /* held (to play keys on the grid): nothing on the way up */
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

/* ---- keys ----------------------------------------------------------------------------------
 * Grid mode (from the start): the white keys are the steps of the page shown (OCT - / OCT + turn the
 * page), the black keys the function keys. REC lit is grid recording: a tap puts a trig or takes it
 * away, a held trig takes locks. Not recording, a white key is heard (stopped) as its step sounds.
 * KEYS mode: every key plays the track in hand; EDIT + KEYS (C#5), or REC, back to the grid. */
static SMALL int pt_what(void)                     /* the step, page, track or pattern op the keys held ask for */
{
    return (pt_mods >> BK_COPY & 1u) ? SQ_COPY : (pt_mods >> BK_PASTE & 1u) ? SQ_PASTE : (pt_mods >> BK_CLEAR & 1u) ? SQ_CLEAR : 0;
}

static SMALL void pt_op(int op, int kind, int b)
{
    static const char *const KIND[4] = {"STEP", "PAGE", "TRACK", "PATTERN"};
    sq_post(op, kind, b, 0);
    toast(op == SQ_COPY ? "COPY " : op == SQ_PASTE ? "PASTE " : "CLEAR ", 0, 0, 0, -1);
    put_s(toast_s + (op == SQ_COPY ? 5 : 6), KIND[kind]);
    pt_opused = 1;
}

static SMALL void pt_keys_set(int on)
{
    pt_keys = on;
    pt_drop_holds();
    pt_mods = 0;
    page = PG_HOME;
    toast(on ? "KEYS" : "GRID", 0, 0, 0, -1);
}

static SMALL void pt_page_go(int d)                /* OCT - / OCT +: the page of steps shown */
{
    int last = (sqi.len - 1) / 16, p = iclamp(pt_page + d, 0, last);
    if (p == pt_page) {
        toast(d < 0 ? "FIRST PAGE" : "LAST PAGE", 0, 0, 0, -1);
        return;
    }
    pt_page = p;
    pt_follow = !sqi.playing || p == sqi.at / 16;  /* (on the playing page: it follows again) */
    pt_drop_holds();
    toast("PAGE ", p + 1, 1, 0, -1);
    put_s(pt_tail(toast_s), p == 0 ? " 1-16" : p == 1 ? " 17-32" : p == 2 ? " 33-48" : " 49-64");
}

static SMALL void pt_tap(void)                     /* TAP: the tempo from the last taps */
{
    int i, n;
    uint32_t span;
    if (pt_ntap && now - pt_tap_ms[0] > 2000u)
        pt_ntap = 0;                              /* (a pause: a new count) */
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

static SMALL void pt_black(int b, int down)
{
    int op = pt_what();
    if (!down) {
        pt_mods &= (uint16_t)~(1u << b);
        if (b == BK_FILL)
            sq_post(SQ_FILL, 0, 0, 0);
        if ((b == BK_COPY || b == BK_PASTE || b == BK_CLEAR) && !pt_opused && !pt_what())
            pt_op(b == BK_COPY ? SQ_COPY : b == BK_PASTE ? SQ_PASTE : SQ_CLEAR, SQC_PAGE, pt_page);   /* alone: the page */
        return;
    }
    pt_mods |= (uint16_t)(1u << b);
    if (b == BK_COPY || b == BK_PASTE || b == BK_CLEAR) {
        int nop = b == BK_COPY ? SQ_COPY : b == BK_PASTE ? SQ_PASTE : SQ_CLEAR, k;
        if (op && op != nop)
            return;
        pt_opused = 0;
        if (pt_held) {                            /* a trig held: that step */
            for (k = 0; k < 16; k++)
                if (pt_held >> k & 1u)
                    pt_op(nop, SQC_STEP, pt_abs(k));
            pt_edited = pt_held;
        } else if (pt_mods >> BK_TRK & 1u)
            pt_op(nop, SQC_TRACK, 0);
    } else if (b == BK_TRK) {
        if (op) {
            pt_op(op, SQC_TRACK, 0);
            pt_mods &= (uint16_t)~(1u << b);
        } else
            toast("TRACK: 1-8", 0, 0, 0, -1);
    } else if (b == BK_PTN) {
        pt_chain = 0;
        toast("PATTERN: 1-4", 0, 0, 0, -1);
    } else if (b == BK_BANK)
        toast("BANK A", 0, 0, 0, -1);
    else if (b == BK_MUTE) {
        pt_mute = !pt_mute;
        pt_drop_holds();
        toast(pt_mute ? "MUTE MODE" : "MUTE MODE OFF", 0, 0, 0, -1);
    } else if (b == BK_FILL) {
        sq_post(SQ_FILL, 1, 0, 0);
        toast("FILL", 0, 0, 0, -1);
    } else if (b == BK_KEYS)
        pt_keys_set(1);
    else if (b == BK_SOUND)
        toast("SOUND: EDIT+PRESET", 0, 0, 0, -1);
    else if (b == BK_TAP)
        pt_tap();
}

static SMALL void pt_track_key(int w)
{
    sq_post(SQ_SELECT, w, 0, 0);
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
        if (pt_ekeys >> key & 1u) {
            pt_ekeys &= ~(1u << key);
            sq_post(SQ_ERASE, SQE_NOTE_OFF, key_note_of(key), 0);
            return 1;
        }
        if (b == BK_CLEAR && pt_erase) {
            pt_erase = 0;
            pt_ekeys = 0;
            pt_mods &= (uint16_t)~(1u << b);
            sq_post(SQ_ERASE, SQE_END, 0, 0);
            return 1;
        }
        if (b < 11 && (pt_mods >> b & 1u)) {
            pt_black(b, 0);
            return 1;
        }
        if (w < 16 && (pt_down >> w & 1u)) {
            pt_down &= (uint16_t)~(1u << w);
            if (pt_held >> w & 1u) {
                if (!(pt_fresh >> w & 1u) && !(pt_edited >> w & 1u) && now - pt_ms[w] < PT_TAP_MS) {
                    if (pt_has >> w & 1u)
                        sq_post(SQ_DRUM, pt_abs(w), pt_drum, 0);
                    else
                        sq_post(SQ_TOGGLE, pt_abs(w), 0, 0);
                }
                pt_held &= (uint16_t)~(1u << w);
                pt_fresh &= (uint16_t)~(1u << w);
                pt_edited &= (uint16_t)~(1u << w);
            }
            return 1;
        }
        return 0;
    }
    if (pt_keys) {                                /* KEYS: every key plays; EDIT + KEYS back to the grid */
        if (b == BK_KEYS && edit) {
            btn_fired[H1_BTN_EDIT] = 1;
            pt_keys_set(0);
            return 1;
        }
        return 0;
    }
    if (b == BK_MUTE && pt_drums() && (btn_held & (1u << H1_BTN_SEQ))) {
        btn_fired[H1_BTN_SEQ] = 1;               /* SEQ + MUTE on a drum track: the lane chosen muted, or on */
        sq_post(SQ_DRUM_MUTE, pt_drum, 0, 0);
        toast(DRUM_NAME[pt_drum], 0, 0, 0, -1);
        put_s(pt_tail(toast_s), sq_drum_mutes(sqi.sel) >> pt_drum & 1 ? " ON" : " MUTED");
        return 1;
    }
    if (sqi.live && !edit && b == BK_CLEAR) {    /* recording live: CLEAR is the live erase */
        pt_erase = 1;
        pt_mods |= (uint16_t)(1u << b);
        toast("ERASE: KEYS, KNOBS", 0, 0, 0, -1);
        return 1;
    }
    if (sqi.live && !edit && pt_erase) {          /* CLEAR held: that note goes from the trigs passed */
        pt_ekeys |= 1u << key;
        sq_post(SQ_ERASE, SQE_NOTE_ON, key_note_of(key), 0);
        return 1;
    }
    if (pt_nmask)                                 /* note entry: the keys play */
        return 0;
    if (btn_held & (1u << H1_BTN_SEQ)) {          /* SEQ held: the keys play */
        btn_fired[H1_BTN_SEQ] = 1;
        return 0;
    }
    if (b < 11) {                                 /* the black keys: always the functions */
        if (edit)
            btn_fired[H1_BTN_EDIT] = 1;
        pt_black(b, 1);
        return 1;
    }
    if (sqi.live && !edit && !(pt_mods & (1u << BK_TRK | 1u << BK_PTN)) && !pt_mute)
        return 0;                                 /* recording live: the white keys play, and are recorded */
    pt_down |= (uint16_t)(1u << w);
    if (pt_mods >> BK_PTN & 1u) {
        if (w < SQ_PATTERNS)
            pt_pattern_key(w);
    } else if (pt_mods >> BK_TRK & 1u) {
        if (w < SQ_TRACKS)
            pt_track_key(w);
    } else if (pt_mute) {
        if (w < SQ_TRACKS) {
            if (edit) {
                btn_fired[H1_BTN_EDIT] = 1;
                pt_solo_key(w);
            } else
                pt_mute_key(w);
        }
    } else if (pt_abs(w) >= sqi.len)
        toast("PAST END", 0, 0, 0, -1);
    else if (pt_what())
        pt_op(pt_what(), SQC_STEP, pt_abs(w));
    else if (!pt_grid) {                          /* not recording: the step heard (stopped) */
        if (!sqi.playing && sq_step_used(sqi.sel, pt_abs(w)))
            sq_post(SQ_AUDITION, pt_abs(w), 0, 0);
        else if (!sqi.playing)
            toast("REC: EDIT STEPS", 0, 0, 0, -1);
    } else if (edit) {
        btn_fired[H1_BTN_EDIT] = 1;
        sq_post(SQ_LOCKTRIG, pt_abs(w), 0, 0);
    } else {
        pt_held |= (uint16_t)(1u << w);
        pt_ms[w] = now;
        pt_has &= (uint16_t)~(1u << w);
        if (pt_drums()) {
            const SqStep *q = sq_step(sqi.sel, pt_abs(w));
            if ((q->flags & SQF_TRIG) && (sq_drum_bits(q) >> pt_drum & 1))
                pt_has |= (uint16_t)(1u << w);    /* (there: a tap takes this drum off) */
            else {
                pt_fresh |= (uint16_t)(1u << w);
                sq_post(SQ_DRUM, pt_abs(w), pt_drum, 1);
            }
        } else if (!sq_step_used(sqi.sel, pt_abs(w))) {
            pt_fresh |= (uint16_t)(1u << w);
            sq_post(SQ_TOGGLE, pt_abs(w), 0, 0);
        }
    }
    return 1;
}

/* note entry: a note just played goes onto the steps; keys down together make one chord */
static SMALL void pt_entry(int key, int note)
{
    int k, first = 1;
    if (!pt_nmask)
        return;
    for (k = 0; k < H1_NKEYS; k++)
        if (k != key && key_down[k])
            first = 0;
    for (k = 0; k < 16; k++)
        if (pt_nmask >> k & 1u)
            sq_post(SQ_STEP_NOTE, pt_abs(k), note, first);
}

/* ---- lights --------------------------------------------------------------------------------- */
static SMALL int pat_key_leds(uint32_t *out)
{
    uint32_t m = 0;
    int i, slow = fractf(tsec * 2.2f) < 0.6f, fast = fractf(tsec * 6.0f) < 0.5f;
    if (pt_nmask || pt_keys)
        return 0;
    if (pt_mods >> BK_TRK & 1u) {
        for (i = 0; i < SQ_TRACKS; i++)
            if (i == sqi.sel ? slow : sq_track_used(i))
                m |= 1u << WHITE_KEY[i];
    } else if (pt_mute) {                          /* lit: the track plays; 9-16: soloed */
        for (i = 0; i < SQ_TRACKS; i++)
            if (!(sq_pattern()->trk[i].mute & 1))
                m |= 1u << WHITE_KEY[i];
        for (i = 0; i < SQ_TRACKS; i++)
            if (sqi.solo >> i & 1)
                m |= 1u << WHITE_KEY[SQ_TRACKS + i];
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
            on = (f & SQF_TRIG) || ((f & SQF_LOCK) && slow);
            if (pt_drums())
                on = (f & SQF_TRIG) && (sq_drum_bits(sq_step(sqi.sel, s)) >> pt_drum & 1);
            if (pt_held >> i & 1u)
                on = fast;
            if ((sqi.playing && s == sqi.at) || (sqi.steprec && s == sqi.cursor && slow))
                on = !on;
            if (on)
                m |= 1u << WHITE_KEY[i];
        }
    }
    for (i = 0; i < 11; i++)                       /* the black keys: those held, and MUTE in mute mode */
        if ((pt_mods >> i & 1u) || (i == BK_MUTE && pt_mute))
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
            if (pt_drums())
                put_s(buf, DRUM_SHORT[pt_drum]);
            else if (q->note[0] && q->note[0] <= 128)
                pt_note_name(q->note[0] - 1, buf);
            else
                put_s(buf, "-");
            pt_column(0, pt_drums() ? "DRUM" : "NOTE", buf, 0);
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

/* a drum track's page: a lane a drum, the sixteen steps across */
static SMALL APART void draw_lanes(void)
{
    int row, i, mutes = sq_drum_mutes(sqi.sel);
    for (row = 0; row < SQ_DRUMS; row++) {
        int d = DRUM_OF[row], muted = mutes >> d & 1;
        f32 y = 70.0f + (f32)row * 8.6f, a = d == pt_drum ? 1.0f : muted ? 0.25f : 0.6f;
        g_text(4.0f, y - 3.5f, DRUM_SHORT[d], 7.0f, d == pt_drum ? 1.4f : 1.0f, a, 0);
        if (muted)
            g_line(3.0f, y, 25.0f, y, 1.2f, 0.9f);
        for (i = 0; i < 16; i++) {
            int s = pt_abs(i);
            f32 x = 36.0f + (f32)i * 12.6f;
            const SqStep *q;
            if (s >= sqi.len)
                continue;
            q = sq_step(sqi.sel, s);
            if ((q->flags & SQF_TRIG) && (sq_drum_bits(q) >> d & 1))
                g_disc(x, y, 3.2f, muted ? 0.3f : a < 0.9f ? 0.75f : 1.0f);
            else
                g_disc(x, y, (i & 3) == 0 ? 1.2f : 0.8f, d == pt_drum ? 0.6f : 0.25f);
        }
    }
    for (i = 0; i < 16; i++) {                     /* under the lanes: held, playing, locked */
        int s = pt_abs(i);
        f32 x = 36.0f + (f32)i * 12.6f;
        if (s >= sqi.len)
            continue;
        if (pt_held >> i & 1u)
            g_line(x, 66.0f, x, 167.0f, 1.0f, 0.5f);
        if (sq_locked_mask(sqi.sel, s))
            g_disc(x, 64.0f, 1.6f, 1.0f);
        if ((sqi.playing && s == sqi.at) || (sqi.steprec && s == sqi.cursor))
            g_line(x - 4.0f, 170.0f, x + 4.0f, 170.0f, 3.0f, 1.0f);
    }
}

/* note entry: the step's notes */
static SMALL void draw_notes(void)
{
    const SqStep *q;
    int k, j;
    char buf[12];
    for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
        ;
    q = sq_step(sqi.sel, pt_abs(k));
    for (j = 0; j < SQ_NOTES; j++) {
        if ((q->flags & SQF_TRIG) && q->note[j] && q->note[j] <= 128)
            pt_note_name(q->note[j] - 1, buf);
        else
            put_s(buf, "-");
        pt_column(j, "NOTE", buf, 0);
    }
}

/* the grid's header. Left: what the knobs are on: a held trig ("S05 TRIG"), the track's settings
 * ("T01 TRACK") or the grid ("T01 GRID"); the screen adds the sound where it fits. Right: a pattern queued ("P1>2"), a chain
 * ("CH 1-2-3"), else the pattern and LIVE, STEP or PLAY. */
static SMALL void pt_header(char *left, char *right)
{
    char *d;
    int s = pt_first(), i;
    if (s >= 0) {
        d = put_s(left, s < 9 ? "S0" : "S");
        d = put_i(d, s + 1);
        d = put_s(d, " TRIG");
    } else {
        d = put_s(left, sqi.sel < 9 ? "T0" : "T");
        d = put_i(d, sqi.sel + 1);
        put_s(d, pt_trig && pt_grid && !sqi.live ? " TRACK" : " GRID");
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
        put_s(d, sqi.live ? " LIVE" : sqi.steprec ? " STEP" : sqi.playing ? " PLAY" : "");
    }
}

/* for the simulator and the tests: KEYS mode on or off, as the KEYS key and EDIT + KEYS do */
SMALL void h1_keys_mode(int on)
{
    if (!on != !pt_keys)
        pt_keys_set(on != 0);
}

/* for the tests: side 0 the header's left, 1 its right */
SMALL const char *h1_grid_header(int side)
{
    static char left[32], right[24];
    sq_info(&sqi);
    pt_header(left, right);
    return side ? right : left;
}

static SMALL APART void draw_grid(void)
{
    const SqPattern *p = sq_pattern();
    char buf[32];
    int i;
    g_mode(G_MAX);
    g_dim(1.0f);
    {
        char right[24];
        pt_header(buf, right);
        if (g_text_w(buf, 11.0f) + g_text_w(insts[st.inst]->name, 11.0f) + g_text_w(right, 11.0f) < 206.0f)
            put_s(put_s(pt_tail(buf), " "), insts[st.inst]->name);
        g_text(8.0f, 6.0f, buf, 11.0f, 1.6f, 1.0f, 0);
        g_text(232.0f, 6.0f, right, 11.0f, 1.6f, sqi.live ? 1.0f : 0.7f, 2);
    }
    if (pt_nmask)
        draw_notes();
    else
        draw_columns();
    if (pt_drums() && !pt_nmask)
        draw_lanes();
    else for (i = 0; i < 16; i++) {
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
            if (q->note[0] && q->note[0] <= 128) {
                pt_note_name(q->note[0] - 1, buf);
                fit_text(x + 13.5f, y + 16.0f, buf, 9.0f, 22.0f, 1.0f);
                if (q->note[1])                    /* a chord: a tick a further note */
                    for (f = 1; f < SQ_NOTES && q->note[f]; f++)
                        g_disc(x + 6.0f + (f32)f * 5.0f, y + 34.0f, 1.6f, 1.0f);
                f = q->flags;
            }
        } else if (f & SQF_LOCK) {
            g_line(x + 6.0f, y + 22.0f, x + 21.0f, y + 22.0f, 2.0f, 0.8f);
        }
        {                                          /* the frame: bright on a beat, heavy when held */
            f32 a = (pt_held | pt_nmask) >> i & 1u ? 1.0f : (s & 3) == 0 ? 0.6f : 0.25f, w = (pt_held | pt_nmask) >> i & 1u ? 3.0f : 1.2f;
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
        if (sqi.solo >> i & 1)
            g_disc(x + 9.0f, 210.0f, 2.5f, 1.0f);
        if ((p->trk[i].mute & 1) || (sqi.solo && !(sqi.solo >> i & 1)))
            g_line(x + 2.0f, 191.0f, x + 16.0f, 191.0f, 1.5f, 1.0f);
    }
    if (toast_t > 1.25f || !toast_s[0])           /* (a toast has the foot while it shows) */
        g_text(120.0f, 226.0f, pt_nmask ? "PLAY NOTES  SELECT STEP  SEL DONE"
                               : pt_drums() ? "SELECT DRUM  SEQ+MUT LANE MUTE"
                               : "PG1 2 3 4  FIL MUT TRK PTN  CPY PST CLR", 7.0f, 1.0f, 0.45f, 1);
}
