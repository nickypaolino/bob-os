/* h1 - Digitakt-style pattern sequencer panel and screen (seq.c). Included by ui.c so it shares
 * ui.c's toasts, pages, encoder acceleration and button state.
 *
 * Explicit mode machine:
 *   PM_PLAY (default at boot):
 *     Animated instrument art + all 27 keys play the active track chromatically.
 *     PRESETS = instrument, ALGORITHM = algorithm, K1-K4 = synth knobs, SELECT = tempo.
 *     REC (tap)        enter PM_GRID (Digitakt Grid Recording, REC LED solid)
 *     REC + PLAY       enter LIVE RECORDING (either order; REC LED blinks, all 27 keys record;
 *                      EDIT held + key or knob = live erase)
 *     SEQ + REC        toggle STEP RECORDING (grid shown with cursor; all 27 keys write chords)
 *     SEQ (held) + W1-8 / W9-16 / B1-4   select track / mute track / select pattern
 *     SEQ (tap)        open PG_SEQ (TRK LEN, MASTER, METER, QUANT)
 *     EDIT + SAVE      undo / redo last pattern change
 *
 *   PM_GRID (Digitakt Grid Recording):
 *     16 white keys = steps 1-16 of the current page (OCT- / OCT+ turn pages).
 *       tap a step     toggle trig (or active drum lane on BONK/TILT/PLUNK)
 *       hold step(s)   K1-K4 lock params (Home, ENV, LFO, FX, or TRIG strip);
 *                      EDIT + knob clears that lock; SELECT = micro-timing;
 *                      OCT-/+ = transpose ±12; PRESETS = sound lock; ALGORITHM = algo lock;
 *                      PLAY (stopped) = audition step; SEL or NOTE = chord/note entry
 *       EDIT + step    toggle trigless lock (no note, locks only)
 *     No step held:
 *       PRESETS / ALGORITHM  always the track's instrument & algorithm (consistent with h1)
 *       SELECT               drum lane picker on drum tracks (auditioned when stopped), else tempo
 *       K1-K4                current strip: SYNTH knobs, TRIG1/TRACK1, or TRIG2/TRACK2
 *     11 black keys (left to right, grouped 3-2-3-2-1, identical on melodic & drum tracks):
 *       0 TRK    hold + W1-8: select track (also target for COPY/PASTE/CLEAR)
 *       1 PTN    hold + W1-4: select/queue/chain pattern (also target for COPY/PASTE/CLEAR)
 *       2 PAGE   tap: cycle page 1-4 (also target for COPY/PASTE/CLEAR)
 *       3 MUTE   hold + W1-8: mute track; hold + W9-16 (or EDIT+W1-8): solo track
 *       4 FILL   hold: FILL condition true
 *       5 COPY   hold + step / PAGE / TRK / PTN+1-4 (never fires on bare tap)
 *       6 PASTE  hold + step / PAGE / TRK / PTN+1-4 (never fires on bare tap)
 *       7 CLEAR  hold + step / PAGE / TRK / PTN+1-4 (never fires on bare tap)
 *       8 NOTE   with step held: chord/note entry; alone: back to PM_PLAY keyboard
 *       9 TRIG   tap: cycle knob strip (SYNTH -> TRIG/TRACK 1 -> TRIG/TRACK 2)
 *      10 TAP    tap: tap tempo
 *     REC or HOME returns to PM_PLAY. */

static const uint8_t BLACK_KEY[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
enum { BK_TRK, BK_PTN, BK_PAGE, BK_MIX, BK_FILL, BK_COPY, BK_PASTE, BK_CLEAR, BK_NOTE, BK_TRIG, BK_TAP };
enum { PM_PLAY, PM_GRID, PM_NOTES };
#define PT_TAP_MS 350u

static int pt_mode, pt_strip, pt_page, pt_follow = 1;
static int mix_open, mix_tab, pt_mix_used;               /* Master Mixer overlay (hold GLO, or tap MIX in Grid) */
static uint16_t pt_held, pt_fresh, pt_edited, pt_down;   /* trigs held/pressed on current page */
static uint32_t pt_ms[16];
static uint16_t pt_mods;                                  /* black keys currently held, by BK_* */
static int pt_chain;                                      /* patterns tapped since PTN went down */
static SqInfo sqi;
static int pt_inst = -1, pt_pat, pt_sel, pt_live_was;
static int pt_erase;                                      /* EDIT held while live recording */
static int pt_clrlock;                                    /* EDIT tapped while holding trig: clear locks */
static int pt_ptn_used;                                   /* a white key 1-4 was pressed while PTN held */
static uint32_t pt_ekeys;                                 /* keys held during live erase */
static uint32_t pt_tap_ms[4];
static int pt_ntap;

/* Drum tracks (BONK, TILT, PLUNK): 12 lanes selected with SELECT */
static const uint8_t DRUM_OF[SQ_DRUMS] = {0, 2, 6, 10, 3, 1, 4, 5, 7, 8, 9, 11};
static const char *const DRUM_NAME[SQ_DRUMS] = {"KICK", "RIM", "SNARE", "CLAP", "LOW TOM", "MID TOM", "HAT", "HIGH TOM",
                                                "SHAKER", "COWBELL", "OPEN HAT", "CRASH"};
static const char *const DRUM_SHORT[SQ_DRUMS] = {"KIK", "RIM", "SNR", "CLP", "LT", "MT", "HAT", "HT", "SHK", "COW", "OHT", "CRS"};
static int pt_drum;
static int pt_daud;
static uint32_t pt_daud_ms;
static uint16_t pt_has;
static uint16_t pt_nmask;                                 /* steps of current page targeted by PM_NOTES */
static uint16_t pt_wipe;                                  /* drums armed to clear on EDIT tap in PM_PLAY */

static SMALL int pt_drums(void) { return sq_is_drum(sqi.sel); }
static SMALL char *pt_tail(char *s) { while (*s) s++; return s; }
static SMALL int pat_grid_shown(void) { return pt_mode != PM_PLAY || sqi.steprec; }
static SMALL int pat_edit_busy(void) { return pt_mode != PM_PLAY || mix_open || sqi.live || sqi.steprec || pt_held || pt_mods; }
static SMALL int pt_abs(int k) { return pt_page * 16 + k; }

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
    pt_follow = 1;
    mix_open = mix_tab = pt_mix_used = 0;
    pt_held = pt_fresh = pt_edited = pt_down = pt_mods = 0;
    pt_chain = 0;
    pt_inst = -1;
    pt_live_was = 0;
    pt_drum = 0;
    pt_nmask = pt_wipe = pt_has = 0;
    pt_daud = 0;
    pt_erase = 0;
    pt_clrlock = 0;
    pt_ptn_used = 0;
    pt_ekeys = 0;
    pt_ntap = 0;
}

static SMALL void mix_enter(int on, int announce)
{
    mix_open = on;
    page = PG_HOME;
    pt_drop_holds();
    pt_mods = 0;
    pt_down = 0;
    pt_wipe = 0;
    if (pt_mode == PM_NOTES)
        pt_mode = PM_GRID;
    if (announce)
        toast(on ? "MASTER MIXER" : "MIXER OFF", 0, 0, 0, -1);
}

static SMALL void pt_toast_track(void)
{
    int t = sqi.sel;
    toast("TRACK ", t + 1, 1, 0, -1);
    put_s(put_s(pt_tail(toast_s), " "), insts[PART_INST(sq_pattern()->trk[t].part)]->name);
}

static SMALL void pt_set_mode(int m, int announce)
{
    if (pt_mode == m && m != PM_NOTES)
        return;
    pt_mode = m;
    pt_mods = 0;
    if (m != PM_NOTES) {
        pt_drop_holds();
        pt_strip = 0;
    }
    if (m == PM_GRID) {
        pt_follow = 1;
        page = PG_HOME;
    } else if (m == PM_PLAY) {
        page = PG_HOME;
    }
    if (announce)
        toast(m == PM_GRID ? "GRID REC" : m == PM_NOTES ? "NOTE ENTRY" : "PLAY", 0, 0, 0, -1);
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
        if (pt_mode == PM_NOTES)
            pt_mode = PM_GRID;
        pt_toast_track();
    }
    if (sqi.pat != pt_pat) {
        pt_pat = sqi.pat;
        pt_drop_holds();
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
    }
    if (pt_daud && now - pt_daud_ms > 300u) {
        eng_post(EV_NOTE_OFF, pt_daud - 1);
        pt_daud = 0;
    }
    if (sqi.live != pt_live_was) {
        pt_live_was = sqi.live;
        if (!sqi.live && pt_erase) {
            pt_erase = 0;
            pt_ekeys = 0;
            sq_post(SQ_ERASE, SQE_END, 0, 0);
        }
        toast(sqi.live ? "LIVE REC" : "LIVE REC OFF", 0, 0, 0, -1);
    }
    if (pt_mode == PM_NOTES) {
        /* hold page while entering notes */
    } else if (!pt_held && sqi.steprec)
        pt_page = sqi.cursor / 16;
    else if (!pt_held && pt_follow && !opt[OPT_FX] && sqi.playing)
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
    return v >= 0 ? v : sq_base_value(sqi.sel, param);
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

static SMALL void pt_sound_lock(int d)
{
    int k, base = PART_INST(sq_pattern()->trk[sqi.sel].part), shown = -1, cleared = 0;
    int full = sq_pattern()->nlock >= SQ_LOCKS;
    for (k = 0; k < 16; k++) {
        int s = pt_abs(k), v, i;
        if (!(pt_held >> k & 1u))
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
    int k, base = sq_pattern()->trk[sqi.sel].part, shown = -1, cleared = 0;
    int full = sq_pattern()->nlock >= SQ_LOCKS;
    if (!part_ok((uint32_t)base))
        base = PART(0, 0);
    for (k = 0; k < 16; k++) {
        int s = pt_abs(k), v, i, a, had;
        if (!(pt_held >> k & 1u))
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

static SMALL void pt_drum_step(int turn)
{
    int row, dr;
    for (row = 0; row < SQ_DRUMS && DRUM_OF[row] != pt_drum; row++)
        ;
    row = iclamp(row + turn, 0, SQ_DRUMS - 1);
    dr = pt_drum = DRUM_OF[row];
    if (pt_daud)
        eng_post(EV_NOTE_OFF, pt_daud - 1);
    pt_daud = 0;
    if (!sqi.playing) {
        eng_post_note(1, 60 + dr, KEYVEL[opt[OPT_KEYVEL]], 0);
        pt_daud = 60 + dr + 1;
        pt_daud_ms = now;
    }
    toast(DRUM_NAME[dr], 0, 0, 0, -1);
    if (sq_drum_mutes(sqi.sel) >> dr & 1)
        put_s(pt_tail(toast_s), " MUTED");
}

/* ---- encoders ------------------------------------------------------------------------------ */
static SMALL int pat_encoder(int enc, int d)
{
    int i = enc - H1_ENC_K1, edit = (btn_held >> H1_BTN_EDIT) & 1u, turn = d < 0 ? -1 : 1;
    sq_info(&sqi);
    if (pt_mode == PM_NOTES && enc == H1_ENC_SELECT) {
        int k;
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        k = iclamp(pt_abs(k) + turn, 0, sqi.len - 1);
        pt_page = k / 16;
        pt_nmask = (uint16_t)(1u << (k % 16));
        return 1;
    }
    if (enc == H1_ENC_SELECT && !pt_held && !edit && page == PG_HOME && pt_drums() && pt_mode == PM_GRID && !sqi.steprec) {
        pt_drum_step(turn);
        return 1;
    }
    if (pt_held) {
        int clr = edit || pt_clrlock;
        pt_edited = pt_held;
        if (edit)
            btn_fired[H1_BTN_EDIT] = 1;
        if (enc == H1_ENC_SELECT)
            pt_field(SQS_MICRO, d);
        else if (enc == H1_ENC_ALGO)
            pt_algo_lock(turn);
        else if (enc == H1_ENC_PRESET)
            pt_sound_lock(turn);
        else if (i >= 0 && page == PG_HOME && pt_strip == 1) {
            if (i == 0) {
                if (pt_drums()) pt_drum_step(turn);
                else pt_move(d);
            }
            else if (i == 1) pt_field(SQS_VEL, accel(enc, d));
            else if (i == 2) pt_field(SQS_LEN, accel(enc, d));
            else pt_field(SQS_COND, d);
        } else if (i >= 0 && page == PG_HOME && pt_strip == 2) {
            if (i == 0) pt_field(SQS_RETRIG, turn);
            else if (i == 1) pt_field(SQS_SLIDE, turn);
            else pt_lock(i == 2 ? SQP_LEVEL : SQP_PAN, accel(enc, d), clr);
        } else if (i >= 0 && pt_param(page, i) >= 0) {
            int p = pt_param(page, i);
            int step = p == SQP_SHAPE || p == SQP_TO || p == SQP_TIME ? d : accel(enc, d);
            int k;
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
    if (sqi.live && pt_erase && pt_param(page, i) >= 0) {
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
    if (sqi.live && pt_param(page, i) >= 0) {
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
        /* MIX (held) + EDIT in Grid on drum tracks toggles active drum lane mute */
        if (btn == H1_BTN_EDIT && pt_mode == PM_GRID && (pt_mods >> BK_MIX & 1u) && pt_drums()) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 1;
            pt_mix_used = 1;
            sq_post(SQ_DRUM_MUTE, pt_drum, 0, 0);
            toast(DRUM_NAME[pt_drum], 0, 0, 0, -1);
            put_s(pt_tail(toast_s), sq_drum_mutes(sqi.sel) >> pt_drum & 1 ? " ON" : " MUTED");
            return 1;
        }
        /* Hold trig(s) + tap EDIT toggles clear-lock mode so one hand can turn knobs */
        if (btn == H1_BTN_EDIT && pt_held) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 1;
            pt_clrlock = !pt_clrlock;
            toast(pt_clrlock ? "CLEAR LOCK: TURN" : "LOCK MODE", 0, 0, 0, -1);
            return 1;
        }
        if (pt_mode == PM_NOTES && (btn == H1_BTN_SEL || btn == H1_BTN_SEQ || btn == H1_BTN_HOME || btn == H1_BTN_REC)) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            pt_nmask = 0;
            pt_mode = PM_GRID;
            toast("NOTES SET", 0, 0, 0, -1);
            return 1;
        }
        if (btn == H1_BTN_SEL && pt_held && pt_mode == PM_GRID) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            if (pt_drums())
                toast("DRUMS: SELECT", 0, 0, 0, -1);
            else {
                uint16_t m = pt_held;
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
        /* Step recording: SEQ + REC (either order) */
        if ((btn == H1_BTN_SEQ && (btn_held & (1u << H1_BTN_REC))) ||
            (btn == H1_BTN_REC && (btn_held & (1u << H1_BTN_SEQ)))) {
            int other = btn == H1_BTN_SEQ ? H1_BTN_REC : H1_BTN_SEQ;
            btn_held |= 1u << btn;
            if (!btn_fired[other]) {
                int next = !sqi.steprec;
                if (next)
                    pt_set_mode(PM_PLAY, 0);      /* (all 27 keys play into step rec while grid is shown) */
                sq_post(SQ_STEPREC, next, 0, 0);
                if (next)
                    page = PG_HOME;
            }
            btn_fired[btn] = btn_fired[other] = 3;
            return 1;
        }
        if (btn == H1_BTN_SAVE && pt_mode == PM_GRID && (pt_mods >> BK_PTN & 1u)) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            pt_ptn_used = 1;
            sq_post(SQ_MARK, 0, 0, 0);
            toast("TEMP SAVED", 0, 0, 0, -1);
            return 1;
        }
        if (btn == H1_BTN_SAVE && (btn_held & (1u << H1_BTN_EDIT))) {
            int us = sq_undo_state();
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            btn_fired[H1_BTN_EDIT] = 1;
            if (!us)
                toast("NOTHING TO UNDO", 0, 0, 0, -1);
            else {
                sq_post(SQ_UNDO, 0, 0, 0);
                toast(us == 2 ? "REDO" : "UNDO", 0, 0, 0, -1);
            }
            return 1;
        }
        if ((btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && pt_held) {
            btn_held |= 1u << btn;
            btn_fired[btn] = 3;
            pt_edited = pt_held;
            pt_move(btn == H1_BTN_OCTUP ? 12 : -12);
            return 1;
        }
        if ((btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && pt_mode == PM_GRID && !sqi.steprec) {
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
        if (sqi.live)
            sq_post(SQ_LIVE, 0, 0, 0);
        else if (sqi.steprec)
            sq_post(SQ_STEPREC, 0, 0, 0);
        else
            pt_set_mode(pt_mode == PM_GRID ? PM_PLAY : PM_GRID, 1);
        return 1;
    }
    if (btn == H1_BTN_HOME && pt_mode != PM_PLAY) {
        btn_held &= ~(1u << btn);
        if (page != PG_HOME)
            page = PG_HOME;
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
    if (btn == H1_BTN_EDIT && sqi.steprec && page == PG_HOME) {
        btn_held &= ~(1u << btn);
        sq_post(SQ_REST, 0, 0, 0);
        return 1;
    }
    return 0;
}

/* ---- keys ---------------------------------------------------------------------------------- */
static SMALL int pt_what(void)
{
    return (pt_mods >> BK_COPY & 1u) ? SQ_COPY : (pt_mods >> BK_PASTE & 1u) ? SQ_PASTE : (pt_mods >> BK_CLEAR & 1u) ? SQ_CLEAR : 0;
}

static SMALL void pt_op(int op, int kind, int b)
{
    static const char *const KIND[4] = {"STEP", "PAGE", "TRACK", "PATTERN"};
    if (op == SQ_PASTE) {
        int ck = sq_clip_kind();
        if (ck < 0) {
            toast("CLIP EMPTY", 0, 0, 0, -1);
            return;
        }
        if (ck != kind) {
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

static SMALL void pt_page_cycle(void)
{
    int n = (sqi.len + 15) / 16;
    int p = n > 1 ? (pt_page + 1) % n : 0;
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

static SMALL void pt_black(int b, int down)
{
    int op = pt_what();
    if (!down) {
        pt_mods &= (uint16_t)~(1u << b);
        if (b == BK_FILL)
            sq_post(SQ_FILL, 0, 0, 0);
        if (b == BK_PTN && !pt_ptn_used && pt_what()) {
            pt_ptn_used = 1;
            pt_op(pt_what(), SQC_PATTERN, sqi.pat);
        }
        if ((b == BK_COPY || b == BK_PASTE || b == BK_CLEAR) && (pt_mods >> BK_PTN & 1u) && !pt_ptn_used) {
            pt_ptn_used = 1;
            pt_op(b == BK_COPY ? SQ_COPY : b == BK_PASTE ? SQ_PASTE : SQ_CLEAR, SQC_PATTERN, sqi.pat);
        }
        if (b == BK_MIX && !pt_mix_used && !pt_what())
            mix_enter(1, 1);
        return;
    }
    pt_mods |= (uint16_t)(1u << b);
    if (b == BK_COPY || b == BK_PASTE || b == BK_CLEAR) {
        int nop = b == BK_COPY ? SQ_COPY : b == BK_PASTE ? SQ_PASTE : SQ_CLEAR, k;
        if (op && op != nop)
            return;
        pt_ptn_used = 0;
        if (pt_held) {
            for (k = 0; k < 16; k++)
                if (pt_held >> k & 1u)
                    pt_op(nop, SQC_STEP, pt_abs(k));
            pt_edited = pt_held;
        } else if (pt_mods >> BK_TRK & 1u)
            pt_op(nop, SQC_TRACK, 0);
        else if (pt_mods >> BK_PAGE & 1u)
            pt_op(nop, SQC_PAGE, pt_page);
    } else if (b == BK_TRK) {
        if (op) {
            pt_op(op, SQC_TRACK, 0);
            pt_mods &= (uint16_t)~(1u << b);
        }
    } else if (b == BK_PAGE) {
        if (op) {
            pt_op(op, SQC_PAGE, pt_page);
            pt_mods &= (uint16_t)~(1u << b);
        } else
            pt_page_cycle();
    } else if (b == BK_PTN) {
        pt_chain = 0;
        pt_ptn_used = 0;
    } else if (b == BK_MIX) {
        pt_mix_used = 0;
    } else if (b == BK_FILL) {
        sq_post(SQ_FILL, 1, 0, 0);
        toast("FILL", 0, 0, 0, -1);
    } else if (b == BK_NOTE) {
        if (pt_held) {
            if (pt_drums())
                toast("DRUMS: SELECT", 0, 0, 0, -1);
            else {
                uint16_t m = pt_held;
                pt_drop_holds();
                pt_nmask = m;
                pt_mode = PM_NOTES;
                page = PG_HOME;
                pt_strip = 0;
                toast("PLAY NOTES", 0, 0, 0, -1);
            }
        } else
            pt_set_mode(PM_PLAY, 1);
    } else if (b == BK_TRIG) {
        pt_strip = page == PG_HOME ? (pt_strip + 1) % 3 : 1;
        page = PG_HOME;
    } else if (b == BK_TAP)
        pt_tap();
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
    pt_ptn_used = 1;
    if (op) {
        pt_op(op, SQC_PATTERN, w);
        return;
    }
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
            sq_post(SQ_ERASE, SQE_NOTE_OFF, key_note_of(key), 0);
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
                if (!pt_held)
                    pt_clrlock = 0;
            }
            return 1;
        }
        return 0;
    }
    /* Live Erase: EDIT held during live recording wipes played notes/drums */
    if (sqi.live && pt_erase) {
        pt_ekeys |= 1u << key;
        sq_post(SQ_ERASE, SQE_NOTE_ON, key_note_of(key), 0);
        return 1;
    }
    /* Live Rec, Step Rec, and Note Entry: all 27 keys are a chromatic keyboard */
    if (sqi.live || sqi.steprec || pt_mode == PM_NOTES) {
        if (pt_mode == PM_NOTES && b == BK_NOTE && edit) {
            btn_fired[H1_BTN_EDIT] = 1;
            pt_nmask = 0;
            pt_mode = PM_GRID;
            toast("NOTES SET", 0, 0, 0, -1);
            return 1;
        }
        return 0;
    }
    /* PM_PLAY: all 27 keys play, except SEQ-held shortcuts for instant track/pattern switching */
    if (pt_mode == PM_PLAY) {
        if (seq_held) {
            btn_fired[H1_BTN_SEQ] = 1;
            if (b < SQ_PATTERNS) {
                pt_chain = 0;
                pt_pattern_key(b);
                return 1;
            }
            if (w < SQ_TRACKS) {
                sq_post(SQ_SELECT, w, 0, 0);
                return 1;
            }
            return 1;
        }
        return 0;
    }
    /* Non-lockable settings pages (KEYS, ARP, GLO, SEQ, MIDI, SETUP, PLAY): keys play to audition */
    if (page != PG_HOME && pt_param(page, 0) < 0)
        return 0;
    /* PM_GRID */
    if (seq_held) {
        btn_fired[H1_BTN_SEQ] = 1;
        return 0;                                 /* SEQ held in grid: play keys without leaving grid */
    }
    if (b < 11) {
        if (edit)
            btn_fired[H1_BTN_EDIT] = 1;
        pt_black(b, 1);
        return 1;
    }
    pt_down |= (uint16_t)(1u << w);
    if (pt_mods >> BK_MIX & 1u) {
        pt_mix_used = 1;
    } else if (pt_mods >> BK_PTN & 1u) {
        if (w < SQ_PATTERNS)
            pt_pattern_key(w);
    } else if (pt_mods >> BK_TRK & 1u) {
        if (w < SQ_TRACKS)
            sq_post(SQ_SELECT, w, 0, 0);
    } else if (pt_abs(w) >= sqi.len)
        toast("PAST END", 0, 0, 0, -1);
    else if (pt_what())
        pt_op(pt_what(), SQC_STEP, pt_abs(w));
    else if (edit) {
        btn_fired[H1_BTN_EDIT] = 1;
        sq_post(SQ_LOCKTRIG, pt_abs(w), 0, 0);
    } else {
        pt_held |= (uint16_t)(1u << w);
        pt_ms[w] = now;
        pt_has &= (uint16_t)~(1u << w);
        if (pt_drums()) {
            const SqStep *q = sq_step(sqi.sel, pt_abs(w));
            if ((q->flags & SQF_TRIG) && (sq_drum_bits(q) >> pt_drum & 1))
                pt_has |= (uint16_t)(1u << w);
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

/* Note entry: notes played together form one chord on the targeted step(s) */
static SMALL void pt_entry(int key, int note)
{
    int k, first = 1;
    if (pt_mode != PM_NOTES || !pt_nmask)
        return;
    for (k = 0; k < H1_NKEYS; k++)
        if (k != key && key_down[k])
            first = 0;
    for (k = 0; k < 16; k++)
        if (pt_nmask >> k & 1u)
            sq_post(SQ_STEP_NOTE, pt_abs(k), note, first);
}

/* ---- key LEDs ------------------------------------------------------------------------------ */
static SMALL int pat_key_leds(uint32_t *out)
{
    uint32_t m = 0;
    int i, slow = fractf(tsec * 2.2f) < 0.6f, fast = fractf(tsec * 6.0f) < 0.5f;
    if (pt_mode == PM_PLAY && !sqi.live && !sqi.steprec && (btn_held >> H1_BTN_SEQ & 1u)) {
        for (i = 0; i < SQ_TRACKS; i++)
            if (i == sqi.sel ? slow : sq_track_used(i))
                m |= 1u << WHITE_KEY[i];
        for (i = 0; i < SQ_PATTERNS; i++)
            if (i == sqi.pat ? slow : i == sqi.queued ? fast : sq_pattern_used(i))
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
    if (pt_mode != PM_GRID || sqi.live || sqi.steprec || (page != PG_HOME && pt_param(page, 0) < 0))
        return 0;
    if (pt_mods >> BK_TRK & 1u) {
        for (i = 0; i < SQ_TRACKS; i++)
            if (i == sqi.sel ? slow : sq_track_used(i))
                m |= 1u << WHITE_KEY[i];
    } else if (pt_mods >> BK_PTN & 1u) {
        for (i = 0; i < SQ_PATTERNS; i++)
            if (i == sqi.pat ? slow : i == sqi.queued ? fast : sq_pattern_used(i))
                m |= 1u << WHITE_KEY[i];
    } else {
        for (i = 0; i < 16; i++) {
            int s = pt_abs(i), f, on;
            if (s >= sqi.len)
                continue;
            f = sq_step(sqi.sel, s)->flags;
            on = (f & SQF_TRIG) || ((f & SQF_LOCK) && slow);
            if (pt_drums())
                on = (f & SQF_TRIG) && (sq_drum_bits(sq_step(sqi.sel, s)) >> pt_drum & 1);
            if (pt_held >> i & 1u)
                on = fast;
            if (sqi.playing && s == sqi.at)
                on = !on;
            if (on)
                m |= 1u << WHITE_KEY[i];
        }
    }
    for (i = 0; i < 11; i++)
        if ((pt_mods >> i & 1u) || (pt_what() && (i == BK_TRK || i == BK_PTN || i == BK_PAGE) && slow))
            m |= 1u << BLACK_KEY[i];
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

static SMALL void pt_gauge_col(int i, const char *name, const char *value, f32 frac, int locked)
{
    f32 cx = 30.0f + (f32)i * 60.0f, top = 66.0f, bot = 148.0f, h = bot - top;
    if (locked)
        g_disc(cx, 58.0f, 2.5f, 1.0f);
    if (frac >= 0.0f) {
        f32 y = bot - sat(frac) * h;
        g_line(cx, top, cx, bot, 2.0f, 0.3f);
        g_line(cx, bot, cx, y, 9.0f, locked ? 1.0f : 0.85f);
        g_line(cx - 13.0f, y, cx + 13.0f, y, 3.0f, 1.0f);
    } else
        g_line(cx - 15.0f, (top + bot) * 0.5f, cx + 15.0f, (top + bot) * 0.5f, 3.0f, locked ? 1.0f : 0.4f);
    fit_text(cx, 164.0f, value, 17.0f, 52.0f, 1.0f);
    fit_text(cx, 192.0f, name, 10.0f, 50.0f, 0.75f);
    if (locked)
        g_line(cx - 16.0f, 211.0f, cx + 16.0f, 211.0f, 3.0f, 1.0f);
}

static SMALL void draw_big_notes(int step)
{
    static const char *const NL[4] = {"N1", "N2", "N3", "N4"};
    const SqStep *q = sq_step(sqi.sel, step);
    int j;
    char buf[12];
    for (j = 0; j < SQ_NOTES; j++) {
        f32 cx = 30.0f + (f32)j * 60.0f;
        if ((q->flags & SQF_TRIG) && q->note[j] && q->note[j] <= 128)
            pt_note_name(q->note[j] - 1, buf);
        else
            put_s(buf, "-");
        fit_text(cx, 102.0f, buf, 22.0f, 54.0f, 1.0f);
        fit_text(cx, 192.0f, NL[j], 10.0f, 50.0f, 0.75f);
    }
}

static SMALL void draw_big_columns(void)
{
    const SqTrack *tk = &sq_pattern()->trk[sqi.sel];
    int s = pt_first(), i;
    char buf[16];
    if (pt_strip && s < 0) {
        if (pt_strip == 1) {
            put_i(buf, tk->len);
            pt_gauge_col(0, "LENGTH", buf, (f32)(tk->len - 1) / 63.0f, 0);
            pt_gauge_col(1, "SPEED", sq_speed_name(tk->speed), (f32)tk->speed / (f32)(SQ_NSPEED - 1), 0);
            pt_gauge_col(2, "METER", O_METER[st.seq[2] < 5 ? st.seq[2] : 0], (f32)(st.seq[2] < 5 ? st.seq[2] : 0) * 0.25f, 0);
            put_i(buf, sq_pattern()->mlen);
            pt_gauge_col(3, "MASTER", buf, (f32)(sq_pattern()->mlen - 1) / 63.0f, 0);
        } else {
            pt_gauge_col(0, "CLICK", O_CLICK[st.seq[5] < 3 ? st.seq[5] : 0], (f32)(st.seq[5] < 3 ? st.seq[5] : 0) * 0.5f, 0);
            put_i(buf, st.glo[1]);
            pt_gauge_col(1, "SWING", buf, (f32)st.glo[1] * 0.01f, 0);
            pt_gauge_col(2, "QUANT", O_QUANT[st.seq[3] < 3 ? st.seq[3] : 0], (f32)(st.seq[3] < 3 ? st.seq[3] : 0) * 0.5f, 0);
            put_i(buf, st.glo[0]);
            pt_gauge_col(3, "BPM", buf, (f32)(st.glo[0] - 40) / 200.0f, 0);
        }
        return;
    }
    if (pt_strip) {
        const SqStep *q = sq_step(sqi.sel, s);
        if (pt_strip == 1) {
            if (pt_drums())
                put_s(buf, DRUM_SHORT[pt_drum]);
            else if (q->note[0] && q->note[0] <= 128)
                pt_note_name(q->note[0] - 1, buf);
            else
                put_s(buf, "-");
            pt_gauge_col(0, pt_drums() ? "DRUM" : "NOTE", buf, -1.0f, 0);
            put_i(buf, q->vel);
            pt_gauge_col(1, "VEL", buf, (f32)q->vel / 127.0f, 0);
            put_i(buf, q->len / 4);
            if (q->len % 4) {
                static const char *const F[4] = {"", ".25", ".5", ".75"};
                put_s(pt_tail(buf), F[q->len % 4]);
            }
            pt_gauge_col(2, "LENGTH", buf, minf((f32)q->len / 64.0f, 1.0f), 0);
            sq_cond_name(q->cond, buf);
            pt_gauge_col(3, "COND", buf, -1.0f, q->cond != 0);
        } else {
            pt_gauge_col(0, "RETRIG", sq_retrig_name(q->retrig), -1.0f, q->retrig != 0);
            pt_gauge_col(1, "SLIDE", q->flags & SQF_SLIDE ? "ON" : "OFF", -1.0f, (q->flags & SQF_SLIDE) != 0);
            i = pt_value(s, SQP_LEVEL);
            put_i(buf, i);
            pt_gauge_col(2, "LEVEL", buf, (f32)i * 0.01f, sq_lock_get(sqi.sel, s, SQP_LEVEL) >= 0);
            i = pt_value(s, SQP_PAN);
            put_i(buf, i);
            pt_gauge_col(3, "PAN", buf, (f32)i * 0.01f, sq_lock_get(sqi.sel, s, SQP_PAN) >= 0);
        }
        return;
    }
    for (i = 0; i < 4; i++) {
        int v = s >= 0 ? pt_value(s, i) : sq_auto_value(i) >= 0 ? sq_auto_value(i) : KNOBS_NOW(st.inst)[i];
        int snd = s >= 0 ? sq_lock_get(sqi.sel, s, SQP_SOUND) : -1;
        put_i(buf, v);
        pt_gauge_col(i, insts[snd >= 0 ? PART_INST(snd) : st.inst]->knob[i], buf,
                     (f32)v * 0.01f, s >= 0 && sq_lock_get(sqi.sel, s, i) >= 0);
    }
}

static SMALL void draw_track_cards(const SqPattern *p)
{
    int i;
    char buf[8];
    for (i = 0; i < SQ_TRACKS; i++) {
        f32 x = 11.0f + (f32)(i & 3) * 56.0f, y = i < 4 ? 70.0f : 138.0f;
        int muted = (p->trk[i].mute & 1) || (sqi.solo && !(sqi.solo >> i & 1));
        int used = sq_track_used(i);
        f32 a = i == sqi.sel ? 1.0f : used ? 0.65f : 0.25f;
        f32 w = i == sqi.sel ? 2.5f : 1.2f;
        g_line(x, y, x + 50.0f, y, w, a);
        g_line(x, y + 58.0f, x + 50.0f, y + 58.0f, w, a);
        g_line(x, y, x, y + 58.0f, w, a);
        g_line(x + 50.0f, y, x + 50.0f, y + 58.0f, w, a);
        buf[0] = 'T'; buf[1] = (char)('1' + i); buf[2] = 0;
        g_text(x + 25.0f, y + 10.0f, buf, 12.0f, 1.8f, muted ? 0.35f : a, 1);
        fit_text(x + 25.0f, y + 32.0f, insts[PART_INST(p->trk[i].part)]->name, 8.0f, 44.0f, muted ? 0.35f : a);
        if (muted)
            g_line(x + 4.0f, y + 29.0f, x + 46.0f, y + 29.0f, 2.0f, 0.9f);
        if (sqi.solo >> i & 1)
            g_text(x + 25.0f, y + 46.0f, "SOLO", 6.5f, 1.0f, 1.0f, 1);
    }
}

static SMALL void draw_pattern_cards(void)
{
    int i;
    char buf[8];
    for (i = 0; i < SQ_PATTERNS; i++) {
        f32 x = 11.0f + (f32)i * 56.0f, y = 84.0f;
        int used = sq_pattern_used(i);
        f32 a = i == sqi.pat ? 1.0f : i == sqi.queued ? 0.9f : used ? 0.65f : 0.25f;
        f32 w = i == sqi.pat ? 2.5f : 1.2f;
        g_line(x, y, x + 50.0f, y, w, a);
        g_line(x, y + 90.0f, x + 50.0f, y + 90.0f, w, a);
        g_line(x, y, x, y + 90.0f, w, a);
        g_line(x + 50.0f, y, x + 50.0f, y + 90.0f, w, a);
        buf[0] = 'P'; buf[1] = (char)('1' + i); buf[2] = 0;
        g_text(x + 25.0f, y + 24.0f, buf, 18.0f, 2.4f, a, 1);
        if (i == sqi.pat)
            g_text(x + 25.0f, y + 58.0f, "PLAY", 8.0f, 1.2f, 1.0f, 1);
        else if (i == sqi.queued)
            g_text(x + 25.0f, y + 58.0f, "NEXT", 8.0f, 1.2f, 1.0f, 1);
        else if (used)
            g_disc(x + 25.0f, y + 62.0f, 3.0f, 0.7f);
    }
}

static SMALL void pt_header(char *left, char *right)
{
    char *d;
    int s = pt_first(), i, nh = pt_held_count();
    if (sqi.steprec) {
        d = put_s(left, sqi.cursor < 9 ? "S0" : "S");
        d = put_i(d, sqi.cursor + 1);
        put_s(d, " STEP");
    } else if (pt_mode == PM_NOTES) {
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
        put_s(d, sqi.live ? " LIVE" : sqi.steprec ? " STEP" : sqi.playing ? " PLAY" : "");
    }
}

static SMALL void pat_draw_play_status(void)
{
    sq_info(&sqi);
    if (btn_held >> H1_BTN_SEQ & 1u) {
        g_mode(G_PAINT);
        g_rect(0.0f, 208.0f, 240.0f, 15.0f, 0.0f);
        g_mode(G_MAX);
        fit_text(120.0f, 211.0f, "1-8 TRK  B1-4 PTN", 8.0f, 232.0f, 0.9f);
    }
    if (sqi.live || sqi.playing || st.hud) {
        char b[20], *d;
        f32 w;
        if (pt_erase)
            put_s(b, "ERASE");
        else if (sqi.live) {
            if (fractf(tsec * 2.5f) >= 0.5f)
                return;
            put_s(b, "REC");
        } else {
            d = put_s(b, "T");
            d = put_i(d, sqi.sel + 1);
            d = put_s(d, " P");
            d = put_i(d, sqi.pat + 1);
            if (sqi.queued >= 0 && sqi.queued != sqi.pat) {
                d = put_s(d, ">");
                put_i(d, sqi.queued + 1);
            }
        }
        w = g_text_w(b, 8.0f);
        g_mode(G_PAINT);
        g_rect(230.0f - w, 31.0f, w + 8.0f, 13.0f, 0.0f);
        g_mode(G_MAX);
        g_text(234.0f, 33.0f, b, 8.0f, 1.3f, 0.9f, 2);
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

static SMALL APART void draw_grid(void)
{
    const SqPattern *p = sq_pattern();
    char title[28], sub[40], right[24];
    char *d;
    int s = pt_first(), nh = pt_held_count(), k;
    g_mode(G_MAX);
    g_dim(1.0f);
    pt_header(title, right);

    /* Big 22px title (Elektron style) */
    if (pt_mods >> BK_TRK & 1u) put_s(title, "TRACK");
    else if (pt_mods >> BK_MIX & 1u) put_s(title, "MIXER");
    else if (pt_mods >> BK_PTN & 1u) put_s(title, "PATTERN");
    else if (pt_mods >> BK_COPY & 1u) put_s(title, "COPY");
    else if (pt_mods >> BK_PASTE & 1u) put_s(title, "PASTE");
    else if (pt_mods >> BK_CLEAR & 1u) put_s(title, "CLEAR");
    else if (sqi.steprec) {
        d = put_s(title, sqi.cursor < 9 ? "S0" : "S");
        d = put_i(d, sqi.cursor + 1);
        put_s(d, " STEP");
    } else if (pt_mode == PM_NOTES) {
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        d = put_s(title, pt_abs(k) < 9 ? "S0" : "S");
        d = put_i(d, pt_abs(k) + 1);
        put_s(d, " NOTE");
    } else if (s >= 0) {
        d = put_s(title, s < 9 ? "S0" : "S");
        d = put_i(d, s + 1);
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
    g_text(228.0f, 16.0f, right, 11.0f, 1.6f, sqi.live ? 1.0f : 0.7f, 2);

    /* Readable 9px subtitle: step notes/locks, modifier prompt, or track/page status */
    sub[0] = 0;
    if (pt_mods >> BK_TRK & 1u) put_s(sub, "WHITE 1-8: SELECT TRACK");
    else if (pt_mods >> BK_MIX & 1u) put_s(sub, pt_drums() ? "RELEASE: MIXER   EDIT: LANE MUTE" : "RELEASE: OPEN MASTER MIXER");
    else if (pt_mods >> BK_PTN & 1u) put_s(sub, "1-4 PTN (MULTI=CHAIN)  SAVE:TMP");
    else if (pt_mods >> BK_COPY & 1u) put_s(sub, "TAP STEP / PG / TRK / PTN");
    else if (pt_mods >> BK_PASTE & 1u) put_s(sub, "TAP STEP / PG / TRK / PTN");
    else if (pt_mods >> BK_CLEAR & 1u) put_s(sub, "TAP STEP / PG / TRK / PTN");
    else if (sqi.steprec) put_s(sub, "KEYS:WRITE  SEL:MOVE  EDT:REST");
    else if (pt_mode == PM_NOTES) put_s(sub, "KEYS:CHORD  EDT:CLR  SEL:DONE");
    else if (s >= 0) {
        if (pt_clrlock)
            put_s(sub, "CLEAR LOCK: TURN KNOB");
        else {
            const SqStep *q = sq_step(sqi.sel, s);
            d = sub;
            if (pt_drums() && (q->flags & SQF_TRIG)) {
                int bits = sq_drum_bits(q), cnt = 0;
                for (k = 0; k < SQ_DRUMS && cnt < 4; k++)
                    if (bits >> DRUM_OF[k] & 1) {
                        if (cnt++) d = put_s(d, " ");
                        d = put_s(d, DRUM_SHORT[DRUM_OF[k]]);
                    }
            } else if ((q->flags & SQF_TRIG) && q->note[0]) {
                for (k = 0; k < SQ_NOTES && q->note[k]; k++) {
                    if (k) d = put_s(d, " ");
                    pt_note_name(q->note[k] - 1, d);
                    d = pt_tail(d);
                }
            } else if (q->flags & SQF_LOCK)
                d = put_s(d, "LOCK TRIG");
            else
                d = put_s(d, "EMPTY");
            if (q->micro) {
                d = put_s(d, q->micro > 0 ? " +" : " ");
                d = put_i(d, q->micro);
            }
            k = sq_lock_get(sqi.sel, s, SQP_SOUND);
            if (k >= 0)
                d = put_s(put_s(d, " "), insts[PART_INST(k)]->name);
            if (q->flags & SQF_SLIDE)
                put_s(d, " SLD");
        }
    } else {
        int npg = (sqi.len + 15) / 16;
        d = sub;
        if (pt_drums()) {
            d = put_s(d, "T");
            d = put_i(d, sqi.sel + 1);
            d = put_s(d, " ");
            d = put_s(d, insts[st.inst]->name);
            if (sq_drum_mutes(sqi.sel) >> pt_drum & 1)
                d = put_s(d, " MUTED");
            d = put_s(d, "  ");
        } else if ((p->trk[sqi.sel].mute & 1) || (sqi.solo && !(sqi.solo >> sqi.sel & 1)))
            d = put_s(d, "MUTED  ");
        d = put_s(d, "PG ");
        d = put_i(d, pt_page + 1);
        d = put_s(d, "/");
        d = put_i(d, npg);
        put_s(d, pt_strip == 1 ? "  TRIG/TRK 1" : pt_strip == 2 ? "  TRIG/TRK 2" : "  SYNTH");
    }
    fit_text(12.0f + minf(g_text_w(sub, 9.0f), 216.0f) * 0.5f, 41.0f, sub, 9.0f, 216.0f, 0.72f);

    /* Main content: big modifier cards, big note slots, or 4 big Elektron parameter columns */
    if (pt_mods >> BK_TRK & 1u)
        draw_track_cards(p);
    else if (pt_mods >> BK_PTN & 1u)
        draw_pattern_cards();
    else if (pt_mode == PM_NOTES) {
        for (k = 0; k < 15 && !(pt_nmask >> k & 1u); k++)
            ;
        draw_big_notes(pt_abs(k));
    } else if (sqi.steprec && !pt_held && !pt_strip)
        draw_big_notes(sqi.cursor);
    else
        draw_big_columns();
}

/* ---- Master Mixer (hold GLO, or tap MIX in Grid) ------------------------------------------- */
static const char *const COMP_RAT[6] = {"OFF", "2:1", "4:1", "8:1", "16:1", "LIM"};
static const char *const MIX_TABS[5] = {"MIX 1-4", "MIX 5-8", "CHANNEL", "COMP", "MASTER"};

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

static SMALL void mix_bipolar_col(int i, const char *name, const char *value, f32 frac01)
{
    f32 cx = 30.0f + (f32)i * 60.0f, top = 66.0f, bot = 148.0f, mid = (top + bot) * 0.5f;
    f32 y = bot - sat(frac01) * (bot - top);
    g_line(cx, top, cx, bot, 2.0f, 0.3f);
    g_line(cx - 9.0f, mid, cx + 9.0f, mid, 2.0f, 0.5f);
    g_line(cx, mid, cx, y, 9.0f, 0.9f);
    g_line(cx - 13.0f, y, cx + 13.0f, y, 3.0f, 1.0f);
    fit_text(cx, 164.0f, value, 17.0f, 52.0f, 1.0f);
    fit_text(cx, 192.0f, name, 10.0f, 50.0f, 0.75f);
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
        if (btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) {
            int other = btn == H1_BTN_OCTUP ? H1_BTN_OCTDN : H1_BTN_OCTUP;
            btn_held |= 1u << btn;
            btn_ms[btn] = now;
            btn_fired[btn] = 0;
            if (!(btn_held >> other & 1u))
                mix_tab = iclamp(mix_tab + (btn == H1_BTN_OCTUP ? 1 : -1), 0, 4);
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
        if (btn == H1_BTN_SAVE) {
            if (btn_held & (1u << H1_BTN_EDIT)) {
                int us = sq_undo_state();
                btn_held |= 1u << btn;
                btn_fired[btn] = 3;
                btn_fired[H1_BTN_EDIT] = 1;
                if (!us)
                    toast("NOTHING TO UNDO", 0, 0, 0, -1);
                else {
                    sq_post(SQ_UNDO, 0, 0, 0);
                    toast(us == 2 ? "REDO" : "UNDO", 0, 0, 0, -1);
                }
                return 1;
            }
            return 0;                             /* SAVE works right inside Mixer */
        }
        mix_enter(0, 0);                          /* FX, SEL, ENV, LFO, ARP, SEQ, REC exit Mixer first */
        return 0;
    }
    if (btn == H1_BTN_GLO || btn == H1_BTN_HOME || btn == H1_BTN_EDIT || btn == H1_BTN_PLAY ||
        btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) {
        btn_held &= ~(1u << btn);
        if (btn_fired[btn])
            return 1;
        if (btn == H1_BTN_GLO || btn == H1_BTN_HOME) {
            mix_enter(0, 1);
            return 1;
        }
        if (btn == H1_BTN_PLAY) {
            if (sqi.playing)
                eng_post(EV_PLAY, 0);
            return 1;
        }
        if (btn == H1_BTN_EDIT) {
            const SqPattern *p = sq_pattern();
            int t, muted = 0;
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
        mix_tab = ((mix_tab + turn) % 5 + 5) % 5;
        return 1;
    }
    if (enc == H1_ENC_PRESET) {
        if (mix_tab == 2) {
            int t = iclamp(sqi.sel + turn, 0, SQ_TRACKS - 1);
            if (t != sqi.sel)
                sq_post(SQ_SELECT, t, 0, 0);
        }
        return 1;
    }
    if (enc == H1_ENC_ALGO || i < 0)
        return 1;
    if (mix_tab == 0 || mix_tab == 1) {
        int t = (mix_tab ? 4 : 0) + i;
        sq_post(SQ_TRACK_SET, t, SQT_LEVEL, iclamp(p->trk[t].level + accel(enc, d), 0, 100));
    } else if (mix_tab == 2) {
        const SqTrack *tk = &p->trk[sqi.sel];
        if (i == 0) sq_post(SQ_TRACK_SET, sqi.sel, SQT_LEVEL, iclamp(tk->level + accel(enc, d), 0, 100));
        else if (i == 1) sq_post(SQ_TRACK_SET, sqi.sel, SQT_PAN, iclamp(tk->pan + accel(enc, d), 0, 100));
        else if (i == 2) sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_ECHO, iclamp(tk->send_echo + accel(enc, d), 0, 100));
        else sq_post(SQ_TRACK_SET, sqi.sel, SQT_SEND_SPACE, iclamp(tk->send_space + accel(enc, d), 0, 100));
    } else if (mix_tab == 3) {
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
    } else {
        uint8_t *fx = (uint8_t *)p->fx;
        if (i == 0) {
            st.seq[5] = (uint8_t)iclamp((int)st.seq[5] + turn, 0, 2);
            mark_dirty();
        } else if (i == 1) {
            fx[0] = (uint8_t)iclamp((int)fx[0] + accel(enc, d), 0, 100);
            sq_post(SQ_TOUCH, 0, 0, 0);
        } else if (i == 2) {
            fx[2] = (uint8_t)iclamp((int)fx[2] + accel(enc, d), 0, 100);
            sq_post(SQ_TOUCH, 0, 0, 0);
        } else {
            fx[3] = (uint8_t)iclamp((int)fx[3] + accel(enc, d), 0, 100);
            sq_post(SQ_TOUCH, 0, 0, 0);
        }
    }
    return 1;
}

static SMALL int mix_key(int key, int down)
{
    int w, b;
    if (!mix_open)
        return 0;
    if (!down)
        return 1;
    sq_info(&sqi);
    for (b = 0; b < 5 && BLACK_KEY[b] != key; b++)
        ;
    if (b < 5) {
        mix_tab = b;
        return 1;
    }
    for (w = 0; w < 16 && WHITE_KEY[w] != key; w++)
        ;
    if (w < SQ_TRACKS) {
        if (mix_tab == 2 && (btn_held >> H1_BTN_EDIT & 1u)) {
            btn_fired[H1_BTN_EDIT] = 1;
            sq_post(SQ_SELECT, w, 0, 0);
        } else
            pt_mute_key(w);
    } else if (w < 16) {
        pt_solo_key(w - SQ_TRACKS);
    }
    return 1;
}

static SMALL int mix_key_leds(uint32_t *out)
{
    uint32_t m = 0;
    int i;
    const SqPattern *p;
    if (!mix_open)
        return 0;
    sq_info(&sqi);
    p = sq_pattern();
    for (i = 0; i < SQ_TRACKS; i++)
        if (!(p->trk[i].mute & 1))
            m |= 1u << WHITE_KEY[i];
    for (i = 0; i < SQ_TRACKS; i++)
        if (sqi.solo >> i & 1)
            m |= 1u << WHITE_KEY[SQ_TRACKS + i];
    m |= 1u << BLACK_KEY[mix_tab];
    *out = m;
    return 1;
}

static SMALL APART void draw_mixer(void)
{
    const SqPattern *p = sq_pattern();
    f32 trk_m[SQ_TRACKS], comp_gr = 0.0f;
    char title[24], sub[40], right[20], buf[16];
    char *d;
    int i;
    sq_info(&sqi);
    eng_mix_meters(trk_m, &comp_gr);
    g_mode(G_MAX);
    g_dim(1.0f);

    if (mix_tab == 2) {
        d = put_s(title, "T");
        d = put_i(d, sqi.sel + 1);
        put_s(put_s(d, " "), insts[PART_INST(p->trk[sqi.sel].part)]->name);
    } else
        put_s(title, MIX_TABS[mix_tab]);
    pt_title_fit(title);

    for (i = 0; i < 5; i++)
        rsquare(172.0f + (f32)i * 11.0f, 12.0f, 8.0f, i == mix_tab ? 1.0f : 0.3f);
    d = put_s(right, "P");
    d = put_i(d, sqi.pat + 1);
    put_s(d, sqi.playing ? " PLAY" : "");
    g_text(228.0f, 25.0f, right, 8.0f, 1.3f, 0.7f, 2);

    if (mix_tab == 3) {
        f32 gx = 34.0f, gw = 194.0f, fill = sat(comp_gr) * gw;
        g_text(12.0f, 41.0f, "GR", 9.0f, 1.3f, 0.85f, 0);
        g_line(gx, 42.0f, gx + gw, 42.0f, 1.0f, 0.25f);
        g_line(gx, 50.0f, gx + gw, 50.0f, 1.0f, 0.25f);
        g_line(gx, 42.0f, gx, 50.0f, 1.0f, 0.25f);
        g_line(gx + gw, 42.0f, gx + gw, 50.0f, 1.0f, 0.25f);
        g_line(gx + gw * (2.0f / 3.0f), 41.0f, gx + gw * (2.0f / 3.0f), 51.0f, 1.0f, 0.45f);
        g_line(gx + gw * (1.0f / 3.0f), 41.0f, gx + gw * (1.0f / 3.0f), 51.0f, 1.0f, 0.45f);
        if (fill > 0.5f)
            g_rect(gx + gw - fill, 43.0f, fill, 6.0f, 1.0f);
    } else {
        if (mix_tab == 2) {
            d = put_s(sub, "1-8 MUT  9-16 SOL  PRE:TRK");
            if (sqi.solo >> sqi.sel & 1) put_s(d, " SOLO");
            else if ((p->trk[sqi.sel].mute & 1) || (sqi.solo && !(sqi.solo >> sqi.sel & 1))) put_s(d, " MUTED");
        } else
            put_s(sub, "1-8 MUTE  9-16 SOLO  EDT:CLR");
        fit_text(12.0f + minf(g_text_w(sub, 9.0f), 216.0f) * 0.5f, 41.0f, sub, 9.0f, 216.0f, 0.72f);
    }

    if (mix_tab == 0 || mix_tab == 1) {
        int base = mix_tab ? 4 : 0;
        for (i = 0; i < 4; i++) {
            int t = base + i;
            const SqTrack *tk = &p->trk[t];
            int muted = (tk->mute & 1) || (sqi.solo && !(sqi.solo >> t & 1));
            f32 cx = 30.0f + (f32)i * 60.0f, fx = cx - 5.0f, mx = cx + 13.0f;
            f32 top = 66.0f, bot = 148.0f, h = bot - top;
            f32 fy = bot - (f32)tk->level * 0.01f * h;
            f32 mfrac = sat(trk_m[t] * 1.4f), my = bot - mfrac * h;
            buf[0] = 'T'; buf[1] = (char)('1' + t); buf[2] = 0;
            g_text(cx, 54.0f, buf, 9.0f, 1.3f, muted ? 0.35f : t == sqi.sel ? 1.0f : 0.75f, 1);
            if (sqi.solo >> t & 1)
                g_disc(cx + 12.0f, 58.0f, 2.2f, 1.0f);
            g_line(fx, top, fx, bot, 2.0f, 0.25f);
            g_line(fx, bot, fx, fy, 9.0f, muted ? 0.3f : 0.9f);
            g_line(fx - 9.0f, fy, fx + 9.0f, fy, 3.0f, muted ? 0.45f : 1.0f);
            g_line(mx, top, mx, bot, 4.0f, 0.18f);
            if (mfrac > 0.01f)
                g_line(mx, bot, mx, my, 4.0f, muted ? 0.35f : 0.95f);
            if (muted) put_s(buf, "MUTE");
            else put_i(buf, tk->level);
            fit_text(cx, 164.0f, buf, 17.0f, 52.0f, muted ? 0.45f : 1.0f);
            fit_text(cx, 192.0f, insts[PART_INST(tk->part)]->name, 10.0f, 50.0f, muted ? 0.4f : 0.75f);
        }
    } else if (mix_tab == 2) {
        const SqTrack *tk = &p->trk[sqi.sel];
        put_i(buf, tk->level);
        pt_gauge_col(0, "LEVEL", buf, (f32)tk->level * 0.01f, 0);
        mix_pan_text(tk->pan, buf);
        mix_bipolar_col(1, "PAN", buf, (f32)tk->pan * 0.01f);
        put_i(buf, tk->send_echo);
        pt_gauge_col(2, "DELAY", buf, (f32)tk->send_echo * 0.01f, 0);
        put_i(buf, tk->send_space);
        pt_gauge_col(3, "REVERB", buf, (f32)tk->send_space * 0.01f, 0);
    } else if (mix_tab == 3) {
        const uint8_t *cp = sq_comp();
        int edit = (btn_held >> H1_BTN_EDIT) & 1u;
        if (edit) {
            put_i(buf, cp[2]);
            pt_gauge_col(0, "REL", buf, (f32)cp[2] * 0.01f, 0);
        } else {
            int db = (int)(-36.0f + (f32)cp[0] * 0.36f + (cp[0] >= 100 ? 0.0f : -0.5f));
            put_i(buf, db);
            pt_gauge_col(0, "THRESH", buf, (f32)cp[0] * 0.01f, 0);
        }
        pt_gauge_col(1, "RATIO", COMP_RAT[cp[1] < 6 ? cp[1] : 0], (f32)cp[1] * 0.2f, cp[1] != 0);
        if (cp[5] == 0)
            put_s(buf, "MAIN");
        else {
            buf[0] = 'T'; buf[1] = (char)('0' + cp[5]); buf[2] = 0;
        }
        pt_gauge_col(2, "SC SRC", buf, (f32)cp[5] / (f32)SQ_TRACKS, cp[5] != 0);
        if (edit) {
            put_i(buf, cp[3]);
            pt_gauge_col(3, "MAKEUP", buf, (f32)cp[3] * 0.01f, cp[3] != 0);
        } else {
            put_i(buf, cp[4]);
            pt_gauge_col(3, "MIX", buf, (f32)cp[4] * 0.01f, 0);
        }
    } else {
        int tval = (int)p->fx[3] - 50;
        pt_gauge_col(0, "CLICK", O_CLICK[st.seq[5] < 3 ? st.seq[5] : 0], (f32)(st.seq[5] < 3 ? st.seq[5] : 0) * 0.5f, 0);
        put_i(buf, p->fx[0]);
        pt_gauge_col(1, "ECHO", buf, (f32)p->fx[0] * 0.01f, 0);
        put_i(buf, p->fx[2]);
        pt_gauge_col(2, "SPACE", buf, (f32)p->fx[2] * 0.01f, 0);
        if (tval > 0) { buf[0] = '+'; put_i(buf + 1, tval); }
        else put_i(buf, tval);
        mix_bipolar_col(3, "TONE", buf, (f32)p->fx[3] * 0.01f);
    }
}
