/* h1 - Phase 3 Digitakt-style sequencer UI screens (Step 3.6c).
 * Matches stock H1's 240x240 vector canon: black ground, anti-aliased stroke font,
 * 4-column bottom strip (cx = 30, 90, 150, 210), all cold UI annotated SMALL. */
#include "ui_seq.h"
#include "internal.h"
#include "gfx.h"

static const char NOTE_NM[12][3] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
static const char SPD_NM[SQ_NSPEED][4] = {"1/8","1/4","1/2","3/4","X1","3/2","X2"};
/* Drum lanes are the drum types, lane = note % 12, the same enum in BONK and TILT. Three letters a lane. */
static const char LANE_NM[SQ_NLANE * 3 + 1] = "KIKRIMSNRCLPLTMMTMCHHHTMSHKCOWOHHCRS";
static const char RAT_NM[3][5] = {"1/16","1/32","1/64"};

/* The trig conditions K1 steps through on the trig screen's second page */
static const uint8_t COND_LIST[] = {
    SQC_ALWAYS, SQC_FILL, SQC_NOT_FILL, SQC_PRE, SQC_NOT_PRE, SQC_FIRST, SQC_NOT_FIRST,
    SQC_PROB(10), SQC_PROB(25), SQC_PROB(33), SQC_PROB(50), SQC_PROB(66), SQC_PROB(75), SQC_PROB(90),
    SQC_RATIO(1, 2), SQC_RATIO(2, 2), SQC_RATIO(1, 3), SQC_RATIO(2, 3), SQC_RATIO(3, 3),
    SQC_RATIO(1, 4), SQC_RATIO(2, 4), SQC_RATIO(3, 4), SQC_RATIO(4, 4), SQC_RATIO(1, 8), SQC_RATIO(8, 8),
};
#define NCOND ((int)sizeof(COND_LIST))

APART static char *u_puts(char *d, const char *s)
{
    while (*s) *d++ = *s++;
    *d = 0;
    return d;
}

APART static char *u_puti(char *d, int v)
{
    char t[12];
    int n = 0;
    if (v < 0) { *d++ = '-'; v = -v; }
    if (v == 0) { *d++ = '0'; *d = 0; return d; }
    while (v > 0 && n < 11) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n--) *d++ = t[n];
    *d = 0;
    return d;
}

APART static void cond_name(char *d, uint8_t c)
{
    static const char NM[7][6] = {"ALW", "FILL", "!FILL", "PRE", "!PRE", "1ST", "!1ST"};
    if (c < 7) {
        u_puts(d, NM[c]);
    } else if (c >= SQC_RATIO_BASE) {
        d = u_puti(d, ((c - SQC_RATIO_BASE) >> 3) + 1);
        d = u_puts(d, ":");
        u_puti(d, ((c - SQC_RATIO_BASE) & 7) + 1);
    } else {
        d = u_puti(d, c >= SQC_PROB_BASE ? c - SQC_PROB_BASE + 1 : c);
        u_puts(d, "%");
    }
}

/* (one name at a time: copy it before asking for another) */
APART const char *ui_seq_lane_name(int inst, int algo, int lane)
{
    static char nm[4];
    int i;
    (void)inst;
    (void)algo;
    for (i = 0; i < 3; i++)
        nm[i] = LANE_NM[(lane < SQ_NLANE ? lane : 0) * 3 + i];
    return nm;
}

APART static char *fmt_trk(char *d, uint8_t trk, uint8_t inst)
{
    d = u_puts(d, "T");
    d = u_puti(d, (int)trk + 1);
    d = u_puts(d, " ");
    return u_puts(d, insts[inst]->name);
}

SMALL static void fmt_note(char *buf, uint8_t midi)
{
    int oct = (int)(midi / 12u) - 1;
    char *p = u_puts(buf, NOTE_NM[midi % 12u]);
    u_puti(p, oct);
}

APART static void draw_box(f32 x, f32 y, f32 w, f32 h, f32 sw, f32 a)
{
    g_line(x, y, x + w, y, sw, a);
    g_line(x + w, y, x + w, y + h, sw, a);
    g_line(x + w, y + h, x, y + h, sw, a);
    g_line(x, y + h, x, y, sw, a);
}

SMALL static void draw_strip4(const char *l0, const char *v0,
                              const char *l1, const char *v1,
                              const char *l2, const char *v2,
                              const char *l3, const char *v3)
{
    const char *lbl[4], *val[4];
    int i;
    lbl[0] = l0; lbl[1] = l1; lbl[2] = l2; lbl[3] = l3;
    val[0] = v0; val[1] = v1; val[2] = v2; val[3] = v3;
    g_line(8.0f, 194.0f, 232.0f, 194.0f, 1.0f, 0.25f);
    for (i = 0; i < 4; i++) {
        f32 cx = 30.0f + (f32)i * 60.0f;
        f32 lw = g_text_w(lbl[i], 8.5f), ls = lw > 54.0f ? 8.5f * 54.0f / lw : 8.5f;
        f32 vw = g_text_w(val[i], 14.0f), vs = vw > 54.0f ? 14.0f * 54.0f / vw : 14.0f;
        g_text(cx, 199.0f + (8.5f - ls) * 0.5f, lbl[i], ls, ls * 0.14f, 0.58f, 1);
        g_text(cx, 212.0f + (14.0f - vs) * 0.5f, val[i], vs, vs * 0.14f, 0.98f, 1);
    }
}

static uint8_t armed;          /* LIVE REC waits: the first key starts the sequencer */
static uint8_t fill_down;      /* ARP is down: FILL */
static uint8_t live_knobs, live_ttl, live_step, live_val[4];
static uint16_t hint_t;        /* frames on this screen: its help lines take turns, 3 s each */
static uint8_t hint_was;

APART static const char *take_turns(const char *const *lines, int n)
{
    return lines[hint_t / 300u % (unsigned)n];
}
static uint8_t rec_down;       /* REC went down in here: 1, 2 held (letting go clears), 3 held longer (more),
                                * 4 used for undo (EDIT again redoes; letting go does nothing) */
static int8_t  trk_hold = -1;  /* TRACKS: bottom key W1..W8 currently held for instrument swap */
static uint8_t trk_hold_used;
#define BK_PREVIEW_MS 450u     /* quick second tap of a black key previews the drum; first tap silently picks */
static uint8_t  bk_last_lane = 0xFFu;
static uint32_t bk_last_ms;
static uint8_t  ctl_no_accel;                    /* set during ui_seq_control_set so sliders step by 1 */
static uint8_t  side_from_home;                  /* 1 when SIDECHAIN was opened by FX, FX from HOME */
static uint8_t  tracks_from_home;                /* 1 when TRACKS was opened by SEL from HOME */
static uint8_t  step_cursor;                     /* 1 when M2 (SELECT) step cursor is shown on GRID */
static int seq_accel(int enc, int d) { return ctl_no_accel ? d : h1_ui_accel(enc, d); }

APART static void draw_header(const UiSeqView *v, const char *title, const char *sub)
{
    char pbuf[4];
    int i, pill_scr = (v->mode != UISQ_SONG);
    g_text(10.0f, pill_scr ? 4.0f : 10.0f, title, pill_scr ? 12.5f : 16.0f, pill_scr ? 1.95f : 2.4f, 1.0f, 0);
    if (sub && sub[0])
        g_text(10.0f, pill_scr ? 20.0f : 30.0f, sub, pill_scr ? 6.5f : 7.5f, 1.0f, 0.55f, 0);
    /* Top-right: Pattern letter (PA-PD) + 4 pattern-page pips + REC/FILL */
    pbuf[0] = 'P'; pbuf[1] = (char)('A' + (v->pat & 3u)); pbuf[2] = 0;
    g_text(230.0f, pill_scr ? 4.0f : 10.0f, pbuf, pill_scr ? 10.0f : 11.0f, 1.5f, 0.85f, 2);
    for (i = 0; i < 4; i++) {
        f32 px = pill_scr ? (200.0f + (f32)i * 9.0f) : (194.0f + (f32)i * 10.0f);
        f32 py = pill_scr ? 23.0f : 31.0f;
        f32 r = pill_scr ? 2.2f : 3.0f;
        if (i == (int)v->page) g_disc(px, py, r, 1.0f);
        else g_ring(px, py, r - 0.2f, 1.0f, 0.38f);
    }
    if (fill_down) {                             /* FILL high in Zone 1, clear of title, PA, and page pips */
        g_rect(166.0f, pill_scr ? 3.0f : 8.0f, 34.0f, pill_scr ? 14.0f : 16.0f, 0.3f);
        g_text(183.0f, pill_scr ? 6.0f : 12.0f, "FILL", 8.0f, 1.6f, 1.0f, 1);
    } else {
        if (v->rec_mode)
            g_disc(180.0f, pill_scr ? 10.0f : 16.0f, 3.8f, v->rec_mode == 2 ? 1.0f : 0.8f);
        if (v->rec_mode == 2)
            g_text(172.0f, pill_scr ? 6.0f : 12.0f, armed ? "ARMED" : "LIVE", 8.0f, 1.3f, 1.0f, 2);
        else if (!v->rec_mode && v->mode == UISQ_GRID)
            g_text(172.0f, 6.0f, "KEYS", 8.0f, 1.3f, 0.6f, 2);
    }
    if (!pill_scr)
        g_line(8.0f, 42.0f, 232.0f, 42.0f, 1.0f, 0.25f);
}

/* The eleven black keys and the drum lane each picks. Lane 5 (the middle tom) has none: eleven keys, twelve
 * lanes, and on every kit it is the one whose sound another lane already has (docs/rebuild/DRUM_LANES.md) */
static const uint8_t BK_KEY[11]  = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static const uint8_t BK_LANE[11] = {0, 2, 3, 6, 10, 4, 7, 1, 8, 9, 11};

static int bk_of_lane(uint8_t ln)
{
    int i;
    for (i = 0; i < 11; i++)
        if (BK_LANE[i] == ln) return i;
    return 0;
}

static uint8_t sound_lane(const SeqTrack *tr, uint8_t lane) { return tr->is_drum ? lane : SQ_SOUND_TRACK; }

/* the four knobs the picked track (or lane) plays on: its own, else the instrument's; 1 when its own */
SMALL static int sound_knobs(const SeqPat *pat, uint8_t trk, uint8_t lane, uint8_t k[4])
{
    const SeqTrack *tr = &pat->trk[trk];
    const uint8_t *s = seq_sound_get(pat, trk, sound_lane(tr, lane));
    int i;
    for (i = 0; i < 4; i++)
        k[i] = s ? s[i] : KNOBS(tr->inst, tr->algo)[i];
    return s != 0;
}

/* ---- Screen 1: SEQ GRID (Synth & Drum views) ------------------------------------------- */
/* "KIK", or "T1" for the whole track: what a held REC is about to take */
APART static void rec_what(char *d, const SeqTrack *tr, uint8_t trk, uint8_t lane)
{
    if (tr->is_drum && rec_down < 3) {
        u_puts(d, ui_seq_lane_name(tr->inst, tr->algo, lane));
    } else {
        d = u_puts(d, "T");
        u_puti(d, (int)trk + 1);
    }
}

SMALL static void draw_grid(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    char title[24], sub[32], s0[10], s1[10], s2[10], s3[10], *p;
    int i;
    fmt_trk(title, v->trk, tr->inst);
    if (tr->is_drum) {
        p = u_puts(sub, "LANE "); p = u_puti(p, bk_of_lane(v->lane) + 1); p = u_puts(p, " ");
        p = u_puts(p, ui_seq_lane_name(tr->inst, tr->algo, v->lane));
        p = u_puts(p, " ");
        p = u_puts(p, insts[tr->inst]->algo[tr->algo]);
        if (SEQ_LMUTE(tr) >> v->lane & 1u)
            u_puts(p, " MUTE");
    } else {
        u_puts(sub, insts[tr->inst]->algo[tr->algo]);
    }
    draw_header(v, title, sub);
    {
        static const char *const SEQ_TABS[3] = {"GRID", "EUCLID", "PATTERNS"};
        ui_draw_pills(32.0f, SEQ_TABS, 3, 0);
    }

    /* 16 steps: 2 rows of 8 bigger cards (25x34 px, x=9..230, y=56..166) with breathing room below pills */
    for (i = 0; i < 16; i++) {
        uint8_t s = (uint8_t)(v->page * 16u + (uint8_t)i);
        const SeqStep *stp = seq_step_get(pat, v->trk, s);
        f32 x = 9.0f + (f32)(i & 7) * 28.0f;
        f32 y = (i < 8 ? 56.0f : 112.0f);
        int active = 0, locked = 0, slide = 0, play = (v->play_step == s);
        int cur_s = (step_cursor && v->step == s);
        char nb[8];
        if (stp) {
            locked = (stp->lock_head != SQ_LOCK_NONE) || ((stp->flags & SQF_LOCK) != 0);
            slide = (stp->flags & SQF_SLIDE) != 0;
            if (tr->is_drum) active = ((stp->flags & SQF_NOTE) && (stp->d.lane_mask & (1u << v->lane)));
            else active = ((stp->flags & SQF_NOTE) != 0);
        }
        /* Step number above card */
        u_puti(nb, (int)s + 1);
        g_text(x + 12.5f, y, nb, 6.0f, 0.9f, (play || cur_s) ? 1.0f : 0.35f, 1);
        /* Step card (25 x 34 px) */
        if (active) g_rect(x, y + 8.0f, 25.0f, 34.0f, play ? 0.35f : 0.16f);
        draw_box(x, y + 8.0f, 25.0f, 34.0f, (play || cur_s) ? 2.0f : 1.0f, (active || cur_s) ? 0.95f : (play ? 0.85f : 0.28f));
        if (cur_s) g_rect(x + 2.0f, y + 6.0f, 21.0f, 2.0f, 1.0f);
        if (active) {
            if (tr->is_drum) {
                g_disc(x + 12.5f, y + 25.0f, 5.0f, 1.0f);
            } else if (stp->d.notes[0]) {
                fmt_note(nb, (uint8_t)(stp->d.notes[0] - 1u));
                g_text(x + 12.5f, y + 18.0f, nb, 7.5f, 1.15f, 1.0f, 1);
            }
        } else if (locked) {
            g_ring(x + 12.5f, y + 25.0f, 4.5f, 1.3f, 0.8f);
        }
        /* Badges below card: p-lock dot, slide bar, playhead bar */
        if (locked) g_disc(x + 7.5f, y + 46.0f, 2.0f, 0.9f);
        if (slide)  g_line(x + 13.0f, y + 46.0f, x + 21.0f, y + 46.0f, 1.8f, 0.9f);
        if (active && stp->cond != SQC_ALWAYS)
            g_text(x + 12.5f, y + 32.0f, "IF", 5.5f, 0.9f, 0.7f, 1);
        if (play)   g_rect(x + 3.0f, y + 50.0f, 19.0f, 3.0f, 1.0f);
    }

    if (rec_down & 2) {
        char w[8], msg[32];
        rec_what(w, tr, v->trk, v->lane);
        u_puts(u_puts(msg, "LET GO: CLEAR "), w);
        g_text(120.0f, 177.0f, msg, 9.0f, 1.5f, 1.0f, 1);
    } else if (v->hold_step == 0xFFu) {
        static const char *const HELP[] = {0, "EDIT: SOUND  EDIT+STEP: TRIG", "REC+PLAY: LIVE  HOLD ARP: FILL",
                                           "HOLD REC: CLEAR  REC+EDIT: UNDO", "PRESETS: TRACK  GLO+KEY: TEMPO"};
        static const char *const LIVE[] = {"LIVE  K1-K4 RECORD THE SOUND", "PLAY: STOP  REC+EDIT: UNDO"};
        const char *t = v->rec_mode == 2 ? armed ? "PLAY A KEY TO START" : take_turns(LIVE, 2) : take_turns(HELP, 5);
        g_text(120.0f, 178.0f, t ? t : v->rec_mode ? "TAP: STEP  HOLD+KNOB: LOCK" : "TAP REC: WRITE  REC+PLAY: LIVE",
               7.0f, 1.0f, 0.55f, 1);
    }

    if (v->hold_step != 0xFFu || v->rec_mode == 2 || step_cursor) { /* held step, M2 cursor (Option 1), or LIVE REC: sound locks */
        const InstDef *def = insts[tr->inst];
        const int held = (v->hold_step != 0xFFu) || (step_cursor && v->rec_mode != 2);
        const uint8_t at = v->hold_step != 0xFFu ? v->hold_step : (step_cursor && v->rec_mode != 2) ? v->step : v->play_step;
        uint8_t k[4], lk;
        char num[4][8], nm[24];
        sound_knobs(pat, v->trk, v->lane, k);
        for (i = 0; i < 4; i++) {
            if (at != 0xFFu && seq_lock_get(pat, v->trk, at, (uint8_t)i, &lk)) {
                k[i] = lk;
                if (held) {
                    g_rect(4.0f + (f32)i * 60.0f, 197.0f, 52.0f, 36.0f, 0.28f);
                    draw_box(4.0f + (f32)i * 60.0f, 197.0f, 52.0f, 36.0f, 1.6f, 1.0f);
                }
            }
            if (!held && (live_knobs >> i & 1u))
                k[i] = live_val[i];
            u_puti(num[i], k[i]);
        }
        if (v->hold_step != 0xFFu) {
            static const char *const HELD[] = {"OCT-: COPY  OCT+: PASTE", "EDIT: TAKE OFF ITS LOCKS"};
            p = u_puts(nm, "STEP "); p = u_puti(p, (int)v->hold_step + 1); u_puts(p, ": TURN TO LOCK");
            g_text(120.0f, 174.0f, nm, 8.0f, 1.3f, 1.0f, 1);
            g_text(120.0f, 185.0f, take_turns(HELD, 2), 6.0f, 0.9f, 0.7f, 1);
        } else if (held) {
            p = u_puts(nm, "S"); if (at + 1u < 10u) *p++ = '0'; p = u_puti(p, (int)at + 1); u_puts(p, " LOCKS");
            g_rect(8.0f, 176.0f, 82.0f, 13.0f, 0.92f);
            g_mode(G_PAINT); g_text(49.0f, 179.0f, nm, 7.5f, 1.2f, 0.0f, 1); g_mode(G_MAX);
        }
        draw_strip4(def->knob[0], num[0], def->knob[1], num[1], def->knob[2], num[2], def->knob[3], num[3]);
        return;
    }
    u_puti(s0, tr->len);
    u_puts(s1, SPD_NM[tr->speed < SQ_NSPEED ? tr->speed : SQ_SPD_1]);
    p = u_puti(s2, pat->swing); u_puts(p, "%");
    u_puti(s3, pat->mlen);
    draw_strip4("LEN", s0, "SPD", s1, "SWG", s2, "PAT", s3);
}

/* ---- Screen 2: TRACK SELECT / MIX / MUTE ----------------------------------------------- */
/* Where the knobs stood when SOUND or TRACKS was opened (or the track / lane it shows changed): a tick on each value,
 * so the old sound can be found again. orig_key says what the four numbers are of. */
static uint8_t orig_val[4], orig_key[3], orig_fresh = 1;
static uint8_t orig_trk_all[SQ_NTRK][4];
uint8_t ui_seq_orig(int i) { return i >= 0 && i < 4 ? orig_val[i] : 0u; }
APART static void draw_orig_bar(f32 cx, f32 now, f32 was)         /* TRACKS: a thin gauge under a knob's number */
{
    g_line(cx - 20.0f, 233.0f, cx + 20.0f, 233.0f, 2.0f, 0.2f);
    g_line(cx - 20.0f, 233.0f, cx - 20.0f + 40.0f * now * 0.01f, 233.0f, 2.0f, 0.75f);
    g_line(cx - 20.0f + 40.0f * was * 0.01f, 230.0f, cx - 20.0f + 40.0f * was * 0.01f, 236.0f, 1.5f, 1.0f);
}

static uint8_t act_seen[SQ_NTRK], act_ttl[SQ_NTRK];   /* TRACKS: a track played a note since the last look: its mark glows, then fades */
#define ACT_FRAMES 12u
uint8_t ui_seq_act(int trk) { return trk >= 0 && trk < SQ_NTRK ? act_ttl[trk] : 0u; }

SMALL static void draw_tracks(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *sel = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    char s0[10], s1[10], s2[10], s3[10];
    int t, drum = sel->is_drum;                  /* a drum track picked: the cards shrink, its lanes under them */
    if (orig_fresh) {
        for (t = 0; t < SQ_NTRK; t++) {
            const SeqTrack *o = &pat->trk[t];
            orig_trk_all[t][0] = o->level; orig_trk_all[t][1] = (uint8_t)(o->pan + 50);
            orig_trk_all[t][2] = o->rev_send; orig_trk_all[t][3] = o->del_send;
        }
        orig_fresh = 0;
    }
    for (t = 0; t < 4; t++) orig_val[t] = orig_trk_all[v->trk < SQ_NTRK ? v->trk : 0][t];
    /* TRACKS: [TRACKS][KEYS] pills, drum lanes on TOP (matching BK1-BK11), 8 track cards below (W1-W16: mute / solo) */
    f32 h = drum ? 49.0f : 60.0f;
    {
        static const char *const HELP[] = {"KEY: PICK  AGAIN: MUTE", "W9-16: SOLO  EDIT+KEY: SOLO",
                                           "EDIT TAP: SIDECHAIN", "BLACK KEY AGAIN: MUTE LANE"};
        static const char *const SEL_TABS[2] = {"TRACKS", "KEYS"};
        draw_header(v, "TRACKS", take_turns(HELP, drum ? 4 : 3));
        ui_draw_pills(32.0f, SEL_TABS, 2, 0);
    }
    {
        uint16_t lane_used = 0;
        if (drum) {
            int s;
            for (s = 0; s < (int)sel->len; s++) {
                const SeqStep *stp = seq_step_get(pat, v->trk, (uint8_t)s);
                if (stp && (stp->flags & SQF_NOTE))
                    lane_used |= stp->d.lane_mask;
            }
        }
        for (t = 0; drum && t < 11; t++) {       /* top row: 11 drum lanes matching physical top keys BK1-BK11 */
            int ln = BK_LANE[t], cur = ln == (int)v->lane, mute = (int)(SEQ_LMUTE(sel) >> ln & 1u);
            f32 x = 10.0f + (f32)t * 20.0f;
            if (cur) g_rect(x, 51.0f, 19.0f, 24.0f, 0.18f);
            draw_box(x, 51.0f, 19.0f, 24.0f, cur ? 1.8f : 1.0f, cur ? 1.0f : (mute ? 0.22f : 0.5f));
            g_text(x + 9.5f, 56.0f, ui_seq_lane_name(sel->inst, sel->algo, ln), 5.5f, 0.9f, mute ? 0.3f : 0.95f, 1);
            if (mute) g_text(x + 9.5f, 66.0f, "M", 6.0f, 1.0f, 0.7f, 1);
            else if (lane_used >> ln & 1u) g_disc(x + 9.5f, 69.5f, 2.0f, 0.9f);
        }
    }
    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        f32 x = 10.0f + (f32)(t & 3) * 56.0f;
        f32 y = drum ? (t < 4 ? 81.0f : 135.0f) : (t < 4 ? 56.0f : 124.0f);
        int cur = (t == (int)v->trk);
        char nb[12], *p;
        uint8_t nf = eng_trk_fires(t);
        if (nf != act_seen[t]) { act_seen[t] = nf; act_ttl[t] = ACT_FRAMES; }
        else if (act_ttl[t]) act_ttl[t]--;
        if (cur) g_rect(x, y, 52.0f, h, 0.14f);
        draw_box(x, y, 52.0f, h, cur ? 2.0f : 1.0f, cur ? 1.0f : (tr->mute ? 0.22f : 0.45f));
        if (act_ttl[t]) g_disc(x + 32.0f, y + 9.0f, 3.2f, 0.25f + 0.75f * (f32)act_ttl[t] / (f32)ACT_FRAMES);
        p = u_puts(nb, "T"); u_puti(p, t + 1);
        g_text(x + 5.0f, y + 5.0f, nb, 8.0f, 1.2f, cur ? 1.0f : 0.65f, 0);
        g_text(x + 47.0f, y + 5.0f, tr->is_drum ? "D" : "S", 7.0f, 1.0f, 0.45f, 2);
        g_text(x + 26.0f, y + (drum ? 17.0f : 19.0f), insts[tr->inst]->name, 8.5f, 1.2f, tr->mute ? 0.3f : 0.95f, 1);
        /* Level bar */
        g_line(x + 6.0f, y + h - 19.0f, x + 46.0f, y + h - 19.0f, 2.0f, 0.2f);
        g_line(x + 6.0f, y + h - 19.0f, x + 6.0f + 40.0f * ((f32)tr->level * 0.01f), y + h - 19.0f, 3.5f, tr->mute ? 0.25f : 0.9f);
        if (tr->solo) g_text(x + 26.0f, y + h - 12.0f, "SOLO", 7.0f, 1.2f, 1.0f, 1);
        else if (tr->mute) g_text(x + 26.0f, y + h - 12.0f, "MUTE", 7.0f, 1.0f, 0.55f, 1);
    }
    u_puti(s0, sel->level);
    if (sel->pan == 0) u_puts(s1, "C"); else u_puti(s1, sel->pan);
    u_puti(s2, sel->rev_send);
    u_puti(s3, sel->del_send);
    draw_strip4("LVL", s0, "PAN", s1, "REV", s2, "DEL", s3);
    draw_orig_bar(30.0f, (f32)sel->level, (f32)orig_val[0]);
    draw_orig_bar(90.0f, (f32)(sel->pan + 50), (f32)orig_val[1]);
    draw_orig_bar(150.0f, (f32)sel->rev_send, (f32)orig_val[2]);
    draw_orig_bar(210.0f, (f32)sel->del_send, (f32)orig_val[3]);
}

/* ---- Screen 3: EUCLID GENERATOR (Non-destructive ring preview) ------------------------- */
SMALL static void draw_euclid(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    uint8_t steps = v->euc_steps ? v->euc_steps : 16;
    uint64_t mask = seq_euclid_mask(v->euc_pulses, steps, v->euc_rot);
    char sub[32], s0[10], s1[10], s2[10], s3[10], *p;
    f32 cx = 76.0f, cy = 112.0f, rad = 42.0f;
    f32 poly[SQ_NSTEP * 2];
    int i, np = 0;

    p = fmt_trk(sub, v->trk, tr->inst);
    if (tr->is_drum) { p = u_puts(p, " "); u_puts(p, ui_seq_lane_name(tr->inst, tr->algo, v->lane)); }
    draw_header(v, "EUCLID", sub);
    {
        static const char *const SEQ_TABS[3] = {"GRID", "EUCLID", "PATTERNS"};
        ui_draw_pills(32.0f, SEQ_TABS, 3, 1);
    }

    /* Geometric Euclidean ring */
    g_ring(cx, cy, rad, 1.2f, 0.3f);
    for (i = 0; i < (int)steps; i++) {
        f32 ang = (f32)i / (f32)steps - 0.25f;
        f32 px = cx + cos_turns(ang) * rad;
        f32 py = cy + sin_turns(ang) * rad;
        if ((mask >> i) & 1ull) {
            poly[np * 2] = px;
            poly[np * 2 + 1] = py;
            np++;
            g_disc(px, py, 3.8f, 1.0f);
        } else {
            g_disc(px, py, 1.6f, 0.35f);
        }
    }
    if (np >= 2) g_poly(poly, np, np >= 3, 1.5f, 0.65f);

    /* Right panel: status & non-destructive apply prompt */
    g_text(146.0f, 66.0f, "PREVIEW", 9.0f, 1.4f, 0.75f, 0);
    p = u_puti(s0, v->euc_pulses); p = u_puts(p, "/"); u_puti(p, steps);
    g_text(146.0f, 84.0f, s0, 14.0f, 2.0f, 1.0f, 0);
    if (v->euc_confirm) {
        draw_box(142.0f, 110.0f, 88.0f, 44.0f, 1.5f, 1.0f);
        g_text(186.0f, 118.0f, "OVERWRITE?", 8.0f, 1.3f, 1.0f, 1);
        g_text(186.0f, 134.0f, "REC=Y  HM=N", 7.0f, 1.0f, 0.8f, 1);
    } else {
        g_text(146.0f, 116.0f, "REC: APPLY", 8.0f, 1.1f, 0.85f, 0);
        g_text(146.0f, 132.0f, "HOME: BACK", 8.0f, 1.0f, 0.45f, 0);
    }
    /* Bottom 16-step preview strip */
    for (i = 0; i < 16 && i < (int)steps; i++) {
        f32 bx = 16.0f + (f32)i * 13.0f;
        int hit = (int)((mask >> i) & 1ull);
        g_rect(bx, 174.0f, 9.0f, hit ? 10.0f : 3.0f, hit ? 0.95f : 0.25f);
    }

    u_puti(s0, v->euc_pulses);
    u_puti(s1, steps);
    u_puti(s2, v->euc_rot);
    p = u_puti(s3, v->euc_prob); u_puts(p, "%");
    draw_strip4("PULSES", s0, "STEPS", s1, "ROT", s2, "PROB", s3);
}

/* ---- Screen 4: TRIG & P-LOCK OVERLAY --------------------------------------------------- */
SMALL static void draw_trig(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    const SeqStep *stp = seq_step_get(pat, v->trk, v->step);
    char title[24], sub[28], s0[10], s1[10], s2[10], s3[10], *p;
    int micro = stp ? stp->micro : 0;
    f32 mx = 120.0f + ((f32)micro / 23.0f) * 86.0f;

    p = u_puts(title, v->trig_page ? "COND S" : "TRIG S");
    if (v->step + 1u < 10u) *p++ = '0';
    u_puti(p, (int)v->step + 1);
    fmt_trk(sub, v->trk, tr->inst);
    draw_header(v, title, sub);
    {
        static const char *const EDIT_TABS[4] = {"GRID", "SOUND", "TRIG", "COND"};
        ui_draw_pills(32.0f, EDIT_TABS, 4, v->trig_page ? 3 : 2);
    }

    /* Trig type & active chord/note */
    g_text(14.0f, 58.0f, (stp && (stp->flags & SQF_LOCK) && !(stp->flags & SQF_NOTE)) ? "LOCK-ONLY" : "NOTE TRIG",
           10.0f, 1.5f, 0.95f, 0);
    if (stp && (stp->flags & SQF_SLIDE))
        g_text(226.0f, 58.0f, "SLIDE", 10.0f, 1.5f, 1.0f, 2);

    /* Visual microtiming bar -23..+23 */
    g_text(14.0f, 90.0f, "MICROTIMING", 7.5f, 1.0f, 0.5f, 0);
    g_line(34.0f, 110.0f, 206.0f, 110.0f, 2.0f, 0.3f);
    g_line(120.0f, 102.0f, 120.0f, 118.0f, 1.5f, 0.5f);
    g_disc(mx, 110.0f, 5.5f, 1.0f);

    /* Lock summary */
    p = u_puts(sub, "POOL "); p = u_puti(p, pat->lock_used); p = u_puts(p, "/"); u_puti(p, SQ_NLOCKS);
    g_text(14.0f, 142.0f, sub, 8.5f, 1.1f, 0.65f, 0);
    g_text(120.0f, 176.0f, "SELECT: STEP  EDIT: TAB  HOME: BACK", 7.0f, 1.0f, 0.48f, 1);

    if (v->trig_page == 0) {
        if (stp && !tr->is_drum && stp->d.notes[0]) fmt_note(s0, (uint8_t)(stp->d.notes[0] - 1u));
        else u_puts(s0, tr->is_drum ? ui_seq_lane_name(tr->inst, tr->algo, v->lane) : "--");
        u_puti(s1, stp ? stp->vel : 127);
        u_puti(s2, stp ? stp->len : 4);
        u_puti(s3, micro);
        draw_strip4("NOTE", s0, "VEL", s1, "LEN", s2, "UTIME", s3);
    } else {
        cond_name(s0, stp ? stp->cond : SQC_ALWAYS);
        u_puts(s1, (stp && (stp->flags & SQF_SLIDE)) ? "ON" : "OFF");
        p = u_puti(s2, stp ? stp->ratchet : 1); u_puts(p, "X");
        u_puts(s3, RAT_NM[(stp && stp->rat_rate < 3u) ? stp->rat_rate : 0u]);
        draw_strip4("COND", s0, "SLIDE", s1, "RATCH", s2, "RATE", s3);
    }
}

/* ---- Screen 6: SOUND (a synth track's, or one drum lane's, own four knobs) -------------- */
SMALL static void draw_sound(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    const InstDef *def = insts[tr->inst];
    char title[24], sub[32], num[4][8], *p;
    uint8_t k[4];
    int i, own = sound_knobs(pat, v->trk, v->lane, k);
    if (orig_fresh || orig_key[0] != v->pat || orig_key[1] != v->trk || orig_key[2] != (tr->is_drum ? v->lane : SQ_SOUND_TRACK)) {
        for (i = 0; i < 4; i++) orig_val[i] = k[i];
        orig_key[0] = v->pat; orig_key[1] = v->trk; orig_key[2] = tr->is_drum ? v->lane : SQ_SOUND_TRACK;
        orig_fresh = 0;
    }
    fmt_trk(title, v->trk, tr->inst);
    p = u_puts(sub, "SOUND: ");
    u_puts(p, tr->is_drum ? ui_seq_lane_name(tr->inst, tr->algo, v->lane) : def->algo[tr->algo]);
    draw_header(v, title, sub);
    {
        static const char *const EDIT_TABS[4] = {"GRID", "SOUND", "TRIG", "COND"};
        ui_draw_pills(32.0f, EDIT_TABS, 4, 1);
    }
    for (i = 0; i < 4; i++) {
        f32 x = 30.0f + (f32)i * 60.0f;
        u_puti(num[i], k[i]);
        g_line(x, 64.0f, x, 134.0f, 6.0f, 0.16f);
        g_line(x, 134.0f, x, 134.0f - 70.0f * (f32)k[i] * 0.01f, 6.0f, own ? 1.0f : 0.5f);
        g_line(x - 8.0f, 134.0f - 70.0f * (f32)orig_val[i] * 0.01f, x + 8.0f, 134.0f - 70.0f * (f32)orig_val[i] * 0.01f, 1.5f, 1.0f);
    }
    g_text(120.0f, 148.0f, own ? "ITS OWN SOUND" : "AS THE INSTRUMENT", 9.0f, 1.3f, own ? 1.0f : 0.6f, 1);
    g_text(120.0f, 166.0f, tr->is_drum ? "BLACK KEY: DRUM  HOME: BACK" : "KEYS PLAY IT  HOME: BACK", 7.0f, 1.0f, 0.55f, 1);
    if (rec_down & 2) {
        char w[8], msg[32];
        rec_what(w, tr, v->trk, v->lane);
        u_puts(u_puts(msg, "LET GO: RESET "), w);
        g_text(120.0f, 180.0f, msg, 9.0f, 1.5f, 1.0f, 1);
    } else {
        static const char *const HELP[] = {"HOLD REC: RESET", "REC+EDIT: UNDO  AGAIN: REDO"};
        g_text(120.0f, 180.0f, take_turns(HELP, 2), 7.0f, 1.0f, 0.42f, 1);
    }
    draw_strip4(def->knob[0], num[0], def->knob[1], num[1], def->knob[2], num[2], def->knob[3], num[3]);
}

/* ---- Screen 8: SONGS (two slots, saved to the flash) ------------------------------------ */
#define SONG_LOAD_MS 2000u
static uint8_t  song_slot, song_ask, song_want, song_full, song_wait;  /* (ask: 1 SAVE again) */
static int8_t   song_hold = -1;                   /* slot key W1..W2 held for 1 s load */
static uint32_t song_hold_ms;
static uint8_t  song_hold_done;
static f32      song_hold_frac;

APART static void draw_hold_bar(f32 frac)         /* shared hold-progress bar above the bottom strip */
{
    f32 f = clampf(frac, 0.0f, 1.0f);
    draw_box(18.0f, 185.0f, 204.0f, 6.0f, 1.0f, 0.45f);
    if (f > 0.01f)
        g_rect(19.0f, 186.0f, 202.0f * f, 4.0f, 0.95f);
}

static void song_look(void)                       /* which slots hold something */
{
    int i;
    for (i = 0, song_full = 0; i < (int)SQ_NSLOTS; i++)
        if (seq_song_gen(i))
            song_full |= (uint8_t)(1u << i);
}

SMALL static void draw_song(const UiSeqView *v)
{
    char nb[2] = "1";
    int i;
    draw_header(v, "SONGS", "KEY 1-2: PICK A SLOT");
    for (i = 0; i < (int)SQ_NSLOTS; i++) {
        f32 x = 34.0f + (f32)i * 104.0f;
        int cur = i == (int)song_slot;
        if (cur) g_rect(x, 58.0f, 68.0f, 64.0f, 0.18f);
        draw_box(x, 58.0f, 68.0f, 64.0f, cur ? 2.2f : 1.0f, cur ? 1.0f : 0.4f);
        nb[0] = (char)('1' + i);
        g_text(x + 34.0f, 68.0f, nb, 22.0f, 2.8f, cur ? 1.0f : 0.6f, 1);
        g_text(x + 34.0f, 104.0f, song_full >> i & 1u ? "SAVED" : "EMPTY", 8.0f, 1.2f, 0.9f, 1);
    }
    g_text(120.0f, 140.0f, song_want ? "SAVING..." : song_ask == 1 ? "SAVE AGAIN: REPLACE" :
           song_hold >= 0 ? "HOLD 2S TO LOAD" : "SAVE: KEEP IT HERE", 10.0f, 1.5f, 1.0f, 1);
    g_text(120.0f, 158.0f, "HOLD KEY 2S: LOAD", 8.0f, 1.2f, 0.8f, 1);
    g_text(120.0f, 173.0f, "STOP FIRST  HOME: BACK", 7.0f, 1.0f, 0.55f, 1);
    if (song_hold >= 0 && song_hold_frac > 0.02f)
        draw_hold_bar(song_hold_frac);
    draw_strip4("KEY 1-2", "SLOT", "SAVE", "SAVE", "HOLD 2S", "LOAD", "HOME", "BACK");
}

/* ---- Screen 7: SIDECHAIN (T1 ducks the mix) --------------------------------------------- */
SMALL static void draw_side(const UiSeqView *v)
{
    const uint8_t *c = seq_chain_work()->sc;
    char s0[10], s1[10], s2[10], s3[10], *p;
    f32 gr = clampf(eng_sc_gr(), 0.0f, 1.0f);    /* the gain it leaves: 1 = nothing taken */
    draw_header(v, "SIDECHAIN", "T1 KICK DUCKS MIX");
    {
        static const char *const FX_TABS[2] = {"FX", "SIDECHAIN"};
        ui_draw_pills(32.0f, FX_TABS, 2, 1);
    }
    g_text(14.0f, 64.0f, "DUCKING NOW", 8.5f, 1.15f, 0.65f, 0);
    draw_box(14.0f, 80.0f, 212.0f, 44.0f, 1.0f, 0.5f);
    if (gr < 0.995f)
        g_rect(16.0f, 82.0f, 208.0f * clampf((1.0f - gr) * 1.6f, 0.0f, 1.0f), 40.0f, 0.9f);
    g_text(120.0f, 142.0f, c[3] ? "ON" : "OFF: TURN K4 UP", 14.0f, 1.9f, 1.0f, 1);
    g_text(120.0f, 176.0f, "FX: FX  HOME: BACK", 7.5f, 1.0f, 0.55f, 1);
    p = u_puti(s0, (int)c[0] - 40); u_puts(p, "DB");
    p = u_puti(s1, c[1]); u_puts(p, ":1");
    u_puti(s2, (int)c[2] * 10);
    p = u_puti(s3, c[3]); u_puts(p, "%");
    draw_strip4("THRESH", s0, "RATIO", s1, "REL MS", s2, "MIX", s3);
}

/* ---- Screen 5: PATTERN SELECT & CHAINING ----------------------------------------------- */
SMALL static void draw_chain(const UiSeqView *v)
{
    const SeqChain *ch = seq_chain_live();
    int i;
    int playing_pat = seq_playing() ? (int)seq_cur_pat() : (int)v->pat, next = seq_playing() ? (int)seq_queued() : -1;
    {
        char h[32] = "EDIT+KEY: COPY A THERE";
        static const char *const SEQ_TABS[3] = {"GRID", "EUCLID", "PATTERNS"};
        h[15] = (char)('A' + (v->pat & 3u));
        draw_header(v, "PATTERNS", h);
        ui_draw_pills(32.0f, SEQ_TABS, 3, 2);
    }
    for (i = 0; i < SQ_NPAT; i++) {
        f32 x = 14.0f + (f32)i * 55.0f;
        int cur = (i == (int)v->pat);
        char nb[4];
        nb[0] = (char)('A' + i); nb[1] = 0;
        if (cur) g_rect(x, 60.0f, 46.0f, 54.0f, 0.18f);
        draw_box(x, 60.0f, 46.0f, 54.0f, cur ? 2.2f : 1.0f, cur ? 1.0f : 0.4f);
        g_text(x + 23.0f, 74.0f, nb, 18.0f, 2.5f, cur ? 1.0f : 0.6f, 1);
        if (i == playing_pat) g_text(x + 23.0f, 100.0f, "PLAY", 6.5f, 1.0f, 0.9f, 1);
        else if (i == next) g_text(x + 23.0f, 100.0f, "NEXT", 6.5f, 1.0f, 0.9f, 1);
    }
    g_text(14.0f, 134.0f, "CHAIN QUEUE", 8.0f, 1.0f, 0.5f, 0);
    if (ch->chain_len == 0) {
        g_text(14.0f, 152.0f, "SINGLE LOOP", 10.0f, 1.3f, 0.8f, 0);
    } else {
        for (i = 0; i < (int)ch->chain_len && i < SQ_NCHAIN; i++) {     /* all of it: two rows of eight */
            char nb[4];
            f32 x = 18.0f + (f32)(i & 7) * 26.0f, y = i < 8 ? 144.0f : 168.0f;
            nb[0] = (char)('A' + ch->chain[i]); nb[1] = 0;
            draw_box(x, y, 20.0f, 21.0f, i == (int)seq_cur_chain_idx() ? 2.0f : 1.0f,
                     i == (int)seq_cur_chain_idx() ? 1.0f : 0.5f);
            g_text(x + 10.0f, y + 6.0f, nb, 10.0f, 1.4f, 0.95f, 1);
        }
    }
    draw_strip4("KEY", "PICK", "SEQ+KEY", "CHAIN", "EDIT+KEY", "COPY", "HOME", "BACK");
}

SMALL void ui_seq_draw(const UiSeqView *v)
{
    static uint8_t last_mode;
    if (!v || v->mode == UISQ_NONE) { last_mode = UISQ_NONE; return; }
    if (v->mode != last_mode) {                   /* a page opened: its knobs' old values are taken afresh */
        orig_fresh = 1;
        last_mode = v->mode;
    }
    g_clear();
    g_mode(G_MAX);
    g_dim(1.0f);
    switch (v->mode) {
    case UISQ_GRID:   draw_grid(v);   break;
    case UISQ_TRACKS: draw_tracks(v); break;
    case UISQ_EUCLID: draw_euclid(v); break;
    case UISQ_TRIG:   draw_trig(v);   break;
    case UISQ_CHAIN:  draw_chain(v);  break;
    case UISQ_SOUND:  draw_sound(v);  break;
    case UISQ_SIDE:   draw_side(v);   break;
    case UISQ_SONG:   draw_song(v);   break;
    default: break;
    }
}

/* ---- Live FM-1 Panel Input Router (Step 3.6d) ------------------------------------------ */
static const uint8_t SQ_WKEY[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static UiSeqView uisq;
static uint8_t sq_punch_held;
static uint8_t sq_last_note = 48;

SMALL static int white_idx(int key)
{
    int i;
    for (i = 0; i < 16; i++)
        if (SQ_WKEY[i] == key) return i;
    return -1;
}

SMALL static int black_idx(int key)
{
    int i;
    for (i = 0; i < 11; i++)
        if (BK_KEY[i] == key) return i;
    return -1;
}

SMALL static void load_euc_preview(void)
{
    if (uisq.lane == 5 && seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum) uisq.lane = 4;   /* (a stale lane 5: it is no drum) */
    const SeqPat *pat = seq_live_pat(uisq.pat);
    uint8_t ln = pat->trk[uisq.trk].is_drum ? uisq.lane : 0;
    const SeqEuc *e = seq_euclid_state(uisq.pat, uisq.trk, ln);
    if (e) {
        uisq.euc_pulses = e->pulses;
        uisq.euc_steps = e->steps ? e->steps : 16;
        uisq.euc_rot = e->rot;
        uisq.euc_prob = e->prob;
    }
    uisq.euc_confirm = 0;
}

#define SQ_NHELD 8                      /* live notes held at once that get a length */
static struct {
    uint32_t tick;                      /* master tick when it went down */
    uint8_t key;                        /* panel key + 1; 0 = free */
    uint8_t part, note, pat, trk;
    uint8_t step;                       /* 0xFF = not recorded */
    uint8_t fresh;                      /* the step held no note before this one */
} sq_held[SQ_NHELD];

#define HOLD_CLEAR_MS 700u              /* REC held: the lane (a synth: the track) is cleared */
#define HOLD_CLEAR_ALL_MS 2000u         /* held on: the whole drum track */

static uint8_t picked;                  /* a pattern other than the playing one was tapped: it stays shown */
static uint8_t full_seen;               /* seq_full_count() last said */
static uint8_t away;                    /* on a page */
static uint8_t page_down;               /* a page button is down: btn + 1. It opens on the way up (FX: unless it punched) */

static uint8_t chain_tap;      /* SEQ went down on the chain screen and no key has been used since */
static uint8_t chain_keys;     /* keys tapped in this hold of SEQ: the first starts the chain again */

static uint8_t want_chain;     /* SEQ went down off the patterns screen: a single tap goes there */
static uint8_t page_picked;    /* OCT- / OCT+ chose the page while playing: it stays put */
static uint8_t edit_down;      /* EDIT: 1 down with nothing else since (a tap on the way up), 2 used */
static uint32_t led_ms;        /* current frame ms for TRACKS slow-pulse note indicator */

/* Step keys held on the grid (a bit a white key, the steps of hold_page on hold_trk). A held step takes the knobs as
 * locks; a tap of one that was there takes it out, on the way up */
static uint16_t held_keys, held_fresh, held_used;
static uint8_t hold_page, hold_trk, hold_pat;
static uint32_t held_ms[16];
#define STEP_TAP_MS 600u       /* held longer than this, it is a look at the step: nothing is taken out */
/* LIVE REC: knobs being turned are written into the steps as they pass, a little while after the last turn */
#define LIVE_TTL 30u           /* frames */
static int held_here(void);
static void undo_mark(uint32_t tag);
/* One gesture, one undo: a run of turns (or a held step's locks) carries one tag, and pushes the copy once */
static uint32_t undo_tag;
static uint8_t undo_ttl, hold_n;
static uint8_t take_undone;    /* REC + EDIT came in a LIVE take: its next note pushes an undo of its own */
#define UNDO_RUN 90u           /* frames (about 1.5 s) without a turn end a run */
#define UNDO_TAG(kind, a, b) ((uint32_t)(kind) << 24 | (uint32_t)uisq.pat << 16 | (uint32_t)(a) << 8 | (uint32_t)(b))
enum { U_KNOB = 1, U_SOUND, U_TRIG, U_LOCK, U_INST };
/* Copy and paste: a step (held on the grid) or a track (on TRACKS), by OCT- and OCT+ */
static struct {
    uint8_t kind;              /* 0 nothing, 1 a step, 2 a track */
    uint8_t drum, locks;       /* (locks: a bit a knob) */
    uint8_t pat, trk;
    uint8_t lock[4];
    SeqStep step;
} clip;static void live_locks(void);

SMALL void ui_seq_init(void)
{
    armed = page_picked = edit_down = take_undone = 0;
    held_keys = held_fresh = held_used = 0;
    undo_tag = 0;
    clip.kind = 0;
    song_slot = song_ask = song_want = 0;
    song_hold = -1; song_hold_done = 0; song_hold_frac = 0.0f;
    live_knobs = live_ttl = 0;
    uisq.hold_step = 0xFFu;
    int i;
    for (i = 0; i < SQ_NHELD; i++)
        sq_held[i].key = 0;
    chain_tap = chain_keys = 0;
    rec_down = 0;
    trk_hold = -1; trk_hold_used = 0;
    bk_last_lane = 0xFFu; bk_last_ms = 0;
    away = page_down = 0;
    side_from_home = tracks_from_home = step_cursor = 0;
    uisq.mode = UISQ_NONE;
    uisq.pat = 0;
    uisq.trk = 0;
    uisq.page = 0;
    uisq.lane = 0;
    uisq.step = 0;
    uisq.trig_page = 0;
    uisq.rec_mode = 0;
    uisq.euc_pulses = 4;
    uisq.euc_steps = 16;
    uisq.euc_rot = 0;
    uisq.euc_prob = 100;
    uisq.euc_confirm = 0;
    uisq.play_step = 0xFFu;
    sq_punch_held = 0;
    sq_last_note = 48;
}

/* SAVE or EDIT on the SONGS screen */
SMALL static void song_do(int save)
{
    char b[16] = "LOADED SONG 1";
    int full = song_full >> song_slot & 1u;
    if (song_want)                                   /* a save is waiting: nothing else until it is written */
        return;
    if (seq_playing() || !h1_loop_quiet()) {
        h1_toast("STOP FIRST");
        return;
    }
    if (save) {
        if (full && song_ask != 1) {
            song_ask = 1;
            return;
        }
        song_ask = 0;
        song_want = 1;                           /* (written by h1_song_poll, once it is quiet) */
        song_wait = 0;
        return;
    }
    if (!full) {
        h1_toast("EMPTY SLOT");
        return;
    }
    song_ask = 0;
    if (seq_song_load(song_slot)) {
        h1_toast("LOAD FAILED");
        return;
    }
    b[12] = (char)('1' + song_slot);
    h1_toast(b);
    uisq.pat = seq_chain_live()->start_pat;
    undo_tag = 0;
}

SMALL void ui_seq_tick(uint32_t now_ms)
{
    led_ms = now_ms;
    if (uisq.mode != UISQ_SONG || away) {
        song_hold = -1;
        song_hold_done = 0;
        song_hold_frac = 0.0f;
        return;
    }
    if (song_hold >= 0 && !song_hold_done) {
        uint32_t dt = now_ms - song_hold_ms;
        song_hold_frac = (f32)dt * (1.0f / (f32)SONG_LOAD_MS);
        if (dt >= SONG_LOAD_MS) {
            song_hold_done = 1;
            song_hold_frac = 0.0f;
            song_do(0);
        }
    }
}

void h1_song_io(int (*rd)(uint32_t, void *, uint32_t), int (*wr)(uint32_t, const void *, uint32_t), uint8_t *buf)
{
    seq_store_io(rd, wr, buf);
}

SMALL void h1_song_boot(void)
{
    int slot = seq_song_boot();
    if (slot >= 0) {
        song_slot = (uint8_t)slot;
        uisq.pat = seq_chain_live()->start_pat;
    }
}

SMALL void h1_song_poll(int quiet)
{
    char b[16] = "SAVED SONG 1";
    if (!song_want)
        return;
    if (seq_playing() || !h1_loop_quiet()) {
        song_want = 0;
        h1_toast("NOT SAVED");
        return;
    }
    if (!quiet && ++song_wait < 120u)            /* (a tail still ringing: 2 s at most) */
        return;
    song_want = 0;
    b[11] = (char)('1' + song_slot);
    h1_toast(seq_song_save(song_slot) ? "SAVE FAILED" : b);
    song_look();
}

SMALL int ui_seq_active(void) { return uisq.mode != UISQ_NONE && !away; }
SMALL int ui_seq_away(void) { return away; }
SMALL void ui_seq_open_chain(void)
{
    if (!want_chain || uisq.mode == UISQ_NONE || away) {
        want_chain = 0;
        return;
    }
    want_chain = 0;
    if (uisq.mode == UISQ_GRID) {
        uisq.mode = UISQ_EUCLID;
        load_euc_preview();
    } else if (uisq.mode == UISQ_EUCLID) {
        uisq.mode = UISQ_CHAIN;
    } else {
        uisq.mode = UISQ_GRID;
    }
}
SMALL void ui_seq_leave(void) { away = 1; held_keys = held_fresh = held_used = 0; trk_hold = -1; trk_hold_used = 0; song_hold = -1; song_hold_frac = 0.0f; }
SMALL void ui_seq_open_side(int from_home)
{
    away = 0;
    uisq.mode = UISQ_SIDE;
    side_from_home = (uint8_t)(from_home ? 1 : 0);
    tracks_from_home = 0;
}
SMALL void ui_seq_open_tracks(int from_home)
{
    away = 0;
    uisq.mode = UISQ_TRACKS;
    tracks_from_home = (uint8_t)(from_home ? 1 : 0);
    side_from_home = 0;
}
SMALL void ui_seq_return(void) { away = 0; }
SMALL uint8_t ui_seq_trk(void) { return uisq.trk; }
SMALL void ui_seq_track(uint8_t *inst, uint8_t *algo)
{
    const SeqTrack *tr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
    *inst = tr->inst;
    *algo = tr->algo;
}
/* Entering the sequencer lands on the track holding HOME's instrument. If no track holds it, stay on the
 * last-picked track without overwriting any track's instrument (instruments are changed only on TRACKS). */
SMALL void ui_seq_pick(uint8_t inst)
{
    const SeqPat *pat = seq_live_pat(uisq.pat);
    uint8_t t;
    for (t = 0; t < SQ_NTRK; t++)
        if (pat->trk[t].inst == inst) {
            uisq.trk = t;
            return;
        }
}
SMALL int ui_seq_punching(void) { return sq_punch_held; }
SMALL uint8_t ui_seq_mode(void) { return uisq.mode; }
SMALL int ui_seq_rec(void) { return uisq.rec_mode == 2 && armed && !seq_playing() ? 3 : uisq.rec_mode; }

SMALL void ui_seq_draw_active(void)
{
    if (uisq.mode == UISQ_NONE) return;
    if (full_seen != seq_full_count()) {         /* a step was turned away: say so, whatever asked for it */
        full_seen = seq_full_count();
        h1_toast("STEPS FULL");
    }
    if (seq_playing()) {
        const SeqPat *pat = seq_live_pat(seq_cur_pat());
        const SeqTrack *tr = &pat->trk[uisq.trk];
        uint32_t stt = seq_speed_ticks(tr->speed);
        uint32_t tpos = seq_pat_pos_ticks() % (tr->len * stt);
        if (!picked)
            uisq.pat = seq_cur_pat();
        else if (uisq.pat == seq_cur_pat())
            picked = 0;
        uisq.play_step = uisq.pat == seq_cur_pat() ? (uint8_t)(tpos / stt) : 0xFFu;
        if (uisq.mode == UISQ_GRID && uisq.play_step != 0xFFu && !page_picked)
            uisq.page = uisq.play_step >> 4;     /* (the grid and the keys' lights follow the playhead) */
    } else {
        picked = 0;
        page_picked = 0;
        uisq.play_step = 0xFFu;
    }
    if (live_ttl) {
        if (uisq.rec_mode != 2 || !seq_playing())
            live_ttl = 0;
        else {
            if (live_step != uisq.play_step)
                live_locks();
            live_ttl--;
        }
        if (!live_ttl)
            live_knobs = 0;
    }
    if (undo_ttl && !--undo_ttl && !held_keys)
        undo_tag = 0;
    uisq.hold_step = 0xFFu;
    if (held_here()) {
        int i;
        for (i = 15; i >= 0; i--)
            if (held_keys >> i & 1u)
                uisq.hold_step = (uint8_t)(hold_page * 16u + (uint8_t)i);
    }
    eng_view_pat(uisq.pat);
    {
        uint8_t now = (uint8_t)(uisq.mode << 3 | uisq.rec_mode | (uisq.hold_step != 0xFFu) << 2);
        hint_t = now == hint_was ? (uint16_t)(hint_t + 1u) : 0u;
        hint_was = now;
    }
    ui_seq_draw(&uisq);
}

static int held_here(void)
{
    return held_keys && uisq.mode == UISQ_GRID && uisq.trk == hold_trk && uisq.pat == hold_pat;
}

/* a knob locked on a step (an empty step becomes lock-only). Returns 0 when there was no room */
SMALL static int put_lock(SeqPat *pat, uint8_t trk, uint8_t s, int k, int val)
{
    SeqStep *stp = seq_step_get_mut(pat, trk, s);
    if (!stp)
        return 0;
    if (seq_lock_set(pat, trk, s, (uint8_t)k, (uint8_t)val)) {
        if (stp->lock_head == SQ_LOCK_NONE && !(stp->flags & SQF_NOTE))
            seq_step_clear(pat, trk, s);
        h1_toast("LOCKS FULL");
        return 0;
    }
    if (!(stp->flags & SQF_NOTE))
        stp->flags |= SQF_LOCK;
    return 1;
}

/* what a step's knob stands at: its lock, else the track's (lane's) sound */
SMALL static int step_knob(const SeqPat *pat, uint8_t s, int k)
{
    uint8_t v[4], lk;
    sound_knobs(pat, uisq.trk, uisq.lane, v);
    return seq_lock_get(pat, uisq.trk, s, (uint8_t)k, &lk) ? lk : v[k];
}

/* LIVE REC: the turned knobs into the step the playhead is on, and into any step it went past since the last look
 * (a slow frame, or a fast track, can pass several: a held knob leaves no gap) */
SMALL static void live_locks(void)
{
    SeqPat *pat;
    int k, n;
    uint8_t s, len;
    if (uisq.play_step == 0xFFu)
        return;
    pat = seq_edit_pat(uisq.pat);
    len = pat->trk[uisq.trk].len;
    s = live_step < len && live_step != uisq.play_step ? (uint8_t)((live_step + 1u) % len) : uisq.play_step;
    for (n = 0; n < SQ_NSTEP; n++) {
        for (k = 0; k < 4; k++)
            if (live_knobs >> k & 1u)
                put_lock(pat, uisq.trk, s, k, live_val[k]);
        if (s == uisq.play_step)
            break;
        s = (uint8_t)((s + 1u) % len);
    }
    for (k = 0; k < 4; k++)
        if (live_knobs >> k & 1u)
            eng_trk_lock(uisq.trk, k, live_val[k]);
    live_step = uisq.play_step;
    seq_commit_pat(uisq.pat);
}

SMALL static void undo_mark(uint32_t tag)
{
    if (!tag || tag != undo_tag)
        seq_undo_push(uisq.pat);
    undo_tag = tag;
    undo_ttl = UNDO_RUN;
}

/* REC held and EDIT: the last change back (again: and forth) */
SMALL static void undo(void)
{
    int p = seq_undo_pat();
    undo_tag = 0;
    take_undone = uisq.rec_mode == 2;
    if (p < 0 || !seq_undo_pop((uint8_t)p)) {
        h1_toast("NOTHING TO UNDO");
        return;
    }
    h1_toast("UNDONE");
}

/* the first of the held steps; 0xFF none */
static uint8_t first_held(void)
{
    int i;
    for (i = 0; i < 16; i++)
        if (held_keys >> i & 1u)
            return (uint8_t)(hold_page * 16u + (uint8_t)i);
    return 0xFFu;
}

SMALL static void copy_step_clip(void)
{
    const SeqPat *pat = seq_live_pat(uisq.pat);
    uint8_t s = first_held();
    const SeqStep *stp = seq_step_get(pat, uisq.trk, s);
    int k;
    if (!stp) {
        h1_toast("NOTHING THERE");
        return;
    }
    clip.kind = 1;
    clip.drum = pat->trk[uisq.trk].is_drum;
    clip.step = *stp;
    clip.locks = 0;
    for (k = 0; k < 4; k++)
        if (seq_lock_get(pat, uisq.trk, s, (uint8_t)k, &clip.lock[k]))
            clip.locks |= (uint8_t)(1u << k);
    held_used |= held_keys;
    h1_toast("STEP COPIED");
}

SMALL static void paste_step_clip(void)
{
    SeqPat *pat = seq_edit_pat(uisq.pat);
    int i, k, full = 0;
    if (clip.kind != 1) {
        h1_toast("NOTHING COPIED");
        return;
    }
    if (clip.drum != pat->trk[uisq.trk].is_drum) {
        h1_toast("WRONG KIND");              /* (a drum step's lanes are not a synth's notes) */
        return;
    }
    if ((held_keys & ~held_fresh) || (held_keys & (held_keys - 1u)) || (held_used & held_keys))
        undo_mark(0);                        /* (one step put in by this very hold: the copy from before it serves) */
    for (i = 0; i < 16; i++)
        if (held_keys >> i & 1u) {
            uint8_t s = (uint8_t)(hold_page * 16u + (uint8_t)i);
            SeqStep *stp;
            seq_step_clear(pat, uisq.trk, s);
            stp = seq_step_get_mut(pat, uisq.trk, s);
            if (!stp)
                continue;                    /* (STEPS FULL: said by the frame) */
            *stp = clip.step;
            stp->lock_head = SQ_LOCK_NONE;
            for (k = 0; k < 4; k++)
                if (clip.locks >> k & 1u)
                    full |= seq_lock_set(pat, uisq.trk, s, (uint8_t)k, clip.lock[k]) != 0;
        }
    held_used |= held_keys;
    seq_commit_pat(uisq.pat);
    h1_toast(full ? "LOCKS FULL" : "STEP PASTED");
}

/* TRACKS: OCT- takes the picked track, OCT+ puts it on the one picked now */
SMALL static void track_clip(int paste)
{
    char b[24], *p;
    if (!paste) {
        clip.kind = 2;
        clip.pat = uisq.pat;
        clip.trk = uisq.trk;
        p = u_puts(b, "T");
        p = u_puti(p, (int)uisq.trk + 1);
        u_puts(p, " COPIED");
    } else if (clip.kind != 2 || (clip.pat == uisq.pat && clip.trk == uisq.trk)) {
        h1_toast(clip.kind != 2 ? "NOTHING COPIED" : "PICK ANOTHER");
        return;
    } else {
        SeqPat *pat = seq_edit_pat(uisq.pat);
        int rc;
        undo_mark(0);
        rc = seq_copy_track(pat, uisq.trk, seq_live_pat(clip.pat), clip.trk);
        seq_commit_pat(uisq.pat);
        p = u_puts(b, "T");
        p = u_puti(p, (int)clip.trk + 1);
        p = u_puts(p, " PASTED T");
        u_puti(p, (int)uisq.trk + 1);
        if (rc)
            u_puts(b, "NOT ALL FIT");
    }
    h1_toast(b);
}

/* lane 0..11 of a drum track, or (-1) everything on a track */
SMALL static void clear_notes(SeqPat *pat, uint8_t trk, int lane)
{
    int s;
    for (s = 0; s < SQ_NSTEP; s++) {
        const SeqStep *cur = seq_step_get(pat, trk, (uint8_t)s);
        SeqStep *stp;
        if (!cur)
            continue;
        if (lane < 0) {
            seq_step_clear(pat, trk, (uint8_t)s);
            continue;
        }
        if (!(cur->d.lane_mask >> lane & 1u))
            continue;
        stp = seq_step_get_mut(pat, trk, (uint8_t)s);
        stp->d.lane_mask &= (uint16_t)~(1u << lane);
        if (stp->d.lane_mask)
            continue;
        seq_step_clear(pat, trk, (uint8_t)s);        /* no drum lanes left: clear orphan locks too (5A) */
    }
}

SMALL void ui_seq_hold(uint32_t ms)
{
    int more = (uisq.mode == UISQ_GRID || uisq.mode == UISQ_SOUND) &&
               seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum;
    if (uisq.mode != UISQ_GRID && uisq.mode != UISQ_SOUND)
        return;
    if (rec_down == 1 && ms > HOLD_CLEAR_MS)
        rec_down = 2;
    else if (rec_down == 2 && more && ms > HOLD_CLEAR_ALL_MS)
        rec_down = 3;
    else
        return;
    h1_toast("LET GO TO CLEAR");                 /* (PLAY, or any other button, keeps it) */
}

/* REC came up after being held */
SMALL static void rec_clear(void)
{
    SeqPat *pat = seq_edit_pat(uisq.pat);
    const SeqTrack *tr = &pat->trk[uisq.trk];
    int all = !tr->is_drum || rec_down == 3;
    char b[24], w[8];
    rec_what(w, tr, uisq.trk, uisq.lane);
    if (uisq.mode == UISQ_SOUND) {               /* back to the instrument's sound (REC+EDIT brings it back) */
        undo_mark(0);
        seq_sound_clear(pat, uisq.trk, all ? -1 : uisq.lane);
        u_puts(u_puts(b, w), " SOUND RESET");
    } else {
        seq_undo_push(uisq.pat);
        clear_notes(pat, uisq.trk, all ? -1 : uisq.lane);
        u_puts(u_puts(b, w), " CLEARED");
    }
    seq_commit_pat(uisq.pat);
    h1_toast(b);
}

static void held_drop(void)    /* a step key down while the screen goes: its key-up never comes back here */
{
    held_keys = held_fresh = held_used = 0;
}

SMALL void ui_seq_toggle(void)
{
    held_drop();
    uisq.mode = (uisq.mode == UISQ_NONE) ? UISQ_GRID : UISQ_NONE;
    uisq.rec_mode = 0;                           /* keys only play until REC is tapped */
    armed = rec_down = fill_down = take_undone = 0;
    seq_set_fill(0);
    away = page_down = 0;
    chain_tap = 0;
    side_from_home = tracks_from_home = step_cursor = 0;
}

SMALL int ui_seq_button(int btn, int down, uint32_t btn_held)
{
    if (down && btn != H1_BTN_EDIT && edit_down)
        edit_down = 2;
    if (down && btn != H1_BTN_REC && btn != H1_BTN_PLAY && btn != H1_BTN_EDIT && (rec_down & 2))
        rec_down = 0;                            /* another button while REC is held: nothing is cleared */
    if (btn == H1_BTN_SEQ) {
        if (down) chain_keys = 0, want_chain = !away;
    }
    /* Global entry combo (active from ANY screen; the way in and out is a double tap of SEQ: ui_seq_toggle) */
    if (down && btn == H1_BTN_ARP && (btn_held & (1u << H1_BTN_SEQ))) {
        uisq.mode = (uisq.mode == UISQ_EUCLID) ? UISQ_GRID : UISQ_EUCLID;
        if (uisq.mode == UISQ_EUCLID) load_euc_preview();
        return 1;
    }
    /* FILL: ARP held, in the sequencer (a tap of it still opens the ARP page: ui.c tells them apart) */
    if (btn == H1_BTN_ARP && (!down || (uisq.mode != UISQ_NONE && !(btn_held & (1u << H1_BTN_SEQ))))) {
        fill_down = (uint8_t)down;
        seq_set_fill(down);
    }
    if (!down && btn == H1_BTN_FX && sq_punch_held) {
        sq_punch_held = 0;
        eng_punch_set(0);
    }
    if (!down && btn == H1_BTN_REC && rec_down) {    /* on the way up: a tap, or a held REC's clear */
        if (rec_down == 1 && uisq.mode != UISQ_NONE)
            uisq.rec_mode = (uisq.rec_mode == 1) ? 0 : 1, armed = 0;
        else if (rec_down < 4 && (uisq.mode == UISQ_GRID || uisq.mode == UISQ_SOUND))
            rec_clear();
        rec_down = 0;
    }
    if (uisq.mode == UISQ_NONE) return 0;

    if (!down) {
        if (btn == H1_BTN_EDIT) {
            if (edit_down == 1 && !away) {
                if (uisq.mode == UISQ_GRID) {
                    uisq.mode = UISQ_SOUND;
                } else if (uisq.mode == UISQ_SOUND) {
                    uisq.mode = UISQ_TRIG;
                    uisq.trig_page = 0;
                } else if (uisq.mode == UISQ_TRIG && uisq.trig_page == 0) {
                    uisq.trig_page = 1;
                } else if (uisq.mode == UISQ_TRIG) {
                    uisq.trig_page = 0;
                    uisq.mode = UISQ_GRID;
                } else if (uisq.mode == UISQ_TRACKS) {
                    uisq.mode = UISQ_SIDE;
                } else if (uisq.mode == UISQ_SIDE) {
                    uisq.mode = UISQ_TRACKS;
                }
            }
            edit_down = 0;
        }
        if (page_down == (uint8_t)(btn + 1)) {
            page_down = 0;
            if (btn == H1_BTN_FX && uisq.mode == UISQ_SIDE && side_from_home) {
                uisq.mode = UISQ_NONE;
                side_from_home = 0;
                return 3;                        /* back to HOME's PG_FX */
            }
            return 2;
        }
        return 1;
    }
    if (btn == H1_BTN_EDIT && rec_down) {            /* REC held, EDIT: undo, and again: redo */
        rec_down = 4;
        undo();
        return 1;
    }
    if (btn == H1_BTN_FX || btn == H1_BTN_ENV || btn == H1_BTN_LFO || btn == H1_BTN_GLO || btn == H1_BTN_ARP) {
        page_down = (uint8_t)(btn + 1);
        return 1;
    }
    if (away) {                                      /* on a page: the transport stays the sequencer's */
        if (btn == H1_BTN_SEQ) {
            away = 0;
            want_chain = 0;                          /* (back to GRID, not on to PATTERNS) */
            uisq.mode = UISQ_GRID;
            return 1;
        }
        if (btn == H1_BTN_SEL) {
            away = 0;
            want_chain = 0;
            uisq.mode = UISQ_TRACKS;
            return 1;
        }
        if (btn == H1_BTN_PLAY) { seq_play(!seq_playing()); return 1; }
        if (btn == H1_BTN_REC) return 1;
        if (btn == H1_BTN_HOME) { away = 0; uisq.mode = UISQ_GRID; return 1; }
        return 0;
    }
    if (btn == H1_BTN_SAVE) {
        if (uisq.mode == UISQ_SONG)
            song_do(1);
        else {
            uisq.mode = UISQ_SONG;
            song_ask = 0;
            rec_down = 0;
            song_look();
        }
        return 1;
    }
    if (btn == H1_BTN_HOME) {
        if (uisq.mode == UISQ_EUCLID && uisq.euc_confirm) { uisq.euc_confirm = 0; return 1; }
        song_hold = -1; song_hold_done = 0; song_hold_frac = 0.0f;
        if (uisq.mode == UISQ_SIDE && side_from_home) {
            side_from_home = 0;
            uisq.mode = UISQ_NONE;
            return 1;
        }
        if (uisq.mode == UISQ_TRACKS && tracks_from_home) {
            tracks_from_home = 0;
            uisq.mode = UISQ_NONE;
            return 1;
        }
        if (uisq.mode != UISQ_GRID) { uisq.mode = UISQ_GRID; step_cursor = 0; return 1; }   /* back to the grid */
        if (step_cursor) { step_cursor = 0; return 1; } /* HOME dismisses M2 auto-lock cursor back to LEN/SPD/SWG/PAT */
        uisq.mode = UISQ_NONE;                       /* (from the grid: out) */
        held_drop();
        fill_down = 0;
        seq_set_fill(0);
        uisq.rec_mode = armed = rec_down = 0;
        return 1;
    }
    if (btn == H1_BTN_PLAY) {
        if (btn_held & (1u << H1_BTN_REC)) {
            if (rec_down & 2)
                h1_toast("NOT CLEARED");             /* (held long on the way to PLAY: nothing goes) */
            rec_down = 0;
            uisq.rec_mode = (uisq.rec_mode == 2) ? 0 : 2;
            if (uisq.rec_mode == 2) {
                uisq.mode = UISQ_GRID;
                seq_undo_push(uisq.pat);             /* (the whole take is one undo) */
                take_undone = 0;
            }
            armed = uisq.rec_mode == 2 && !seq_playing();
        } else {
            if (seq_playing() && uisq.rec_mode == 2)
                uisq.rec_mode = 0;                   /* (stopping a take ends it: REC is off, not left writing steps) */
            armed = live_knobs = live_ttl = 0;
            seq_play(!seq_playing());
        }
        return 1;
    }
    if (btn == H1_BTN_REC) {
        if (uisq.mode == UISQ_EUCLID) {
            SeqPat *pat = seq_edit_pat(uisq.pat);
            if (!uisq.euc_confirm && seq_euclid_has_existing(pat, uisq.trk, uisq.lane)) {
                uisq.euc_confirm = 1;
            } else {
                seq_undo_push(uisq.pat);
                seq_euclid_apply(pat, uisq.pat, uisq.trk, uisq.lane,
                                 uisq.euc_pulses, uisq.euc_steps, uisq.euc_rot, uisq.euc_prob, sq_last_note);
                seq_commit_pat(uisq.pat);
                h1_toast("EUCLID APPLIED");
                uisq.euc_confirm = 0;
                uisq.mode = UISQ_GRID;
            }
        } else {
            rec_down = 1;                            /* (the tap, or the hold, tells: ui_seq_hold) */
        }
        return 1;
    }
    if (btn == H1_BTN_SEL) {
        held_drop();
        if (uisq.mode == UISQ_TRACKS) {
            if (tracks_from_home) {
                tracks_from_home = 0;
                uisq.mode = UISQ_NONE;
                return 4;                        /* HOME SEL re-tap -> PG_KEYS (4C-2) */
            }
            return 5;                            /* SEQ SEL re-tap -> PG_KEYS away (4C-2) */
        }
        uisq.mode = UISQ_TRACKS;
        return 1;
    }
    if (btn == H1_BTN_SEQ) {
        if (uisq.mode == UISQ_CHAIN) chain_tap = 1;      /* (leaves on the way up, if no key is used) */
        return 1;                                        /* (else ui_seq_open_chain, or a key: the screen) */
    }
    if ((btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && held_here()) {   /* a held step: copy, paste */
        if (btn == H1_BTN_OCTDN) copy_step_clip();
        else paste_step_clip();
        return 1;
    }
    if ((btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && uisq.mode == UISQ_TRACKS) {
        track_clip(btn == H1_BTN_OCTUP);
        return 1;
    }
    if (btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) {
        const SeqTrack *tr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
        uint8_t max_pg = (uint8_t)((tr->len > 0u ? tr->len - 1u : 0u) >> 4);
        if (uisq.mode == UISQ_GRID && !tr->is_drum && (uisq.rec_mode != 1 || max_pg == 0u))
            return 0;                            /* synth octave shift (never jumps to empty page 2 on <=16 steps) */
        if (btn == H1_BTN_OCTDN && uisq.page > 0) { uisq.page--; page_picked = 1; return 1; }
        if (btn == H1_BTN_OCTUP && uisq.page < max_pg) { uisq.page++; page_picked = 1; return 1; }
        return 0;
    }
    if (btn == H1_BTN_EDIT) {
        if (held_here()) {                           /* held steps: their locks come off */
            SeqPat *pat = seq_edit_pat(uisq.pat);
            int i;
            undo_mark(0);
            for (i = 0; i < 16; i++)
                if (held_keys >> i & 1u) {
                    uint8_t s = (uint8_t)(hold_page * 16u + (uint8_t)i);
                    const SeqStep *stp = seq_step_get(pat, uisq.trk, s);
                    seq_step_clear_locks(pat, uisq.trk, s);
                    if (stp && !(stp->flags & SQF_NOTE))
                        seq_step_clear(pat, uisq.trk, s);
                }
            held_used |= held_keys;
            seq_commit_pat(uisq.pat);
            h1_toast("LOCKS CLEARED");
        } else edit_down = 1;
    }
    return 1;
}

/* The step whose time is nearest the playhead, on the selected track of the playing pattern; *ahead: it has
 * yet to fire on this pass */
SMALL static uint8_t nearest_step(const SeqPat *pat, uint8_t trk, int *ahead)
{
    const SeqTrack *tr = &pat->trk[trk];
    int32_t stt = (int32_t)seq_speed_ticks(tr->speed), len = tr->len, loop = len * stt;
    int32_t pos = (int32_t)(seq_pat_pos_ticks() % (uint32_t)loop), best = loop, at = 0;
    int i;
    for (i = -1; i <= 1; i++) {
        int32_t s = (pos / stt + i + len) % len;
        int32_t ft = s * stt + ((s & 1) ? ((int32_t)(pat->swing - 50u) * 2 * stt + 50) / 100 : 0);
        int32_t d = (ft - pos + 2 * loop + loop / 2) % loop - loop / 2;
        if ((d < 0 ? -d : d) < (best < 0 ? -best : best)) {
            best = d;
            at = s;
        }
    }
    *ahead = best >= 0;
    return (uint8_t)at;
}

/* Write a hit into the playing pattern. Returns the step, 0xFF when it could not be written */
SMALL static uint8_t live_write(uint8_t p, int note, int vel, uint8_t *fresh)
{
    SeqPat *pat = seq_edit_pat(p);
    const SeqTrack *tr = &pat->trk[uisq.trk];
    int ahead, i, at = -1;
    uint8_t s = nearest_step(pat, uisq.trk, &ahead);
    SeqStep *stp;
    unsigned bits;
    if (take_undone) {                               /* (an undo came in the take: what follows can be undone again) */
        take_undone = 0;
        seq_undo_push(p);
    }
    stp = seq_step_get_mut(pat, uisq.trk, s);
    if (!stp)
        return 0xFFu;
    *fresh = !(stp->flags & SQF_NOTE);
    if (tr->is_drum) {
        bits = 1u << (note % 12);
        stp->d.lane_mask |= (uint16_t)bits;
    } else {
        for (i = SQ_NPOLY - 1; i >= 0; i--)          /* the same note again, else a free slot, else the last */
            if (!stp->d.notes[i])
                at = i;
        for (i = 0; i < SQ_NPOLY; i++)
            if (stp->d.notes[i] == note + 1)
                at = i;
        if (at < 0)
            at = SQ_NPOLY - 1;
        stp->d.notes[at] = (uint8_t)(note + 1);
        bits = 1u << at;
    }
    stp->flags |= SQF_NOTE;
    stp->vel = (uint8_t)iclamp(vel, 1, 127);
    if (ahead)                                       /* (before the pattern is published: never twice) */
        seq_skip_set(uisq.trk, s, bits, seq_speed_ticks(tr->speed));
    seq_commit_pat(p);
    return s;
}

/* a held live note ends: its note off, and on a synth track its length into the step */
SMALL static void live_release(int h)
{
    eng_post_sq(0, sq_held[h].part, sq_held[h].trk, sq_held[h].note, 0);
    sq_held[h].key = 0;
    if (sq_held[h].step != 0xFFu && seq_playing()) {
        SeqPat *pat = seq_edit_pat(sq_held[h].pat);
        uint8_t trk = sq_held[h].trk;
        if (!pat->trk[trk].is_drum && seq_step_get(pat, trk, sq_held[h].step)) {
            SeqStep *stp = seq_step_get_mut(pat, trk, sq_held[h].step);
            uint32_t q = seq_speed_ticks(pat->trk[trk].speed) / 4u;      /* a quarter step, in ticks, at this track's speed */
            int len = iclamp((int)((seq_master_tick() - sq_held[h].tick + q / 2u) / q), 1, 64);
            if (sq_held[h].fresh || len > stp->len) {
                stp->len = (uint8_t)len;
                seq_commit_pat(sq_held[h].pat);
            }
        }
    }
}

/* A note on the picked track's part, held by a panel key until it comes up. Returns its slot, or -1 */
SMALL static int hand_note(int key, uint8_t p, int note, int vel)
{
    const SeqTrack *tr = &seq_live_pat(p)->trk[uisq.trk];
    int h;
    for (h = 0; h < SQ_NHELD && sq_held[h].key; h++)
        ;
    if (h == SQ_NHELD)
        return -1;
    eng_inst_track(tr->inst, uisq.trk);
    eng_view_pat(p);
    if (seq_playing()) {                             /* (stopped, the sends stay off: they would stay on the hand) */
        eng_track_send(uisq.trk, 0, (f32)tr->rev_send * 0.01f);
        eng_track_send(uisq.trk, 1, (f32)tr->del_send * 0.01f);
    }
    sq_held[h].key = (uint8_t)(key + 1);
    sq_held[h].part = (uint8_t)PART(tr->inst, tr->algo);
    sq_held[h].note = (uint8_t)note;
    sq_held[h].pat = p;
    sq_held[h].trk = uisq.trk;
    sq_held[h].tick = seq_master_tick();
    sq_held[h].step = 0xFFu;
    eng_post_sq(1, sq_held[h].part, uisq.trk, note, vel);
    return h;
}

SMALL int ui_seq_live(int key, int down, int note, int vel, uint32_t btn_held)
{
    const SeqTrack *tr;
    uint8_t p;
    int h;
    if (down && edit_down)
        edit_down = 2;
    for (h = 0; h < SQ_NHELD; h++)
        if (sq_held[h].key == key + 1) {
            if (!down) {
                int w = white_idx(key);
                live_release(h);
                if (w >= 0)
                    held_keys &= (uint16_t)~(1u << w);   /* (a note played on a synth grid held its step: let go) */
            }
            return 1;
        }
    if (!down || away || (uisq.mode != UISQ_SOUND && (uisq.mode != UISQ_GRID || uisq.rec_mode == 1)) ||
        (btn_held & (1u << H1_BTN_FX | 1u << H1_BTN_EDIT | 1u << H1_BTN_SEQ)))
        return 0;
    if (armed) {                                     /* the take starts on this note: it is step 1 */
        armed = 0;
        seq_play(1);
    }
    p = seq_playing() ? seq_cur_pat() : uisq.pat;
    tr = &seq_live_pat(p)->trk[uisq.trk];
    if (uisq.mode == UISQ_GRID && uisq.rec_mode != 2 && tr->is_drum)
        return 0;                                    /* a drum grid: black keys pick a lane, white keys write steps (no REC) */
    if (tr->is_drum) {
        note = 60 + note % 12;                       /* (the pitch the pattern will play it at) */
        if (uisq.mode == UISQ_SOUND) {               /* the black keys pick the drum, any key plays it */
            if (black_idx(key) >= 0)
                uisq.lane = BK_LANE[black_idx(key)];
            note = 60 + uisq.lane;
        } else if (uisq.rec_mode == 2) {
            if (black_idx(key) >= 0)                 /* (a black key is the drum it picks, as it is with REC off) */
                note = 60 + BK_LANE[black_idx(key)];
            uisq.lane = (uint8_t)(note % 12);
        }
    } else {
        sq_last_note = (uint8_t)note;
    }
    h = hand_note(key, p, note, vel);
    if (h >= 0 && uisq.mode == UISQ_GRID && uisq.rec_mode == 0 && white_idx(key) >= 0) {
        /* a synth grid with REC off: the key plays; held, it is also that step, for a knob's lock */
        if (!held_here())
            held_keys = 0, hold_n++;
        hold_page = uisq.page;
        hold_trk = uisq.trk;
        hold_pat = uisq.pat;
        uisq.step = (uint8_t)(uisq.page * 16u + (uint8_t)white_idx(key));
        held_keys |= (uint16_t)(1u << white_idx(key));
        held_fresh &= (uint16_t)~(1u << white_idx(key));
        held_used &= (uint16_t)~(1u << white_idx(key));
    }
    if (h >= 0 && uisq.mode == UISQ_GRID && uisq.rec_mode == 2 && seq_playing())
        sq_held[h].step = live_write(p, note, vel, &sq_held[h].fresh);
    return 1;
}

/* A trig on the grid's picked lane (a synth: the note) put in, or taken out */
SMALL static void step_toggle(uint8_t s)
{
    SeqPat *pat = seq_edit_pat(uisq.pat);
    const SeqStep *cur = seq_step_get(pat, uisq.trk, s);
    SeqStep *stp;
    undo_mark(0);
    if (pat->trk[uisq.trk].is_drum) {
        uint16_t bit = (uint16_t)(1u << uisq.lane);
        if (cur && (cur->flags & SQF_NOTE) && (cur->d.lane_mask & bit)) {
            stp = seq_step_get_mut(pat, uisq.trk, s);
            stp->d.lane_mask &= (uint16_t)~bit;
            if (!stp->d.lane_mask) seq_step_clear(pat, uisq.trk, s);
        } else {
            stp = seq_step_get_mut(pat, uisq.trk, s);
            if (stp) { stp->flags |= SQF_NOTE; stp->d.lane_mask |= bit; }
        }
    } else if (cur && (cur->flags & SQF_NOTE)) {
        seq_step_clear(pat, uisq.trk, s);
    } else {
        stp = seq_step_get_mut(pat, uisq.trk, s);
        if (stp) { stp->flags = SQF_NOTE; stp->d.notes[0] = (uint8_t)(sq_last_note + 1u); stp->vel = 127; stp->len = 4; }
    }
    seq_commit_pat(uisq.pat);
}

SMALL int ui_seq_key(int key, int down, uint32_t btn_held, uint32_t ms)
{
    int wi = white_idx(key);
    /* Hold FX + white keys 1-4: live master Punch-In FX on ANY screen */
    if (wi >= 0 && wi < 4 && ((btn_held & (1u << H1_BTN_FX)) || (!down && (sq_punch_held >> wi & 1u)))) {
        if (down && page_down == H1_BTN_FX + 1) page_down = 0;   /* (held for the punch, not the page) */
        if (down) sq_punch_held |= (uint8_t)(1u << wi);
        else      sq_punch_held &= (uint8_t)~(1u << wi);
        eng_punch_set(sq_punch_held);
        return 1;
    }
    if (uisq.mode == UISQ_NONE || away) return 0;
    if (down && wi >= 0 && (btn_held & (1u << H1_BTN_SEQ)))
        uisq.mode = UISQ_CHAIN;
    if (down && uisq.mode == UISQ_TRACKS && black_idx(key) >= 0 && seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum) {
        uint8_t ln = BK_LANE[black_idx(key)];
        if (uisq.lane == ln) {
            SeqPat *pat = seq_edit_pat(uisq.pat);
            undo_mark(0);
            pat->trk[uisq.trk].lmute[ln >> 3] ^= (uint8_t)(1u << (ln & 7u));
            seq_commit_pat(uisq.pat);
        } else {
            uisq.lane = ln;                              /* mixer page: silent select (never fires drum audio) */
        }
        return 1;
    }
    if (down && (uisq.mode == UISQ_GRID || uisq.mode == UISQ_EUCLID) && black_idx(key) >= 0 &&
        seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum) {
        uint8_t ln = BK_LANE[black_idx(key)];
        int preview = (ln == bk_last_lane && (ms - bk_last_ms) <= BK_PREVIEW_MS);
        uisq.lane = ln;
        bk_last_lane = ln;
        bk_last_ms = ms;
        if (preview)
            hand_note(key, seq_playing() ? seq_cur_pat() : uisq.pat, 60 + uisq.lane, KEYVEL[opt[OPT_KEYVEL]]);
        if (uisq.mode == UISQ_EUCLID)
            load_euc_preview();
        return 1;
    }
    if (!down && wi >= 0 && (held_keys >> wi & 1u)) {  /* a step key let go */
        uint16_t bit = (uint16_t)(1u << wi);
        if ((held_here() || (uisq.mode == UISQ_TRIG && uisq.trk == hold_trk && uisq.pat == hold_pat)) &&
            !((held_fresh | held_used) & bit) && ms - held_ms[wi] < STEP_TAP_MS)
            step_toggle((uint8_t)(hold_page * 16u + (uint8_t)wi));
        held_keys &= (uint16_t)~bit;
        return 1;
    }
    if (!down && wi >= 0 && uisq.mode == UISQ_SONG && song_hold == wi) {
        song_hold = -1;
        song_hold_done = 0;
        song_hold_frac = 0.0f;
        return 1;
    }
    if (!down && wi >= 0 && uisq.mode == UISQ_TRACKS && trk_hold == wi) {
        if (!trk_hold_used && wi < SQ_NTRK) {
            SeqPat *pat = seq_edit_pat(uisq.pat);
            undo_mark(0);
            pat->trk[wi].mute ^= 1;
            seq_commit_pat(uisq.pat);
        }
        trk_hold = -1;
        trk_hold_used = 0;
        return 1;
    }
    if (!down || wi < 0) return 1;

    if (uisq.mode == UISQ_TRACKS && wi >= SQ_NTRK && wi < 16) {
        SeqPat *pat = seq_edit_pat(uisq.pat);            /* W9-16 on TRACKS: 1-tap Solo T1-T8 */
        undo_mark(0);
        pat->trk[wi - SQ_NTRK].solo ^= 1;
        seq_commit_pat(uisq.pat);
        return 1;
    }
    if (uisq.mode == UISQ_TRACKS && wi < SQ_NTRK) {
        if (btn_held & (1u << H1_BTN_EDIT)) {            /* EDIT + key: solo */
            SeqPat *pat = seq_edit_pat(uisq.pat);
            undo_mark(0);
            pat->trk[wi].solo ^= 1;
            seq_commit_pat(uisq.pat);
            uisq.trk = (uint8_t)wi;
        } else if (uisq.trk == (uint8_t)wi) {            /* hold + PRESETS swaps inst; quick tap mutes on release */
            trk_hold = (int8_t)wi;
            trk_hold_used = 0;
        } else {
            uisq.trk = (uint8_t)wi;
            trk_hold = (int8_t)wi;
            trk_hold_used = 1;                           /* picking a new track: release will not mute */
        }
        return 1;
    }
    if (uisq.mode == UISQ_CHAIN && wi < SQ_NPAT) {
        SeqChain *ch = seq_chain_work();
        chain_tap = 0;
        if (btn_held & (1u << H1_BTN_EDIT)) {            /* EDIT + key: the picked pattern, copied there */
            if ((uint8_t)wi != uisq.pat) {
                char b[16] = "A COPIED TO A";
                b[0] = (char)('A' + uisq.pat);
                b[12] = (char)('A' + wi);
                seq_undo_push((uint8_t)wi);
                undo_tag = 0;
                seq_copy_pat(seq_edit_pat((uint8_t)wi), seq_live_pat(uisq.pat));
                seq_commit_pat((uint8_t)wi);
                h1_toast(b);
            }
            return 1;
        }
        if (btn_held & (1u << H1_BTN_SEQ)) {
            if (!chain_keys++) seq_chain_clear(ch, (uint8_t)wi);
            seq_chain_push(ch, (uint8_t)wi);
            seq_queue(SQ_NPAT);
        } else {
            seq_chain_clear(ch, (uint8_t)wi);
            uisq.pat = (uint8_t)wi;
            if (seq_playing()) {                     /* it plays at the end of this one */
                seq_queue((uint8_t)wi);
                picked = (uint8_t)wi != seq_cur_pat();
            }
        }
        seq_chain_commit();
        return 1;
    }
    if (uisq.mode == UISQ_SONG) {
        if (wi < (int)SQ_NSLOTS && !song_want) {       /* (the slot a waiting save was asked for stays) */
            song_slot = (uint8_t)wi;
            song_ask = 0;
            song_hold = (int8_t)wi;
            song_hold_ms = ms;
            song_hold_done = 0;
            song_hold_frac = 0.0f;
        }
        return 1;
    }
    if (uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRIG) {
        uint8_t s = (uint8_t)(uisq.page * 16u + (uint8_t)wi);
        SeqPat *pat = seq_edit_pat(uisq.pat);
        const SeqTrack *tr = &pat->trk[uisq.trk];
        uisq.step = s;
        if (btn_held & (1u << H1_BTN_EDIT)) {
            /* Lock-only trig alias; a step with a note keeps it */
            SeqStep *stp;
            undo_mark(0);
            stp = seq_step_get_mut(pat, uisq.trk, s);
            if (stp && !(stp->flags & SQF_NOTE)) { stp->flags |= SQF_LOCK; seq_commit_pat(uisq.pat); }
            uisq.trig_page = 0;
            uisq.mode = UISQ_TRIG;
            return 1;
        }
        /* a step that is there stays until the key comes up (a tap toggles; held >= 600 ms aims/locks without toggling) */
        if (!held_here())
            held_keys = 0, hold_n++;                 /* (a new hold: its locks are their own undo) */
        hold_page = uisq.page;
        hold_trk = uisq.trk;
        hold_pat = uisq.pat;
        held_keys |= (uint16_t)(1u << wi);
        held_fresh &= (uint16_t)~(1u << wi);
        held_used &= (uint16_t)~(1u << wi);
        held_ms[wi] = ms;
        if (uisq.mode == UISQ_GRID) {
            const SeqStep *cur = seq_step_get(pat, uisq.trk, s);
            int there = cur && ((cur->flags & SQF_NOTE) ? !tr->is_drum || (cur->d.lane_mask >> uisq.lane & 1u)
                                                       : cur->lock_head != SQ_LOCK_NONE);
            if (!there) {
                held_fresh |= (uint16_t)(1u << wi);
                step_toggle(s);
            }
        }
        return 1;
    }
    return 1;
}

SMALL int ui_seq_encoder(int enc, int d)
{
    SeqPat *pat;
    SeqTrack *tr;
    int commit = 1;
    if (uisq.mode == UISQ_NONE || d == 0) return 0;
    if (enc == H1_ENC_SELECT) {
        if (away) return 1;
        {
            const SeqTrack *lt = &seq_live_pat(uisq.pat)->trk[uisq.trk];
            if (uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRIG) {
                int len = lt->len > 0 ? (int)lt->len : 16;
                int ns = ((int)uisq.step + d) % len;
                if (ns < 0) ns += len;
                uisq.step = (uint8_t)ns;
                uisq.page = uisq.step >> 4;
                if (lt->len > 16u) page_picked = 1;
                step_cursor = 1;
            } else if (lt->is_drum && (uisq.mode == UISQ_SOUND || uisq.mode == UISQ_EUCLID || uisq.mode == UISQ_TRACKS)) {
                int bi = (bk_of_lane(uisq.lane) + d) % 11;
                if (bi < 0) bi += 11;
                uisq.lane = BK_LANE[bi];
                if (uisq.mode == UISQ_EUCLID) load_euc_preview();
            }
        }
        return 1;
    }
    if (edit_down)
        edit_down = 2;
    if (away && enc != H1_ENC_PRESET && enc != H1_ENC_ALGO) return 0;   /* (PRESETS picks the track on a page too) */
    if (enc == H1_ENC_PRESET) {                      /* the track, T1..T8; or on TRACKS with W1..W8 held: swap its instrument */
        if (uisq.mode == UISQ_TRACKS && !away && trk_hold >= 0 && trk_hold < SQ_NTRK) {
            SeqPat *ep = seq_edit_pat(uisq.pat);
            uint8_t t = (uint8_t)trk_hold;
            int ni = ep->trk[t].inst, kind = seq_inst_is_drum(ni);
            int n = d < 0 ? -d : d, dir = d < 0 ? NINST - 1 : 1;
            while (n-- > 0)
                do ni = (ni + dir) % NINST; while (seq_inst_is_drum(ni) != kind);
            if (ni != ep->trk[t].inst) {
                undo_mark(UNDO_TAG(U_INST, t, 0));
                seq_track_set_inst(ep, t, (uint8_t)ni, 0);
                seq_commit_pat(uisq.pat);
            }
            trk_hold_used = 1;
            return 1;
        }
        uisq.trk = (uint8_t)iclamp((int)uisq.trk + (d > 0 ? 1 : -1), 0, SQ_NTRK - 1);
        step_cursor = 0;
        {
            uint8_t tl = seq_live_pat(uisq.pat)->trk[uisq.trk].len;
            if (tl > 0u && uisq.step >= tl) uisq.step = (uint8_t)(tl - 1u);
        }
        if (uisq.mode == UISQ_TRIG) uisq.mode = UISQ_GRID;
        if (uisq.mode == UISQ_EUCLID) load_euc_preview();
        return 1;
    }
    pat = seq_edit_pat(uisq.pat);
    tr = &pat->trk[uisq.trk];

    if (enc == H1_ENC_ALGO) {
        int na = NALGOS(tr->inst);
        int al = ((int)tr->algo + d) % na;
        if (al < 0) al += na;
        undo_mark(UNDO_TAG(U_INST, uisq.trk, 1));
        seq_track_set_inst(pat, uisq.trk, tr->inst, (uint8_t)al);
    } else if (uisq.mode == UISQ_SOUND && enc >= H1_ENC_K1 && enc <= H1_ENC_K4) {
        uint8_t k[4], *s;
        undo_mark(UNDO_TAG(U_SOUND, uisq.trk, sound_lane(tr, uisq.lane)));
        sound_knobs(pat, uisq.trk, uisq.lane, k);
        s = seq_sound_mut(pat, uisq.trk, sound_lane(tr, uisq.lane), k);
        if (s)
            s[enc - H1_ENC_K1] = (uint8_t)iclamp((int)s[enc - H1_ENC_K1] + seq_accel(enc, d), 0, 100);
        else
            h1_toast("SOUNDS FULL"), commit = 0;
    } else if (uisq.mode == UISQ_GRID && enc >= H1_ENC_K1 && enc <= H1_ENC_K4 && held_here()) {
        int k = enc - H1_ENC_K1, i, step = seq_accel(enc, d);   /* p-locks on the held steps */
        undo_mark(UNDO_TAG(U_LOCK, uisq.trk, hold_n));
        for (i = 0; i < 16; i++)
            if (held_keys >> i & 1u) {
                uint8_t s = (uint8_t)(hold_page * 16u + (uint8_t)i);
                if (put_lock(pat, uisq.trk, s, k, iclamp(step_knob(pat, s, k) + step, 0, 100)))
                    held_used |= (uint16_t)(1u << i);
            }
    } else if (uisq.mode == UISQ_GRID && enc >= H1_ENC_K1 && enc <= H1_ENC_K4 && step_cursor && uisq.rec_mode != 2) {
        int k = enc - H1_ENC_K1, step = seq_accel(enc, d);      /* Option 1: M2 cursor auto-lock aimed step on K1-K4 */
        undo_mark(UNDO_TAG(U_LOCK, uisq.trk, 128u + uisq.step));
        put_lock(pat, uisq.trk, uisq.step, k, iclamp(step_knob(pat, uisq.step, k) + step, 0, 100));
    } else if (uisq.mode == UISQ_GRID && uisq.rec_mode == 2 && enc >= H1_ENC_K1 && enc <= H1_ENC_K4) {
        int k = enc - H1_ENC_K1, step = seq_accel(enc, d);      /* LIVE REC: the sound, written as it passes */
        uint8_t v[4], *s_;
        sound_knobs(pat, uisq.trk, uisq.lane, v);
        if (seq_playing() && uisq.play_step != 0xFFu) {
            if (!live_knobs)
                live_step = uisq.play_step;          /* (a new take of the knobs starts here) */
            if (!(live_knobs >> k & 1u))
                live_val[k] = (uint8_t)step_knob(pat, uisq.play_step, k);
            live_val[k] = (uint8_t)iclamp((int)live_val[k] + step, 0, 100);
            live_knobs |= (uint8_t)(1u << k);
            live_ttl = LIVE_TTL;
            live_locks();                            /* (commits) */
            commit = 0;
        } else {
            undo_mark(UNDO_TAG(U_SOUND, uisq.trk, sound_lane(tr, uisq.lane)));
            if ((s_ = seq_sound_mut(pat, uisq.trk, sound_lane(tr, uisq.lane), v)) != 0)
                s_[k] = (uint8_t)iclamp((int)s_[k] + step, 0, 100);
        }
    } else if (uisq.mode == UISQ_GRID) {
        if (enc >= H1_ENC_K1 && enc <= H1_ENC_K4)
            undo_mark(UNDO_TAG(U_KNOB, uisq.trk, enc));
        if (enc == H1_ENC_K1) tr->len = (uint8_t)iclamp((int)tr->len + d, 1, SQ_NSTEP);
        else if (enc == H1_ENC_K2) tr->speed = (uint8_t)iclamp((int)tr->speed + d, 0, SQ_NSPEED - 1);
        else if (enc == H1_ENC_K3) pat->swing = (uint8_t)iclamp((int)pat->swing + d, 50, 80);
        else if (enc == H1_ENC_K4) {
            pat->mlen = (uint8_t)iclamp((int)pat->mlen + d, 1, SQ_NSTEP);
        } else commit = 0;
    } else if (uisq.mode == UISQ_SIDE && enc >= H1_ENC_K1 && enc <= H1_ENC_K4) {
        static const uint8_t LO[4] = {0, 1, 1, 0}, HI[4] = {40, 20, 100, 100};
        SeqChain *ch = seq_chain_work();
        int k = enc - H1_ENC_K1;
        ch->sc[k] = (uint8_t)iclamp((int)ch->sc[k] + (k == 3 ? seq_accel(enc, d) : d), LO[k], HI[k]);
        seq_chain_commit();
        commit = 0;
    } else if (uisq.mode == UISQ_TRACKS) {
        if (enc >= H1_ENC_K1 && enc <= H1_ENC_K4)
            undo_mark(UNDO_TAG(U_KNOB, uisq.trk, 16 + enc));
        if (enc == H1_ENC_K1) tr->level = (uint8_t)iclamp((int)tr->level + seq_accel(enc, d), 0, 100);
        else if (enc == H1_ENC_K2) tr->pan = (int8_t)iclamp((int)tr->pan + seq_accel(enc, d), -50, 50);
        else if (enc == H1_ENC_K3) { tr->rev_send = (uint8_t)iclamp((int)tr->rev_send + seq_accel(enc, d), 0, 100); if (seq_playing()) eng_track_send(uisq.trk, 0, tr->rev_send * 0.01f); }
        else if (enc == H1_ENC_K4) { tr->del_send = (uint8_t)iclamp((int)tr->del_send + seq_accel(enc, d), 0, 100); if (seq_playing()) eng_track_send(uisq.trk, 1, tr->del_send * 0.01f); }
        else commit = 0;
    } else if (uisq.mode == UISQ_EUCLID) {
        commit = 0;
        if (enc == H1_ENC_K1) uisq.euc_pulses = (uint8_t)iclamp((int)uisq.euc_pulses + d, 0, uisq.euc_steps);
        else if (enc == H1_ENC_K2) {
            uisq.euc_steps = (uint8_t)iclamp((int)uisq.euc_steps + d, 1, SQ_NSTEP);
            if (uisq.euc_pulses > uisq.euc_steps) uisq.euc_pulses = uisq.euc_steps;
        } else if (enc == H1_ENC_K3) {
            int r = ((int)uisq.euc_rot + d) % (int)uisq.euc_steps;
            if (r < 0) r += (int)uisq.euc_steps;
            uisq.euc_rot = (uint8_t)r;
        } else if (enc == H1_ENC_K4) {
            uisq.euc_prob = (uint8_t)iclamp((int)uisq.euc_prob + d * 5, 0, 100);
        }
    } else if (uisq.mode == UISQ_TRIG) {
        SeqStep *stp;
        if (enc >= H1_ENC_K1 && enc <= H1_ENC_K4 && !(tr->is_drum && enc == H1_ENC_K1 && !uisq.trig_page))
            undo_mark(UNDO_TAG(U_TRIG, uisq.trk, uisq.step));
        stp = seq_step_get_mut(pat, uisq.trk, uisq.step);
        if (!stp) return 1;
        if (uisq.trig_page == 0) {
            if (enc == H1_ENC_K1 && !tr->is_drum) {
                int nv = stp->d.notes[0] ? (int)stp->d.notes[0] - 1 : (int)sq_last_note;
                nv = iclamp(nv + d, 12, 108);
                stp->d.notes[0] = (uint8_t)(nv + 1);
                sq_last_note = (uint8_t)nv;
            } else if (enc == H1_ENC_K2) stp->vel = (uint8_t)iclamp((int)stp->vel + d * 4, 1, 127);
            else if (enc == H1_ENC_K3) stp->len = (uint8_t)iclamp((int)stp->len + d, 1, 64);
            else if (enc == H1_ENC_K4) stp->micro = (int8_t)iclamp((int)stp->micro + d, -23, 23);
            else commit = 0;
        } else {
            if (enc == H1_ENC_K1) {
                int c;
                for (c = NCOND - 1; c > 0 && COND_LIST[c] != stp->cond; c--)
                    ;
                stp->cond = COND_LIST[iclamp(c + d, 0, NCOND - 1)];
            } else if (enc == H1_ENC_K2) stp->flags = (uint8_t)(d > 0 ? stp->flags | SQF_SLIDE : stp->flags & ~SQF_SLIDE);
            else if (enc == H1_ENC_K3) stp->ratchet = (uint8_t)iclamp((int)stp->ratchet + d, 1, 8);
            else if (enc == H1_ENC_K4) stp->rat_rate = (uint8_t)iclamp((int)stp->rat_rate + d, 0, 2);
            else commit = 0;
        }
    } else {
        commit = 0;
    }
    if (commit) seq_commit_pat(uisq.pat);
    return 1;
}

/* ---- every knob as a number, for the simulator's sliders and the screen reader (h1_control): what the sequencer's
 * encoders are tied to right now, as ui_seq_encoder takes them. Returns 0 when the sequencer does not own the knob
 * (not open; or away, where only PRESET and ALGO are its; SELECT is held inert). ---------------------------------------- */
SMALL int ui_seq_control(int enc, int *v, int *lo, int *hi, const char **name, const char **text)
{
    static char buf[H1_NENC][20];
    const SeqPat *pat;
    const SeqTrack *tr;
    const InstDef *def;
    char *d = buf[enc < 0 || enc >= H1_NENC ? 0 : enc];
    int val = 0, a = 0, b = 0, k = enc - H1_ENC_K1;
    const char *nm = "", *tx = d;
    if (uisq.mode == UISQ_NONE || enc < 0 || enc >= H1_NENC)
        return 0;
    if (away && enc != H1_ENC_PRESET && enc != H1_ENC_ALGO)
        return 0;
    d[0] = 0;
    pat = seq_live_pat(uisq.pat);
    tr = &pat->trk[uisq.trk];
    def = insts[tr->inst];
    if (enc == H1_ENC_PRESET) {
        val = (int)uisq.trk + 1; a = 1; b = SQ_NTRK; nm = "TRACK";
        u_puti(u_puts(d, "T"), val);
    } else if (enc == H1_ENC_SELECT) {               /* GRID/TRIG: step cursor; drum SOUND/EUCLID/TRACKS: drum lane */
        if (uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRIG) {
            val = (int)uisq.step + 1; a = 1; b = tr->len > 0 ? tr->len : 16; nm = "STEP";
            u_puti(u_puts(d, "S"), val);
        } else if (tr->is_drum && (uisq.mode == UISQ_SOUND || uisq.mode == UISQ_EUCLID || uisq.mode == UISQ_TRACKS)) {
            val = bk_of_lane(uisq.lane) + 1; a = 1; b = 11; nm = "LANE";
            tx = ui_seq_lane_name(tr->inst, tr->algo, uisq.lane);
        }
    } else if (enc == H1_ENC_ALGO) {
        val = tr->algo; b = NALGOS(tr->inst) - 1; nm = "ALGORITHM"; tx = def->algo[tr->algo];
    } else if (uisq.mode == UISQ_SOUND || (uisq.mode == UISQ_GRID && (held_here() || step_cursor || uisq.rec_mode == 2))) {
        uint8_t kn[4];                               /* the sound (held step or M2 cursor lock, else track sound) */
        uint8_t at = held_here() ? (uisq.hold_step != 0xFFu ? uisq.hold_step : (uint8_t)(hold_page * 16u)) : uisq.step;
        sound_knobs(pat, uisq.trk, uisq.lane, kn);
        val = uisq.mode == UISQ_GRID && (held_here() || (step_cursor && uisq.rec_mode != 2)) ? step_knob(pat, at, k) : kn[k];
        b = 100; nm = def->knob[k];
        u_puti(d, val);
    } else if (uisq.mode == UISQ_GRID) {
        static const char *const N[4] = {"LEN", "SPEED", "SWING", "PATTERN LEN"};
        nm = N[k];
        if (k == 0) { val = tr->len; a = 1; b = SQ_NSTEP; u_puti(d, val); }
        else if (k == 1) { val = tr->speed; b = SQ_NSPEED - 1; tx = SPD_NM[tr->speed < SQ_NSPEED ? tr->speed : SQ_SPD_1]; }
        else if (k == 2) { val = pat->swing; a = 50; b = 80; u_puts(u_puti(d, val), "%"); }
        else { val = pat->mlen; a = 1; b = SQ_NSTEP; u_puti(d, val); }
    } else if (uisq.mode == UISQ_TRACKS) {
        static const char *const N[4] = {"LEVEL", "PAN", "REVERB SEND", "DELAY SEND"};
        nm = N[k]; b = 100;
        val = k == 0 ? tr->level : k == 1 ? tr->pan : k == 2 ? tr->rev_send : tr->del_send;
        if (k == 1) { a = -50; b = 50; }
        u_puti(d, val);
    } else if (uisq.mode == UISQ_EUCLID) {
        static const char *const N[4] = {"PULSES", "STEPS", "ROTATION", "PROBABILITY"};
        nm = N[k];
        if (k == 0) { val = uisq.euc_pulses; b = uisq.euc_steps; }
        else if (k == 1) { val = uisq.euc_steps; a = 1; b = SQ_NSTEP; }
        else if (k == 2) { val = uisq.euc_rot; b = uisq.euc_steps - 1; }
        else { val = uisq.euc_prob; b = 100; }
        u_puti(d, val);
    } else if (uisq.mode == UISQ_TRIG) {
        const SeqStep *stp = seq_step_get(pat, uisq.trk, uisq.step);
        static const char *const N0[4] = {"NOTE", "VELOCITY", "LENGTH", "MICROTIMING"};
        static const char *const N1[4] = {"CONDITION", "SLIDE", "RATCHETS", "RATCHET RATE"};
        nm = uisq.trig_page ? N1[k] : N0[k];
        if (stp && !uisq.trig_page) {
            if (k == 0) { val = stp->d.notes[0] ? stp->d.notes[0] - 1 : sq_last_note; a = 12; b = 108; }
            else if (k == 1) { val = stp->vel; a = 1; b = 127; }
            else if (k == 2) { val = stp->len; a = 1; b = 64; }
            else { val = stp->micro; a = -23; b = 23; }
            u_puti(d, val);
        } else if (stp) {
            if (k == 0) {
                for (val = NCOND - 1; val > 0 && COND_LIST[val] != stp->cond; val--)
                    ;
                b = NCOND - 1; cond_name(d, stp->cond);
            } else if (k == 1) { val = (stp->flags & SQF_SLIDE) != 0; b = 1; tx = val ? "ON" : "OFF"; }
            else if (k == 2) { val = stp->ratchet; a = 1; b = 8; u_puti(d, val); }
            else { val = stp->rat_rate; b = 2; u_puti(d, val); }
        }
    } else if (uisq.mode == UISQ_SIDE) {
        static const char *const N[4] = {"THRESHOLD", "RATIO", "RELEASE", "MIX"};
        static const uint8_t LO[4] = {0, 1, 1, 0}, HI[4] = {40, 20, 100, 100};
        val = seq_chain_live()->sc[k]; a = LO[k]; b = HI[k]; nm = N[k];
        u_puti(d, val);
    }
    if (v) *v = val;
    if (lo) *lo = a;
    if (hi) *hi = b;
    if (name) *name = nm;
    if (text) *text = tx;
    return 1;
}

/* a slider's value: turned there one detent at a time by ui_seq_encoder itself, so the undo mark, the clamps and
 * the toasts are a real turn's. Stops at the value, at its nearest (a knob that moves by 2), or when a turn
 * changes nothing. */
SMALL int ui_seq_control_set(int enc, int want)
{
    int cur, lo, hi, n, dir, nv;
    if (!ui_seq_control(enc, &cur, &lo, &hi, 0, 0))
        return 0;
    want = iclamp(want, lo, hi);
    dir = want > cur ? 1 : -1;
    ctl_no_accel = 1;
    for (n = 0; n < 130 && cur != want; n++) {
        ui_seq_encoder(enc, dir);
        ui_seq_control(enc, &nv, 0, 0, 0, 0);
        if (nv == cur || (nv - want) * dir > 0)
            break;
        cur = nv;
    }
    ctl_no_accel = 0;
    return 1;
}

static int trk_has_notes(const SeqPat *pat, int t)
{
    int s, len = pat->trk[t].len;
    for (s = 0; s < len; s++) {
        const SeqStep *stp = seq_step_get(pat, (uint8_t)t, (uint8_t)s);
        if (stp && (stp->flags & SQF_NOTE))
            return 1;
    }
    return 0;
}

SMALL uint32_t ui_seq_key_leds(void)
{
    uint32_t m = 0;
    const SeqPat *pat = seq_live_pat(uisq.pat);
    const SeqTrack *tr = &pat->trk[uisq.trk];
    int i;
    if (uisq.mode == UISQ_TRACKS) {
        int any = 0, pulse_hi = ((led_ms / 450u) & 1u) == 0u;
        for (i = 0; i < SQ_NTRK; i++)
            any |= pat->trk[i].solo;
        for (i = 0; i < SQ_NTRK; i++) {
            int heard = any ? pat->trk[i].solo : !pat->trk[i].mute;
            if (heard && trk_has_notes(pat, i) && pulse_hi)
                m |= 1u << SQ_WKEY[i];               /* slow-pulsing bright: heard track with notes */
            if (pat->trk[i].solo)
                m |= 1u << SQ_WKEY[SQ_NTRK + i];     /* W9-16 bright: soloed track */
        }
        for (i = 0; tr->is_drum && i < 11; i++) {
            int ln = BK_LANE[i], unmuted = !(SEQ_LMUTE(tr) >> ln & 1u);
            if (unmuted && (ln != (int)uisq.lane || pulse_hi))
                m |= 1u << BK_KEY[i];
        }
        return m;
    }
    if (uisq.mode == UISQ_CHAIN) {
        m |= 1u << SQ_WKEY[uisq.pat & 3u];
        return m;
    }
    if (uisq.mode == UISQ_SONG)                      /* the two slot keys: the picked one */
        return 1u << SQ_WKEY[song_slot < SQ_NSLOTS ? song_slot : 0];
    if (uisq.mode == UISQ_SIDE)                      /* (no key does anything here) */
        return 0;
    if (uisq.mode == UISQ_SOUND) {
        for (i = 0; tr->is_drum && i < 11; i++)
            if (BK_LANE[i] == uisq.lane) m |= 1u << BK_KEY[i];
        return m;
    }
    for (i = 0; i < 16; i++) {
        uint8_t s = (uint8_t)(uisq.page * 16u + (uint8_t)i);
        const SeqStep *stp = seq_step_get(pat, uisq.trk, s);
        if (stp && (stp->flags & SQF_NOTE)) {        /* (a lock-only step, and a drum step of another lane, are half-lit) */
            if (!tr->is_drum || (stp->d.lane_mask & (1u << uisq.lane)))
                m |= 1u << SQ_WKEY[i];
        }
        if (uisq.play_step == s)
            m ^= 1u << SQ_WKEY[i];
    }
    for (i = 0; tr->is_drum && i < 11; i++)
        if (BK_LANE[i] == uisq.lane) m |= 1u << BK_KEY[i];
    return m;
}

/* Half-lit: the beats (steps 1, 5, 9, 13), to find one's place in the dark, and on a drum track the black keys
 * of the lanes that hold something */
SMALL uint32_t ui_seq_key_leds_mid(void)
{
    const SeqPat *pat;
    uint32_t m = 0, lanes = 0;
    int i;
    if (!ui_seq_active())
        return 0;
    if (uisq.mode == UISQ_TRACKS) {                  /* heard tracks sit steady dim (notes pulse bright over this) */
        int any = 0;
        const SeqTrack *sel;
        pat = seq_live_pat(uisq.pat);
        sel = &pat->trk[uisq.trk];
        for (i = 0; i < SQ_NTRK; i++)
            any |= pat->trk[i].solo;
        for (i = 0; i < SQ_NTRK; i++)
            if (any ? pat->trk[i].solo : !pat->trk[i].mute)
                m |= 1u << SQ_WKEY[i];
        if (sel->is_drum) {
            int pulse_hi = ((led_ms / 450u) & 1u) == 0u;
            for (i = 0; i < 11; i++) {
                int ln = BK_LANE[i];
                if (ln == (int)uisq.lane) {
                    int unmuted = !(SEQ_LMUTE(sel) >> ln & 1u);
                    if (unmuted || pulse_hi)         /* unmuted: bright<->mid; muted: mid<->off */
                        m |= 1u << BK_KEY[i];
                }
            }
        }
        return m & ~ui_seq_key_leds();
    }
    if (uisq.mode == UISQ_SONG) {                    /* the other slot, when it holds a song */
        for (i = 0; i < (int)SQ_NSLOTS; i++)
            if (i != song_slot && (song_full >> i & 1u))
                m |= 1u << SQ_WKEY[i];
        return m;
    }
    if (uisq.mode != UISQ_GRID)
        return 0;
    pat = seq_live_pat(uisq.pat);
    for (i = 0; i < 16; i += 4)
        m |= 1u << SQ_WKEY[i];
    for (i = 0; i < 16; i++) {                       /* a step that is only locks, or has a hit on another lane */
        const SeqStep *stp = seq_step_get(pat, uisq.trk, (uint8_t)(uisq.page * 16u + (uint8_t)i));
        if (stp && (stp->flags & (SQF_NOTE | SQF_LOCK)))
            m |= 1u << SQ_WKEY[i];
    }
    if (pat->trk[uisq.trk].is_drum) {
        for (i = 0; i < SQ_NSTEP; i++) {
            const SeqStep *stp = seq_step_get(pat, uisq.trk, (uint8_t)i);
            if (stp && (stp->flags & SQF_NOTE))
                lanes |= stp->d.lane_mask;
        }
        for (i = 0; i < 11; i++)
            if (lanes >> BK_LANE[i] & 1u) m |= 1u << BK_KEY[i];
    }
    return m & ~ui_seq_key_leds();
}
