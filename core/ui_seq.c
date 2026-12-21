/* h1 - Phase 3 Digitakt-style sequencer UI screens (Step 3.6c).
 * Matches stock H1's 240x240 vector canon: black ground, anti-aliased stroke font,
 * 4-column bottom strip (cx = 30, 90, 150, 210), all cold UI annotated SMALL. */
#include "ui_seq.h"
#include "internal.h"
#include "gfx.h"

static const char NOTE_NM[12][3] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
static const char SPD_NM[SQ_NSPEED][4] = {"1/8","1/4","1/2","3/4","X1","3/2","X2"};
/* Drum lanes are the drum types, lane = note % 12, the same enum in BONK and TILT (2-char + full names). */
static const char LANE_NM[SQ_NLANE][3] = {"BD","RM","SD","CP","LT","MT","CH","HT","SH","CB","OH","CR"};
static const char LANE_FULL[SQ_NLANE][11] = {
    "KICK","RIM","SNARE","CLAP","LOW TOM","MID TOM","CLSD HAT","HI TOM","SHAKER","COWBELL","OPEN HAT","CRASH"
};
static const char RAT_NM[3][5] = {"1/16","1/32","1/64"};

/* The trig conditions K1 steps through on the trig screen's second page */
static const uint8_t COND_LIST[] = {
    SQC_ALWAYS, SQC_FILL, SQC_NOT_FILL, SQC_PRE, SQC_NOT_PRE, SQC_FIRST, SQC_NOT_FIRST,
    SQC_PROB(10), SQC_PROB(25), SQC_PROB(33), SQC_PROB(50), SQC_PROB(66), SQC_PROB(75), SQC_PROB(90),
    SQC_RATIO(1, 2), SQC_RATIO(2, 2), SQC_RATIO(1, 3), SQC_RATIO(2, 3), SQC_RATIO(3, 3),
    SQC_RATIO(1, 4), SQC_RATIO(2, 4), SQC_RATIO(3, 4), SQC_RATIO(4, 4), SQC_RATIO(1, 8), SQC_RATIO(8, 8),
};
static const uint8_t EUC_PROBS[8] = {10, 25, 33, 50, 66, 75, 90, 100};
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

APART const char *ui_seq_lane_name(int inst, int algo, int lane)
{
    (void)inst;
    (void)algo;
    return LANE_NM[lane >= 0 && lane < SQ_NLANE ? lane : 0];
}

APART const char *ui_seq_lane_full(int lane)
{
    return LANE_FULL[lane >= 0 && lane < SQ_NLANE ? lane : 0];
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

APART static void draw_diamond(f32 cx, f32 cy, f32 r, f32 a)
{
    g_line(cx, cy - r, cx + r, cy, 1.35f, a);
    g_line(cx + r, cy, cx, cy + r, 1.35f, a);
    g_line(cx, cy + r, cx - r, cy, 1.35f, a);
    g_line(cx - r, cy, cx, cy - r, 1.35f, a);
}

/* Proposal B v3 (owner-approved 2026-12-18): unified 10.5 px labels (y=193.5) + 14.5 px values (y=215) */
APART static void draw_fit(f32 cx, f32 y, const char *s, f32 sz, f32 mw, f32 a, int align)
{
    f32 w = g_text_w(s, sz);
    if (w > mw) { f32 ns = sz * mw / w; y += (sz - ns) * 0.5f; sz = ns; }
    g_text(cx, y, s, sz, maxf(1.25f, sz * 0.142f), a, align);
}

/* Zone 2 transient text banner (replaces tab labels + active bar while keeping y = 42 rule) */
APART static void draw_tab_msg(const char *msg)
{
    g_line(4.0f, 42.0f, 236.0f, 42.0f, 1.0f, 0.26f);
    draw_fit(120.0f, 28.0f, msg, 10.5f, 224.0f, 1.0f, 1);
}

/* Zone 2 monochrome Hold-REC progress bar (y = 27..40, hides tabs, keeps y = 42 rule) */
APART static void draw_hold_tab(const char *msg, f32 frac)
{
    f32 f = clampf(frac, 0.0f, 1.0f);
    g_line(4.0f, 42.0f, 236.0f, 42.0f, 1.0f, 0.26f);
    draw_fit(10.0f, 28.0f, msg, 9.5f, 106.0f, 1.0f, 0);
    draw_box(122.0f, 28.0f, 110.0f, 11.0f, 1.2f, 0.75f);
    if (f > 0.005f)
        g_rect(124.0f, 30.0f, 106.0f * f, 7.0f, 0.95f);
}

SMALL static void draw_strip4_w(const char *l0, const char *v0,
                                const char *l1, const char *v1,
                                const char *l2, const char *v2,
                                const char *l3, const char *v3, f32 val_mw)
{
    const char *lbl[4], *val[4];
    int i;
    lbl[0] = l0; lbl[1] = l1; lbl[2] = l2; lbl[3] = l3;
    val[0] = v0; val[1] = v1; val[2] = v2; val[3] = v3;
    g_line(4.0f, 188.0f, 236.0f, 188.0f, 1.2f, 0.30f);
    for (i = 0; i < 4; i++) {
        f32 cx = 30.0f + (f32)i * 60.0f;
        draw_fit(cx, 193.5f, lbl[i], 10.5f, 52.0f, 0.65f, 1);
        draw_fit(cx, 215.0f, val[i], 14.5f, val_mw, 1.0f, 1);
    }
}

SMALL static void draw_strip4(const char *l0, const char *v0,
                              const char *l1, const char *v1,
                              const char *l2, const char *v2,
                              const char *l3, const char *v3)
{
    draw_strip4_w(l0, v0, l1, v1, l2, v2, l3, v3, 48.0f);
}

/* Shared 4-slider renderer for TRIG / COND / SOUND (matches draw_page Proposal B v3 geometry y=60..166) */
SMALL static void draw_sliders4(const char *const lbl[4], const char *const val[4], const f32 frac[4], const f32 orig[4])
{
    int i;
    for (i = 0; i < 4; i++) {
        f32 cx = 30.0f + (f32)i * 60.0f;
        f32 top = 60.0f, bot = 166.0f, h = bot - top;
        if (frac[i] < 0.0f) {                    /* drum TRIG K1 lane badge (scrollable via K1 or black keys) */
            draw_box(cx - 18.0f, 100.0f, 36.0f, 30.0f, 1.4f, 0.62f);
            draw_fit(cx, 108.0f, val[i], 13.5f, 30.0f, 0.96f, 1);
            continue;
        }
        {
            f32 y = bot - clampf(frac[i], 0.0f, 1.0f) * h;
            g_line(cx, top, cx, bot, 2.5f, 0.30f);
            g_line(cx, bot, cx, y, 10.0f, 0.96f);
            g_line(cx - 14.0f, y, cx + 14.0f, y, 3.0f, 1.0f);
            if (orig) {
                f32 oy = bot - clampf(orig[i], 0.0f, 1.0f) * h;
                g_line(cx - 10.0f, oy, cx + 10.0f, oy, 1.5f, 0.7f);
            }
        }
    }
    draw_strip4(lbl[0], val[0], lbl[1], val[1], lbl[2], val[2], lbl[3], val[3]);
}

static uint8_t armed;          /* LIVE REC waits: the first key starts the sequencer */
static uint8_t fill_down;      /* ARP held >= 180 ms: FILL active */
static uint8_t arp_down;       /* ARP currently held in sequencer */
static uint32_t arp_down_ms;   /* timestamp when ARP went down */
static uint32_t seq_now_ms;    /* latest frame timestamp from ui_seq_tick */
static uint8_t live_knobs, live_ttl, live_step, live_val[4];
static uint8_t rec_down;       /* REC went down in here: 1 active, 4 used for undo, 5 clear already fired */
static uint8_t rec_clear_arm;  /* 1 only on 2nd tap within REC_DTAP_MS on GRID/SOUND/TRACKS/PATTERNS */
static uint8_t rec_clear_restored; /* 1 once a clear hold restored rec_mode back to pre-tap1 state */
static uint8_t rec_prev_mode;  /* uisq.rec_mode before 1st REC tap so double-tap-hold never leaves step-rec on */
static uint8_t rec_tapped;     /* 1 after a clean 1st REC tap release */
static uint32_t rec_tap_ms;    /* timestamp of 1st REC tap release */
static uint32_t rec_down_ms;   /* timestamp of current REC press (only <350 ms counts as tap) */
static uint32_t rec_hold_ms;   /* current double-tap-hold REC duration in ms for Zone 2 progress bar */
#define REC_DTAP_MS       450u /* window between 1st REC release and 2nd REC press to arm clear hold */
#define HOLD_CLEAR_ALL_MS 2000u/* full 2.0 s hold required to clear lane / track / pattern */
#define REC_BAR_GATE_MS   150u /* hide progress bar on quick taps (< 150 ms) */
static int8_t   trk_hold = -1; /* TRACKS: bottom key W1..W8 currently held for instrument swap */
static uint8_t  trk_hold_used;
static uint32_t trk_hold_ms;
#define BK_PREVIEW_MS 450u     /* when playing: 1st black-key tap picks silently, quick 2nd tap previews; when stopped: 1st tap plays */
#define BK_MUTE_MS    500u     /* TRACKS black-key 0.5 s hold threshold to toggle drum lane mute (Nick override) */
#define FILL_GATE_MS  180u     /* ARP hold threshold before FILL fires (stops tap-to-ARP fill glitch) */
#define LEN_SNAP_MS   380u     /* brief sticky detent pause at standard bar lengths 16, 32, 48, 64 */
static uint8_t  bk_last_lane = 0xFFu;
static uint8_t  bk_last_trk  = 0xFFu;
static uint32_t bk_last_ms, lane_flash_ms;
#define CHAIN_ADD_HOLD_MS 2000u
#define CHAIN_ADD_GATE_MS 400u
static int8_t   chain_add_key = -1;
static uint8_t  chain_add_done;
static uint32_t chain_add_ms;
static f32      chain_add_frac;
static uint8_t  away_seq_hold; /* PG_FX over SEQ: 1 = SEQ held (wait for W1..W4 or tap-up), 2 = consumed by W1..W4 */
static int8_t   bk_mute_idx = -1;
static uint8_t  bk_mute_fired;
static uint32_t bk_mute_ms;
static uint8_t  len_hold_enc, len_hold_cnt;
static uint32_t len_hold_ms;
static uint8_t  ctl_no_accel;                    /* set during ui_seq_control_set so sliders step by 1 */
static uint8_t  side_from_home;                  /* 1 when SIDECHAIN was opened by FX, FX from HOME */
static uint8_t  tracks_from_home;                /* 1 when TRACKS was opened by SEL from HOME */
static uint8_t  songs_from_home;                 /* 1 when SONGS was opened by SAVE from HOME/standalone */
static uint8_t  away, edit_down;
static uint32_t edit_down_ms;                    /* timestamp when EDIT went down for >=120ms GRID SOUND preview */
static uint8_t  rec_clr_valid, rec_clr_kind, rec_clr_pat, rec_clr_target;
static uint32_t rec_clr_gen;
static uint8_t  algo_prev_on, algo_prev_part, algo_prev_trk, algo_prev_note;
static uint32_t algo_prev_ms;
/* PATTERNS Option 1 + Elektron per-pattern master FX state */
static uint8_t  chain_cur, chain_clr_arm;
static uint32_t chain_clr_ms;
static uint8_t  chain_rnd_valid, chain_rnd_len, chain_rnd_on;
static uint8_t  chain_rnd_pat[SQ_NCHAIN], chain_rnd_rep[SQ_NCHAIN];
static uint8_t  pat_clip_valid, pat_clip_src;
static uint8_t  fx_sync_pat = 0xFFu, fx_base_valid, fx_redo_valid;
static uint8_t  fx_save_undo, fx_save_had;       /* 1 right after OCT+ save so REC+EDIT truly reverts pat_mfx */
static uint8_t  fx_base[4], fx_redo[4];
static uint8_t  fx_song[4];                     /* shared master FX across unsaved patterns */
static uint8_t  fx_prev[4], fx_mark[4];         /* last-frame knob value; per-pass baseline tick */
static uint32_t fx_turn_ms[4];
#define FX_PASS_MS 1200u                        /* knob idle this long -> next turn snaps tick to pre-turn value */
static int seq_accel(int enc, int d) { return ctl_no_accel ? d : h1_ui_accel(enc, d); }
static int len_snap_step(int enc, int cur, int d)
{
    (void)enc; (void)cur;
    return d;
}

APART static void draw_header(const UiSeqView *v, const char *title, const char *ctx)
{
    int multi = (!fill_down && v->mode == UISQ_GRID &&
                 seq_live_pat(v->pat)->trk[v->trk < SQ_NTRK ? v->trk : 0].len > 16u);
    f32 tmw = multi ? (v->rec_mode == 2 ? 82.0f : 90.0f) : ((ctx && ctx[0]) ? 118.0f : 164.0f);
    f32 cmw = multi ? 84.0f : 114.0f;
    /* Proposal B v2 single-line bold split-header (y = 5..21): NO redundant PA on GRID/EUCLID; full width */
    draw_fit(6.0f, 5.0f, title, 16.0f, tmw, 1.0f, 0);
    if (fill_down) {                             /* FILL takes the right status slot cleanly clear of title */
        g_rect(196.0f, 5.0f, 38.0f, 16.0f, 0.30f);
        g_text(215.0f, 9.0f, "FILL", 8.0f, 1.6f, 1.0f, 1);
    } else if (ctx && ctx[0]) {
        draw_fit(234.0f, 8.0f, ctx, 12.0f, cmw, 0.85f, 2);
    }
    if (!fill_down && v->mode == UISQ_GRID && v->rec_mode == 2 && !multi)
        g_disc(122.0f, 13.0f, 3.8f, 1.0f);       /* LIVE REC dot cleanly in header gap */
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
/* "BD", or "T1" for the whole track: what a double-tap-held REC is about to clear */
APART static void rec_what(char *d, const SeqTrack *tr, uint8_t trk, uint8_t lane, int whole_trk)
{
    if (tr->is_drum && !whole_trk) {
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
    {
        const SeqChain *ch = seq_chain_live();
        if (ch->chain_on && ch->chain_len > 0) {
            uint8_t idx = seq_cur_chain_idx();
            uint8_t ppat = seq_playing() ? seq_cur_pat() : v->pat;
            if (idx >= ch->chain_len) idx = 0;
            if (tr->is_drum) {
                char *tp = u_puts(title, "T");
                tp = u_puti(tp, (int)v->trk + 1);
                tp = u_puts(tp, " ");
                tp = u_puts(tp, ui_seq_lane_name(tr->inst, tr->algo, v->lane));
                if (SEQ_LMUTE(tr) >> v->lane & 1u)
                    u_puts(tp, " M");
            }
            p = u_puts(sub, "CHN ");
            p = u_puti(p, (int)idx + 1);
            p = u_puts(p, "/");
            p = u_puti(p, (int)ch->chain_len);
            p = u_puts(p, " ");
            *p++ = (char)('A' + (ppat & 3u));
            *p = 0;
        } else if (tr->is_drum) {
            p = u_puts(sub, insts[tr->inst]->algo[tr->algo]);
            p = u_puts(p, " ");
            p = u_puts(p, ui_seq_lane_name(tr->inst, tr->algo, v->lane));
            if (SEQ_LMUTE(tr) >> v->lane & 1u)
                u_puts(p, " M");
        } else {
            u_puts(sub, insts[tr->inst]->algo[tr->algo]);
        }
    }
    draw_header(v, title, sub);
    if (tr->is_drum && lane_flash_ms && (uint32_t)(seq_now_ms - lane_flash_ms) < 500u && !fill_down) {
        /* Crisp 500 ms highlight right under the top-right drum name (keeps Zone 2 tabs clean) */
        g_rect(170.0f, 21.0f, 64.0f, 2.2f, 1.0f);
    }
    /* Proposal B v3 Bar indicator: crisp "1/2" readout + sharp underline bar segments matching tab rail */
    if (tr->len > 16u && !fill_down) {
        int npg = iclamp(((int)tr->len + 15) >> 4, 2, 4), bi;
        int cur_pg = iclamp((int)(v->page & 3u), 0, npg - 1);
        char btxt[6];
        f32 cx = v->rec_mode == 2 ? 126.5f : 122.0f;
        f32 seg_w = npg == 2 ? 12.0f : (npg == 3 ? 8.0f : 6.0f);
        f32 gap = 2.0f;
        f32 tot_w = (f32)npg * seg_w + (f32)(npg - 1) * gap;
        f32 sx = cx - tot_w * 0.5f;
        btxt[0] = (char)('1' + cur_pg);
        btxt[1] = '/';
        btxt[2] = (char)('0' + npg);
        btxt[3] = 0;
        if (v->rec_mode == 2)
            g_disc(sx - 7.0f, 11.5f, 3.0f, 1.0f);
        g_text(cx, 5.5f, btxt, 8.5f, 1.35f, 0.92f, 1);
        for (bi = 0; bi < npg; bi++) {
            f32 bx = sx + (f32)bi * (seg_w + gap);
            if (bi == cur_pg)
                g_rect(bx, 16.5f, seg_w, 2.4f, 1.0f);
            else
                g_rect(bx, 17.1f, seg_w, 1.2f, 0.32f);
        }
    }
    if (rec_clear_arm && rec_down == 1 && rec_hold_ms >= REC_BAR_GATE_MS) {
        char w[8], msg[24];
        rec_what(w, tr, v->trk, v->lane, 0);
        u_puts(u_puts(msg, "CLEAR "), w);
        draw_hold_tab(msg, (f32)rec_hold_ms / (f32)HOLD_CLEAR_ALL_MS);
    } else if (v->hold_step != 0xFFu) {
        char nm[24];
        p = u_puts(nm, "S"); if (v->hold_step + 1u < 10u) *p++ = '0';
        p = u_puti(p, (int)v->hold_step + 1); u_puts(p, " LOCKS");
        draw_tab_msg(nm);
    } else if (!away && (edit_down == 1 || edit_down == 2) && v->rec_mode != 2 &&
               (edit_down == 2 || (uint32_t)(seq_now_ms - edit_down_ms) >= (tr->is_drum ? 380u : 220u))) {
        draw_tab_msg("LENGTH + SPEED");
    } else if (v->rec_mode == 2 && armed) {
        draw_tab_msg(opt[OPT_RECSTART] ? "PRESS PLAY TO REC" : "1ST NOTE STARTS REC");
    } else {
        static const char *const SEQ_TABS[3] = {"GRID", "EUCLID", "PAT"};
        ui_draw_pills(27.0f, SEQ_TABS, 3, 0);
    }

    /* Proposal B v3: 16 step pads (27x41 px, Row 1 y=67..108, Row 2 y=134..175, 12 px air above & below) */
    for (i = 0; i < 16; i++) {
        uint8_t s = (uint8_t)(v->page * 16u + (uint8_t)i);
        const SeqStep *stp = seq_step_get(pat, v->trk, s);
        f32 x      = 3.5f + (f32)(i & 7) * 29.5f;
        f32 num_y  = (i < 8 ? 55.0f  : 122.0f);
        f32 pad_y  = (i < 8 ? 67.0f  : 134.0f);
        f32 pad_h  = 41.0f;
        f32 lock_y = (i < 8 ? 111.5f : 178.5f);
        f32 play_y = (i < 8 ? 115.5f : 182.5f);
        int active = 0, locked = 0, lock_only = 0, slide = 0, play = (v->play_step == s);
        char nb[8];
        if (stp) {
            locked = (stp->lock_head != SQ_LOCK_NONE) || ((stp->flags & SQF_LOCK) != 0);
            lock_only = locked && !(stp->flags & SQF_NOTE);
            slide = (stp->flags & SQF_SLIDE) != 0;
            if (tr->is_drum) active = ((stp->flags & SQF_NOTE) && (stp->d.lane_mask & (1u << v->lane)));
            else active = ((stp->flags & SQF_NOTE) != 0);
        }
        /* Step number above pad (8 px crisp, 3 px gap to pad) */
        u_puti(nb, (int)s + 1);
        g_text(x + 13.5f, num_y, nb, 8.0f, 1.2f, play ? 1.0f : 0.48f, 1);
        /* Step pad (27 x 41 px) */
        if (active) g_rect(x, pad_y, 27.0f, pad_h, play ? 0.34f : 0.16f);
        draw_box(x, pad_y, 27.0f, pad_h, play ? 2.2f : 1.0f, active ? 0.98f : (play ? 0.88f : 0.32f));
        if (active) {
            if (tr->is_drum) {
                g_disc(x + 13.5f, pad_y + pad_h * 0.5f, 5.5f, 1.0f);
            } else if (stp->d.notes[0]) {
                fmt_note(nb, (uint8_t)(stp->d.notes[0] - 1u));
                draw_fit(x + 13.5f, pad_y + 16.0f, nb, 9.5f, 24.0f, 1.0f, 1);
            }
        }
        /* IF diamond inside top-right corner of pad */
        if (active && stp->cond != SQC_ALWAYS)
            draw_diamond(x + 21.5f, pad_y + 5.0f, 2.3f, 0.98f);
        /* Dedicated lock + slide badge lane below pad */
        if ((active && locked) || lock_only) g_disc(x + 8.0f, lock_y, 1.8f, 0.95f);
        if (slide)  g_line(x + 13.5f, lock_y, x + 21.0f, lock_y, 1.8f, 0.95f);
        /* Dedicated playhead bar */
        if (play)   g_rect(x + 3.0f, play_y, 21.0f, 3.0f, 1.0f);
    }

    if (v->hold_step == 0xFFu && v->rec_mode != 2 &&     /* GRID K1-K4 = sound first; hold EDIT = LEN/SPEED/SWING/MLEN */
        (away || edit_down == 0 || edit_down == 3 || (edit_down == 1 && (uint32_t)(seq_now_ms - edit_down_ms) < (tr->is_drum ? 380u : 220u)))) {
        const InstDef *sdef = insts[tr->inst];
        uint8_t k[4];
        char num[4][8];
        sound_knobs(pat, v->trk, v->lane, k);
        for (i = 0; i < 4; i++)
            u_puti(num[i], k[i]);
        draw_strip4(sdef->knob[0], num[0], sdef->knob[1], num[1], sdef->knob[2], num[2], sdef->knob[3], num[3]);
        return;
    }
    if (v->hold_step != 0xFFu || v->rec_mode == 2) { /* held step or LIVE REC: sound locks */
        const InstDef *def = insts[tr->inst];
        const int held = (v->hold_step != 0xFFu);
        const uint8_t at = held ? v->hold_step : v->play_step;
        uint8_t k[4], lk;
        char num[4][8];
        sound_knobs(pat, v->trk, v->lane, k);
        if (held) {
            g_rect(4.0f, 188.0f, 232.0f, 50.0f, 0.14f);
            draw_box(4.0f, 188.0f, 232.0f, 50.0f, 1.4f, 0.72f);
        }
        for (i = 0; i < 4; i++) {
            if (at != 0xFFu && seq_lock_get(pat, v->trk, at, (uint8_t)i, &lk)) {
                k[i] = lk;
                if (held)
                    draw_box(5.0f + (f32)i * 59.0f, 190.0f, 54.0f, 44.0f, 1.6f, 1.0f);
            }
            if (!held && (live_knobs >> i & 1u))
                k[i] = live_val[i];
            u_puti(num[i], k[i]);
        }
        draw_strip4(def->knob[0], num[0], def->knob[1], num[1], def->knob[2], num[2], def->knob[3], num[3]);
        return;
    }
    u_puti(s0, tr->len);
    u_puts(s1, SPD_NM[tr->speed < SQ_NSPEED ? tr->speed : SQ_SPD_1]);
    p = u_puti(s2, pat->swing); u_puts(p, "%");
    u_puti(s3, pat->mlen);
    draw_strip4("LEN", s0, "SPEED", s1, "SWING", s2, "MLEN", s3);
}

/* ---- Screen 2: TRACK SELECT / MIX / MUTE ----------------------------------------------- */
/* Where the knobs stood when SOUND or TRACKS was opened (or the track / lane it shows changed): a tick on each value,
 * so the old sound can be found again. orig_key says what the four numbers are of. */
static uint8_t orig_val[4], orig_key[3], orig_fresh = 1;
static uint8_t orig_trk_all[SQ_NTRK][4];
uint8_t ui_seq_orig(int i) { return i >= 0 && i < 4 ? orig_val[i] : 0u; }

static uint8_t act_seen[SQ_NTRK], act_ttl[SQ_NTRK];   /* TRACKS: a track played a note since the last look: its mark glows, then fades */
#define ACT_FRAMES 12u
uint8_t ui_seq_act(int trk) { return trk >= 0 && trk < SQ_NTRK ? act_ttl[trk] : 0u; }

SMALL static void draw_tracks(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *sel = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    char s0[10], s1[10], s2[10], s3[10];
    int t;
    if (orig_fresh) {
        for (t = 0; t < SQ_NTRK; t++) {
            const SeqTrack *o = &pat->trk[t];
            orig_trk_all[t][0] = o->level; orig_trk_all[t][1] = (uint8_t)(o->pan + 50);
            orig_trk_all[t][2] = o->rev_send; orig_trk_all[t][3] = o->del_send;
        }
        orig_fresh = 0;
    }
    for (t = 0; t < 4; t++) orig_val[t] = orig_trk_all[v->trk < SQ_NTRK ? v->trk : 0][t];
    /* Proposal B v3 TRACKS: preset + 2-char drum lane + boxed [A] badge; card rows y=49 and y=118 */
    {
        static const char *const SEL_TABS[2] = {"TRACKS", "KEYS"};
        char hdr[32], pb[2], *hp = u_puts(hdr, insts[sel->inst]->algo[sel->algo]);
        if (sel->is_drum) {
            hp = u_puts(hp, " ");
            hp = u_puts(hp, ui_seq_lane_name(sel->inst, sel->algo, v->lane));
            if (SEQ_LMUTE(sel) >> v->lane & 1u) u_puts(hp, " M");
        }
        draw_header(v, "TRACKS", 0);
        if (!fill_down) {
            pb[0] = (char)('A' + (v->pat & 3u)); pb[1] = 0;
            draw_fit(210.0f, 8.0f, hdr, 12.0f, 108.0f, 0.85f, 2);
            if (sel->is_drum && lane_flash_ms && (uint32_t)(seq_now_ms - lane_flash_ms) < 500u)
                g_rect(146.0f, 21.0f, 64.0f, 2.2f, 1.0f);
            draw_box(216.0f, 6.0f, 18.0f, 15.0f, 1.2f, 0.90f);
            g_text(225.0f, 9.0f, pb, 9.5f, 1.45f, 1.0f, 1);
        }
        if (rec_clear_arm && rec_down == 1 && rec_hold_ms >= REC_BAR_GATE_MS) {
            char w[8], msg[24];
            rec_what(w, sel, v->trk, v->lane, 1);
            u_puts(u_puts(msg, "CLEAR "), w);
            draw_hold_tab(msg, (f32)rec_hold_ms / (f32)HOLD_CLEAR_ALL_MS);
        } else if (trk_hold >= 0) {
            draw_tab_msg("TURN PRESETS: SWAP");
        } else {
            ui_draw_pills(27.0f, SEL_TABS, 2, 0);
        }
    }
    for (t = 0; t < SQ_NTRK; t++) {
        const SeqTrack *tr = &pat->trk[t];
        f32 x = 4.0f + (f32)(t & 3) * 59.0f;
        f32 y = t < 4 ? 49.0f : 118.0f;
        const f32 h = 63.0f;
        int cur = (t == (int)v->trk);
        int has_data = 0, si;
        char nb[12], *p;
        uint8_t nf = eng_trk_fires(t);
        for (si = 0; si < SQ_NSTEP; si++)
            if (seq_step_get(pat, (uint8_t)t, (uint8_t)si)) { has_data = 1; break; }
        if (nf != act_seen[t]) { act_seen[t] = nf; act_ttl[t] = ACT_FRAMES; }
        else if (act_ttl[t]) act_ttl[t]--;
        if (cur) g_rect(x, y, 55.0f, h, 0.16f);
        draw_box(x, y, 55.0f, h, cur ? 2.2f : 1.0f, cur ? 1.0f : (tr->mute ? 0.25f : 0.50f));
        if (act_ttl[t]) {
            f32 pf = (f32)act_ttl[t] / (f32)ACT_FRAMES;
            g_disc(x + 34.0f, y + 9.0f, 2.4f + 1.2f * pf, 0.58f + 0.42f * pf);
        } else if (has_data) {
            g_disc(x + 34.0f, y + 9.0f, 2.3f, tr->mute ? 0.52f : 0.62f);
        }
        p = u_puts(nb, "T"); u_puti(p, t + 1);
        g_text(x + 5.0f, y + 5.0f, nb, 9.5f, 1.45f, cur ? 1.0f : 0.72f, 0);
        g_text(x + 50.0f, y + 5.0f, tr->is_drum ? "D" : "S", 8.5f, 1.2f, 0.52f, 2);
        draw_fit(x + 27.5f, y + (tr->is_drum ? 18.5f : 21.0f), insts[tr->inst]->name, 11.5f, 49.0f, tr->mute ? 0.34f : 1.0f, 1);
        if (tr->is_drum) {
            uint16_t lm = SEQ_LMUTE(tr);
            int bi;
            for (bi = 0; bi < 11; bi++) {
                int ln = BK_LANE[bi], muted = (lm >> ln) & 1u;
                f32 px = x + 6.5f + (f32)bi * 4.0f;
                if (muted)
                    g_rect(px, y + 38.0f, 2.2f, 1.5f, tr->mute ? 0.14f : 0.24f);
                else
                    g_rect(px, y + 35.5f, 2.2f, 4.0f, tr->mute ? 0.26f : (cur && ln == (int)v->lane ? 1.0f : 0.86f));
            }
        }
        /* Fat level bar */
        g_line(x + 6.0f, y + h - 18.0f, x + 49.0f, y + h - 18.0f, 2.5f, 0.26f);
        g_line(x + 6.0f, y + h - 18.0f, x + 6.0f + 43.0f * ((f32)tr->level * 0.01f), y + h - 18.0f, 4.0f, tr->mute ? 0.26f : 0.95f);
        if (tr->solo) g_text(x + 27.5f, y + h - 11.0f, "SOLO", 8.0f, 1.3f, 1.0f, 1);
        else if (tr->mute) g_text(x + 27.5f, y + h - 11.0f, "MUTE", 8.0f, 1.2f, 0.60f, 1);
    }
    u_puti(s0, sel->level);
    if (sel->pan == 0) u_puts(s1, "C"); else u_puti(s1, sel->pan);
    u_puti(s2, sel->rev_send);
    u_puti(s3, sel->del_send);
    if (trk_hold >= 0 && trk_hold < SQ_NTRK)
        draw_strip4("INST", insts[pat->trk[trk_hold].inst]->name, "PAN", s1, "REV", s2, "DELAY", s3);
    else
        draw_strip4("LEVEL", s0, "PAN", s1, "REV", s2, "DELAY", s3);
}

/* ---- Screen 3: EUCLID GENERATOR (Non-destructive ring preview) ------------------------- */
SMALL static void draw_euclid(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    uint8_t steps = v->euc_steps ? v->euc_steps : 16;
    uint64_t mask = seq_euclid_mask(v->euc_pulses, steps, v->euc_rot);
    char title[24], sub[32], s0[10], s1[10], s2[10], s3[10], *p;
    f32 cx = 65.0f, cy = 118.0f, rad = 41.0f;
    f32 poly[SQ_NSTEP * 2];
    int i, np = 0;

    fmt_trk(title, v->trk, tr->inst);
    if (tr->is_drum) {
        p = u_puts(sub, insts[tr->inst]->algo[tr->algo]);
        p = u_puts(p, " ");
        u_puts(p, ui_seq_lane_name(tr->inst, tr->algo, v->lane));
    } else {
        u_puts(sub, insts[tr->inst]->algo[tr->algo]);
    }
    draw_header(v, title, sub);
    {
        static const char *const SEQ_TABS[3] = {"GRID", "EUCLID", "PAT"};
        ui_draw_pills(27.0f, SEQ_TABS, 3, 1);
    }

    /* Geometric Euclidean ring + 12-o'clock Beat-1 north tick */
    g_ring(cx, cy, rad, 1.4f, 0.30f);
    g_line(cx, cy - rad - 7.0f, cx, cy - rad - 2.5f, 2.0f, 0.90f);
    for (i = 0; i < (int)steps; i++) {
        f32 ang = (f32)i / (f32)steps - 0.25f;
        f32 px = cx + cos_turns(ang) * rad;
        f32 py = cy + sin_turns(ang) * rad;
        if ((mask >> i) & 1ull) {
            poly[np * 2] = px;
            poly[np * 2 + 1] = py;
            np++;
            g_disc(px, py, 4.2f, 1.0f);
        } else {
            g_disc(px, py, 1.9f, 0.38f);
        }
    }
    if (np >= 2) g_poly(poly, np, np >= 3, 1.6f, 0.70f);

    /* Right panel: large ratio + apply prompt aligned with ring center */
    p = u_puti(s0, v->euc_pulses); p = u_puts(p, "/"); u_puti(p, steps);
    g_text(173.0f, 90.0f, s0, 18.0f, 2.5f, 1.0f, 1);
    if (v->euc_confirm) {
        draw_box(126.0f, 120.0f, 94.0f, 46.0f, 1.8f, 1.0f);
        g_text(173.0f, 128.0f, "OVERWRITE?", 9.5f, 1.45f, 1.0f, 1);
        g_text(173.0f, 146.0f, "REC: YES", 9.0f, 1.35f, 0.85f, 1);
    } else {
        g_text(173.0f, 136.0f, "REC: APPLY", 10.5f, 1.55f, 0.90f, 1);
    }

    u_puti(s0, v->euc_pulses);
    u_puti(s1, steps);
    u_puti(s2, v->euc_rot);
    p = u_puti(s3, v->euc_prob); u_puts(p, "%");
    draw_strip4("PULSE", s0, "STEPS", s1, "ROT", s2, "PROB", s3);
}

/* ---- Screen 4: TRIG & COND (Proposal B: 4 clean vertical sliders, ZERO text walls) ------ */
SMALL static void draw_trig(const UiSeqView *v)
{
    const SeqPat *pat = seq_live_pat(v->pat);
    const SeqTrack *tr = &pat->trk[v->trk < SQ_NTRK ? v->trk : 0];
    const SeqStep *stp = seq_step_get(pat, v->trk, v->step);
    static const char *const EDIT_TABS[2] = {"TRIG", "COND"};
    char title[16], sub[32], s0[10], s1[10], s2[10], s3[10], *p;
    int micro = stp ? stp->micro : 0;
    const char *lbl[4], *val[4];
    f32 frac[4];

    p = u_puts(title, "STEP ");
    if (v->step + 1u < 10u) *p++ = '0';
    u_puti(p, (int)v->step + 1);
    p = u_puts(sub, "T"); p = u_puti(p, (int)v->trk + 1); p = u_puts(p, " ");
    if (tr->is_drum) {
        p = u_puts(p, insts[tr->inst]->algo[tr->algo]);
        p = u_puts(p, " ");
        u_puts(p, ui_seq_lane_name(tr->inst, tr->algo, v->lane));
    } else {
        u_puts(p, insts[tr->inst]->name);
    }
    draw_header(v, title, sub);
    if (rec_clear_arm && rec_down == 1 && rec_hold_ms >= REC_BAR_GATE_MS) {
        char w[8], msg[24];
        rec_what(w, tr, v->trk, v->lane, 0);
        u_puts(u_puts(msg, "CLEAR "), w);
        draw_hold_tab(msg, (f32)rec_hold_ms / (f32)HOLD_CLEAR_ALL_MS);
    } else {
        ui_draw_pills(27.0f, EDIT_TABS, 2, v->trig_page ? 1 : 0);
    }

    if (v->trig_page == 0) {
        int note_v = (stp && !tr->is_drum && stp->d.notes[0]) ? (int)(stp->d.notes[0] - 1u) : 48;
        int vel_v = stp ? stp->vel : 127;
        int len_v = stp ? stp->len : 4;
        if (stp && !tr->is_drum && stp->d.notes[0]) fmt_note(s0, (uint8_t)(stp->d.notes[0] - 1u));
        else u_puts(s0, tr->is_drum ? ui_seq_lane_name(tr->inst, tr->algo, v->lane) : "--");
        u_puti(s1, vel_v);
        u_puti(s2, len_v);
        if (micro > 0) { s3[0] = '+'; u_puti(s3 + 1, micro); } else u_puti(s3, micro);
        lbl[0] = tr->is_drum ? "LANE" : "NOTE"; lbl[1] = "VEL"; lbl[2] = "LEN"; lbl[3] = "UTIME";
        val[0] = s0; val[1] = s1; val[2] = s2; val[3] = s3;
        frac[0] = tr->is_drum ? -1.0f : clampf((f32)(note_v - 12) / 96.0f, 0.0f, 1.0f);
        frac[1] = (f32)vel_v / 127.0f;
        frac[2] = clampf((f32)(len_v - 1) / 63.0f, 0.0f, 1.0f);
        frac[3] = (f32)(micro + 23) / 46.0f;
    } else {
        int ci, sld = (stp && (stp->flags & SQF_SLIDE)) ? 1 : 0;
        int rat = stp ? stp->ratchet : 1;
        int rr = (stp && stp->rat_rate < 3u) ? stp->rat_rate : 0;
        for (ci = NCOND - 1; ci > 0 && COND_LIST[ci] != (stp ? stp->cond : SQC_ALWAYS); ci--)
            ;
        cond_name(s0, stp ? stp->cond : SQC_ALWAYS);
        u_puts(s1, sld ? "ON" : "OFF");
        p = u_puti(s2, rat); u_puts(p, "X");
        u_puts(s3, RAT_NM[rr]);
        lbl[0] = "COND"; lbl[1] = "SLIDE"; lbl[2] = "RATCH"; lbl[3] = "RATE";
        val[0] = s0; val[1] = s1; val[2] = s2; val[3] = s3;
        frac[0] = (f32)ci / (f32)(NCOND - 1);
        frac[1] = (f32)sld;
        frac[2] = (f32)(rat - 1) / 7.0f;
        frac[3] = (f32)rr * 0.5f;
    }
    draw_sliders4(lbl, val, frac, 0);
}

/* UISQ_SOUND removed: GRID K1-K4 edit track/lane sound directly; EDIT+FX resets sound. */
/* ---- Screen 8: SONGS (two slots, saved to the flash) ------------------------------------ */
#define SONG_LOAD_MS 2000u
#define SONG_LOAD_CONFIRM_MS 1000u
#define SONG_LOAD_GATE_MS 350u
#define SONG_SAVE_HOLD_MS 3000u
#define SONG_SAVE_GATE_MS 150u
#define SONG_SAVE_VIS_MS  650u
static uint8_t  song_slot, song_ask, song_want, song_full, song_wait, song_drawn; /* (ask: 1 armed for 3 s SAVE hold) */
static uint8_t  song_saving_vis, song_save_down;
static uint32_t song_save_ms, song_save_down_ms;
static f32      song_save_frac;
static int8_t   song_hold = -1;                   /* slot key W1..W2 held for 2 s load (or 1 s confirm) */
static int8_t   song_load_arm = -1;               /* P1-15/D6: slot armed for 1 s dirty-load confirm */
static uint32_t song_hold_ms;
static uint8_t  song_hold_done;
static f32      song_hold_frac;

static void song_look(void)                       /* which slots hold something */
{
    int i;
    for (i = 0, song_full = 0; i < (int)SQ_NSLOTS; i++)
        if (seq_song_gen(i))
            song_full |= (uint8_t)(1u << i);
}

SMALL static void draw_song(const UiSeqView *v)
{
    char nb[2] = "1", msg[20];
    int i;
    uint32_t sv_dt = song_saving_vis ? (seq_now_ms - song_save_ms) : SONG_SAVE_VIS_MS;
    if (song_saving_vis && !song_want && sv_dt >= SONG_SAVE_VIS_MS)
        song_saving_vis = 0;
    draw_header(v, "SONGS", 0);
    if (song_save_down == 1 && song_save_frac > 0.0f) {
        u_puts(msg, "SAVING SONG 1");
        msg[12] = (char)('1' + (song_slot & 1));
        draw_hold_tab(msg, song_save_frac);
    } else if (song_want || song_saving_vis) {
        if (song_drawn < 255u) song_drawn++;
        u_puts(msg, "SAVING SONG 1");
        msg[12] = (char)('1' + (song_slot & 1));
        draw_hold_tab(msg, 1.0f);
    } else if (rec_clear_arm && rec_down == 1 && rec_hold_ms >= REC_BAR_GATE_MS) {
        draw_hold_tab("NEW SONG", (f32)(rec_hold_ms - REC_BAR_GATE_MS) / (f32)(HOLD_CLEAR_ALL_MS - REC_BAR_GATE_MS));
    } else if (song_hold >= 0 && song_hold_frac > 0.0f) { /* >= 350 ms gate: quick W1/W2 taps never flicker */
        if (song_load_arm == song_hold && seq_song_dirty()) {
            u_puts(msg, "CONFIRM LOAD 1");
            msg[13] = (char)('1' + (song_hold & 1));
        } else {
            u_puts(msg, "LOAD SONG 1");
            msg[10] = (char)('1' + (song_hold & 1));
        }
        draw_hold_tab(msg, song_hold_frac);
    } else {
        g_line(4.0f, 42.0f, 236.0f, 42.0f, 1.0f, 0.26f);
    }
    for (i = 0; i < (int)SQ_NSLOTS; i++) {
        f32 x = 28.0f + (f32)i * 108.0f;
        int cur = i == (int)song_slot;
        if (cur) g_rect(x, 54.0f, 76.0f, 74.0f, 0.18f);
        draw_box(x, 54.0f, 76.0f, 74.0f, cur ? 2.4f : 1.0f, cur ? 1.0f : 0.45f);
        nb[0] = (char)('1' + i);
        g_text(x + 38.0f, 64.0f, nb, 26.0f, 3.2f, cur ? 1.0f : 0.65f, 1);
        g_text(x + 38.0f, 104.0f, song_full >> i & 1u ? "SAVED" : "EMPTY", 10.0f, 1.45f, 0.95f, 1);
    }
    if (song_save_down == 1 || song_want || song_saving_vis) {
        u_puts(msg, "SAVING SONG 1");
        msg[12] = (char)('1' + (song_slot & 1));
        draw_fit(120.0f, 144.0f, msg, 11.5f, 224.0f, 0.95f, 1);
    } else {
        draw_fit(120.0f, 144.0f, song_ask == 1 ? "HOLD SAVE 3S TO SAVE" :
                 (song_load_arm == (int8_t)song_slot && seq_song_dirty()) ? "UNSAVED: HOLD 1S" :
                 song_hold >= 0 ? "HOLD 2S TO LOAD" : "SAVE 3S OR HOLD 2S", 11.5f, 224.0f, 1.0f, 1);
    }
    g_text(120.0f, 165.0f, song_save_down == 1 ? "RELEASE TO CANCEL" : "STOP FIRST", 9.5f, 1.35f, 0.55f, 1);
    draw_strip4("SLOT", "1-2", "SAVE", "3S", "LOAD", "2S", "NEW", "REC X2");
}

/* ---- Screen 7: SIDECHAIN (Proposal B: KICK PUMP + clean THR/RAT/REL/MIX strip) ---------- */
SMALL static void draw_side(const UiSeqView *v)
{
    const uint8_t *c = seq_chain_work()->sc;
    static const char *const FX_TABS[2] = {"FX", "SIDECHAIN"};
    char s0[10], s1[10], s2[10], s3[10], *p;
    f32 gr = clampf(eng_sc_gr(), 0.0f, 1.0f);    /* the gain it leaves: 1 = nothing taken */
    draw_header(v, "SIDECHAIN", "T1+T8 KIK");
    ui_draw_pills(27.0f, FX_TABS, 2, 1);
    g_text(120.0f, 62.0f, "SYNTH BUS DUCK", 11.0f, 1.55f, 0.74f, 1);
    draw_box(14.0f, 84.0f, 212.0f, 42.0f, 1.5f, 0.55f);
    if (gr < 0.995f)
        g_rect(17.0f, 87.0f, 206.0f * clampf((1.0f - gr) * 1.6f, 0.0f, 1.0f), 36.0f, 0.90f);
    g_text(120.0f, 142.0f, c[3] ? "ACTIVE" : "TURN K4 UP", 14.5f, 2.0f, 1.0f, 1);
    {
        int dfx = eng_sc_drum_fx();
        g_text(60.0f, 162.0f, "W1 DRY", 9.0f, 1.3f, dfx ? 0.45f : 1.0f, 1);
        g_text(168.0f, 162.0f, "W2 DRUMS TO FX", 9.0f, 1.3f, dfx ? 1.0f : 0.45f, 1);
        if (!dfx) g_rect(36.0f, 173.5f, 48.0f, 2.0f, 0.95f);
        else      g_rect(120.0f, 173.5f, 96.0f, 2.0f, 0.95f);
    }
    p = u_puti(s0, (int)c[0] - 40); u_puts(p, "DB");
    p = u_puti(s1, c[1]); u_puts(p, ":1");
    u_puti(s2, (int)c[2] * 10);
    p = u_puti(s3, c[3]); u_puts(p, "%");
    draw_strip4("THR", s0, "RAT", s1, "REL", s2, "MIX", s3);
}

/* ---- Screen 5: PATTERN SELECT & CHAINING (Option 1: Non-Destructive SINGLE/CHAIN) ------- */
SMALL static void draw_chain(const UiSeqView *v)
{
    const SeqChain *ch = seq_chain_live();
    static const char *const SEQ_TABS[3] = {"GRID", "EUCLID", "PAT"};
    char ctx[12], s0[10], s1[4], s2[6], s3[6], *p;
    int i;
    int playing_pat = seq_playing() ? (int)seq_cur_pat() : (int)v->pat, next = seq_playing() ? (int)seq_queued() : -1;
    uint8_t cur_slot = ch->chain_len > 0 ? (chain_cur < ch->chain_len ? chain_cur : (uint8_t)(ch->chain_len - 1u)) : 0u;
    if (ch->chain_on) {
        p = u_puts(ctx, "CHN ");
        u_puti(p, (int)ch->chain_len);
    } else {
        u_puts(ctx, "SNGL");
    }
    draw_header(v, "PATTERNS", ctx);
    if (rec_clear_arm && rec_down == 1 && rec_hold_ms >= REC_BAR_GATE_MS) {
        char msg[16];
        u_puts(msg, "CLEAR PAT A");
        msg[10] = (char)('A' + (v->pat & 3u));
        draw_hold_tab(msg, (f32)rec_hold_ms / (f32)HOLD_CLEAR_ALL_MS);
    } else if (chain_add_key >= 0 && !chain_add_done && chain_add_frac > 0.0f) {
        char msg[16];
        u_puts(msg, "ADD PAT A");
        msg[8] = (char)('A' + (chain_add_key & 3));
        draw_hold_tab(msg, chain_add_frac);
    } else {
        ui_draw_pills(27.0f, SEQ_TABS, 3, 2);
    }
    for (i = 0; i < SQ_NPAT; i++) {
        f32 x = 10.0f + (f32)i * 57.0f;
        int cur = (i == (int)v->pat);
        char nb[4];
        nb[0] = (char)('A' + i); nb[1] = 0;
        if (cur) g_rect(x, 54.0f, 49.0f, 64.0f, 0.18f);
        draw_box(x, 54.0f, 49.0f, 64.0f, cur ? 2.4f : 1.0f, cur ? 1.0f : 0.45f);
        if (ch->pat_mfx_set >> i & 1u)
            g_text(x + 44.0f, 57.0f, "FX+", 7.5f, 1.15f, 0.90f, 2);
        g_text(x + 24.5f, 70.0f, nb, 20.0f, 2.8f, cur ? 1.0f : 0.65f, 1);
        if (i == playing_pat) g_text(x + 24.5f, 99.0f, "PLAY", 8.5f, 1.3f, 0.95f, 1);
        else if (i == next) g_text(x + 24.5f, 99.0f, "NEXT", 8.5f, 1.3f, 0.95f, 1);
    }
    g_text(10.0f, 126.0f, ch->chain_on ? "CHAIN" : "SINGLE", 9.0f, 1.35f, 0.62f, 0);
    if (ch->chain_len == 0) {
        g_text(10.0f, 143.0f, ch->chain_on ? "TAP W1-4 TO ADD" : "SINGLE LOOP", 12.0f, 1.7f, 0.92f, 0);
        g_text(10.0f, 162.0f, ch->chain_on ? "W7 RANDOM CHAIN" : "TURN K4 FOR CHAIN", 8.5f, 1.25f, 0.56f, 0);
    } else if (ch->chain_len <= 8) {
        for (i = 0; i < (int)ch->chain_len; i++) {
            char nb[4];
            uint8_t rep = ch->chain_rep[i] ? ch->chain_rep[i] : 1u;
            f32 x = 12.0f + (f32)i * 27.0f;
            int is_cur = (ch->chain_on && i == (int)cur_slot);
            int is_play = (ch->chain_on && seq_playing() && seq_chain_entered() && i == (int)seq_cur_chain_idx());
            nb[0] = (char)('A' + ch->chain[i]);
            if (rep > 1u) { nb[1] = (char)('0' + rep); nb[2] = 0; } else { nb[1] = 0; }
            if (is_cur) g_rect(x, 140.0f, 23.0f, 23.0f, 0.22f);
            draw_box(x, 140.0f, 23.0f, 23.0f, is_cur ? 2.2f : (is_play ? 1.6f : 1.0f),
                     !ch->chain_on ? 0.30f : ((is_cur || is_play) ? 1.0f : 0.52f));
            g_text(x + 11.5f, 146.0f, nb, rep > 1u ? 9.5f : 11.0f, 1.45f, ch->chain_on ? 0.98f : 0.42f, 1);
            if (is_play) g_rect(x + 7.5f, 165.5f, 8.0f, 2.2f, 1.0f);
        }
        if (ch->chain_on && ch->chain_len < 8) {
            f32 x = 12.0f + (f32)ch->chain_len * 27.0f;
            draw_box(x, 140.0f, 23.0f, 23.0f, 1.0f, 0.32f);
            g_text(x + 11.5f, 146.0f, "+", 11.0f, 1.45f, 0.45f, 1);
        }
    } else {
        for (i = 0; i < (int)ch->chain_len && i < SQ_NCHAIN; i++) {
            char nb[4];
            f32 x = 12.0f + (f32)(i & 7) * 27.0f, y = i < 8 ? 138.0f : 156.0f;
            int is_cur = (ch->chain_on && i == (int)cur_slot);
            int is_play = (ch->chain_on && seq_playing() && seq_chain_entered() && i == (int)seq_cur_chain_idx());
            nb[0] = (char)('A' + ch->chain[i]); nb[1] = 0;
            if (is_cur) g_rect(x, y, 23.0f, 15.0f, 0.22f);
            draw_box(x, y, 23.0f, 15.0f, (is_cur || is_play) ? 2.0f : 1.0f,
                     !ch->chain_on ? 0.30f : ((is_cur || is_play) ? 1.0f : 0.52f));
            g_text(x + 11.5f, y + 3.0f, nb, 8.5f, 1.3f, ch->chain_on ? 0.98f : 0.42f, 1);
        }
    }
    draw_fit(120.0f, 175.0f, ch->chain_on ? "W1-4 ADD  W5 UNDO  W6 CLR  W7 RND" : "W1-4 PICK  OCT-/+ COPY/PASTE", 8.2f, 228.0f, 0.62f, 1);
    if (ch->chain_len > 0) {
        p = u_puti(s0, (int)cur_slot + 1);
        p = u_puts(p, "/");
        u_puti(p, (int)ch->chain_len);
    } else {
        u_puts(s0, "--");
    }
    s1[0] = (char)('A' + ((ch->chain_on && ch->chain_len > 0 ? ch->chain[cur_slot] : v->pat) & 3u));
    s1[1] = 0;
    {
        uint8_t r = (ch->chain_len > 0 && ch->chain_rep[cur_slot]) ? ch->chain_rep[cur_slot] : 1u;
        s2[0] = (char)('0' + r); s2[1] = 'X'; s2[2] = 0;
    }
    u_puts(s3, ch->chain_on ? "CHN" : "SNGL");
    draw_strip4("SLOT", s0, "PAT", s1, "REP", s2, "MODE", s3);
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
        uisq.euc_steps = e->steps ? e->steps : 16;
        uisq.euc_pulses = e->pulses ? e->pulses : 1;
        if (uisq.euc_pulses > uisq.euc_steps) uisq.euc_pulses = uisq.euc_steps;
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

/* HOLD_CLEAR_MS / HOLD_CLEAR_ALL_MS defined above near rec_hold_ms */

static uint8_t picked;                  /* a pattern other than the playing one was tapped: it stays shown */
static uint8_t full_seen;               /* seq_full_count() last said */
/* away declared above */
static uint8_t page_down;               /* a page button is down: btn + 1. It opens on the way up (FX: unless it punched) */

static uint8_t chain_tap;      /* SEQ went down on the chain screen and no key has been used since */
static uint8_t chain_keys;     /* keys tapped in this hold of SEQ: the first starts the chain again */

static uint8_t want_chain;     /* SEQ went down off the patterns screen: a single tap goes there */
static uint8_t page_picked;    /* OCT- / OCT+ chose the page while playing: it stays put */
/* edit_down declared above */

/* Step keys held on the grid (a bit a white key, the steps of hold_page on hold_trk). A held step takes the knobs as
 * locks; a tap of one that was there takes it out, on the way up */
static uint16_t held_keys, held_fresh, held_used;
static uint8_t hold_page, hold_trk, hold_pat;
static uint32_t held_ms[16];
#define STEP_TAP_MS 600u       /* held longer than this, it is a look at the step: nothing is taken out */
/* LIVE REC: knobs being turned are written into the steps as they pass, a little while after the last turn */
#define LIVE_TTL 6u            /* frames (~100 ms: catches slow-frame gaps without dragging across the bar) */
static int held_here(void);
static void held_drop(void);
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
    armed = page_picked = edit_down = take_undone = away_seq_hold = 0;
    held_keys = held_fresh = held_used = 0;
    undo_tag = 0;
    clip.kind = 0;
    song_slot = song_ask = song_want = song_saving_vis = song_save_down = 0;
    song_save_frac = 0.0f;
    song_hold = -1; song_load_arm = -1; song_hold_done = 0; song_hold_frac = 0.0f;
    live_knobs = live_ttl = 0;
    uisq.hold_step = 0xFFu;
    int i;
    for (i = 0; i < SQ_NHELD; i++)
        sq_held[i].key = 0;
    chain_tap = chain_keys = 0;
    chain_cur = chain_clr_arm = chain_rnd_valid = pat_clip_valid = 0;
    fx_sync_pat = 0xFFu; fx_base_valid = fx_redo_valid = fx_save_undo = fx_save_had = 0;
    rec_down = 0; rec_hold_ms = 0;
    rec_clear_arm = rec_clear_restored = rec_tapped = 0; rec_tap_ms = 0;
    trk_hold = -1; trk_hold_used = 0;
    bk_last_lane = 0xFFu; bk_last_trk = 0xFFu; bk_last_ms = 0; lane_flash_ms = 0;
    chain_add_key = -1; chain_add_done = 0; chain_add_ms = 0; chain_add_frac = 0.0f;
    bk_mute_idx = -1; bk_mute_fired = 0; bk_mute_ms = 0;
    len_hold_enc = len_hold_cnt = 0; len_hold_ms = 0;
    away = page_down = away_seq_hold = 0;
    side_from_home = tracks_from_home = songs_from_home = arp_down = 0;
    if (algo_prev_on)
        eng_post_sq(0, algo_prev_part, algo_prev_trk, algo_prev_note, 0);
    rec_clr_valid = algo_prev_on = 0;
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
    if (seq_playing()) {
        h1_toast("STOP FIRST");
        return;
    }
    if (save) {
        song_load_arm = -1;
        song_ask = 0;
        song_want = 1;                           /* (written by h1_song_poll, once it is quiet) */
        song_saving_vis = 1;
        song_save_ms = seq_now_ms;
        song_wait = 0;
        song_drawn = 0;
        return;
    }
    if (!full) {
        song_load_arm = -1;
        h1_toast("EMPTY SLOT");
        return;
    }
    song_ask = 0;
    if (seq_song_dirty() && song_load_arm != (int8_t)song_slot) {
        song_load_arm = (int8_t)song_slot;
        h1_toast("UNSAVED: HOLD 1S");
        return;
    }
    song_load_arm = -1;
    if (seq_song_load(song_slot)) {
        h1_toast("LOAD FAILED");
        return;
    }
    b[12] = (char)('1' + song_slot);
    h1_toast(b);
    uisq.pat = seq_chain_live()->start_pat;
    undo_tag = 0;
    fx_sync_pat = 0xFFu; fx_base_valid = fx_redo_valid = fx_save_undo = fx_save_had = 0;
    chain_cur = chain_clr_arm = chain_rnd_valid = pat_clip_valid = 0;
    ui_seq_pull_inst_vols();
}

SMALL static void algo_preview_stop(void)
{
    if (algo_prev_on) {
        eng_post_sq(0, algo_prev_part, algo_prev_trk, algo_prev_note, 0);
        algo_prev_on = 0;
    }
}

SMALL void ui_seq_sync_inst_vol(uint8_t inst, int vol)
{
    uint8_t p = seq_playing() ? seq_cur_pat() : uisq.pat;
    const SeqPat *lp = seq_live_pat(p);
    uint8_t lv = (uint8_t)iclamp(vol, 0, 100);
    int t, need = 0;
    for (t = 0; t < SQ_NTRK; t++)
        if (lp->trk[t].inst == inst && lp->trk[t].level != lv)
            need = 1;
    if (need) {
        SeqPat *ep = seq_edit_pat(p);
        for (t = 0; t < SQ_NTRK; t++)
            if (ep->trk[t].inst == inst)
                ep->trk[t].level = lv;
        seq_commit_pat(p);
    }
}

SMALL void ui_seq_pull_inst_vols(void)
{
    uint8_t p = seq_playing() ? seq_cur_pat() : uisq.pat;
    const SeqPat *lp = seq_live_pat(p);
    int t;
    for (t = 0; t < SQ_NTRK; t++)
        st.ip[lp->trk[t].inst].mix[IP_CUT] = (uint8_t)(100 - iclamp(lp->trk[t].level, 0, 100));
}

SMALL void ui_seq_edit_used(void)
{
    if (edit_down) edit_down = 2;
}

SMALL uint8_t ui_seq_pat(void)
{
    return seq_playing() ? seq_cur_pat() : uisq.pat;
}

SMALL void ui_seq_pat_fx_sync(void)
{
    uint8_t *m = eng_master_fx();
    uint8_t p;
    int i;
    if (!m) return;
    p = ui_seq_pat();
    if (p != fx_sync_pat || !fx_base_valid) {
        const SeqChain *ch = seq_chain_live();
        if (fx_base_valid && fx_sync_pat < SQ_NPAT && !(ch->pat_mfx_set >> fx_sync_pat & 1u))
            for (i = 0; i < 4; i++)
                fx_song[i] = m[i];               /* preserve unsaved pattern's live FX across switches */
        else if (!fx_base_valid)
            for (i = 0; i < 4; i++)
                fx_song[i] = m[i];
        fx_sync_pat = p;
        fx_redo_valid = fx_save_undo = fx_save_had = 0;
        if (ch->pat_mfx_set >> p & 1u) {
            for (i = 0; i < 4; i++)
                m[i] = fx_base[i] = ch->pat_mfx[p][i];
        } else {
            for (i = 0; i < 4; i++)
                m[i] = fx_base[i] = fx_song[i];
        }
        for (i = 0; i < 4; i++) {
            fx_mark[i] = fx_prev[i] = m[i];
            fx_turn_ms[i] = seq_now_ms - FX_PASS_MS;
        }
        fx_base_valid = 1;
        return;
    }
    for (i = 0; i < 4; i++) {                    /* every new knob turn moves its tick to where it stood before */
        if (m[i] == fx_prev[i])
            continue;
        if ((uint32_t)(seq_now_ms - fx_turn_ms[i]) >= FX_PASS_MS) {
            fx_mark[i] = fx_prev[i];
            if (!(seq_chain_live()->pat_mfx_set >> p & 1u))
                fx_base[i] = fx_prev[i];         /* unsaved pattern: undo snaps back to the tick */
        }
        fx_turn_ms[i] = seq_now_ms;
        fx_prev[i] = m[i];
    }
}

SMALL int ui_seq_pat_fx_base(int k)
{
    if (!fx_base_valid || k < 0 || k >= 4) return -1;
    return (int)fx_mark[k];
}

SMALL int ui_seq_pat_fx_dirty(void)
{
    uint8_t *m = eng_master_fx();
    int i;
    if (!m || !fx_base_valid) return 0;
    for (i = 0; i < 4; i++)
        if (m[i] != fx_base[i]) return 1;
    return 0;
}

SMALL void ui_seq_pat_fx_reload(void)
{
    uint8_t *m = eng_master_fx();
    int i;
    if (!m) return;
    if (!fx_base_valid) ui_seq_pat_fx_sync();
    if (ui_seq_pat_fx_dirty()) {
        for (i = 0; i < 4; i++) {
            fx_redo[i] = m[i];
            m[i] = fx_base[i];
            fx_mark[i] = fx_prev[i] = m[i];
            fx_turn_ms[i] = seq_now_ms - FX_PASS_MS;
        }
        fx_redo_valid = 1;
        fx_save_undo = 0;
        h1_toast("FX RELOADED");
    } else if (fx_redo_valid && fx_save_undo) {
        uint8_t p = ui_seq_pat();
        SeqChain *ch = seq_chain_work();
        if (fx_save_had) {
            for (i = 0; i < 4; i++) {
                ch->pat_mfx[p][i] = m[i] = fx_base[i] = fx_mark[i] = fx_prev[i] = fx_redo[i];
                fx_turn_ms[i] = seq_now_ms - FX_PASS_MS;
            }
            ch->pat_mfx_set |= (uint8_t)(1u << p);
        } else {
            ch->pat_mfx_set &= (uint8_t)~(1u << p);
            for (i = 0; i < 4; i++) {
                fx_song[i] = m[i] = fx_base[i] = fx_mark[i] = fx_prev[i] = fx_redo[i];
                fx_turn_ms[i] = seq_now_ms - FX_PASS_MS;
            }
        }
        seq_chain_commit();
        fx_redo_valid = fx_save_undo = fx_save_had = 0;
        h1_toast("FX SAVE UNDONE");
    } else if (fx_redo_valid) {
        for (i = 0; i < 4; i++) {
            m[i] = fx_redo[i];
            fx_mark[i] = fx_prev[i] = m[i];
            fx_turn_ms[i] = seq_now_ms - FX_PASS_MS;
        }
        fx_redo_valid = 0;
        h1_toast("FX REDONE");
    } else {
        h1_toast("FX CLEAN");
    }
}

SMALL void ui_seq_pat_fx_save(void)
{
    uint8_t *m = eng_master_fx();
    SeqChain *ch;
    uint8_t p;
    char tb[22];
    int i, had;
    if (!m) return;
    p = ui_seq_pat();
    ch = seq_chain_work();
    had = (ch->pat_mfx_set >> p & 1u) != 0;
    for (i = 0; i < 4; i++)
        fx_redo[i] = had ? ch->pat_mfx[p][i] : fx_song[i]; /* stash prior saved snapshot or unsaved default */
    fx_save_had = (uint8_t)had;
    fx_save_undo = 1;
    fx_redo_valid = 1;
    for (i = 0; i < 4; i++) {
        ch->pat_mfx[p][i] = fx_base[i] = fx_mark[i] = fx_prev[i] = m[i];
        fx_turn_ms[i] = seq_now_ms - FX_PASS_MS;
    }
    ch->pat_mfx_set |= (uint8_t)(1u << p);
    fx_base_valid = 1;
    seq_chain_commit();
    u_puts(tb, "PATTERN A FX SAVED");
    tb[8] = (char)('A' + (p & 3u));
    h1_toast(tb);
}

SMALL static void update_play_step(void)
{
    const SeqPat *pat = seq_live_pat(uisq.pat);
    if (seq_playing()) {
        const SeqTrack *tr = &pat->trk[uisq.trk];
        uint32_t stt = seq_speed_ticks(tr->speed);
        uint32_t len = tr->len ? tr->len : 16u;
        uint32_t tpos = seq_pat_tick() % (len * stt);
        if (!picked)
            uisq.pat = seq_cur_pat();
        else if (uisq.pat == seq_cur_pat())
            picked = 0;
        uisq.play_step = uisq.pat == seq_cur_pat() ? (uint8_t)(tpos / stt) : 0xFFu;
        if ((uisq.mode == UISQ_GRID || away) && uisq.play_step != 0xFFu && !page_picked)
            uisq.page = uisq.play_step >> 4;     /* (the grid and away playhead LEDs follow the playhead) */
    } else {
        if (uisq.play_step != 0xFFu) {
            if (!page_picked)
                uisq.page = 0;                   /* stopped edge: return cleanly to bar 1 instead of stranding on page 2 */
            page_picked = 0;
        }
        picked = 0;
        uisq.play_step = 0xFFu;
    }
}

SMALL void ui_seq_idle_tick(uint32_t now_ms)
{
    seq_now_ms = now_ms;
    ui_seq_pat_fx_sync();
    if (uisq.mode != UISQ_NONE && away)
        update_play_step();                      /* keep away playhead LED (PG_FX etc.) live every frame */
    if (algo_prev_on && (uint32_t)(now_ms - algo_prev_ms) >= 70u)
        algo_preview_stop();
}

SMALL void ui_seq_tick(uint32_t now_ms)
{
    seq_now_ms = now_ms;
    ui_seq_pat_fx_sync();
    if (edit_down == 1 && !away && uisq.mode == UISQ_GRID && !held_here() && uisq.rec_mode != 2 &&
        (uint32_t)(now_ms - edit_down_ms) >= (seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum ? 380u : 220u))
        edit_down = 2;
    if (algo_prev_on && now_ms - algo_prev_ms >= 70u)
        algo_preview_stop();
    if (arp_down && !fill_down && now_ms - arp_down_ms >= FILL_GATE_MS) {
        fill_down = 1;
        seq_set_fill(1);
    }
    if (uisq.mode != UISQ_TRACKS || away) {
        bk_mute_idx = -1;
        bk_mute_fired = 0;
    } else if (bk_mute_idx >= 0 && !bk_mute_fired && now_ms - bk_mute_ms >= BK_MUTE_MS &&
               seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum) {
        uint8_t ln = BK_LANE[bk_mute_idx];
        SeqPat *pat = seq_edit_pat(uisq.pat);
        char mb[20], *mp;
        int muted;
        bk_mute_fired = 1;
        undo_mark(0);
        pat->trk[uisq.trk].lmute[ln >> 3] ^= (uint8_t)(1u << (ln & 7u));
        muted = (SEQ_LMUTE(&pat->trk[uisq.trk]) >> ln & 1u) != 0;
        seq_commit_pat(uisq.pat);
        mp = u_puts(mb, ui_seq_lane_full(ln));
        u_puts(mp, muted ? " MUTED" : " ON");
        h1_toast(mb);
    }
    if (uisq.mode != UISQ_CHAIN || away) {
        chain_add_key = -1;
        chain_add_done = 0;
        chain_add_frac = 0.0f;
    } else if (chain_add_key >= 0 && !chain_add_done) {
        uint32_t dt = now_ms >= chain_add_ms ? (now_ms - chain_add_ms) : 0u;
        chain_add_frac = dt >= CHAIN_ADD_GATE_MS
            ? clampf((f32)(dt - CHAIN_ADD_GATE_MS) * (1.0f / (f32)(CHAIN_ADD_HOLD_MS - CHAIN_ADD_GATE_MS)), 0.0f, 1.0f)
            : 0.0f;
        if (dt >= CHAIN_ADD_HOLD_MS) {
            SeqChain *ch = seq_chain_work();
            chain_add_done = 1;
            chain_add_frac = 0.0f;
            chain_rnd_valid = 0;
            if (ch->chain_len < SQ_NCHAIN) {
                char ab[14] = "ADDED PAT A";
                seq_chain_push(ch, (uint8_t)chain_add_key);
                chain_cur = (uint8_t)(ch->chain_len - 1u);
                uisq.pat = (uint8_t)chain_add_key;
                seq_queue(SQ_NPAT);
                seq_chain_commit();
                ab[10] = (char)('A' + (chain_add_key & 3));
                h1_toast(ab);
            } else {
                h1_toast("CHAIN FULL");
            }
        }
    }
    if (uisq.mode != UISQ_SONG || away) {
        song_hold = -1;
        song_load_arm = -1;
        song_hold_done = 0;
        song_hold_frac = 0.0f;
        song_save_down = 0;
        song_save_frac = 0.0f;
        return;
    }
    if (song_save_down == 1) {
        uint32_t dt = now_ms - song_save_down_ms;
        song_save_frac = dt >= SONG_SAVE_GATE_MS
            ? clampf((f32)(dt - SONG_SAVE_GATE_MS) * (1.0f / (f32)(SONG_SAVE_HOLD_MS - SONG_SAVE_GATE_MS)), 0.0f, 1.0f)
            : 0.0f;
        if (dt >= SONG_SAVE_HOLD_MS) {
            song_save_down = 2;
            song_save_frac = 0.0f;
            song_do(1);
        }
    }
    if (song_hold >= 0 && !song_hold_done) {
        uint32_t need = (song_load_arm == song_hold && seq_song_dirty()) ? SONG_LOAD_CONFIRM_MS : SONG_LOAD_MS;
        uint32_t dt = now_ms - song_hold_ms;
        song_hold_frac = dt >= SONG_LOAD_GATE_MS
            ? (f32)(dt - SONG_LOAD_GATE_MS) * (1.0f / (f32)(need - SONG_LOAD_GATE_MS))
            : 0.0f;
        if (dt >= need) {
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
    int rc;
    if (!song_want)
        return;
    if (seq_playing()) {
        song_want = song_saving_vis = 0;
        h1_toast("NOT SAVED");
        return;
    }
    if (song_drawn < 2u && ++song_wait < 4u)     /* ensure Zone 2 SAVING... progress bar paints onto LCD first */
        return;
    if (!quiet && ++song_wait < 120u)            /* (a tail still ringing: 2 s at most) */
        return;
    song_want = 0;
    b[11] = (char)('1' + song_slot);
    rc = seq_song_save(song_slot);
    song_saving_vis = 0;
    h1_toast(rc ? "SAVE FAILED" : b);
    song_look();
}

SMALL int ui_seq_saving(void)
{
    if (song_saving_vis && !song_want && (uint32_t)(seq_now_ms - song_save_ms) >= SONG_SAVE_VIS_MS)
        song_saving_vis = 0;
    return uisq.mode == UISQ_SONG && !away && (song_want || song_saving_vis);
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
    held_drop();
    if (uisq.mode == UISQ_GRID) {
        uisq.mode = UISQ_EUCLID;
        load_euc_preview();
    } else if (uisq.mode == UISQ_EUCLID) {
        uisq.mode = UISQ_CHAIN;
    } else {
        uisq.mode = UISQ_GRID;
    }
}
SMALL void ui_seq_leave(void) { away = 1; away_seq_hold = 0; algo_preview_stop(); held_keys = held_fresh = held_used = 0; trk_hold = -1; trk_hold_used = 0; bk_mute_idx = -1; bk_mute_fired = 0; len_hold_cnt = 0; song_hold = -1; song_load_arm = -1; song_hold_frac = 0.0f; }
SMALL void ui_seq_open_side(int from_home)
{
    away = 0;
    held_drop();
    uisq.mode = UISQ_SIDE;
    side_from_home = (uint8_t)(from_home ? 1 : 0);
    tracks_from_home = songs_from_home = 0;
}
SMALL void ui_seq_cancel_side_home(void)
{
    if (uisq.mode == UISQ_SIDE && side_from_home) {
        uisq.mode = UISQ_NONE;
        side_from_home = 0;
    }
}
SMALL void ui_seq_open_tracks(int from_home)
{
    if (from_home && uisq.mode == UISQ_NONE)
        ui_seq_pick(st.inst);
    away = 0;
    held_drop();
    uisq.mode = UISQ_TRACKS;
    tracks_from_home = (uint8_t)(from_home ? 1 : 0);
    side_from_home = songs_from_home = 0;
}
SMALL void ui_seq_open_songs(int from_home)
{
    away = 0;
    want_chain = 0;
    held_drop();
    uisq.mode = UISQ_SONG;
    song_ask = 0;
    song_save_down = 0;
    song_save_frac = 0.0f;
    song_load_arm = -1;
    rec_down = 0;
    rec_hold_ms = 0;
    song_look();
    songs_from_home = (uint8_t)(from_home ? 1 : 0);
    side_from_home = tracks_from_home = 0;
}
SMALL int ui_seq_songs_from_home(void) { return uisq.mode == UISQ_SONG && songs_from_home; }
SMALL void ui_seq_step_track(int d)
{
    uint8_t tl, max_pg;
    if (!d) return;
    uisq.trk = (uint8_t)iclamp((int)uisq.trk + d, 0, SQ_NTRK - 1);
    page_picked = 0;
    tl = seq_live_pat(uisq.pat)->trk[uisq.trk].len;
    max_pg = (uint8_t)((tl > 0u ? tl - 1u : 0u) >> 4);
    if (tl > 0u && uisq.step >= tl) uisq.step = (uint8_t)(tl - 1u);
    if (uisq.page > max_pg) uisq.page = max_pg;
    if (uisq.mode == UISQ_EUCLID) load_euc_preview();
}
SMALL void ui_seq_return(void) { away = 0; }
SMALL uint8_t ui_seq_trk(void) { return uisq.trk; }
SMALL uint8_t ui_seq_lane(void) { return uisq.lane; }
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
int ui_seq_note_held(int part, int trk, int note)
{
    int h;
    for (h = 0; h < SQ_NHELD; h++)
        if (sq_held[h].key && sq_held[h].part == (uint8_t)part &&
            sq_held[h].trk == (uint8_t)trk && sq_held[h].note == (uint8_t)note)
            return 1;
    return 0;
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
        int h;
        for (h = 0; h < SQ_NHELD; h++)
            if (sq_held[h].key && sq_held[h].step != 0xFFu) {
                SeqPat *ep = seq_edit_pat(sq_held[h].pat);
                uint8_t trk = sq_held[h].trk;
                if (!ep->trk[trk].is_drum && seq_step_get(ep, trk, sq_held[h].step)) {
                    uint32_t q = seq_speed_ticks(ep->trk[trk].speed) / 4u;
                    int len = iclamp((int)((seq_master_tick() - sq_held[h].tick + q / 2u) / q), 1, 64);
                    SeqStep *stp = seq_step_get_mut(ep, trk, sq_held[h].step);
                    if (stp && (sq_held[h].fresh || len > stp->len) && stp->len != (uint8_t)len) {
                        stp->len = (uint8_t)len;
                        seq_commit_pat(sq_held[h].pat);
                    }
                }
            }
    }
    update_play_step();
    {
        const SeqTrack *ctr = &seq_live_pat(uisq.pat)->trk[uisq.trk < SQ_NTRK ? uisq.trk : 0];
        uint8_t max_pg = (uint8_t)((ctr->len > 0u ? ctr->len - 1u : 0u) >> 4);
        if (uisq.page > max_pg)
            uisq.page = max_pg;                  /* never strand a 16-step track on page 2+ */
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
        const SeqTrack *htr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
        int live_synth = !htr->is_drum && uisq.rec_mode == 0;
        int i;
        for (i = 15; i >= 0; i--)
            if ((held_keys >> i & 1u) &&
                ((held_used >> i & 1u) || (!live_synth && (seq_now_ms - held_ms[i] >= 650u))))
                uisq.hold_step = (uint8_t)(hold_page * 16u + (uint8_t)i);
    }
    eng_view_pat(uisq.pat);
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
        int exists = seq_step_get(pat, uisq.trk, s) != 0;
        if (exists || (pat->step_used < SQ_NACTIVE - 8u && pat->lock_used < SQ_NLOCKS - 12u)) {
            for (k = 0; k < 4; k++)
                if (live_knobs >> k & 1u)
                    put_lock(pat, uisq.trk, s, k, live_val[k]);
        }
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
    rec_clr_valid = 0;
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
    rec_clr_valid = 0;
    take_undone = uisq.rec_mode == 2;
    if (p < 0 || !seq_undo_pop((uint8_t)p)) {
        h1_toast("NOTHING TO UNDO");
        return;
    }
    {
        char b[16];
        u_puts(b, "UNDONE PAT A");
        b[11] = (char)('A' + (p & 3));
        h1_toast(b);
    }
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
        if (!(cur->flags & SQF_NOTE)) {              /* lock-only orphan step: clear it when clearing a lane */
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

SMALL static void rec_clear(void);
SMALL void ui_seq_hold(uint32_t ms)
{
    if (!rec_clear_arm || rec_down != 1)
        return;
    if (uisq.mode != UISQ_GRID && uisq.mode != UISQ_TRIG && uisq.mode != UISQ_SOUND &&
        uisq.mode != UISQ_TRACKS && uisq.mode != UISQ_CHAIN && uisq.mode != UISQ_SONG)
        return;
    rec_hold_ms = ms;
    if (ms >= REC_BAR_GATE_MS && !rec_clear_restored) {
        uisq.rec_mode = rec_prev_mode;
        rec_clear_restored = 1;
    }
    if (ms >= HOLD_CLEAR_ALL_MS) {
        rec_clear();
        rec_down = 5;                            /* already cleared: letting go is a no-op */
        rec_clear_arm = 0;
        rec_hold_ms = 0;
        rec_tapped = 0;
    }
}

/* Double-tap-and-hold REC reached 2.0 s */
SMALL static void rec_clear(void)
{
    SeqPat *pat = seq_edit_pat(uisq.pat);
    const SeqTrack *tr = &pat->trk[uisq.trk];
    int all = !tr->is_drum || uisq.mode == UISQ_TRACKS;
    char b[24], w[8];
    if (uisq.mode == UISQ_SONG) {                /* SONGS: 2x tap+hold 2s REC -> clean NEW SONG (mfx 0, all inst vols 100%) & jump straight to T1 GRID */
        int i;
        eng_post(EV_PANIC, 0);
        seq_play(0);
        seq_init();
        ui_seq_init();
        for (i = 0; i < NINST; i++)
            st.ip[i].mix[IP_CUT] = 0;            /* restore all HOME instrument volumes to 100% so synths never launch silent */
        h1_state_touch();
        eng_master_open(1);
        {
            uint8_t *m = eng_master_fx();
            if (m) { m[0] = 0; m[1] = 3; m[2] = 0; m[3] = 50; }
        }
        eng_sc_drum_fx_set(1);
        uisq.mode = UISQ_GRID;
        uisq.trk = 0;
        uisq.pat = 0;
        songs_from_home = 0;
        song_ask = 0;
        h1_toast("NEW SONG");
        return;
    }
    if (uisq.mode == UISQ_CHAIN) {               /* PATTERNS: clear all 8 tracks of picked pattern (REC+EDIT undoes) */
        int t;
        seq_undo_push(uisq.pat);
        for (t = 0; t < SQ_NTRK; t++)
            clear_notes(pat, (uint8_t)t, -1);
        seq_commit_pat(uisq.pat);
        u_puts(b, "PAT A CLEARED");
        b[4] = (char)('A' + uisq.pat);
        h1_toast(b);
        return;
    }
    rec_what(w, tr, uisq.trk, uisq.lane, all);
    seq_undo_push(uisq.pat);
    clear_notes(pat, uisq.trk, all ? -1 : uisq.lane);
    u_puts(u_puts(b, w), " CLEARED");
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
    rec_hold_ms = 0;
    rec_clear_arm = rec_clear_restored = rec_tapped = 0;
    seq_set_fill(0);
    away = page_down = away_seq_hold = 0;
    chain_tap = 0;
    side_from_home = tracks_from_home = songs_from_home = arp_down = 0;
    rec_clr_valid = 0;
    algo_preview_stop();
}

SMALL int ui_seq_button(int btn, int down, uint32_t btn_held)
{
    if (down && btn != H1_BTN_EDIT && btn != H1_BTN_FX && edit_down)
        edit_down = 2;
    if (down && btn != H1_BTN_REC)
        rec_tapped = 0;
    if (down && btn != H1_BTN_REC && btn != H1_BTN_PLAY && btn != H1_BTN_EDIT &&
        (rec_clear_arm || (rec_down == 1 && uisq.mode == UISQ_EUCLID))) {
        rec_down = 0;
        rec_clear_arm = rec_clear_restored = 0;
        rec_hold_ms = 0;                         /* another button while REC is held: nothing is cleared/applied */
    }
    if (btn == H1_BTN_SEQ) {
        if (down) chain_keys = 0, want_chain = !away;
    }
    /* Global entry combo (active from ANY screen; the way in and out is a double tap of SEQ: ui_seq_toggle) */
    if (down && btn == H1_BTN_ARP && (btn_held & (1u << H1_BTN_SEQ))) {
        uisq.mode = (uisq.mode == UISQ_EUCLID) ? UISQ_GRID : UISQ_EUCLID;
        if (uisq.mode == UISQ_EUCLID) load_euc_preview();
        return 1;
    }
    /* FILL: ARP held >= 180 ms in the sequencer (quick tap opens ARP page cleanly without a FILL glitch) */
    if (btn == H1_BTN_ARP) {
        if (!down) {
            arp_down = 0;
            if (fill_down) {
                fill_down = 0;
                seq_set_fill(0);
            }
        } else if (uisq.mode != UISQ_NONE && !(btn_held & (1u << H1_BTN_SEQ))) {
            arp_down = 1;
            arp_down_ms = seq_now_ms;
        }
    }
    if (!down && btn == H1_BTN_FX && sq_punch_held) {
        sq_punch_held = 0;
        eng_punch_set(0);
    }
    if (!down && btn == H1_BTN_REC && rec_down) {    /* on the way up: EUCLID apply, clean quick tap (<350 ms), or cancelled/completed clear */
        if (rec_down == 1 && uisq.mode == UISQ_EUCLID) {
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
            rec_tapped = 0;
        } else if (rec_down == 1 && !rec_clear_restored && uisq.mode != UISQ_NONE && !away &&
            (seq_now_ms < rec_down_ms || (uint32_t)(seq_now_ms - rec_down_ms) < 350u)) {
            if (uisq.mode == UISQ_SONG) {
                rec_tapped = 1;
                rec_tap_ms = seq_now_ms;
            } else {
                rec_prev_mode = uisq.rec_mode;
                uisq.rec_mode = uisq.rec_mode ? 0 : 1;   /* any REC mode (STEP or LIVE) turns OFF on a single REC tap */
                armed = live_knobs = live_ttl = 0;
                held_drop();
                rec_tapped = 1;
                rec_tap_ms = seq_now_ms;
            }
        } else {
            rec_tapped = 0;
        }
        rec_down = 0; rec_clear_arm = rec_clear_restored = 0; rec_hold_ms = 0;
    }
    if (!down && btn == H1_BTN_EDIT && uisq.mode == UISQ_NONE) edit_down = 0;
    if (uisq.mode == UISQ_NONE) return 0;

    if (!down) {
        if (btn == H1_BTN_SEQ && away && away_seq_hold) {
            int clean = (away_seq_hold == 1);
            away_seq_hold = 0;
            if (clean) {
                away = 0; want_chain = 0;
                uisq.mode = UISQ_GRID;
            }
            return 1;
        }
        if (btn == H1_BTN_SAVE && uisq.mode == UISQ_SONG && !away && song_save_down) {
            int early = (song_save_down == 1);
            uint32_t held_dt = seq_now_ms >= song_save_down_ms ? (seq_now_ms - song_save_down_ms) : 0u;
            song_save_down = 0;
            song_save_frac = 0.0f;
            if (early) {
                song_ask = held_dt < 250u ? 1u : 0u;
                h1_toast(held_dt < 250u ? "HOLD SAVE 3S" : "SAVE CANCELLED");
            }
        }
        if (btn == H1_BTN_EDIT) {
            if (edit_down == 1 && away && ui_page() == PG_FX) {
                away = 0; want_chain = 0; edit_down = 0;
                held_drop();
                uisq.mode = UISQ_GRID;
                return 1;
            }
            if (edit_down == 1 && !away) {
                held_drop();
                if (uisq.mode == UISQ_GRID) {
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
                } else if (uisq.mode == UISQ_EUCLID) {
                    uisq.mode = UISQ_GRID;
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
            if (uisq.mode == UISQ_SONG && songs_from_home) {
                uisq.mode = UISQ_NONE;
                songs_from_home = 0;
                return 3;                        /* opened SONGS from HOME: page buttons return to standalone pages */
            }
            return 2;
        }
        return 1;
    }
    if (btn == H1_BTN_EDIT && rec_down) {            /* REC held, EDIT: on PG_FX reload FX; else undo/redo */
        rec_down = 4;
        rec_clear_arm = rec_clear_restored = 0;
        rec_hold_ms = 0;
        if (away && ui_page() == PG_FX)
            ui_seq_pat_fx_reload();
        else
            undo();
        return 1;
    }
    if (btn == H1_BTN_FX && away && edit_down && ui_page() == PG_FX) {
        edit_down = 3;
        ui_seq_pat_fx_reload();                  /* EDIT + FX on PG_FX undoes/reloads Pattern FX */
        return 1;
    }
    if (btn == H1_BTN_FX && !away && edit_down && uisq.mode == UISQ_GRID) {
        SeqPat *pat = seq_edit_pat(uisq.pat);
        const SeqTrack *tr = &pat->trk[uisq.trk];
        uint8_t tgt = (uint8_t)(uisq.trk * 16u + (tr->is_drum ? uisq.lane : 12u));
        char b[24], w[8];
        edit_down = 3;                           /* consumed combo: never flash bottom LENGTH+SPEED strip */
        rec_what(w, tr, uisq.trk, uisq.lane, !tr->is_drum);
        if (rec_clr_valid && rec_clr_pat == uisq.pat && rec_clr_kind == 3u && rec_clr_target == tgt &&
            rec_clr_gen == seq_edit_gen() &&
            seq_undo_pat() == (int)uisq.pat && seq_undo_pop(uisq.pat)) {
            undo_tag = 0;
            rec_clr_valid = 0;
            u_puts(u_puts(b, w), " RESTORED");
        } else {
            seq_undo_push(uisq.pat);
            undo_tag = 0;
            seq_sound_clear(pat, uisq.trk, tr->is_drum ? uisq.lane : -1);
            seq_commit_pat(uisq.pat);
            rec_clr_valid = 1; rec_clr_pat = uisq.pat; rec_clr_kind = 3u; rec_clr_target = tgt;
            rec_clr_gen = seq_edit_gen();
            u_puts(u_puts(b, w), " SOUND RESET");
        }
        h1_toast(b);
        return 1;
    }
    if (btn == H1_BTN_FX || btn == H1_BTN_ENV || btn == H1_BTN_LFO || btn == H1_BTN_GLO || btn == H1_BTN_ARP) {
        if (edit_down) edit_down = 3;            /* never let EDIT+FX on non-GRID screens trigger EDIT tap on release */
        page_down = (uint8_t)(btn + 1);
        return 1;
    }
    if (away) {                                      /* on a page: the transport stays the sequencer's */
        if (btn == H1_BTN_SEQ) {
            if (ui_page() == PG_FX) {
                away_seq_hold = 1;                   /* defer GRID return to clean release so Hold SEQ + W1..W4 picks pattern */
                return 1;
            }
            away = 0;
            want_chain = 0;                          /* (back to GRID, not on to PATTERNS) */
            uisq.mode = UISQ_GRID;
            return 1;
        }
        if (btn == H1_BTN_SEL) {
            away = 0;
            want_chain = 0;
            if (ui_page() == PG_KEYS)                /* 3-state SEL loop: GRID -> TRACKS -> KEYS -> GRID */
                uisq.mode = UISQ_GRID;
            else                                     /* from FX/ENV/LFO/ARP/GLO: SEL still opens TRACKS */
                uisq.mode = UISQ_TRACKS;
            return 1;
        }
        if (btn == H1_BTN_PLAY) {
            if (btn_held & (1u << H1_BTN_REC)) {
                away = 0;
            } else {
                if (seq_playing() && uisq.rec_mode == 2)
                    uisq.rec_mode = 0;
                armed = live_knobs = live_ttl = 0;
                if (!seq_playing()) page_picked = 0;
                seq_play(!seq_playing());
                return 1;
            }
        } else {
            if (btn == H1_BTN_REC) {
                if (ui_page() == PG_FX) {
                    rec_down = 1;
                    rec_down_ms = seq_now_ms;
                    rec_clear_arm = rec_clear_restored = 0;
                }
                return 1;
            }
            if (btn == H1_BTN_SAVE && ui_page() == PG_FX)
                return 0;                            /* PG_FX handles Hold SAVE 2 s (Pat FX) vs quick tap (SONGS) */
            if (btn == H1_BTN_SAVE && !ui_reset_armed()) {
                ui_seq_open_songs(0);
                return 1;
            }
            if (btn == H1_BTN_EDIT) {
                if (ui_page() == PG_FX) {
                    edit_down = 1;               /* allow EDIT+FX undo on PG_FX; clean release returns to GRID */
                    edit_down_ms = seq_now_ms;
                    return 1;
                }
                away = 0; want_chain = 0; edit_down = 0;
                held_drop();
                uisq.mode = UISQ_GRID;
                return 1;
            }
            if (btn == H1_BTN_HOME) { away = 0; uisq.mode = UISQ_GRID; return 1; }
            return 0;
        }
    }
    if (btn == H1_BTN_SAVE) {
        if (uisq.mode == UISQ_SONG) {
            if (!song_want) {
                if (seq_playing()) {
                    h1_toast("STOP FIRST");
                } else {                         /* 1-step hold SAVE 3 s directly (quick tap <250 ms reminds HOLD SAVE 3S) */
                    song_ask = 1;
                    song_load_arm = -1;
                    song_save_down = 1;
                    song_save_down_ms = seq_now_ms;
                    song_save_frac = 0.0f;
                }
            }
        } else {
            ui_seq_open_songs(tracks_from_home || side_from_home);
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
        if (uisq.mode == UISQ_SONG && songs_from_home) {
            songs_from_home = 0;
            uisq.mode = UISQ_NONE;
            return 1;
        }
        if (uisq.mode != UISQ_GRID) { held_drop(); uisq.mode = UISQ_GRID; return 1; }   /* back to the grid */
        uisq.mode = UISQ_NONE;                       /* (from the grid: out) */
        held_drop();
        arp_down = fill_down = 0;
        seq_set_fill(0);
        uisq.rec_mode = armed = rec_down = 0;
        rec_hold_ms = 0;
        return 1;
    }
    if (btn == H1_BTN_PLAY) {
        if (btn_held & (1u << H1_BTN_REC)) {
            rec_down = 0; rec_clear_arm = rec_clear_restored = rec_tapped = 0; rec_hold_ms = 0;
            uisq.rec_mode = (uisq.rec_mode == 2) ? 0 : 2;
            if (uisq.rec_mode == 2) {
                uisq.mode = UISQ_GRID;
                seq_undo_push(uisq.pat);             /* (the whole take is one undo) */
                take_undone = 0;
                armed = (uint8_t)(!seq_playing());   /* paused -> arm for first note; running -> continue live */
            } else {
                armed = 0;
            }
        } else if (!seq_playing() && armed && uisq.rec_mode == 2) {
            armed = 0;                               /* ON PLAY mode (or manual PLAY while armed): launch LIVE REC */
            page_picked = 0;
            seq_play(1);
        } else {
            if (seq_playing() && uisq.rec_mode == 2)
                uisq.rec_mode = 0;                   /* (stopping a take ends it: REC is off, not left writing steps) */
            armed = live_knobs = live_ttl = 0;
            if (!seq_playing()) page_picked = 0;
            seq_play(!seq_playing());
        }
        return 1;
    }
    if (btn == H1_BTN_REC) {
        if (uisq.mode == UISQ_EUCLID) {
            rec_down = 1;
            rec_down_ms = seq_now_ms;
            rec_clear_arm = rec_clear_restored = 0;
            rec_hold_ms = 0;
        } else if (uisq.mode == UISQ_SONG) {
            rec_down = 1;
            rec_down_ms = seq_now_ms;
            rec_clear_arm = (uint8_t)(rec_tapped && (seq_now_ms - rec_tap_ms) <= REC_DTAP_MS);
            rec_clear_restored = rec_clear_arm;
            rec_hold_ms = 0;
            if (rec_clear_arm) rec_tapped = 0;
        } else {
            int clearable = (uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRIG ||
                             uisq.mode == UISQ_TRACKS || uisq.mode == UISQ_CHAIN);
            rec_down = 1;
            rec_down_ms = seq_now_ms;
            rec_clear_arm = (uint8_t)(clearable && rec_tapped && (seq_now_ms - rec_tap_ms) <= REC_DTAP_MS);
            rec_clear_restored = 0;
            rec_hold_ms = 0;
            if (rec_clear_arm) rec_tapped = 0;
        }
        return 1;
    }
    if (btn == H1_BTN_SEL) {
        held_drop();
        if (uisq.mode == UISQ_TRACKS) {
            if (tracks_from_home) {
                tracks_from_home = 0;
                uisq.mode = UISQ_NONE;
                return 4;                        /* HOME -> SEL -> TRACKS -> SEL -> KEYS */
            }
            return 5;                            /* GRID -> SEL -> TRACKS -> SEL -> KEYS -> SEL -> GRID */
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
    if ((btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) && uisq.mode == UISQ_CHAIN) {
        char tb[16];
        if (btn == H1_BTN_OCTDN) {
            pat_clip_valid = 1;
            pat_clip_src = uisq.pat;
            u_puts(tb, "PAT A COPIED");
            tb[4] = (char)('A' + (uisq.pat & 3u));
            h1_toast(tb);
        } else if (!pat_clip_valid) {
            h1_toast("NOTHING COPIED");
        } else if (pat_clip_src == uisq.pat) {
            h1_toast("PICK ANOTHER");
        } else {
            seq_undo_push(uisq.pat);
            undo_tag = 0;
            seq_copy_pat(seq_edit_pat(uisq.pat), seq_live_pat(pat_clip_src));
            seq_commit_pat(uisq.pat);
            u_puts(tb, "A PASTED TO A");
            tb[0] = (char)('A' + (pat_clip_src & 3u));
            tb[12] = (char)('A' + (uisq.pat & 3u));
            h1_toast(tb);
        }
        return 1;
    }
    if (btn == H1_BTN_OCTDN || btn == H1_BTN_OCTUP) {
        const SeqTrack *tr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
        uint8_t max_pg = (uint8_t)((tr->len > 0u ? tr->len - 1u : 0u) >> 4);
        int seq_held = (btn_held & (1u << H1_BTN_SEQ)) != 0u;
        int can_page = tr->is_drum || seq_held || uisq.rec_mode == 1 || (uisq.rec_mode == 2 && !seq_playing());
        if (seq_held) want_chain = 0;
        if (max_pg == 0u) {
            if (seq_held || (uisq.mode == UISQ_GRID && tr->is_drum)) {
                h1_toast("LEN 16 - TURN K1");
                return 1;
            }
            return 0;                            /* <=16 steps synth: bare OCT shifts octave */
        }
        if (uisq.mode == UISQ_GRID && !can_page)
            return 0;                            /* synth GRID live play: bare OCT shifts octave; paused REC or SEQ+OCT pages bars */
        if (btn == H1_BTN_OCTDN && uisq.page > 0) uisq.page--;
        else if (btn == H1_BTN_OCTUP && uisq.page < max_pg) uisq.page++;
        if (seq_playing()) page_picked = 1;          /* only hold bar while playing; stopped OCT browsing auto-follows on PLAY */
        {
            char bb[12];
            bb[0] = 'B'; bb[1] = 'A'; bb[2] = 'R'; bb[3] = ' ';
            bb[4] = (char)('1' + uisq.page);
            bb[5] = '/';
            bb[6] = (char)('1' + max_pg);
            bb[7] = 0;
            h1_toast(bb);
        }
        return 1;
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
        } else {
            edit_down = 1;
            edit_down_ms = seq_now_ms;
        }
    }
    return 1;
}

/* The step whose time is nearest the playhead, on the selected track of the playing pattern; *ahead: it has
 * yet to fire on this pass */
SMALL static uint8_t nearest_step(const SeqPat *pat, uint8_t trk, int *ahead)
{
    const SeqTrack *tr = &pat->trk[trk];
    int32_t stt = (int32_t)seq_speed_ticks(tr->speed), len = tr->len ? (int32_t)tr->len : 16, loop = len * stt;
    int32_t pos = (int32_t)(seq_pat_tick() % (uint32_t)loop), best = loop, at = 0;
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
    rec_clr_valid = 0;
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
    if (down && edit_down && !(black_idx(key) >= 0 && seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum))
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
    if (!down || away || uisq.mode != UISQ_GRID || uisq.rec_mode == 1 ||
        (btn_held & (1u << H1_BTN_FX | 1u << H1_BTN_EDIT | 1u << H1_BTN_SEQ | 1u << H1_BTN_REC)))
        return 0;
    p = seq_playing() ? seq_cur_pat() : uisq.pat;
    tr = &seq_live_pat(p)->trk[uisq.trk];
    if (uisq.mode == UISQ_GRID && tr->is_drum && (uisq.rec_mode != 2 || white_idx(key) >= 0))
        return 0;                                    /* drum GRID: W1-16 toggle steps (disabled in LIVE REC); BK1-11 live-record drums */
    if (armed && !opt[OPT_RECSTART]) {               /* ON KEY: the take starts on this note (step 1); ON PLAY: practice freely until PLAY */
        armed = 0;
        seq_play(1);
        p = seq_cur_pat();
        tr = &seq_live_pat(p)->trk[uisq.trk];
    }
    if (tr->is_drum) {
        note = 60 + note % 12;                       /* (the pitch the pattern will play it at) */
        if (uisq.rec_mode == 2) {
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
        held_ms[white_idx(key)] = seq_now_ms;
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
    rec_clr_valid = 0;
    seq_commit_pat(uisq.pat);
}

/* Drum track black key: stopped = 1st tap picks & plays; playing = 1st tap picks silently, quick 2nd tap previews. */
SMALL static int lane_tap(int key, uint32_t ms)
{
    const SeqTrack *tr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
    uint8_t ln;
    int preview;
    if (!tr->is_drum)
        return 0;
    ln = BK_LANE[black_idx(key)];
    preview = !seq_playing() || (uisq.trk == bk_last_trk && ln == bk_last_lane && (ms - bk_last_ms) <= BK_PREVIEW_MS);
    uisq.lane = ln;
    bk_last_trk = uisq.trk;
    bk_last_lane = ln;
    bk_last_ms = ms;
    if (!away && uisq.mode == UISQ_GRID)
        lane_flash_ms = ms ? ms : 1u;
    if (preview)
        hand_note(key, seq_playing() ? seq_cur_pat() : uisq.pat, 60 + uisq.lane, 127);
    if (uisq.mode == UISQ_EUCLID)
        load_euc_preview();
    return 1;
}

SMALL int ui_seq_key(int key, int down, uint32_t btn_held, uint32_t ms)
{
    int wi = white_idx(key);
    if (down) rec_tapped = 0;
    /* Hold FX + white keys 1-4: live master Punch-In FX on ANY screen */
    if (wi >= 0 && wi < 4 && ((btn_held & (1u << H1_BTN_FX)) || (!down && (sq_punch_held >> wi & 1u)))) {
        if (down && page_down == H1_BTN_FX + 1) page_down = 0;   /* (held for the punch, not the page) */
        if (down) sq_punch_held |= (uint8_t)(1u << wi);
        else      sq_punch_held &= (uint8_t)~(1u << wi);
        eng_punch_set(sq_punch_held);
        return 1;
    }
    if (uisq.mode == UISQ_NONE) return 0;
    if (away) {                                      /* PG_FX over SEQ: SEQ+W1..W4 switches Pattern A..D directly */
        if (down && ui_page() == PG_FX && (btn_held & (1u << H1_BTN_SEQ)) && wi >= 0 && wi < SQ_NPAT) {
            SeqChain *ch = seq_chain_work();
            char pb[12] = "PATTERN A";
            want_chain = 0;
            away_seq_hold = 2;                       /* consumed: releasing SEQ stays on PG_FX */
            uisq.pat = (uint8_t)wi;
            if (!ch->chain_on) {
                ch->start_pat = (uint8_t)wi;
                if (seq_playing()) {
                    seq_queue((uint8_t)wi);
                    picked = (uint8_t)wi != seq_cur_pat();
                }
                seq_chain_commit();
            }
            ui_seq_pat_fx_sync();
            pb[8] = (char)('A' + wi);
            h1_toast(pb);
            return 1;
        }
        if (ui_page() == PG_FX && seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum && wi >= 0)
            return 1;
        return down && black_idx(key) >= 0 && !(btn_held & (1u << H1_BTN_REC)) && lane_tap(key, ms);
    }
    if (uisq.mode == UISQ_GRID && uisq.rec_mode == 2 && wi >= 0 && seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum)
        return 1;                                    /* drum LIVE REC: white keys silent (Elektron-style deferred to backlog) */
    if (down && (uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRIG || uisq.mode == UISQ_EUCLID) &&
        edit_down && black_idx(key) >= 0 &&
        seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum) {
        /* Elektron-style Quick Mute right on GRID/TRIG/EUCLID: Hold EDIT + tap BK1..BK11 toggles drum lane mute immediately */
        uint8_t ln = BK_LANE[black_idx(key)];
        SeqPat *pat = seq_edit_pat(uisq.pat);
        char mb[20], *mp;
        int muted;
        edit_down = 3;                           /* consumed combo: never flash bottom LENGTH+SPEED strip */
        uisq.lane = ln;                          /* focus muted lane so top-right header shows M immediately */
        lane_flash_ms = ms ? ms : 1u;
        undo_mark(0);
        pat->trk[uisq.trk].lmute[ln >> 3] ^= (uint8_t)(1u << (ln & 7u));
        muted = (SEQ_LMUTE(&pat->trk[uisq.trk]) >> ln & 1u) != 0;
        seq_commit_pat(uisq.pat);
        mp = u_puts(mb, ui_seq_lane_full(ln));
        u_puts(mp, muted ? " MUTED" : " ON");
        h1_toast(mb);
        return 1;
    }
    if (down && uisq.mode == UISQ_SONG && rec_down == 1) {
        rec_down = 4; rec_clear_arm = rec_clear_restored = 0; rec_hold_ms = 0; rec_tapped = 0;
        return 1;
    }
    if (!down && black_idx(key) >= 0) {
        int was = bk_mute_idx, fired = bk_mute_fired;
        bk_mute_idx = -1;
        bk_mute_fired = 0;
        if (uisq.mode == UISQ_TRACKS) {
            if (!fired && was == black_idx(key) && seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum) {
                const SeqTrack *tr = &seq_live_pat(uisq.pat)->trk[uisq.trk];
                uisq.lane = BK_LANE[was];
                lane_flash_ms = ms ? ms : 1u;
                if (!seq_playing()) {
                    algo_preview_stop();
                    eng_inst_track(tr->inst, uisq.trk);
                    eng_view_pat(uisq.pat);
                    algo_prev_part = (uint8_t)PART(tr->inst, tr->algo);
                    algo_prev_trk  = uisq.trk;
                    algo_prev_note = (uint8_t)(60 + uisq.lane);
                    algo_prev_ms   = seq_now_ms;
                    algo_prev_on   = 1;
                    eng_post_sq(1, algo_prev_part, algo_prev_trk, algo_prev_note, 127);
                }
            }
            return 1;
        }
    }
    /* Hold REC + Tap BK1..BK11 on a drum track: instant clear of that drum lane, and re-tap restores it! */
    if (down && (btn_held & (1u << H1_BTN_REC)) && black_idx(key) >= 0 &&
        (uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRACKS || uisq.mode == UISQ_SOUND || uisq.mode == UISQ_TRIG) &&
        seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum) {
        SeqPat *pat = seq_edit_pat(uisq.pat);
        const SeqTrack *tr = &pat->trk[uisq.trk];
        uint8_t ln = BK_LANE[black_idx(key)];
        uint8_t kind = (uisq.mode == UISQ_SOUND) ? 3u : 2u;
        uint8_t tgt = (uint8_t)(uisq.trk * 16u + ln);
        char cb[24], *cp;
        rec_down = 4; rec_clear_arm = 0; rec_hold_ms = 0; rec_tapped = 0;
        bk_mute_idx = -1; bk_mute_fired = 0;
        uisq.lane = ln;
        if (rec_clr_valid && rec_clr_pat == uisq.pat && rec_clr_kind == kind && rec_clr_target == tgt &&
            rec_clr_gen == seq_edit_gen() &&
            seq_undo_pat() == (int)uisq.pat && seq_undo_pop(uisq.pat)) {
            undo_tag = 0;
            rec_clr_valid = 0;
            cp = u_puts(cb, ui_seq_lane_name(tr->inst, tr->algo, ln));
            u_puts(cp, " RESTORED");
            h1_toast(cb);
        } else {
            seq_undo_push(uisq.pat);
            undo_tag = 0;
            if (kind == 3u) seq_sound_clear(pat, uisq.trk, ln);
            else clear_notes(pat, uisq.trk, ln);
            seq_commit_pat(uisq.pat);
            rec_clr_valid = 1; rec_clr_pat = uisq.pat; rec_clr_kind = kind; rec_clr_target = tgt;
            rec_clr_gen = seq_edit_gen();
            cp = u_puts(cb, ui_seq_lane_name(tr->inst, tr->algo, ln));
            u_puts(cp, kind == 3u ? " SOUND RESET" : " CLEARED");
            h1_toast(cb);
        }
        return 1;
    }
    /* Hold REC + Tap W1..W8 on TRACKS: instant clear of T1..T8, and re-tap restores it! */
    if (down && (btn_held & (1u << H1_BTN_REC)) && uisq.mode == UISQ_TRACKS && wi >= 0 && wi < SQ_NTRK) {
        SeqPat *pat = seq_edit_pat(uisq.pat);
        char cb[24], *cp;
        rec_down = 4; rec_clear_arm = 0; rec_hold_ms = 0; rec_tapped = 0;
        trk_hold = -1; trk_hold_used = 0;
        uisq.trk = (uint8_t)wi;
        if (rec_clr_valid && rec_clr_pat == uisq.pat && rec_clr_kind == 1u && rec_clr_target == (uint8_t)wi &&
            rec_clr_gen == seq_edit_gen() &&
            seq_undo_pat() == (int)uisq.pat && seq_undo_pop(uisq.pat)) {
            undo_tag = 0;
            rec_clr_valid = 0;
            cp = u_puts(cb, "T"); cp = u_puti(cp, wi + 1); u_puts(cp, " RESTORED");
            h1_toast(cb);
        } else {
            seq_undo_push(uisq.pat);
            undo_tag = 0;
            clear_notes(pat, (uint8_t)wi, -1);
            seq_commit_pat(uisq.pat);
            rec_clr_valid = 1; rec_clr_pat = uisq.pat; rec_clr_kind = 1u; rec_clr_target = (uint8_t)wi;
            rec_clr_gen = seq_edit_gen();
            cp = u_puts(cb, "T"); cp = u_puti(cp, wi + 1); u_puts(cp, " CLEARED");
            h1_toast(cb);
        }
        return 1;
    }
    if (down && (btn_held & (1u << H1_BTN_REC))) {
        rec_down = 4;
        rec_clear_arm = rec_clear_restored = 0;
        rec_hold_ms = 0;
        rec_tapped = 0;
        return 1;
    }
    if (down && uisq.mode == UISQ_TRACKS && black_idx(key) >= 0 && seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum) {
        int bi = black_idx(key);
        bk_mute_idx = (int8_t)bi;
        bk_mute_ms = ms;
        bk_mute_fired = 0;
        return 1;
    }
    if (down && (uisq.mode == UISQ_GRID || uisq.mode == UISQ_EUCLID || uisq.mode == UISQ_TRIG) &&
        black_idx(key) >= 0 && lane_tap(key, ms))
        return 1;
    if (!down && wi >= 0 && (held_keys >> wi & 1u)) {  /* a step key let go (GRID toggles; TRIG/COND only selects step) */
        uint16_t bit = (uint16_t)(1u << wi);
        if (held_here() && !((held_fresh | held_used) & bit) && ms - held_ms[wi] < STEP_TAP_MS)
            step_toggle((uint8_t)(hold_page * 16u + (uint8_t)wi));
        held_keys &= (uint16_t)~bit;
        return 1;
    }
    if (!down && wi >= 0 && uisq.mode == UISQ_CHAIN && chain_add_key == wi) {
        chain_add_key = -1;
        chain_add_done = 0;
        chain_add_frac = 0.0f;
        return 1;
    }
    if (!down && wi >= 0 && uisq.mode == UISQ_SONG && song_hold == wi) {
        song_hold = -1;
        song_hold_done = 0;
        song_hold_frac = 0.0f;
        return 1;
    }
    if (!down && wi >= 0 && uisq.mode == UISQ_TRACKS && trk_hold == wi) {
        if (!trk_hold_used && wi < SQ_NTRK && (seq_now_ms - trk_hold_ms) < 400u) {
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
        } else if (uisq.trk == (uint8_t)wi) {            /* hold + PRESETS swaps inst; quick tap (<400 ms) mutes on release */
            trk_hold = (int8_t)wi;
            trk_hold_used = 0;
            trk_hold_ms = seq_now_ms;
        } else {
            uisq.trk = (uint8_t)wi;
            trk_hold = (int8_t)wi;
            trk_hold_used = 1;                           /* picking a new track: release will not mute */
            trk_hold_ms = seq_now_ms;
        }
        return 1;
    }
    if (uisq.mode == UISQ_CHAIN) {
        SeqChain *ch = seq_chain_work();
        chain_tap = 0;
        if (wi < SQ_NPAT) {
            chain_clr_arm = 0;
            if (btn_held & (1u << H1_BTN_EDIT)) {            /* EDIT + key: quick copy alias */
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
            if (ch->chain_on) {                              /* CHAIN mode: tap selects A..D; hold 2 s appends to chain */
                uisq.pat = (uint8_t)wi;
                chain_add_key = (int8_t)wi;
                chain_add_ms = ms;
                chain_add_done = 0;
                chain_add_frac = 0.0f;
            } else {                                         /* SINGLE mode: pick/queue A..D non-destructively */
                ch->start_pat = (uint8_t)wi;
                uisq.pat = (uint8_t)wi;
                if (seq_playing()) {
                    seq_queue((uint8_t)wi);
                    picked = (uint8_t)wi != seq_cur_pat();
                }
            }
            seq_chain_commit();
            return 1;
        }
        if (ch->chain_on && wi == 4) {                       /* W5: 1-tap UNDO / backspace (or revert W7 RND) */
            chain_clr_arm = 0;
            if (chain_rnd_valid) {
                int j;
                ch->chain_len = chain_rnd_len;
                ch->chain_on = chain_rnd_on;
                for (j = 0; j < SQ_NCHAIN; j++) {
                    ch->chain[j] = chain_rnd_pat[j];
                    ch->chain_rep[j] = chain_rnd_rep[j];
                }
                chain_rnd_valid = 0;
                if (chain_cur >= ch->chain_len && ch->chain_len > 0)
                    chain_cur = (uint8_t)(ch->chain_len - 1u);
                seq_chain_commit();
                h1_toast("CHAIN REVERTED");
            } else if (ch->chain_len > 0) {
                char rb[12] = "REMOVED A";
                rb[8] = (char)('A' + (ch->chain[ch->chain_len - 1u] & 3u));
                seq_chain_pop(ch);
                ch->chain_on = 1u;                           /* stay in CHAIN mode so player can keep building */
                if (chain_cur >= ch->chain_len && ch->chain_len > 0)
                    chain_cur = (uint8_t)(ch->chain_len - 1u);
                seq_chain_commit();
                h1_toast(rb);
            }
            return 1;
        }
        if (ch->chain_on && wi == 5) {                       /* W6: safe 2-tap CLEAR chain */
            if (ch->chain_len == 0) {
                h1_toast("CHAIN EMPTY");
            } else if (chain_clr_arm && (uint32_t)(ms - chain_clr_ms) <= 2500u) {
                chain_clr_arm = 0;
                chain_rnd_valid = 0;
                seq_chain_clear(ch, uisq.pat);
                chain_cur = 0;
                seq_queue(SQ_NPAT);
                seq_chain_commit();
                h1_toast("CHAIN CLEARED");
            } else {
                chain_clr_arm = 1;
                chain_clr_ms = ms;
                h1_toast("TAP W6 AGAIN");
            }
            return 1;
        }
        if (ch->chain_on && wi == 6) {                       /* W7: smart RANDOM chain from non-empty patterns */
            uint8_t avail[SQ_NPAT];
            int na = 0, j;
            chain_clr_arm = 0;
            for (j = 0; j < SQ_NPAT; j++)
                if (seq_pat_has_notes((uint8_t)j))
                    avail[na++] = (uint8_t)j;
            if (na == 0) {
                h1_toast("EMPTY PATTERNS");
                return 1;
            }
            for (j = 1; j < na; j++) {                       /* anchor currently active pattern at avail[0] */
                if (avail[j] == uisq.pat) {
                    uint8_t tmp = avail[0];
                    avail[0] = avail[j];
                    avail[j] = tmp;
                    break;
                }
            }
            if (!chain_rnd_valid) {                          /* preserve original pre-RND chain across repeated re-rolls */
                chain_rnd_len = ch->chain_len;
                chain_rnd_on = ch->chain_on;
                for (j = 0; j < SQ_NCHAIN; j++) {
                    chain_rnd_pat[j] = ch->chain[j];
                    chain_rnd_rep[j] = ch->chain_rep[j];
                }
                chain_rnd_valid = 1;
            }
            ch->chain_len = 8;
            ch->chain_on = 1;
            ch->chain[0] = avail[0];
            ch->chain_rep[0] = 1;
            for (j = 1; j < 8; j++) {
                uint32_t r = rng_next(&eng_rng);
                ch->chain[j] = (na == 1 || j == 1 || ((j & 1) == 0 && (r & 1u))) ? avail[0] : avail[r % (uint32_t)na];
                ch->chain_rep[j] = 1;
            }
            chain_cur = 0;
            uisq.pat = ch->chain[0];
            seq_queue(SQ_NPAT);
            seq_chain_commit();
            h1_toast("RANDOM CHAIN");
            return 1;
        }
        if (ch->chain_on && wi >= 8 && wi < 16) {            /* W9..W16: select chain slot 1..8 directly */
            uint8_t sl = (uint8_t)(wi - 8);
            if (sl < ch->chain_len) {
                chain_cur = sl;
                uisq.pat = ch->chain[sl];
            }
            return 1;
        }
        return 1;
    }
    if (uisq.mode == UISQ_SONG) {
        if (wi < (int)SQ_NSLOTS && !song_want) {       /* (the slot a waiting save was asked for stays) */
            if ((uint8_t)wi != song_slot)
                song_load_arm = -1;
            song_slot = (uint8_t)wi;
            song_ask = 0;
            song_hold = (int8_t)wi;
            song_hold_ms = ms;
            song_hold_done = 0;
            song_hold_frac = 0.0f;
        }
        return 1;
    }
    if (uisq.mode == UISQ_SIDE) {
        if (wi == 0 || wi == 1) {
            eng_sc_drum_fx_set(wi == 1);
            h1_toast(wi == 1 ? "DRUMS -> FX" : "DRUMS DRY");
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
        if (uisq.mode == UISQ_TRIG)              /* TRIG/COND: white key selects step ONLY; never sets held_keys */
            return 1;
        /* Synth step-mode gate-tie (D6): holding start step W_a + tapping later step W_b stretches LEN */
        if (uisq.mode == UISQ_GRID && !tr->is_drum && uisq.rec_mode == 1 && held_here() && hold_page == uisq.page) {
            int lo_w;
            for (lo_w = 0; lo_w < wi; lo_w++)
                if (held_keys >> lo_w & 1u) {
                    uint8_t s0 = (uint8_t)(hold_page * 16u + (uint8_t)lo_w);
                    SeqStep *stp0 = seq_step_get(pat, uisq.trk, s0) ? seq_step_get_mut(pat, uisq.trk, s0) : 0;
                    if (stp0 && (stp0->flags & SQF_NOTE)) {
                        int span = wi - lo_w + 1;
                        char tb[16], *tp;
                        undo_mark(0);
                        stp0->len = (uint8_t)iclamp(span * 4, 4, 64);
                        held_used |= (uint16_t)(1u << lo_w);
                        seq_commit_pat(uisq.pat);
                        tp = u_puts(tb, "LEN ");
                        tp = u_puti(tp, span);
                        u_puts(tp, " STEPS");
                        h1_toast(tb);
                        return 1;
                    }
                    break;
                }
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

SMALL static int trk_swap_inst(SeqPat *ep, uint8_t t, int d)
{
    int ni = ep->trk[t].inst, kind = seq_inst_is_drum(ni);
    int n = d < 0 ? -d : d, dir = d < 0 ? NINST - 1 : 1;
    while (n-- > 0)
        do ni = (ni + dir) % NINST; while (seq_inst_is_drum(ni) != kind);
    if (ni == ep->trk[t].inst) return 0;
    undo_mark(UNDO_TAG(U_INST, t, 0));
    seq_track_set_inst(ep, t, (uint8_t)ni, 0);
    return 1;
}

SMALL int ui_seq_encoder(int enc, int d)
{
    SeqPat *pat;
    SeqTrack *tr;
    int commit = 1;
    if (uisq.mode == UISQ_NONE || d == 0) return 0;
    rec_tapped = 0;
    if (uisq.mode == UISQ_EUCLID && rec_down == 1)
        rec_down = 4;
    if (edit_down)
        edit_down = 2;
    if (enc == H1_ENC_SELECT) {
        const SeqTrack *lt = &seq_live_pat(uisq.pat)->trk[uisq.trk];
        if (!away && uisq.mode == UISQ_TRIG) {       /* TRIG / COND: SELECT scrolls step S01..S<len> */
            int len = lt->len > 0 ? (int)lt->len : 16;
            int ns = ((int)uisq.step + d) % len;
            if (ns < 0) ns += len;
            uisq.step = (uint8_t)ns;
            uisq.page = uisq.step >> 4;
            if (lt->len > 16u) page_picked = 1;
        } else if (!away && lt->is_drum && (uisq.mode == UISQ_GRID || uisq.mode == UISQ_SOUND)) {
            /* Drum GRID / SOUND: SELECT adjusts active drum lane volume (circular volume ring overlay) */
            SeqPat *ep = seq_edit_pat(uisq.pat);
            SeqTrack *etr = &ep->trk[uisq.trk];
            int lv = iclamp((int)SEQ_LVOL_GET(etr, uisq.lane) + d, 0, 15);
            undo_mark(UNDO_TAG(U_KNOB, uisq.trk, 20 + uisq.lane));
            SEQ_LVOL_SET(etr, uisq.lane, lv);
            seq_commit_pat(uisq.pat);
            h1_vol_ring(ui_seq_lane_full(uisq.lane), seq_lvol_pct((uint8_t)lv));
        } else if (!away && lt->is_drum && uisq.mode == UISQ_EUCLID) {
            int bi = (bk_of_lane(uisq.lane) + d) % 11;
            if (bi < 0) bi += 11;
            uisq.lane = BK_LANE[bi];
            load_euc_preview();
        } else {
            /* SELECT is volume everywhere else in SEQ & on every page opened from SEQ (circular volume ring) */
            SeqPat *ep = seq_edit_pat(uisq.pat);
            SeqTrack *etr = &ep->trk[uisq.trk];
            char vb[20], *vp;
            undo_mark(UNDO_TAG(U_KNOB, uisq.trk, 16));
            etr->level = (uint8_t)iclamp((int)etr->level + d, 0, 100);
            st.ip[etr->inst].mix[IP_CUT] = (uint8_t)(100 - etr->level);
            seq_commit_pat(uisq.pat);
            vp = u_puts(vb, "T"); vp = u_puti(vp, (int)uisq.trk + 1);
            vp = u_puts(vp, " "); u_puts(vp, insts[etr->inst]->name);
            h1_vol_ring(vb, etr->level);
        }
        return 1;
    }
    if (away && enc != H1_ENC_PRESET && enc != H1_ENC_ALGO) return 0;   /* (PRESETS picks the track on a page too) */
    if (enc == H1_ENC_PRESET) {                      /* the track, T1..T8; or on TRACKS with W1..W8 held: swap its instrument */
        if (uisq.mode == UISQ_TRACKS && !away && trk_hold >= 0 && trk_hold < SQ_NTRK) {
            if (trk_swap_inst(seq_edit_pat(uisq.pat), (uint8_t)trk_hold, d))
                seq_commit_pat(uisq.pat);
            trk_hold_used = 1;
            return 1;
        }
        songs_from_home = 0;
        ui_seq_step_track(d);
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
        if (tr->is_drum && !seq_playing()) {
            seq_commit_pat(uisq.pat);
            commit = 0;
            algo_preview_stop();
            eng_inst_track(tr->inst, uisq.trk);
            eng_view_pat(uisq.pat);
            algo_prev_part = (uint8_t)PART(tr->inst, (uint8_t)al);
            algo_prev_trk  = uisq.trk;
            algo_prev_note = (uint8_t)(60 + uisq.lane);
            algo_prev_ms   = seq_now_ms;
            algo_prev_on   = 1;
            eng_post_sq(1, algo_prev_part, algo_prev_trk, algo_prev_note, 127);
        }
    } else if (uisq.mode == UISQ_GRID && !edit_down && !held_here() && uisq.rec_mode != 2 &&
               enc >= H1_ENC_K1 && enc <= H1_ENC_K4) {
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
        if (enc == H1_ENC_K1) {
            int sd = len_snap_step(enc, tr->len, d);
            if (sd) tr->len = (uint8_t)iclamp((int)tr->len + sd, 1, SQ_NSTEP);
            else commit = 0;
        }
        else if (enc == H1_ENC_K2) tr->speed = (uint8_t)iclamp((int)tr->speed + d, 0, SQ_NSPEED - 1);
        else if (enc == H1_ENC_K3) pat->swing = (uint8_t)iclamp((int)pat->swing + d, 50, 80);
        else if (enc == H1_ENC_K4) {
            int sd = len_snap_step(enc, pat->mlen, d);
            if (sd) pat->mlen = (uint8_t)iclamp((int)pat->mlen + sd, 1, SQ_NSTEP);
            else commit = 0;
        } else commit = 0;
    } else if (uisq.mode == UISQ_SIDE && enc >= H1_ENC_K1 && enc <= H1_ENC_K4) {
        static const uint8_t LO[4] = {0, 1, 1, 0}, HI[4] = {40, 20, 100, 100};
        SeqChain *ch = seq_chain_work();
        int k = enc - H1_ENC_K1;
        ch->sc[k] = (uint8_t)iclamp((int)ch->sc[k] + (k == 3 ? seq_accel(enc, d) : d), LO[k], HI[k]);
        seq_chain_commit();
        commit = 0;
    } else if (uisq.mode == UISQ_TRACKS) {
        if (enc == H1_ENC_K1 && !away && trk_hold >= 0 && trk_hold < SQ_NTRK) {
            commit = trk_swap_inst(pat, (uint8_t)trk_hold, d);
            trk_hold_used = 1;
        } else {
            if (enc >= H1_ENC_K1 && enc <= H1_ENC_K4)
                undo_mark(UNDO_TAG(U_KNOB, uisq.trk, 16 + enc));
            if (enc == H1_ENC_K1) {
                tr->level = (uint8_t)iclamp((int)tr->level + d, 0, 100);
                st.ip[tr->inst].mix[IP_CUT] = (uint8_t)(100 - tr->level);
            }
            else if (enc == H1_ENC_K2) tr->pan = (int8_t)iclamp((int)tr->pan + seq_accel(enc, d), -50, 50);
            else if (enc == H1_ENC_K3) { tr->rev_send = (uint8_t)iclamp((int)tr->rev_send + seq_accel(enc, d), 0, 100); if (seq_playing()) eng_track_send(uisq.trk, 0, tr->rev_send * 0.01f); }
            else if (enc == H1_ENC_K4) { tr->del_send = (uint8_t)iclamp((int)tr->del_send + seq_accel(enc, d), 0, 100); if (seq_playing()) eng_track_send(uisq.trk, 1, tr->del_send * 0.01f); }
            else commit = 0;
        }
    } else if (uisq.mode == UISQ_CHAIN && enc >= H1_ENC_K1 && enc <= H1_ENC_K4) {
        static const uint8_t REPS[4] = {1, 2, 4, 8};
        SeqChain *ch = seq_chain_work();
        commit = 0;
        chain_clr_arm = 0;
        if (enc == H1_ENC_K1 && ch->chain_len > 0) {         /* SLOT */
            chain_cur = (uint8_t)iclamp((int)chain_cur + d, 0, (int)ch->chain_len - 1);
            uisq.pat = ch->chain[chain_cur];
        } else if (enc == H1_ENC_K2) {                       /* PAT (in-place edit in CHAIN, else pick) */
            if (ch->chain_on && ch->chain_len > 0) {
                uint8_t sl = chain_cur < ch->chain_len ? chain_cur : (uint8_t)(ch->chain_len - 1u);
                int np = iclamp((int)ch->chain[sl] + d, 0, SQ_NPAT - 1);
                ch->chain[sl] = (uint8_t)np;
                uisq.pat = (uint8_t)np;
                chain_rnd_valid = 0;
            } else {
                int np = iclamp((int)uisq.pat + d, 0, SQ_NPAT - 1);
                uisq.pat = (uint8_t)np;
                ch->start_pat = (uint8_t)np;
                if (seq_playing())
                    seq_queue((uint8_t)np);
            }
            seq_chain_commit();
        } else if (enc == H1_ENC_K3 && ch->chain_len > 0) {  /* REP 1X / 2X / 4X / 8X */
            uint8_t sl = chain_cur < ch->chain_len ? chain_cur : (uint8_t)(ch->chain_len - 1u);
            int ri = 0, j;
            for (j = 0; j < 4; j++)
                if (REPS[j] == ch->chain_rep[sl]) { ri = j; break; }
            ch->chain_rep[sl] = REPS[iclamp(ri + d, 0, 3)];
            chain_rnd_valid = 0;
            seq_chain_commit();
        } else if (enc == H1_ENC_K4) {                       /* MODE: non-destructive SINGLE <-> CHAIN */
            uint8_t nxt = d > 0 ? 1u : 0u;
            if (ch->chain_on != nxt) {
                ch->chain_on = nxt;
                if (nxt && ch->chain_len > 0 && chain_cur >= ch->chain_len)
                    chain_cur = (uint8_t)(ch->chain_len - 1u);
                if (!nxt)
                    ch->start_pat = uisq.pat;
                seq_queue(SQ_NPAT);
                seq_chain_commit();
                h1_toast(nxt ? "CHAIN ON" : "SINGLE LOOP");
            }
        }
    } else if (uisq.mode == UISQ_EUCLID) {
        commit = 0;
        if (enc == H1_ENC_K1) uisq.euc_pulses = (uint8_t)iclamp((int)uisq.euc_pulses + d, 1, uisq.euc_steps);
        else if (enc == H1_ENC_K2) {
            uisq.euc_steps = (uint8_t)iclamp((int)uisq.euc_steps + d, 1, SQ_NSTEP);
            if (uisq.euc_pulses > uisq.euc_steps) uisq.euc_pulses = uisq.euc_steps;
        } else if (enc == H1_ENC_K3) {
            int r = ((int)uisq.euc_rot + d) % (int)uisq.euc_steps;
            if (r < 0) r += (int)uisq.euc_steps;
            uisq.euc_rot = (uint8_t)r;
        } else if (enc == H1_ENC_K4) {
            int bi = 7, i;
            for (i = 0; i < 8; i++)
                if (uisq.euc_prob <= EUC_PROBS[i]) { bi = i; break; }
            uisq.euc_prob = EUC_PROBS[iclamp(bi + d, 0, 7)];
        }
    } else if (uisq.mode == UISQ_TRIG) {
        SeqStep *stp;
        if (enc < H1_ENC_K1 || enc > H1_ENC_K4)
            return 1;
        if (tr->is_drum && enc == H1_ENC_K1 && !uisq.trig_page) {
            int bi = iclamp(bk_of_lane(uisq.lane) + d, 0, 10);
            uisq.lane = BK_LANE[bi];
            return 1;                            /* scrolls drum lane even on empty step, never allocates pool slot */
        }
        if (!seq_step_get(pat, uisq.trk, uisq.step)) /* empty step: never allocate a zombie slot in 64-step pool */
            return 1;
        undo_mark(UNDO_TAG(U_TRIG, uisq.trk, uisq.step));
        stp = seq_step_get_mut(pat, uisq.trk, uisq.step);
        if (!stp) return 1;
        if (uisq.trig_page == 0) {
            if (enc == H1_ENC_K1 && !tr->is_drum) {
                int nv = stp->d.notes[0] ? (int)stp->d.notes[0] - 1 : (int)sq_last_note;
                nv = iclamp(nv + d, 12, 108);
                stp->d.notes[0] = (uint8_t)(nv + 1);
                sq_last_note = (uint8_t)nv;
            } else if (enc == H1_ENC_K2) stp->vel = (uint8_t)iclamp((int)stp->vel + seq_accel(enc, d), 1, 127);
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
    if (away && enc != H1_ENC_PRESET && enc != H1_ENC_ALGO && enc != H1_ENC_SELECT)
        return 0;
    d[0] = 0;
    pat = seq_live_pat(uisq.pat);
    tr = &pat->trk[uisq.trk];
    def = insts[tr->inst];
    if (enc == H1_ENC_PRESET) {
        val = (int)uisq.trk + 1; a = 1; b = SQ_NTRK; nm = "TRACK";
        u_puti(u_puts(d, "T"), val);
    } else if (enc == H1_ENC_SELECT) {               /* TRIG/COND: step; drum GRID/SOUND: lane vol; everything else & away: track vol */
        if (!away && uisq.mode == UISQ_TRIG) {
            val = (int)uisq.step + 1; a = 1; b = tr->len > 0 ? tr->len : 16; nm = "STEP";
            u_puti(u_puts(d, "S"), val);
        } else if (!away && tr->is_drum && (uisq.mode == UISQ_GRID || uisq.mode == UISQ_SOUND)) {
            val = (int)SEQ_LVOL_GET(tr, uisq.lane); a = 0; b = 15; nm = "LANE VOL";
            u_puts(u_puti(d, seq_lvol_pct((uint8_t)val)), "%");
        } else if (!away && tr->is_drum && uisq.mode == UISQ_EUCLID) {
            val = bk_of_lane(uisq.lane) + 1; a = 1; b = 11; nm = "LANE";
            tx = ui_seq_lane_name(tr->inst, tr->algo, uisq.lane);
        } else {
            val = tr->level; a = 0; b = 100; nm = "TRACK VOL";
            u_puts(u_puti(d, val), "%");
        }
    } else if (enc == H1_ENC_ALGO) {
        val = tr->algo; b = NALGOS(tr->inst) - 1; nm = "ALGORITHM"; tx = def->algo[tr->algo];
    } else if (uisq.mode == UISQ_GRID && (held_here() || uisq.rec_mode == 2 || !edit_down)) {
        uint8_t kn[4];                               /* the sound (held step lock, else track sound) */
        uint8_t at = held_here() ? (uisq.hold_step != 0xFFu ? uisq.hold_step : (uint8_t)(hold_page * 16u)) : uisq.step;
        sound_knobs(pat, uisq.trk, uisq.lane, kn);
        val = uisq.mode == UISQ_GRID && held_here() ? step_knob(pat, at, k) : kn[k];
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
        if (k == 0) { val = uisq.euc_pulses; a = 1; b = uisq.euc_steps; }
        else if (k == 1) { val = uisq.euc_steps; a = 1; b = SQ_NSTEP; }
        else if (k == 2) { val = uisq.euc_rot; b = uisq.euc_steps - 1; }
        else { val = uisq.euc_prob; b = 100; }
        u_puti(d, val);
    } else if (uisq.mode == UISQ_TRIG) {
        const SeqStep *stp = seq_step_get(pat, uisq.trk, uisq.step);
        static const char *const N0[4] = {"NOTE", "VELOCITY", "LENGTH", "MICROTIMING"};
        static const char *const N1[4] = {"CONDITION", "SLIDE", "RATCHETS", "RATCHET RATE"};
        nm = uisq.trig_page ? N1[k] : (tr->is_drum && k == 0 ? "LANE" : N0[k]);
        if (tr->is_drum && !uisq.trig_page && k == 0) {
            val = bk_of_lane(uisq.lane); a = 0; b = 10;
            tx = ui_seq_lane_name(tr->inst, tr->algo, uisq.lane);
        } else if (stp && !uisq.trig_page) {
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
    } else if (uisq.mode == UISQ_CHAIN) {
        const SeqChain *ch = seq_chain_live();
        static const char *const N[4] = {"SLOT", "PATTERN", "REPEAT", "MODE"};
        uint8_t sl = ch->chain_len > 0 ? (chain_cur < ch->chain_len ? chain_cur : (uint8_t)(ch->chain_len - 1u)) : 0u;
        nm = N[k];
        if (k == 0) { val = ch->chain_len ? (int)sl + 1 : 0; a = 0; b = ch->chain_len; u_puti(d, val); }
        else if (k == 1) { val = ch->chain_on && ch->chain_len ? ch->chain[sl] : uisq.pat; b = SQ_NPAT - 1; d[0] = (char)('A' + val); d[1] = 0; }
        else if (k == 2) { val = ch->chain_len && ch->chain_rep[sl] ? ch->chain_rep[sl] : 1; a = 1; b = 8; d[0] = (char)('0' + val); d[1] = 'X'; d[2] = 0; }
        else { val = ch->chain_on; b = 1; tx = val ? "CHN" : "SNGL"; }
    } else if (uisq.mode == UISQ_SIDE) {
        static const char *const N[4] = {"THRESHOLD", "RATIO", "RELEASE", "MIX"};
        static const uint8_t LO[4] = {0, 1, 1, 0}, HI[4] = {40, 20, 100, 100};
        val = seq_chain_live()->sc[k]; a = LO[k]; b = HI[k]; nm = N[k];
        u_puti(d, val);
    } else {
        return 0;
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

/* Drum track black-key lane ladder: *pick = picked lane (calm mid), return = lanes with hits in pattern (dim).
 * When skip_muted != 0 (TRACKS), muted lanes stay dark. */
SMALL static uint32_t lane_leds(uint32_t *pick, int skip_muted)
{
    const SeqPat *pat = seq_live_pat(uisq.pat);
    const SeqTrack *tr = &pat->trk[uisq.trk];
    uint32_t m = 0, hit = 0, mute = 0;
    int i;
    *pick = 0;
    if (!tr->is_drum)
        return 0;
    if (skip_muted)
        mute = SEQ_LMUTE(tr);
    for (i = 0; i < (int)tr->len; i++) {
        const SeqStep *stp = seq_step_get(pat, uisq.trk, (uint8_t)i);
        if (stp && (stp->flags & SQF_NOTE))
            hit |= stp->d.lane_mask;
    }
    hit &= ~mute;
    for (i = 0; i < 11; i++) {
        if (hit >> BK_LANE[i] & 1u)
            m |= 1u << BK_KEY[i];
        if (BK_LANE[i] == uisq.lane && !(mute >> BK_LANE[i] & 1u))
            *pick = 1u << BK_KEY[i];
    }
    return m;
}

SMALL uint32_t ui_seq_away_lane_leds(uint32_t *hits, uint32_t *bk_mask)
{
    uint32_t pick = 0, m = 0, bkm = 0;
    int i;
    if (hits) *hits = 0;
    if (bk_mask) *bk_mask = 0;
    if (uisq.mode == UISQ_NONE || !away)
        return 0;
    if (!seq_live_pat(uisq.pat)->trk[uisq.trk].is_drum)
        return 0;
    for (i = 0; i < 11; i++)
        bkm |= 1u << BK_KEY[i];
    m = lane_leds(&pick, 0);
    if (hits) *hits = m;
    if (bk_mask) *bk_mask = bkm;
    return pick;
}

SMALL uint32_t ui_seq_key_leds(void)
{
    uint32_t m = 0, pick = 0;
    const SeqPat *pat = seq_live_pat(uisq.pat);
    const SeqTrack *tr = &pat->trk[uisq.trk];
    int i;
    if (uisq.mode == UISQ_TRACKS) {
        int any = 0;
        for (i = 0; i < SQ_NTRK; i++)
            any |= pat->trk[i].solo;
        for (i = 0; i < SQ_NTRK; i++) {
            int heard = any ? pat->trk[i].solo : !pat->trk[i].mute;
            if (heard && trk_has_notes(pat, i))
                m |= 1u << SQ_WKEY[i];               /* steady mid (hardware): heard track with notes (NO strobe) */
            if (pat->trk[i].solo)
                m |= 1u << SQ_WKEY[SQ_NTRK + i];     /* W9-16 bright accent: soloed track */
        }
        m |= lane_leds(&pick, 1);
        return m | pick;
    }
    if (uisq.mode == UISQ_CHAIN) {
        const SeqChain *ch = seq_chain_live();
        uint8_t pat_lit = (ch->chain_on && seq_playing()) ? seq_cur_pat() : uisq.pat;
        m |= 1u << SQ_WKEY[pat_lit & 3u];
        if (ch->chain_on && ch->chain_len > 0) {
            if (seq_playing()) {
                if (seq_chain_entered()) {
                    uint8_t ps = seq_cur_chain_idx();
                    if (ps < 8u && ps < ch->chain_len)
                        m |= 1u << SQ_WKEY[8u + ps];
                }
            } else if (chain_cur < 8u && chain_cur < ch->chain_len) {
                m |= 1u << SQ_WKEY[8u + chain_cur];
            }
        }
        return m;
    }
    if (uisq.mode == UISQ_SONG)                      /* the two slot keys: the picked one */
        return 1u << SQ_WKEY[song_slot < SQ_NSLOTS ? song_slot : 0];
    if (uisq.mode == UISQ_SIDE)                      /* W1 = DRUMS DRY, W2 = DRUMS TO FX */
        return 1u << SQ_WKEY[eng_sc_drum_fx() ? 1 : 0];
    lane_leds(&m, 0);
    for (i = 0; i < 16; i++) {
        uint8_t s = (uint8_t)(uisq.page * 16u + (uint8_t)i);
        const SeqStep *stp = seq_step_get(pat, uisq.trk, s);
        if (stp && (stp->flags & SQF_NOTE)) {        /* (a lock-only step is half-lit; other drum lanes stay unlit) */
            if (!tr->is_drum || (stp->d.lane_mask & (1u << uisq.lane)))
                m |= 1u << SQ_WKEY[i];
        }
        if (uisq.play_step == s)
            m ^= 1u << SQ_WKEY[i];
    }
    return m;
}

/* Half-lit: the beats (steps 1, 5, 9, 13), to find one's place in the dark, and lock-only steps */
SMALL uint32_t ui_seq_key_leds_mid(void)
{
    const SeqPat *pat;
    uint32_t m = 0, pick = 0;
    int i;
    if (!ui_seq_active())
        return 0;
    if (uisq.mode == UISQ_TRACKS) {                  /* empty heard tracks sit steady dim; unmuted drum hit lanes dim */
        int any = 0;
        pat = seq_live_pat(uisq.pat);
        for (i = 0; i < SQ_NTRK; i++)
            any |= pat->trk[i].solo;
        for (i = 0; i < SQ_NTRK; i++)
            if (any ? pat->trk[i].solo : !pat->trk[i].mute)
                m |= 1u << SQ_WKEY[i];
        m |= lane_leds(&pick, 1);
        return m & ~ui_seq_key_leds();
    }
    if (uisq.mode == UISQ_CHAIN) {                   /* Gentle dim guide: W1-4 A..D, plus W5-7 & W9-16 in CHAIN */
        const SeqChain *ch = seq_chain_live();
        for (i = 0; i < SQ_NPAT; i++)
            m |= 1u << SQ_WKEY[i];
        if (ch->chain_on) {
            m |= 1u << SQ_WKEY[6];                   /* W7 = RND */
            if (ch->chain_len > 0) {
                int lim = ch->chain_len < 8 ? (int)ch->chain_len : 8;
                m |= (1u << SQ_WKEY[4]) | (1u << SQ_WKEY[5]); /* W5 = UNDO, W6 = CLR */
                for (i = 0; i < lim; i++)
                    m |= 1u << SQ_WKEY[8 + i];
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
    if (uisq.mode == UISQ_SIDE)                      /* dim unselected W1/W2 option so both choices are visible */
        return 1u << SQ_WKEY[eng_sc_drum_fx() ? 0 : 1];
    m = lane_leds(&pick, 0);
    if (uisq.mode != UISQ_GRID)
        return m & ~ui_seq_key_leds();
    pat = seq_live_pat(uisq.pat);
    if (opt[OPT_LEDS] != 3)                          /* NO BEAT (3): hide constant 1/5/9/13 dim guides for pure step contrast */
        for (i = 0; i < 16; i += 4)
            m |= 1u << SQ_WKEY[i];
    for (i = 0; i < 16; i++) {                       /* lock-only steps (drum tracks hide other lanes' notes for step contrast) */
        const SeqStep *stp = seq_step_get(pat, uisq.trk, (uint8_t)(uisq.page * 16u + (uint8_t)i));
        uint8_t need = pat->trk[uisq.trk].is_drum ? SQF_LOCK : (SQF_NOTE | SQF_LOCK);
        if (stp && (stp->flags & need))
            m |= 1u << SQ_WKEY[i];
    }
    return m & ~ui_seq_key_leds();
}

/* Ultra-dim steady tier: currently unused (drum lanes use mid/dim ladder for reliable FM-1 visibility) */
SMALL uint32_t ui_seq_key_leds_ulow(void)
{
    return 0;
}

/* Bright accent tier ONLY: single moving playhead on GRID/TRIG/EUCLID, soloed keys on TRACKS, playing slot on PATTERNS.
 * All other active keys use the calm mid tier (~8%) on hardware to eliminate glare. */
SMALL uint32_t ui_seq_key_leds_hi(void)
{
    uint32_t m = 0;
    int i;
    if (uisq.mode == UISQ_NONE)
        return 0;
    if (away) {
        if (seq_playing() && uisq.play_step != 0xFFu && (uisq.play_step >> 4) == uisq.page)
            return 1u << SQ_WKEY[uisq.play_step & 15u];
        return 0;
    }
    if (uisq.mode == UISQ_TRACKS) {
        const SeqPat *pat = seq_live_pat(uisq.pat);
        for (i = 0; i < SQ_NTRK; i++)
            if (pat->trk[i].solo)
                m |= 1u << SQ_WKEY[SQ_NTRK + i];
        return m;
    }
    if (uisq.mode == UISQ_CHAIN) {
        const SeqChain *ch = seq_chain_live();
        if (ch->chain_on && seq_playing() && seq_chain_entered()) {
            uint8_t ps = seq_cur_chain_idx();
            if (ps < 8u && ps < ch->chain_len)
                return 1u << SQ_WKEY[8u + ps];
        }
        return 0;
    }
    if ((uisq.mode == UISQ_GRID || uisq.mode == UISQ_TRIG || uisq.mode == UISQ_EUCLID) &&
        uisq.play_step != 0xFFu && (uisq.play_step >> 4) == uisq.page) {
        uint32_t bit = 1u << SQ_WKEY[uisq.play_step & 15u];
        return ui_seq_key_leds() & bit;
    }
    return 0;
}
